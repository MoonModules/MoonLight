/// @module I80Peripheral
/// @also ParallelLedDriver

#include "doctest.h"
#include "light/drivers/ParallelLedDriver.h"
#include "light/drivers/I80Peripheral.h"   // I80Peripheral: the i80 clock/DC defaults
#include "correction_presets.h"
#include "platform/platform_leds.h"   // RmtLoopbackResult
#include "platform/platform_io.h"   // clearTestGpioCapability, GpioCapability, setTestGpioCapability

#include <cstring>
#include <vector>

// The DRIVER half of the 74HCT595 shift-register expander (unit_ParallelSlots pins the encoded bits): the arithmetic the memory budget depends on, and the config guards that stop a mis-wired board from emitting an unsustainable waveform.
//
//   - lanes = pins x 8 (each data pin fans out to 8 strands through its '595)
//   - the DMA frame grows x8 (a '595 is serial-in: presenting a slot costs 8 shift cycles)
//   - but extra STRANDS are free (they ride the bus width), so 15x256 and 48x256 cost the SAME
//   - the bus stays 8-bit: 48 strands on 6 pins is not a 16-bit bus
//   - the latch is a bus lane, so it must not collide with a data pin

namespace {

using mm::nrOfLightsType;

// A mock peripheral whose "bus" is plain memory (the shape of MockPeripheral in unit_ParallelLedDriver_doublebuffer.cpp), so the lane/frame arithmetic is provable on the host; it models an i80-shaped bus (powerOfTwoBus true).
class MockPeripheral : public mm::LedPeripheral {
public:
    uint8_t lanesAvailable() const MM_NONBLOCKING override { return 8; }   // 8 data lines, like an 8-bit bus
    bool powerOfTwoBus() const override { return true; }    // the BUS rounds to 8/16 whatever the pin count
    bool loopbackFullWidth() const override { return false; }
    bool supportsPinExpander() const override { return true; }   // memory bus: the expander is allowed
    const char* initFailMsg() const override { return "mock init failed"; }
    mm::LedHwBlock hwBlock() const override { return mm::LedHwBlock::None; }   // mock drives no real block

    void addBusControls(mm::ControlList&) override {}
    bool busControlTriggersBuild(const char*) const override { return false; }
    void recordBusPins() override {}
    bool extraBusPinsCurrent() const override { return true; }
    const char* validateBusPins(const uint16_t*, uint8_t) const override { return nullptr; }
    const char* validateBusFatal() const override { return nullptr; }
    uint16_t clockPinForBus() const override { return 99; }   // a recognizable "parked here" sentinel

    bool busInit(size_t frameBytes, bool) override {
        cap_ = frameBytes;
        buf_.assign(frameBytes, 0);
        return true;
    }
    uint8_t* busBuffer(uint8_t i) override { return (i == 0 && !buf_.empty()) ? buf_.data() : nullptr; }
    size_t busCapacity() const override { return cap_; }
    // busTransmit models the enqueue/completion split: true means the transfer is queued (like esp_lcd's tx_color returning ESP_OK), not that the frame reached the wire; completion is the separate signal busWait gives.
    bool busTransmit(uint8_t, size_t) override { transmits_++; return true; }
    // busWait is the completion half: `waitTimesOut` models a done-signal that stays silent (a stuck DMA); the driver degrades instead of wedging and holds a buffer a transfer may still read untouched.
    bool busWait(uint8_t, uint32_t) override { return !waitTimesOut; }
    bool waitTimesOut = false;
    // `abandonRefused` models a transfer the peripheral cannot cancel and which still runs, as a slow queued SPI transfer is.
    bool busAbandon(uint8_t) override { return !abandonRefused; }
    bool abandonRefused = false;
    uint32_t busLastTransmitUs() const override { return 0; }
    void busDeinit() override { cap_ = 0; buf_.clear(); }
    mm::platform::RmtLoopbackResult busLoopback(const uint8_t*, size_t, size_t, uint8_t) override {
        return {};
    }

    size_t transmitCount() const { return transmits_; }

private:
    std::vector<uint8_t> buf_;
    size_t cap_ = 0;
    size_t transmits_ = 0;
};

// A ParallelLedDriver subclass that exposes the protected lane-math internals a test needs (physPins_, encodeRows), keeping the production class's public surface narrow, as unit_MultiPinLedDriver.cpp's `Expose` does.
class MockShiftDriver : public mm::ParallelLedDriver {
public:
    MockShiftDriver() { setMaxCurrentForTest(0); }   // these tests read exact wire bytes, not the current limit
    // The streaming ring encodes one SLICE at a time into the small buffer the DMA reads next, which is sound only if a sliced encode is byte-identical to the whole-frame encode; this exposes the encoder to pin that.
    template <class Slot>
    void encodeSliceForTest(uint8_t outCh, uint8_t* dst, mm::nrOfLightsType first,
                            mm::nrOfLightsType count, bool closeFrame) {
        this->template encodeRows<Slot>(outCh, dst, first, count, closeFrame);
    }
    // Test-only view of the derived lane math.
    uint8_t physPinsForTest() const { return physPins_; }
    // The GPIO list + length handed to the PERIPHERAL, the two must agree, or the platform reads off the end of the array. See the padding test below. (busPinList/busPinCount are already public.)
    const uint16_t* busPinListForTest() { return this->busPinList(); }
    uint8_t busPinCountForTest() const { return this->busPinCount(); }
};

// Bring a mock driver up on `lights` lights with the given pin list and expander setting. shiftOn fits the 74HCT595 expander (8 strands per pin); latch is the latch GPIO.
void wire(MockShiftDriver& d, MockPeripheral& peripheral, mm::Buffer& src, mm::Correction& corr,
          nrOfLightsType lights, const char* pins, bool shiftOn, int8_t latch,
          const char* ledsPerPin = "") {
    d.setPeripheralForTest(&peripheral);
    std::strcpy(d.pins, pins);
    std::strcpy(d.ledsPerPin, ledsPerPin);
    d.pinExpander = shiftOn;
    d.latchPin = latch;
    // These tests exercise the SINGLE-buffer expander/ring path: MockPeripheral::busInit ignores the double-buffer request, so the driver runs in single-buffer mode explicitly.
    d.doubleBuffer = false;
    REQUIRE(src.allocate(lights, 3) == (lights > 0));
    mm::rebuildFromPreset(corr, 255, mm::PresetOrder::GRB);
    d.defineControls();
    d.setSourceBuffer(&src);
    d.correctionForTest() = corr;
    d.applyState();
}

} // namespace

// Each data pin fans out to 8 strands through its '595, so the driver drives pins x 8 lanes: pins are the scarce resource, not strands.
TEST_CASE("shift register: lanes = pins x 8") {
    MockShiftDriver d;
    MockPeripheral peripheral;
    mm::Buffer src;
    mm::Correction corr;
    // 6 data pins + a latch → 48 strands, the PO's 48x256 panel.
    wire(d, peripheral, src, corr, 48 * 256, "1,2,3,4,5,6", /*shiftOn=*/true, /*latch=*/7);

    CHECK(d.physPinsForTest() == 6);
    CHECK(d.laneCount() == 48);          // 6 pins x 8 outputs
    CHECK(d.maxLaneLights() == 256);     // 12288 lights spread over 48 strands
}

// ROBUSTNESS INVARIANT: a driver consumes only what it drives (pins x ledsPerPin) and clamps any excess lights the layout declares, so every source read stays in-bounds; source = 1920, capacity 2 x 8 x 60 = 960, furthest read < 1920.
TEST_CASE("shift register: driver clamps to pins x ledsPerPin, ignoring a larger layout") {
    MockShiftDriver d;
    MockPeripheral peripheral;
    mm::Buffer src;
    mm::Correction corr;
    // Source is 1920 lights (a 5x3 grid of 8x16 panels); the driver only drives 2 pins x 8 x 60 = 960.
    wire(d, peripheral, src, corr, /*lights=*/1920, "9,10", /*shiftOn=*/true, /*latch=*/11, /*ledsPerPin=*/"60");

    CHECK(d.laneCount() == 16);           // 2 pins x 8 outputs
    CHECK(d.maxLaneLights() == 60);       // clamped to ledsPerPin, NOT the 1920/16 the source could feed

    // Every lane drives exactly ledsPerPin, and the total the driver consumes is its capacity (960), not the source's 1920, the excess is ignored.
    nrOfLightsType total = 0;
    for (uint8_t i = 0; i < d.laneCount(); i++) {
        CHECK(d.laneLightCount(i) == 60);
        total += d.laneLightCount(i);
    }
    CHECK(total == 960);

    // The furthest source light the encode addresses is laneStart_[last] + (maxLaneLights - 1) = 959, strictly inside the 1920 source, so no read runs past the buffer.
    CHECK(total <= src.count());
}

// Direct mode is unchanged: one strand per pin, no latch. Pins the no-regression half, the expander must not have altered the existing behavior.
TEST_CASE("shift register: direct mode still drives one strand per pin") {
    MockShiftDriver d;
    MockPeripheral peripheral;
    mm::Buffer src;
    mm::Correction corr;
    wire(d, peripheral, src, corr, 4 * 256, "1,2,3,4", /*shiftOn=*/false, /*latch=*/-1);

    CHECK(d.physPinsForTest() == 4);
    CHECK(d.laneCount() == 4);           // no fan-out
    CHECK(d.maxLaneLights() == 256);
}

// The budget counts every lane's lights together, and its line takes the resting status's place.
TEST_CASE("ParallelLedDriver applies its current budget over all its lanes and shows the lights it carries") {
    MockShiftDriver d;
    MockPeripheral peripheral;
    mm::Buffer src;
    mm::Correction corr;
    d.setMaxCurrentForTest(300);   // 256 lights idle at 256 mA, which leaves 44: seven lights at a tenth of 60 mA
    wire(d, peripheral, src, corr, 4 * 64, "1,2,3,4", /*shiftOn=*/false, /*latch=*/-1);
    CHECK(d.currentLimit() == doctest::Approx(0.1f));
    CHECK(d.litLights() == 7);
    REQUIRE(d.status() != nullptr);
    CHECK(std::strstr(d.status(), "7 of 256 lights lit") != nullptr);
}

// The wire carries the budget: the lights it carries go out corrected, every light past them black, on every lane.
TEST_CASE("ParallelLedDriver sends the lights its budget carries and black past them") {
    MockShiftDriver d;
    MockPeripheral peripheral;
    mm::Buffer src;
    mm::Correction corr;
    d.setMaxCurrentForTest(300);   // seven of 256 lights lit, as above
    wire(d, peripheral, src, corr, 4 * 64, "1,2,3,4", /*shiftOn=*/false, /*latch=*/-1);
    REQUIRE(d.litLights() == 7);
    const size_t bytes = d.frameBytes();
    const auto encode = [&] {
        std::vector<uint8_t> out(bytes, 0);
        d.encodeSliceForTest<uint8_t>(3, out.data(), 0, 0, /*closeFrame=*/true);
        return out;
    };
    std::memset(src.data(), 0, static_cast<size_t>(src.count()) * 3);
    const std::vector<uint8_t> dark = encode();
    std::memset(src.data(), 255, static_cast<size_t>(src.count()) * 3);
    const std::vector<uint8_t> white = encode();
    std::memset(src.data() + 7 * 3, 0, static_cast<size_t>(src.count() - 7) * 3);
    const std::vector<uint8_t> firstSeven = encode();
    CHECK(white == firstSeven);   // the lights past the seventh go out black whatever the effect drew
    CHECK(white != dark);         // and the seven carry their color
}

// The x8 fan-out multiplies the frame, but extra STRANDS are free (they ride the bus width): 15x256 and 48x256 lights cost the SAME DMA frame, the fact the memory model rests on.
TEST_CASE("shift register: frame is set by strand LENGTH and the fan-out, not by strand COUNT") {
    mm::Correction corr;

    // 2 pins x 8 = 16 strands, 256 lights each.
    MockShiftDriver small;
    MockPeripheral peripheralSmall;
    mm::Buffer srcSmall;
    wire(small, peripheralSmall, srcSmall, corr, 16 * 256, "1,2", /*shiftOn=*/true, /*latch=*/3);
    CHECK(small.laneCount() == 16);
    CHECK(small.maxLaneLights() == 256);

    // 6 pins x 8 = 48 strands, still 256 lights each, 3x the strands, 3x the lights.
    MockShiftDriver big;
    MockPeripheral peripheralBig;
    mm::Buffer srcBig;
    wire(big, peripheralBig, srcBig, corr, 48 * 256, "1,2,3,4,5,6", /*shiftOn=*/true, /*latch=*/7);
    CHECK(big.laneCount() == 48);
    CHECK(big.maxLaneLights() == 256);

    // Same strand LENGTH → same frame, despite 3x the strands and 3x the lights.
    CHECK(big.frameBytes() == small.frameBytes());
}

// The x8 IS paid for, in the frame: the same strands at the same length cost 8x the DMA bytes with the expander fitted. (This is what walls the classic ESP32, its DMA can't reach PSRAM.)
TEST_CASE("shift register: the fan-out costs 8x the DMA frame") {
    mm::Correction corr;

    // 8 strands, 256 lights each, direct (8 pins, one strand each).
    MockShiftDriver direct;
    MockPeripheral peripheralDirect;
    mm::Buffer srcDirect;
    wire(direct, peripheralDirect, srcDirect, corr, 8 * 256, "1,2,3,4,5,6,7,8", /*shiftOn=*/false, /*latch=*/-1);
    CHECK(direct.laneCount() == 8);
    CHECK(direct.maxLaneLights() == 256);

    // The same 8 strands at the same length, but through ONE pin's '595.
    MockShiftDriver shifted;
    MockPeripheral peripheralShifted;
    mm::Buffer srcShifted;
    wire(shifted, peripheralShifted, srcShifted, corr, 8 * 256, "1", /*shiftOn=*/true, /*latch=*/2);
    CHECK(shifted.laneCount() == 8);
    CHECK(shifted.maxLaneLights() == 256);

    // Identical strands, but the serial shift-out costs 8 bus words per slot instead of 1; the ratio is asserted as substantial growth, not exactly 8x, because both frames carry a scaled 64-byte-aligned latch pad.
    CHECK(shifted.frameBytes() > direct.frameBytes() * 7);
}




// The bus width follows the PHYSICAL pins (+ the latch lane), not the strand count: 48 strands on 6 pins is still an 8-bit bus, else 16-bit slots on an 8-bit bus would emit garbage.
TEST_CASE("shift register: 48 strands on 6 pins is still an 8-bit bus") {
    MockShiftDriver d;
    MockPeripheral peripheral;
    mm::Buffer src;
    mm::Correction corr;
    wire(d, peripheral, src, corr, 48 * 256, "1,2,3,4,5,6", /*shiftOn=*/true, /*latch=*/7);

    CHECK(d.laneCount() == 48);   // ...strands, but
    // frameBytes = rows x channels x 24 slots x slotBytes x 8 (+ pad). With an 8-bit bus slotBytes is 1; a (wrong) 16-bit bus would double this. Derive the expected value from the 8-bit assumption and check the driver agrees.
    const size_t rowBytes = static_cast<size_t>(256) * 3 * 24 * 1 * 8;
    CHECK(d.frameBytes() >= rowBytes);
    CHECK(d.frameBytes() < rowBytes * 2);   // a 16-bit bus would be >= 2x
}

// The latch is a real bus lane (a bit in every bus word), so it cannot double as a data pin, that lane would carry the latch waveform instead of pixel data. A config error, not a crash.
TEST_CASE("shift register: latchPin colliding with a data pin is a config error") {
    MockShiftDriver d;
    MockPeripheral peripheral;
    mm::Buffer src;
    mm::Correction corr;
    wire(d, peripheral, src, corr, 8 * 256, "1,2,3,4", /*shiftOn=*/true, /*latch=*/3);   // 3 is a data pin

    CHECK(d.severity() == mm::MoonModule::Severity::Error);
    CHECK(d.laneCount() == 0);   // idles rather than driving a broken bus
}

// Without a latch the '595s never present a byte, so the strands would stay dark. Refuse the config rather than run a bus that silently outputs nothing.
TEST_CASE("shift register: the expander needs a latchPin") {
    MockShiftDriver d;
    MockPeripheral peripheral;
    mm::Buffer src;
    mm::Correction corr;
    wire(d, peripheral, src, corr, 8 * 256, "1,2,3,4", /*shiftOn=*/true, /*latch=*/-1);   // unset

    CHECK(d.severity() == mm::MoonModule::Severity::Error);
    CHECK(d.laneCount() == 0);
}

// The latch must not land on the peripheral's WR/DC pins (bench-found: WR defaults to GPIO 10), a silent-garbage failure; I80Peripheral::validateBusFatal guards that, this pins the base's data-pin collision half.
TEST_CASE("shift register: driver refuses a latch that collides with a data lane") {
    MockShiftDriver d;
    MockPeripheral peripheral;
    mm::Buffer src;
    mm::Correction corr;
    // Latch on data pin 2 → the lane would carry the latch waveform instead of pixels.
    wire(d, peripheral, src, corr, 8 * 256, "1,2,3", /*shiftOn=*/true, /*latch=*/2);
    CHECK(d.severity() == mm::MoonModule::Severity::Error);
    CHECK(d.laneCount() == 0);
}

// The loopback test frame carries the expander's x8 factor, else the real DMA path clocks out a truncated waveform and every bit fails like broken hardware; the mock's busLoopback is a stub, so this pins the SIZE arithmetic.
TEST_CASE("shift register: the loopback test frame is 8x the direct-mode frame") {
    mm::Correction corr;

    MockShiftDriver direct;
    MockPeripheral peripheralDirect;
    mm::Buffer srcDirect;
    wire(direct, peripheralDirect, srcDirect, corr, 8 * 64, "1,2,3,4,5,6,7,8", /*shiftOn=*/false, /*latch=*/-1);

    MockShiftDriver shifted;
    MockPeripheral peripheralShifted;
    mm::Buffer srcShifted;
    wire(shifted, peripheralShifted, srcShifted, corr, 8 * 64, "1", /*shiftOn=*/true, /*latch=*/2);

    // Same strands, same length; the shift frame pays 8 bus words per slot instead of 1, and frameBytes() mirrors the loopback's per-light sizing, so the ratio is the invariant worth pinning.
    CHECK(shifted.frameBytes() > direct.frameBytes() * 7);
}

// Robust to any input (CLAUDE.md): flipping the expander on and off on a live driver must reconfigure cleanly each time, never wedge or leave stale lane state behind.
TEST_CASE("shift register: toggling the expander live reconfigures cleanly") {
    MockShiftDriver d;
    MockPeripheral peripheral;
    mm::Buffer src;
    mm::Correction corr;
    wire(d, peripheral, src, corr, 8 * 256, "1,2,3,4", /*shiftOn=*/false, /*latch=*/-1);
    CHECK(d.laneCount() == 4);
    const size_t directFrame = d.frameBytes();

    // Expander ON (with a latch) → 32 strands, bigger frame.
    d.pinExpander = true;
    d.latchPin = 7;
    d.applyState();
    CHECK(d.laneCount() == 32);          // 4 pins x 8
    CHECK(d.frameBytes() > directFrame);

    // ...and back OFF → exactly the original configuration, no residue.
    d.pinExpander = false;
    d.applyState();
    CHECK(d.laneCount() == 4);
    CHECK(d.frameBytes() == directFrame);
    CHECK(d.severity() != mm::MoonModule::Severity::Error);
}

// REGRESSION GUARDS for the 2026-07-14 bench failure: the x8 frame (154 KB) takes ~4.6 ms, esp_lcd's mount failed silently mid-transfer, and the driver waited out a 1 s timeout per frame; these pin the observable behavior, not the encoder layout.

// A transfer that stays pending forever must not wedge the driver (the bench saw a 42 ms tick for a 4.6 ms transfer): it stays responsive and leaves the in-flight buffer intact.
TEST_CASE("shift register: a transfer that never completes does not wedge the driver") {
    MockShiftDriver d;
    MockPeripheral peripheral;
    mm::Buffer src;
    mm::Correction corr;
    wire(d, peripheral, src, corr, 16 * 256, "1,2", /*shiftOn=*/true, /*latch=*/3);
    REQUIRE(d.laneCount() == 16);

    peripheral.waitTimesOut = true;      // the DMA's done signal stays silent: exactly the bench failure

    // Tick repeatedly. The driver must keep running (no hang, no crash) and must NOT report success.
    for (int i = 0; i < 5; i++) d.tick();

    // It must still be alive and configured, degraded, not dead.
    CHECK(d.laneCount() == 16);
    CHECK(d.severity() != mm::MoonModule::Severity::Error);
}

// While a transfer may still read a buffer, the driver must NOT encode into it again, or half of one frame and half of the next reach the wire (the bench's scattered random pixels).
TEST_CASE("shift register: a timed-out transfer never gets its buffer re-encoded") {
    MockShiftDriver d;
    MockPeripheral peripheral;
    mm::Buffer src;
    mm::Correction corr;
    wire(d, peripheral, src, corr, 16 * 256, "1,2", /*shiftOn=*/true, /*latch=*/3);

    peripheral.waitTimesOut = true;
    d.tick();                       // starts a transfer that will never complete
    const size_t transmitsAfterFirst = peripheral.transmitCount();

    // Snapshot the buffer the stuck transfer still reads (via busBuffer(0), the memory the encoder writes): no new transmit and no re-encode, so the bytes stay unchanged while the transfer is in flight.
    const uint8_t* live = peripheral.busBuffer(0);
    REQUIRE(live != nullptr);
    const std::vector<uint8_t> snapshot(live, live + peripheral.busCapacity());

    d.tick();                       // must NOT transmit again NOR re-encode over the live buffer
    d.tick();

    CHECK(peripheral.transmitCount() == transmitsAfterFirst);   // no new transfer while the old one is stuck
    // And the buffer contents are untouched, the stronger invariant the timeout exists to protect.
    const uint8_t* after = peripheral.busBuffer(0);
    REQUIRE(after != nullptr);
    CHECK(std::vector<uint8_t>(after, after + peripheral.busCapacity()) == snapshot);
}

// A broken bus must not cost the user the DEVICE: a persistently dead bus is GIVEN UP ON, the driver reports the failure and stops spending the render thread, so output idles while WiFi/HTTP stay reachable.
TEST_CASE("a persistently dead bus is given up on, so it cannot starve the device") {
    MockShiftDriver d;
    MockPeripheral peripheral;
    mm::Buffer src;
    mm::Correction corr;
    wire(d, peripheral, src, corr, 16 * 256, "1,2", /*shiftOn=*/true, /*latch=*/3);

    peripheral.waitTimesOut = true;   // the DMA never signals done, every frame, forever

    for (int i = 0; i < 40; i++) d.tick();

    // It gave up: the failure is REPORTED (the user can see why the LEDs are dark)...
    CHECK(d.severity() == mm::MoonModule::Severity::Error);
    // ...and it stopped spending the render thread on a bus that stays dead: the exact count is free, but it is BOUNDED, not all 40 ticks.
    CHECK(peripheral.transmitCount() < 40u);
}

// The give-up retry abandons a missed transfer only where the peripheral lets go of it: a slow SPI transfer cannot be canceled and still reads its buffer, so the retry leaves its bytes as they are.
TEST_CASE("a give-up retry leaves alone a buffer whose transfer the peripheral still runs") {
    MockShiftDriver d;
    MockPeripheral peripheral;
    mm::Buffer src;
    mm::Correction corr;
    wire(d, peripheral, src, corr, 16 * 256, "1,2", /*shiftOn=*/true, /*latch=*/3);

    peripheral.waitTimesOut = true;
    peripheral.abandonRefused = true;
    d.tick();   // the transfer that keeps running
    const uint8_t* live = peripheral.busBuffer(0);
    REQUIRE(live != nullptr);
    const std::vector<uint8_t> snapshot(live, live + peripheral.busCapacity());
    std::memset(src.data(), 0x55, src.bytes());   // a new picture, so an encode over the live buffer would change it
    for (int i = 0; i < 200; i++) d.tick();   // past the give-up and several of its retries
    CHECK(peripheral.transmitCount() == 1u);
    CHECK(std::vector<uint8_t>(live, live + peripheral.busCapacity()) == snapshot);

    peripheral.abandonRefused = false;   // the peripheral lets go: the next retry encodes the new picture and sends it
    for (int i = 0; i < 60; i++) d.tick();
    CHECK(peripheral.transmitCount() > 1u);
    CHECK(std::vector<uint8_t>(live, live + peripheral.busCapacity()) != snapshot);
}

// Giving up must not be permanent: the user fixes the setting that broke the bus, the driver rebuilds, and the LEDs come back, no reboot (the live-reconfiguration rule).
TEST_CASE("a given-up driver recovers when the bus is fixed") {
    MockShiftDriver d;
    MockPeripheral peripheral;
    mm::Buffer src;
    mm::Correction corr;
    wire(d, peripheral, src, corr, 16 * 256, "1,2", /*shiftOn=*/true, /*latch=*/3);

    peripheral.waitTimesOut = true;
    for (int i = 0; i < 40; i++) d.tick();
    REQUIRE(d.severity() == mm::MoonModule::Severity::Error);   // gave up
    const size_t transmitsWhileDead = peripheral.transmitCount();

    // The user fixes the config: the bus is rebuilt, and now transfers complete.
    peripheral.waitTimesOut = false;
    d.applyState();          // prepare -> reinit: a fresh bus deserves a clean slate

    for (int i = 0; i < 5; i++) d.tick();

    CHECK(peripheral.transmitCount() > transmitsWhileDead);               // transmitting again
    CHECK(d.severity() != mm::MoonModule::Severity::Error);     // and the error is cleared
}

// THE INVARIANT THE STREAMING RING RESTS ON: encoding in slices yields EXACTLY the bytes of the whole-frame encode, and only the LAST slice closes the frame (the latch pad), else a mid-frame pad resets the strand halfway.
TEST_CASE("streaming ring: a sliced encode is byte-identical to the whole-frame encode") {
    mm::Correction corr;
    MockShiftDriver whole;
    MockPeripheral peripheral;
    mm::Buffer srcWhole;
    wire(whole, peripheral, srcWhole, corr, 16 * 32, "1,2", /*shiftOn=*/true, /*latch=*/3);
    REQUIRE(whole.maxLaneLights() == 32);

    // Fill the source with a dense, varied pattern, a sparse/zero buffer would hide a slicing bug.
    for (nrOfLightsType i = 0; i < 16 * 32; i++) {
        uint8_t* px = srcWhole.data() + i * 3;
        px[0] = static_cast<uint8_t>(i * 7 + 1);
        px[1] = static_cast<uint8_t>(i * 13 + 2);
        px[2] = static_cast<uint8_t>(i * 29 + 3);
    }

    const uint8_t outCh = 3;
    const size_t bytes = whole.frameBytes();
    std::vector<uint8_t> refBuf(bytes, 0), sliceBuf(bytes, 0);

    // Reference: the whole frame in one call (what the driver does today).
    whole.encodeSliceForTest<uint8_t>(outCh, refBuf.data(), 0, 0, /*closeFrame=*/true);

    // The ring's way: the same frame in slices of 8 rows, each written at its own offset. Only the final slice closes the frame.
    const nrOfLightsType rows = whole.maxLaneLights();
    const nrOfLightsType per = 8;
    // Bytes one row emits: channels x 8 bits x 3 slots x outputsPerPin, at 1 byte per slot (8-bit bus).
    const size_t rowBytes = static_cast<size_t>(outCh) * 8 * 3 * 8;
    for (nrOfLightsType first = 0; first < rows; first += per) {
        const bool last = (first + per >= rows);
        whole.encodeSliceForTest<uint8_t>(outCh, sliceBuf.data() + first * rowBytes,
                                          first, per, /*closeFrame=*/last);
    }

    CHECK(std::memcmp(refBuf.data(), sliceBuf.data(), bytes) == 0);
}

// The pin list handed to the peripheral is exactly as long as its count: busPinList() pads to the bus width with spares parked on the clock pin, unless the backend routes its own GPIOs and says it needs no pad (a pad claims a REAL pin).
TEST_CASE("a peripheral that routes its own pins is handed only the lanes it drives") {
    mm::Buffer src;
    mm::Correction corr;

    struct SelfRoutingPeripheral : MockPeripheral {
        bool spareLanesNeedPad() const override { return false; }
    };

    SUBCASE("direct mode: 3 pins stay 3 lanes, nothing parked on the clock pin") {
        MockShiftDriver d;
        SelfRoutingPeripheral peripheral;
        wire(d, peripheral, src, corr, 64, "1,2,4", /*shiftOn=*/false, /*latch=*/-1);

        REQUIRE(d.busPinCountForTest() == 3);
        const uint16_t* list = d.busPinListForTest();
        CHECK(list[0] == 1);
        CHECK(list[1] == 2);
        CHECK(list[2] == 4);
        for (uint8_t i = 0; i < 3; i++) CHECK(list[i] != 99);   // the clock pin is never claimed
    }

    SUBCASE("shift mode: the latch is a real lane, so it is still handed over") {
        MockShiftDriver d;
        SelfRoutingPeripheral peripheral;
        wire(d, peripheral, src, corr, 64, "1,2", /*shiftOn=*/true, /*latch=*/7);

        REQUIRE(d.busPinCountForTest() == 3);       // 2 data + the latch
        const uint16_t* list = d.busPinListForTest();
        CHECK(list[0] == 1);
        CHECK(list[1] == 2);
        CHECK(list[2] == 7);                        // the latch lane
    }
}

TEST_CASE("bus pin list is padded to the full bus width, in both modes") {
    mm::Buffer src;
    mm::Correction corr;

    SUBCASE("direct mode: 3 pins → 8 lanes, 5 parked on the clock pin") {
        MockShiftDriver d;
        MockPeripheral peripheral;
        wire(d, peripheral, src, corr, 64, "1,2,4", /*shiftOn=*/false, /*latch=*/-1);

        REQUIRE(d.busPinCountForTest() == 8);        // the BUS width, not the pin count
        const uint16_t* list = d.busPinListForTest();
        CHECK(list[0] == 1);
        CHECK(list[1] == 2);
        CHECK(list[2] == 4);
        for (uint8_t i = 3; i < 8; i++) CHECK(list[i] == 99);   // parked on clockPinForBus()
    }

    SUBCASE("shift mode: 2 pins + latch → 8 lanes, the rest parked") {
        MockShiftDriver d;
        MockPeripheral peripheral;
        wire(d, peripheral, src, corr, 64, "1,2", /*shiftOn=*/true, /*latch=*/7);

        REQUIRE(d.busPinCountForTest() == 8);
        const uint16_t* list = d.busPinListForTest();
        CHECK(list[0] == 1);
        CHECK(list[1] == 2);
        CHECK(list[2] == 7);                                    // the latch takes bus bit physPins_
        for (uint8_t i = 3; i < 8; i++) CHECK(list[i] == 99);
    }

    // (The 16-bit bus is exercised in unit_I80LedDriver, on a driver whose chip actually HAS 16 lanes; this mock declares 8, so a 9th pin is correctly clamped away rather than widening the bus.)
}

// The shift-mode loopback frame reserves the trailing latch word encodeLoopbackFrameShift always writes (a heap overrun otherwise); ASan catches the pre-fix code, the CHECKs pin that the loopback completes and leaves the driver healthy.
TEST_CASE("shift register: the loopback frame has room for its closing latch word") {
    MockShiftDriver d;
    MockPeripheral peripheral;
    mm::Buffer src;
    mm::Correction corr;
    wire(d, peripheral, src, corr, 16 * 8, "1,2", /*shiftOn=*/true, /*latch=*/3);
    REQUIRE(d.laneCount() == 16);          // 2 pins x 8 outputs

    d.loopbackTest = true;
    d.loopbackStrand = 0;
    d.applyState();                        // arms the self-test
    d.tick();                              // builds + "transmits" the test frame (mock bus)

    // It must not have fallen into the out-of-memory branch, and must still be a live driver.
    CHECK(d.severity() != mm::MoonModule::Severity::Error);
    CHECK(d.laneCount() == 16);
}

// A peripheral that CANNOT host the '595 (Parlio's transfer cap, classic i80 = I2S) hides its pinExpander control, so the driver degrades to direct mode rather than wedge in an error status the user cannot fix.
struct NoExpanderPeripheral : MockPeripheral {
    bool supportsPinExpander() const override { return false; }
};

// Switching to a peripheral that cannot host the expander degrades the EFFECTIVE mode (pinExpanderMode()) to direct, leaving the stored pinExpander=true intact, so switching back restores shift mode, with no error status.
TEST_CASE("pinExpander degrades to direct on a peripheral that can't host it, keeping the saved value") {
    NoExpanderPeripheral peripheral;   // declared before the driver: borrowed, must outlive it
    MockShiftDriver d;
    mm::Buffer src;
    mm::Correction corr;
    // Ask for the expander (as a stale saved config or a post-switch state would): 3 data pins, latch set.
    wire(d, peripheral, src, corr, 3 * 8, "1,2,3", /*shiftOn=*/true, /*latch=*/7);

    CHECK(d.pinExpander);                                       // saved value PRESERVED (not mutated)
    CHECK_FALSE(d.pinExpanderMode());                           // but the EFFECTIVE mode is direct
    CHECK(d.severity() != mm::MoonModule::Severity::Error);     // NOT a dead-end error
    CHECK(d.laneCount() == 3);                                  // 3 pins → 3 direct lanes (not ×8)
}

// Regression: the i80 clock/DC defaults 10/11 are the FLASH bus on a classic ESP32 (a silent TG1WDT reset on the QuinLED Dig-Next-2); defaults are now chosen per chip off `i2sLanes > 0` and reinit() refuses any reserved bus pin.
TEST_CASE("the i80 clock and DC defaults never land on a chip's flash pins") {
    mm::ParallelLedDriver p;   // the wiring is the driver's, whichever peripheral drives it
    // Classic ESP32 reserves 6-11 for flash; every other supported chip has 10/11 free. Whichever build this is, the defaults must sit outside that range on the classic path.
    if constexpr (mm::platform::i2sLanes > 0) {  // compiles out on every host build; flash pins are a classic-ESP32 property
        CHECK(p.clockPin != 10);
        CHECK(p.dcPin != 11);
        CHECK((p.clockPin < 6 || p.clockPin > 11));
        CHECK((p.dcPin < 6 || p.dcPin > 11));
    }
    // And they are always real, distinct, output-capable pins: esp_lcd rejects a negative pin, and the two signals cannot share one wire.
    CHECK(p.clockPin >= 0);
    CHECK(p.dcPin >= 0);
    CHECK(p.clockPin != p.dcPin);
}

// The guard on the host: routing a bus pin onto flash/PSRAM lines busy-waits to a watchdog reset on the classic ESP32, so the driver refuses BEFORE touching the bus; setTestGpioCapability makes that testable here.
TEST_CASE("a bus pin wired to flash is refused, not routed") {
    mm::platform::clearTestGpioCapability();
    mm::platform::GpioCapability flash;      // what a flash pin reports
    flash.reserved = true;
    mm::platform::setTestGpioCapability(3, flash);

    MockShiftDriver d;
    MockPeripheral peripheral;
    mm::Buffer src;
    mm::Correction corr;
    wire(d, peripheral, src, corr, 64, "3", /*shiftOn=*/false, /*latch=*/-1);

    // Refused with a status that NAMES the pin, which is the whole point: the watchdog reset this replaces printed nothing a user could act on.
    REQUIRE(d.status() != nullptr);
    CHECK(std::strstr(d.status(), "GPIO 3") != nullptr);
    CHECK(std::strstr(d.status(), "flash") != nullptr);
    mm::platform::clearTestGpioCapability();
}

// The WR/DC half of the reserved-pin refusal, through wire()/applyState() with a REAL I80Peripheral (validateBusFatal needs the owner_ that attach() sets): at full bus width WR has no spare lane and DC bypasses the lane list.
TEST_CASE("a full-width bus still refuses a WR or DC pin wired to flash") {
    mm::platform::clearTestGpioCapability();
    mm::platform::GpioCapability flash;
    flash.reserved = true;
    mm::platform::setTestGpioCapability(11, flash);       // stands in for a flash pin

    // Inlined rather than routed through wire(), which is typed to MockPeripheral&: this test needs the REAL I80Peripheral (see the class comment above) so owner_ is genuinely attached.
    MockShiftDriver d;
    mm::I80Peripheral peripheral;
    mm::Buffer src;
    mm::Correction corr;
    d.clockPin = 10;
    d.dcPin    = 11;                              // DC on the reserved pin
    d.setPeripheralForTest(&peripheral);
    std::strcpy(d.pins, "10,20,21,22,23,24,25,26");        // full 8-wide bus: no spare lane for WR
    d.pinExpander = false;
    d.latchPin = -1;
    d.doubleBuffer = false;
    REQUIRE(src.allocate(8, 3));
    mm::rebuildFromPreset(corr, 255, mm::PresetOrder::GRB);
    d.defineControls();
    d.setSourceBuffer(&src);
    d.correctionForTest() = corr;
    d.applyState();

    REQUIRE(d.status() != nullptr);
    CHECK(std::strstr(d.status(), "dcPin") != nullptr);
    CHECK(std::strstr(d.status(), "flash") != nullptr);

    d.clockPin = 11;                                       // and the same for WR
    d.dcPin    = 10;
    d.applyState();
    REQUIRE(d.status() != nullptr);
    CHECK(std::strstr(d.status(), "clockPin") != nullptr);

    mm::platform::clearTestGpioCapability();
}
