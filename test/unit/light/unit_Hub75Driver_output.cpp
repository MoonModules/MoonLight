/// @module Hub75Driver
/// @also DriverBase

/// What Hub75Driver asks of its output: the card the output publishes, in the order the card shows it, and the status and the peripheral block it answers once the bus runs.

#include "doctest.h"
#include "../core/conditional_controls.h"   // mm::isHidden, mm::isVisible, mm::controlIndex
#include "core/module/Control.h"
#include "hub75_port.h"
#include "hub75_blanking.h"   // mm::hub75SetBlanking
#include "light/drivers/Correction.h"
#include "correction_presets.h"   // rebuildFromPreset
#include "light/drivers/Hub75Driver.h"
#include "light/layers/Buffer.h"
#include "light/layouts/PanelLayout.h"
#include "light/layouts/PanelsLayout.h"
#include "light/layouts/RingLayout.h"
#include "platform/Hub75Bus.h"   // kHub75ParlioMaxBitDepth
#include "platform/platform_heap.h"   // alloc
#include "platform/platform_leds.h"   // setTestHub75RefreshHz, Hub75TestPort, hub75TestPort
#include "wall_fixture.h"

#include <cstring>
#include <memory>
#include <string>
#include <type_traits>
#include <vector>

namespace {

// A driver wired as in production. The driver and layer together outgrow a test stack frame.
struct WiredDriver {
    mm::Wall wall;
    mm::Buffer source;
    mm::Hub75Driver driver;

    explicit WiredDriver(uint16_t height = 32, uint16_t width = 16) : wall(width, height) {
        driver.setMaxCurrentForTest(0);   // these tests read the driver's status, not the current limit's
        REQUIRE(source.allocate(width * height, 3));
        driver.setLayer(&wall.layer);
        driver.setSourceBuffer(&source);
        driver.defineControls();   // the card first, as the module owner builds it, so the backends on offer are known
        driver.applyState();
    }
    // The owner releases a driver before destroying it, which frees what prepare() allocated.
    ~WiredDriver() { driver.release(); }
};

// An output that counts what the driver asks of it, in place of the bus output, to pin how often the driver calls across the interface.
struct CountingOutput : mm::Hub75Output {
    size_t count = 16u * 32u;           // the lights it answers
    mutable size_t lightsCalls = 0;     // counted from const lights()
    size_t shows = 0;
    size_t probe = 0;                   // the light whose red show() records
    uint8_t probeRed = 0;               // the red of light `probe` in the last frame shown
    const char* warn = nullptr;         // the warning it answers, null while healthy

    void addWiringControls(mm::ControlList&) override {}
    void addControls(mm::ControlList&) override {}
    bool onControlChanged(const char*) override { return false; }
    bool affectsPrepare(const char*) const override { return false; }
    mm::DepthRange depthRange() const override { return {2, 6}; }
    size_t frameBytes(uint16_t, uint16_t, uint8_t) const override { return 0; }
    const char* open(uint16_t, uint16_t) override { return nullptr; }
    const char* describe() const MM_NONBLOCKING override { return "counting"; }
    const char* warning() const MM_NONBLOCKING override { return warn; }
    size_t lights() const MM_NONBLOCKING override { lightsCalls++; return count; }
    void show(const uint8_t* rgb, uint8_t) MM_NONBLOCKING override { shows++; probeRed = rgb[probe * 3]; }
    void tick1s() MM_NONBLOCKING override {}
    void close() override {}
    mm::LedHwBlock hwBlock() const override { return mm::LedHwBlock::LcdCam; }
    uint8_t fixedPins(mm::MoonModule::FixedPin*, uint8_t) const override { return 0; }
};

// A driver on a 16 x 32 wall over a counting output, on the heap since a driver and a layer outgrow a test's stack frame; the driver is unprepared.
struct CountedDriver {
    mm::Wall wall{16, 32};
    mm::Buffer source;
    mm::Hub75Driver driver;
    CountingOutput out;

    CountedDriver() {
        driver.setMaxCurrentForTest(0);   // these tests read the driver's status, not the current limit's
        REQUIRE(source.allocate(16 * 32, 3));
        driver.outputForTest() = &out;
        driver.setLayer(&wall.layer);
        driver.setSourceBuffer(&source);
        mm::Correction correction;
        mm::rebuildFromPreset(correction, 255, mm::PresetOrder::RGB);
        driver.correctionForTest() = correction;
    }
    ~CountedDriver() { driver.release(); }
};

// The status a healthy 16x32 panel shows on the bus.
const char* const kHealthyStatus = "16x32, 1/16 scan, 6-bit, 11,160 Hz, 54% duty (LCD_CAM)";
// A driver on the bus in that layout, opened.
std::unique_ptr<WiredDriver> runningWiredDriver() {
    auto w = std::make_unique<WiredDriver>();
    REQUIRE(w->driver.severity() == mm::MoonModule::Severity::Status);
    return w;
}

// Give `d` a gain, which asks for tables, under a heap that refuses them, which the status says.
void gainsShort(mm::Hub75Driver& d) {
    d.correctionForTest().gainGreen = 128;
    mm::RefuseAbove refuse(512);   // the gained tables, four rows of 256 bytes, are refused
    d.rebuildCorrection(255);
}

const char* const kPinNames[] = {"r1", "g1", "b1", "r2", "g2", "b2", "a", "b", "c", "d", "e", "clk", "lat", "oe"};

}  // namespace

TEST_CASE("Hub75Driver's card lists the board, the fourteen pins, the peripheral, the scan rate, the depth, the minimum refresh, the clock edge, blanking and the refresh, each bound to its own member") {
    // A saved config reads the card by name and writes through the bound member, so the order, the ranges and the binding stay as they are.
    auto d = std::make_unique<mm::Hub75Driver>();
    d->defineControls();
    const char* const expected[] = {"board", "r1", "g1", "b1", "r2", "g2", "b2", "a", "b", "c", "d", "e",
                                    "clk", "lat", "oe", "peripheral", "scan", "bitDepth", "minRefresh", "clockEdge", "blankBefore", "blankAfter", "refresh"};
    const void* const bound[] = {&d->boardSel, &d->r1, &d->g1, &d->b1, &d->r2, &d->g2, &d->b2, &d->addrA, &d->addrB,
                                 &d->addrC, &d->addrD, &d->addrE, &d->clk, &d->lat, &d->oe, &d->peripheralSel_,
                                 &d->scanSel, &d->bitDepth, &d->minRefresh, &d->clockEdgeSel, &d->blankBefore, &d->blankAfter, nullptr};   // the refresh readout binds a text buffer
    const size_t count = sizeof(expected) / sizeof(expected[0]);
    // The driver's own controls follow the base's, so the card's tail is Hub75Driver's, from its board on.
    const uint8_t total = d->controls().count();
    REQUIRE(total >= count);
    const uint8_t first = static_cast<uint8_t>(total - count);
    for (size_t i = 0; i < count; i++) {
        CAPTURE(i);
        const mm::ControlDescriptor& c = d->controls()[static_cast<uint8_t>(first + i)];
        CHECK(std::strcmp(c.name, expected[i]) == 0);
        if (bound[i]) CHECK(c.ptr == bound[i]);
    }
    const auto& depth = d->controls()[static_cast<uint8_t>(first + 17)];
    CHECK(depth.min == 2);
    CHECK(depth.max == mm::platform::hub75MaxBitDepth(mm::platform::Hub75Backend::LcdCam));
    CHECK(d->controls()[static_cast<uint8_t>(first + 16)].max == 5);   // auto, 1/4, 1/8, 1/16, 1/32
    CHECK(d->controls()[static_cast<uint8_t>(first + 19)].max == 2);   // rising, falling
    CHECK(d->controls()[static_cast<uint8_t>(first + 22)].type == mm::ControlType::ReadOnly);
    CHECK(d->scanSel == mm::Hub75Driver::kScanAuto);
    CHECK(d->bitDepth == 6);
    CHECK(d->clockEdgeSel == mm::Hub75Driver::kEdgeRising);
    CHECK(d->blankBefore == 0);
    CHECK(d->blankAfter == 0);
}

TEST_CASE("Hub75Driver's status names the geometry, the scan, the depth and the backend the bus runs at") {
    mm::PortGuard guard;
    auto w = std::make_unique<WiredDriver>();
    CHECK(w->driver.severity() == mm::MoonModule::Severity::Status);
    CHECK(std::string(w->driver.status()) == "16x32, 1/16 scan, 6-bit, 11,160 Hz, 54% duty (LCD_CAM)");
}

TEST_CASE("LCD_CAM blanking validates a complete update against the fitted pass") {
    mm::PortGuard guard;
    auto w = std::make_unique<WiredDriver>();
    auto& d = w->driver;
    d.blankBefore = 12;
    d.blankAfter = 2;
    d.prepare();
    const int before = mm::controlIndex(d, "blankBefore");
    const int after = mm::controlIndex(d, "blankAfter");
    REQUIRE(before >= 0);
    REQUIRE(after >= 0);
    const char* patch = R"({"blankAfter":6,"blankBefore":8})";
    CHECK(mm::applyControlValue(d.controls()[after], patch, "blankAfter") == mm::ApplyResult::Ok);
    CHECK(mm::applyControlValue(d.controls()[before], patch, "blankBefore") == mm::ApplyResult::Ok);
    d.prepare();
    CHECK(d.blankBefore == 8);
    CHECK(d.blankAfter == 6);
    CHECK(d.severity() == mm::MoonModule::Severity::Warning);
    CHECK(std::string(d.status()).find("merges gray") != std::string::npos);

    const char* saved = R"({"blankBefore":17})";
    CHECK(mm::applyControlValue(d.controls()[before], saved, "blankBefore") != mm::ApplyResult::Ok);
    CHECK(mm::applyControlValue(d.controls()[before], saved, "blankBefore", mm::ApplyPolicy::Clamp) == mm::ApplyResult::Ok);
    d.prepare();
    CHECK(d.blankBefore == 16);
    CHECK(std::string(d.status()).find("Reduce blanking") != std::string::npos);
    mm::Wall wider(128, 64);
    d.setLayer(&wider.layer);
    d.prepare();
    CHECK(d.blankBefore == 16);
    CHECK(d.severity() == mm::MoonModule::Severity::Status);
    d.setLayer(&w->wall.layer);
}

TEST_CASE("LCD_CAM blanking updates both reported duty and current budget") {
    mm::PortGuard guard;
    auto w = std::make_unique<WiredDriver>();
    auto& d = w->driver;
    const auto& out = *d.outputForTest();
    const uint64_t plainPulse = out.budgetPulse(255), plainPeriod = out.budgetPeriod();
    d.blankBefore = 8;
    d.blankAfter = 2;
    d.prepare();
    CHECK(std::string(d.outputForTest()->describe()) == "16x32, 1/16 scan, 6-bit, 11,160 Hz, 18% duty (LCD_CAM)");
    CHECK(out.budgetPulse(255) * plainPeriod < plainPulse * out.budgetPeriod());   // fewer lit clocks in the address
    CHECK(out.budgetPulse(255) * 112 == 20 * out.budgetPeriod());   // 20 lit clocks in 112 per address

    d.blankBefore = 16;
    d.prepare();
    CHECK(std::string(d.status()).find("Reduce blanking") != std::string::npos);
}

TEST_CASE("LCD_CAM blanking applies on the next frame with no reopen, and its status, warning and budget follow at once") {
    mm::PortGuard guard;
    auto w = std::make_unique<WiredDriver>();
    auto& d = w->driver;
    std::memset(w->source.data(), 255, w->source.bytes());
    d.tick();
    size_t bytes = 0;
    std::vector<uint8_t> before(mm::platform::hub75TestFrame(&bytes), mm::platform::hub75TestFrame(&bytes) + bytes);
    const auto deinits = mm::platform::hub75TestPort().deinits;
    const auto& out = *d.outputForTest();
    const auto [plainPulse, plainPeriod] = mm::hub75SetBlanking(d, 8, 2);
    CHECK(std::string(d.outputForTest()->describe()) == "16x32, 1/16 scan, 6-bit, 11,160 Hz, 18% duty (LCD_CAM)");
    CHECK(out.budgetPulse(255) * plainPeriod < plainPulse * out.budgetPeriod());
    d.tick();
    CHECK(mm::platform::hub75TestPort().deinits == deinits);   // the peripheral stays open
    std::vector<uint8_t> after(mm::platform::hub75TestFrame(&bytes), mm::platform::hub75TestFrame(&bytes) + bytes);
    CHECK(after != before);   // the next frame carries the dark clocks
    d.blankBefore = d.blankAfter = 16;
    d.onControlChanged("blankAfter");
    CHECK(d.severity() == mm::MoonModule::Severity::Warning);
    CHECK(std::string(d.status()).find("No lit clocks left") != std::string::npos);
    d.tick();   // a pair with no lit clock encodes a dark frame and does not crash
    d.blankBefore = d.blankAfter = 0;
    d.onControlChanged("blankBefore");
    CHECK(std::string(d.status()) == kHealthyStatus);
    CHECK(out.budgetPulse(255) * plainPeriod == plainPulse * out.budgetPeriod());
}

TEST_CASE("A live blanking change moves the current budget to what a reopen with that pair gives") {
    mm::PortGuard guard;
    auto w = std::make_unique<WiredDriver>();
    auto& d = w->driver;
    d.setMaxCurrentForTest(10);
    d.prepare();
    const uint8_t plainCeiling = d.brightnessCeiling();
    const mm::nrOfLightsType plainLit = d.litLights();
    d.blankBefore = 8;
    d.blankAfter = 2;
    d.onControlChanged("blankBefore");
    const uint8_t liveCeiling = d.brightnessCeiling();
    const mm::nrOfLightsType liveLit = d.litLights();
    CHECK((liveCeiling != plainCeiling || liveLit != plainLit));   // fewer lit clocks cost less current

    d.prepare();   // the same pair through a reopen
    CHECK(d.brightnessCeiling() == liveCeiling);
    CHECK(d.litLights() == liveLit);
}

TEST_CASE("A HUB75 frame takes the deepest bit depth whose planes fit the budget, none when even two planes exceed it") {
    mm::Hub75Geometry g;
    g.width = 16; g.height = 32; g.scanRate = 16; g.bitDepth = 6;   // 6336 bytes at 6-bit, 2560 at 5, 1024 at 2
    auto depth = [&](size_t budget) { return mm::hub75DriveFitting(g, budget, 0, 0, 0).bitDepth; };   // no chain priced, no repeats
    CHECK(depth(SIZE_MAX) == 6);
    CHECK(depth(6336) == 6);
    CHECK(depth(6335) == 5);
    CHECK(depth(1024) == 2);
    CHECK(depth(1023) == 0);
}

// @covers rule:mooncore#internal-ram
TEST_CASE("Hub75Driver runs its panel shallower when the asked depth's frame leaves internal RAM below the floor, and says so") {
    mm::PortGuard guard;
    struct FreeInternal { explicit FreeInternal(size_t b) { mm::platform::setTestFreeInternalHeap(b); } ~FreeInternal() { mm::platform::setTestFreeInternalHeap(0); } };
    {
        // The host has no PSRAM, so the 1536-byte correction buffer stays internal too and the frame leaves room for it.
        FreeInternal free(mm::platform::internalFreeFloor() + 1536 + 2800);   // room for 5-bit's 2560 bytes, short of 6-bit's 3072 at its fastest drive
        auto w = std::make_unique<WiredDriver>();
        CHECK(w->driver.severity() == mm::MoonModule::Severity::Warning);
        CHECK(std::string(w->driver.status()) == "running 5-bit: 6-bit leaves too little internal RAM for WiFi and the web UI");
    }
    {
        FreeInternal free(mm::platform::internalFreeFloor() + 4000);   // the same room, less the correction buffer: 2464 bytes, short of 5-bit
        auto w = std::make_unique<WiredDriver>();
        CHECK(std::string(w->driver.status()) == "running 4-bit: 6-bit leaves too little internal RAM for WiFi and the web UI");
    }
    {
        FreeInternal free(mm::platform::internalFreeFloor() + 500);    // short of even 2-bit's 1024
        auto w = std::make_unique<WiredDriver>();
        CHECK(w->driver.severity() == mm::MoonModule::Severity::Error);
        CHECK(std::string(w->driver.status()) == "16x32: internal RAM too short even at 2-bit");
    }
}

TEST_CASE("Hub75Driver holds the peripheral block only while its bus runs") {
    mm::PortGuard guard;
    auto w = std::make_unique<WiredDriver>();   // applying its state opens the bus
    REQUIRE(w->driver.severity() == mm::MoonModule::Severity::Status);
    CHECK(w->driver.hwBlock() == mm::LedHwBlock::LcdCam);
    w->driver.release();
    CHECK(w->driver.hwBlock() == mm::LedHwBlock::None);
    w->driver.prepare();
    CHECK(w->driver.hwBlock() == mm::LedHwBlock::LcdCam);
}

TEST_CASE("Hub75Driver asks for a re-prepare on a change to the board, each of the fourteen pins, the peripheral, the scan rate, the bit depth, the minimum refresh or the clock edge, and for none on the refresh readout or the brightness") {
    auto d = std::make_unique<mm::Hub75Driver>();
    d->defineControls();
    for (const char* name : kPinNames) {
        CAPTURE(name);
        CHECK(d->affectsPrepare(name));
    }
    for (const char* name : {"board", "peripheral", "scan", "bitDepth", "minRefresh", "clockEdge"}) {
        CAPTURE(name);
        CHECK(d->affectsPrepare(name));
    }
    CHECK_FALSE(d->affectsPrepare("refresh"));
    CHECK_FALSE(d->affectsPrepare("localBrightness"));
}

TEST_CASE("Hub75Driver offers the clock edge as rising, then falling") {
    // The labels index the select, so the first reads rising, the default, and the second falling.
    auto d = std::make_unique<mm::Hub75Driver>();
    d->defineControls();
    CHECK(mm::optionIndex(*d, "clockEdge", "rising") == mm::Hub75Driver::kEdgeRising);
    CHECK(mm::optionIndex(*d, "clockEdge", "falling") == mm::Hub75Driver::kEdgeFalling);
}

TEST_CASE("Hub75Driver offers the scan rate as auto, 1/4, 1/8, 1/16, then 1/32, on the scan select and not the clock edge's") {
    // The labels index the select, and kScanRates maps each index to the rate it names.
    auto d = std::make_unique<mm::Hub75Driver>();
    d->defineControls();
    CHECK(mm::optionIndex(*d, "scan", "auto") == mm::Hub75Driver::kScanAuto);
    CHECK(mm::optionIndex(*d, "scan", "1/4") == mm::Hub75Driver::kScan4);
    CHECK(mm::optionIndex(*d, "scan", "1/8") == mm::Hub75Driver::kScan8);
    CHECK(mm::optionIndex(*d, "scan", "1/16") == mm::Hub75Driver::kScan16);
    CHECK(mm::optionIndex(*d, "scan", "1/32") == mm::Hub75Driver::kScan32);
    CHECK(mm::optionIndex(*d, "scan", "rising") == -1);
    CHECK(mm::optionIndex(*d, "clockEdge", "1/16") == -1);
}

TEST_CASE("Hub75Driver hides the fourteen pin rows on a published board and shows them on Custom, re-rendering the card on each pick") {
    // A published map is soldered, so its pins stay bound and hidden; Custom is the hand-wired panel, whose pins the user edits.
    auto d = std::make_unique<mm::Hub75Driver>();
    d->defineControls();
    const int published = mm::optionIndex(*d, "board", "MatrixPortal S3");
    const int custom = mm::optionIndex(*d, "board", "Custom");
    REQUIRE(published >= 0);
    REQUIRE(custom >= 0);

    d->boardSel = static_cast<uint8_t>(custom);
    d->onControlChanged("board");
    for (const char* name : kPinNames) {
        CAPTURE(name);
        CHECK(mm::isVisible(*d, name));
    }

    d->boardSel = static_cast<uint8_t>(published);
    d->onControlChanged("board");
    for (const char* name : kPinNames) {
        CAPTURE(name);
        CHECK(mm::isHidden(*d, name));
    }
}

TEST_CASE("Hub75Driver keeps a pin edit on an editable board, since only a board pick writes a board's map") {
    auto d = std::make_unique<mm::Hub75Driver>();
    d->defineControls();
    d->boardSel = static_cast<uint8_t>(mm::optionIndex(*d, "board", "S3 generic"));   // editable, and not Custom
    d->onControlChanged("board");
    CHECK(d->r1 == 4);
    d->r1 = 20;
    d->onControlChanged("r1");
    CHECK(d->r1 == 20);
}

TEST_CASE("Hub75Driver leaves the card as it is on a change the output does not answer with a rebuild") {
    auto d = std::make_unique<mm::Hub75Driver>();
    d->defineControls();
    const int r1 = mm::controlIndex(*d, "r1");
    REQUIRE(r1 >= 0);
    REQUIRE(mm::isHidden(*d, "r1"));   // the first board is published, so its pins are hidden
    d->controls().setHidden(static_cast<uint8_t>(r1), false);   // a mark only a rebuild would take back
    d->onControlChanged("r1");
    CHECK(mm::isVisible(*d, "r1"));
    d->onControlChanged("board");   // a board change does rebuild, which hides the pin again
    CHECK(mm::isHidden(*d, "r1"));
}

TEST_CASE("Hub75Driver publishes the measured refresh on its one-second tick while the bus runs") {
    // The readout starts empty; the first tick publishes the platform's rate, a first 0 Hz included, since a host panel measures 0.
    mm::PortGuard guard;
    auto w = std::make_unique<WiredDriver>();
    const int i = mm::controlIndex(w->driver, "refresh");
    REQUIRE(i >= 0);
    const char* const refresh = static_cast<const char*>(w->driver.controls()[static_cast<uint8_t>(i)].ptr);
    CHECK(std::string(refresh) == "");
    w->driver.release();
    w->driver.tick1s();
    CHECK(std::string(refresh) == "");   // a stopped bus leaves the readout as it was
    w->driver.prepare();
    w->driver.tick1s();
    CHECK(std::string(refresh) == "0 Hz");
    mm::platform::setTestHub75RefreshHz(1508);
    w->driver.tick1s();
    CHECK(std::string(refresh) == "1508 Hz");
    mm::platform::setTestHub75RefreshHz(60);
    w->driver.tick1s();
    CHECK(std::string(refresh) == "60 Hz");
}

TEST_CASE("Hub75Driver's headroom is its refresh over the 100 Hz flicker line, none at an unmeasured 0 Hz") {
    mm::PortGuard guard;
    auto w = std::make_unique<WiredDriver>();
    w->driver.prepare();
    w->driver.tick1s();
    CHECK_FALSE(w->driver.headroom().has_value());   // a host panel measures 0 Hz
    CHECK(w->driver.dmaBytes() > 0);                 // the encoded frame the scan's DMA reads
    mm::platform::setTestHub75RefreshHz(400);
    w->driver.tick1s();
    CHECK(w->driver.headroom() == 75);               // (400 - 100) / 400
    mm::platform::setTestHub75RefreshHz(90);
    w->driver.tick1s();
    CHECK(w->driver.headroom() == 0);                // under the line, it flickers
    w->driver.release();
    CHECK_FALSE(w->driver.headroom().has_value());   // a stopped panel measures no refresh
    CHECK(w->driver.dmaBytes() == 0);
}

TEST_CASE("Hub75Driver reads its output's lights once, in prepare(), and a frame costs the output's show() alone") {
    auto w = std::make_unique<CountedDriver>();
    w->driver.prepare();
    REQUIRE(w->driver.severity() == mm::MoonModule::Severity::Status);
    CHECK(w->out.lightsCalls == 1);
    w->source.data()[0] = 200;
    for (int frame = 0; frame < 5; frame++) w->driver.tick();
    CHECK(w->out.shows == 5);
    CHECK(w->out.probeRed == 200);
    CHECK(w->out.lightsCalls == 1);   // five frames later, still the prepare()'s one
    w->driver.onCorrectionChanged();
    CHECK(w->out.lightsCalls == 1);
}

// The correction buffer is the CPU's alone, so it leaves internal RAM to the panel's DMA frame once taking it would cross the floor: there it comes from the PSRAM-first heap, which this test refuses, so a refusal shows which heap was asked.
TEST_CASE("Hub75Driver takes its correction buffer from internal RAM while the floor stays intact, and from PSRAM past it") {
    struct Heap { ~Heap() { mm::platform::setTestFreeInternalHeap(0); mm::platform::setTestAllocRefusedFrom(0); } } heap;
    {
        auto w = std::make_unique<CountedDriver>();
        w->out.count = 16u * 16u;
        mm::platform::setTestAllocRefusedFrom(1);   // the PSRAM-first heap refuses every request
        mm::platform::setTestFreeInternalHeap(mm::platform::internalFreeFloor() + 16u * 16u * 3u);   // room above the floor
        w->driver.prepare();
        CHECK(w->driver.severity() == mm::MoonModule::Severity::Status);
        mm::platform::setTestAllocRefusedFrom(0);
    }
    {
        auto w = std::make_unique<CountedDriver>();
        w->out.count = 16u * 16u;
        mm::platform::setTestAllocRefusedFrom(1);
        mm::platform::setTestFreeInternalHeap(mm::platform::internalFreeFloor() + 100u);   // taking it would cross the floor
        w->driver.prepare();
        CHECK(std::string(w->driver.status()) == "not enough memory for the correction buffer");
    }
}

namespace {
// A driver whose correction scratch a test sizes directly, with each placement.
struct WireProbe : mm::DriverBase {
    void setSourceBuffer(mm::Buffer* /*buf*/) override {}
    bool take(size_t bytes, mm::ScratchRam ram) { ensureWire(bytes, ram); const bool got = static_cast<bool>(wire_); wire_.resize(0); return got; }
};
}  // namespace

TEST_CASE("A small scratch an interrupt reads stays in internal RAM below the floor, where a frame-sized one moves to PSRAM") {
    struct Heap { ~Heap() { mm::platform::setTestFreeInternalHeap(0); mm::platform::setTestAllocRefusedFrom(0); } } heap;
    WireProbe d;
    mm::platform::setTestAllocRefusedFrom(1);   // the PSRAM-first heap refuses every request, so only internal RAM answers
    mm::platform::setTestFreeInternalHeap(mm::platform::internalFreeFloor() + 100u);   // under the floor once 512 bytes are taken
    CHECK(d.take(512, mm::ScratchRam::Internal));          // the parallel driver's encode scratch: the ring refuses one in PSRAM
    CHECK_FALSE(d.take(512, mm::ScratchRam::AboveFloor));  // HUB75's frame: past the floor it goes to PSRAM, refused here
}

TEST_CASE("Hub75Driver reads its output's lights again on every prepare, and the next frame has the new length") {
    auto w = std::make_unique<CountedDriver>();
    w->out.count = 16u * 16u;
    w->driver.prepare();
    REQUIRE(w->driver.severity() == mm::MoonModule::Severity::Status);
    CHECK(w->out.lightsCalls == 1);
    CHECK(w->driver.dynamicBytes() == 16u * 16u * 3u);
    w->out.count = 16u * 32u;   // the box the output opens at has grown
    w->driver.prepare();
    REQUIRE(w->driver.severity() == mm::MoonModule::Severity::Status);
    CHECK(w->out.lightsCalls == 2);
    REQUIRE(w->driver.dynamicBytes() == 16u * 32u * 3u);   // the scratch holds the new frame, so the frame below stays inside it
    w->out.probe = 300;   // a light past the first box
    w->source.data()[300 * 3] = 99;
    w->driver.tick();
    CHECK(w->out.probeRed == 99);
    CHECK(w->out.lightsCalls == 2);
}

TEST_CASE("Hub75BusOutput is final, so a call whose static type is the bus output resolves without dispatch") {
    CHECK(std::is_final_v<mm::Hub75BusOutput>);
}

TEST_CASE("Hub75Driver sizes its correction scratch to one RGB frame of the layout's box") {
    mm::PortGuard guard;
    auto w = std::make_unique<WiredDriver>();   // 16 x 32 lights, three bytes each
    REQUIRE(w->driver.severity() == mm::MoonModule::Severity::Status);
    CHECK(w->driver.dynamicBytes() == 16u * 32u * 3u);
}

TEST_CASE("Hub75Driver offers LCD_CAM and Parlio where the silicon has both, and opens the one the peripheral select names") {
    mm::PortGuard guard(true);
    auto w = std::make_unique<WiredDriver>();
    mm::Hub75Driver& d = w->driver;
    const mm::platform::Hub75TestPort& port = mm::platform::hub75TestPort();
    CHECK(mm::optionIndex(d, "peripheral", "LCD_CAM") == 0);
    const int parlio = mm::optionIndex(d, "peripheral", "Parlio");
    REQUIRE(parlio == 1);
    CHECK(port.backend == mm::platform::Hub75Backend::LcdCam);
    CHECK(d.hwBlock() == mm::LedHwBlock::LcdCam);

    d.peripheralSel_ = static_cast<uint8_t>(parlio);
    d.prepare();
    CHECK(port.backend == mm::platform::Hub75Backend::Parlio);
    CHECK(d.hwBlock() == mm::LedHwBlock::Parlio);
    CHECK(std::string(d.status()) == "16x32, 1/16 scan, 6-bit, 6,313 Hz, 32% duty (Parlio)");
    d.blankBefore = 16;
    d.blankAfter = 1;
    d.prepare();
    CHECK(d.severity() == mm::MoonModule::Severity::Warning);
    CHECK(std::string(d.status()).find("merges gray") != std::string::npos);
    d.blankAfter = 0;
    d.prepare();
    CHECK(d.severity() == mm::MoonModule::Severity::Status);
}

TEST_CASE("Hub75Driver answers the first backend on offer for a peripheral select past the options") {
    mm::PortGuard guard(true);
    auto w = std::make_unique<WiredDriver>();
    mm::Hub75Driver& d = w->driver;
    REQUIRE(mm::optionIndex(d, "peripheral", "Parlio") == 1);
    mm::platform::setTestHub75(true, false);   // the port offers LCD_CAM alone
    d.rebuildControls();                        // one option; backendIndex_[1] still holds Parlio
    d.peripheralSel_ = 1;
    CHECK(d.selectedBackend() == mm::platform::Hub75Backend::LcdCam);
}

TEST_CASE("Hub75Driver hands the port the fourteen pins in ribbon order and the clock edge the card names") {
    // Fourteen distinct pins on Custom, which keeps what is typed, so a swapped or dropped line reads as the wrong number.
    mm::PortGuard guard;
    auto w = std::make_unique<WiredDriver>();
    mm::Hub75Driver& d = w->driver;
    d.boardSel = static_cast<uint8_t>(mm::optionIndex(d, "board", "Custom"));
    d.onControlChanged("board");
    int8_t* const pins[] = {&d.r1, &d.g1, &d.b1, &d.r2, &d.g2, &d.b2, &d.addrA, &d.addrB,
                            &d.addrC, &d.addrD, &d.addrE, &d.clk, &d.lat, &d.oe};
    for (size_t i = 0; i < 14; i++) *pins[i] = static_cast<int8_t>(4 + i);
    d.prepare();
    REQUIRE(d.severity() == mm::MoonModule::Severity::Status);

    const mm::platform::Hub75Pins& got = mm::platform::hub75TestPort().pins;
    const uint16_t handed[] = {got.r1, got.g1, got.b1, got.r2, got.g2, got.b2, got.a, got.b,
                               got.c, got.d, got.e, got.clk, got.lat, got.oe};
    for (size_t i = 0; i < 14; i++) {
        CAPTURE(kPinNames[i]);
        CHECK(handed[i] == 4 + i);
    }
    CHECK_FALSE(got.clkFalling);

    d.clockEdgeSel = mm::Hub75Driver::kEdgeFalling;
    d.prepare();
    CHECK(mm::platform::hub75TestPort().pins.clkFalling);
}

TEST_CASE("Hub75Driver asks the platform about the bytes its layout takes, and none for a layout that leaves a partial scan row pair") {
    mm::PortGuard guard;
    auto w = std::make_unique<WiredDriver>();
    mm::Hub75Geometry geo;   // 16x32 at the default 1/16 scan and 6-bit
    geo.width = 16;
    geo.height = 32;
    geo.scanRate = 16;
    geo.bitDepth = 6;
    REQUIRE(geo.frameBytes() > 0);
    CHECK(mm::platform::hub75TestPort().offeredBytes == geo.frameBytes());

    // 24 rows at 1/8 leave three rows a scan, which pair up no better than one; its geometry still has a size, which the output does not offer.
    auto odd = std::make_unique<WiredDriver>(24);
    odd->driver.scanSel = mm::Hub75Driver::kScan8;
    odd->driver.rebuildControls();
    CHECK(mm::platform::hub75TestPort().offeredBytes == 0);
}

TEST_CASE("Hub75Driver offers 48 rows at 1/8 scan and refuses them at 1/16, so the scan select reaches the geometry") {
    // 48 rows leave 6 rows a scan at 1/8, which pair, and 3 at 1/16, which do not; auto (24) is unsupported.
    mm::PortGuard guard;
    auto w = std::make_unique<WiredDriver>(48);   // auto gives 1/24 (unsupported)
    CHECK(w->driver.severity() == mm::MoonModule::Severity::Error);
    CHECK(mm::platform::hub75TestPort().offeredBytes == 0);
    w->driver.scanSel = mm::Hub75Driver::kScan8;
    w->driver.rebuildControls();
    CHECK(mm::platform::hub75TestPort().offeredBytes > 0);
    w->driver.prepare();
    CHECK(w->driver.severity() == mm::MoonModule::Severity::Status);
    CHECK(std::string(w->driver.status()) == "16x48, 1/8 scan, 6-bit, 8,680 Hz, 32% duty (LCD_CAM)");
    w->driver.scanSel = mm::Hub75Driver::kScan16;
    w->driver.rebuildControls();
    CHECK(mm::platform::hub75TestPort().offeredBytes == 0);
    w->driver.prepare();
    CHECK(w->driver.severity() == mm::MoonModule::Severity::Error);
}

TEST_CASE("Hub75Driver releases the panel's peripheral when it stops, and when the scan will not start") {
    mm::PortGuard guard;
    auto w = std::make_unique<WiredDriver>();
    mm::Hub75Driver& d = w->driver;
    const mm::platform::Hub75TestPort& port = mm::platform::hub75TestPort();
    REQUIRE(mm::platform::hub75TestFrame(nullptr) != nullptr);
    const uint32_t before = port.deinits;
    d.release();
    CHECK(port.deinits == before + 1);
    CHECK(mm::platform::hub75TestFrame(nullptr) == nullptr);

    mm::platform::setTestHub75StartFails(true);
    d.prepare();
    CHECK(d.severity() == mm::MoonModule::Severity::Error);
    CHECK(std::string(d.status()) == "the panel scan would not start");
    CHECK(mm::platform::hub75TestFrame(nullptr) == nullptr);   // the opened port is let go, not left holding its pins
    CHECK(d.hwBlock() == mm::LedHwBlock::None);
}

TEST_CASE("Hub75Driver keeps the gain-memory warning on its status through a prepare and the one-second tick, and shows the panel's status once the gains fit") {
    mm::PortGuard guard;
    auto w = runningWiredDriver();
    mm::Hub75Driver& d = w->driver;
    gainsShort(d);
    CHECK(d.severity() == mm::MoonModule::Severity::Warning);
    CHECK(std::string(d.status()).find("color balance") != std::string::npos);
    d.prepare();   // the order production runs: the rebuild first, then the prepare
    CHECK(d.severity() == mm::MoonModule::Severity::Warning);
    CHECK(std::string(d.status()).find("color balance") != std::string::npos);
    d.tick1s();
    CHECK(d.severity() == mm::MoonModule::Severity::Warning);
    CHECK(std::string(d.status()).find("color balance") != std::string::npos);

    d.rebuildCorrection(255);   // the memory is back, so the gains apply and the warning leaves
    d.tick1s();
    CHECK(d.severity() == mm::MoonModule::Severity::Status);
    CHECK(std::string(d.status()) == kHealthyStatus);
}

TEST_CASE("Hub75Driver shows the output's warning over the gain warning, and the gain warning again once the output's ends, the same each second") {
    auto w = std::make_unique<CountedDriver>();
    mm::Hub75Driver& d = w->driver;
    d.prepare();
    gainsShort(d);
    const std::string gains = d.status();
    REQUIRE(d.severity() == mm::MoonModule::Severity::Warning);
    w->out.warn = "the output is stalled";
    for (int second = 0; second < 2; second++) {
        d.tick1s();
        CHECK(std::string(d.status()) == "the output is stalled");
    }
    w->out.warn = nullptr;
    for (int second = 0; second < 2; second++) {
        d.tick1s();
        CHECK(std::string(d.status()) == gains);
    }
    d.rebuildCorrection(255);   // the gains fit, so only the output's own status remains
    d.tick1s();
    CHECK(std::string(d.status()) == "counting");
}

TEST_CASE("Hub75Driver's memory readout is its frame of three bytes a light while it runs, for a wiring of 32 channels too, and 0 after a release") {
    mm::PortGuard guard;
    auto w = runningWiredDriver();
    mm::Hub75Driver& d = w->driver;
    CHECK(d.dynamicBytes() == 16u * 32u * 3u);
    const mm::WideProfile wide;
    d.correctionForTest().rebuild(255, wide.roles, 32);
    d.onCorrectionChanged();
    CHECK(d.dynamicBytes() == 16u * 32u * 3u);   // a wider light corrects on the stack, its first three channels into the frame
    d.prepare();
    CHECK(d.dynamicBytes() == 16u * 32u * 3u);
    d.release();
    CHECK(d.dynamicBytes() == 0);
}

TEST_CASE("Hub75Driver's memory readout counts the gained tables and the 16-bit tables beside the frame, and returns to 0 after a release") {
    mm::PortGuard guard;
    auto w = runningWiredDriver();
    mm::Hub75Driver& d = w->driver;
    d.correctionForTest().gainGreen = 128;
    d.rebuildCorrection(255);
    d.prepare();
    CHECK(d.dynamicBytes() == 16u * 32u * 3u + 4u * 256u);   // the frame and four gained rows of 256 bytes
    d.correctionForTest().wide = true;
    d.rebuildCorrection(255);
    d.prepare();
    CHECK(d.dynamicBytes() == 16u * 32u * 3u + 4u * 256u + 2u * (256u + 4u * 256u));   // and the 16-bit curve and its gained rows
    d.release();
    CHECK(d.dynamicBytes() == 0);
}

namespace {

template <typename SetupFn>
struct CustomBusRig {
    mm::Layouts layouts;
    mm::Layer layer;
    mm::Buffer source;
    mm::Hub75Driver driver;

    explicit CustomBusRig(SetupFn&& setup) {
        driver.setMaxCurrentForTest(0);   // these tests read the driver's status and frame, not the current limit's
        setup(layouts);
        layouts.applyState();
        layer.setLayouts(&layouts);
        layer.setChannelsPerLight(3);
        layer.applyState();
        if (layer.physicalLightCount() > 0) REQUIRE(source.allocate(layer.physicalLightCount(), 3));
        driver.setLayer(&layer);
        driver.setSourceBuffer(&source);
        driver.defineControls();
        mm::rebuildFromPreset(driver.correctionForTest(), 255, mm::PresetOrder::RGB);
        driver.applyState();
    }
    ~CustomBusRig() { driver.release(); }
};

template <typename SetupFn>
std::unique_ptr<CustomBusRig<SetupFn>> makeBusRig(SetupFn&& setup) {
    return std::make_unique<CustomBusRig<SetupFn>>(std::forward<SetupFn>(setup));
}

}  // namespace

TEST_CASE("Hub75Driver on ESP32 derives chained panel geometry from PanelsLayout and encodes panel-by-panel") {
    mm::PortGuard guard;
    mm::PanelsLayout wall;
    wall.horizontalPanels = 1;
    wall.verticalPanels = 2;
    wall.panelWidth = 16;
    wall.panelHeight = 32;
    wall.snake = false;
    auto rig = makeBusRig([&](mm::Layouts& l) { l.addChild(&wall); });
    CHECK(rig->driver.severity() == mm::MoonModule::Severity::Status);
    CHECK(std::string(rig->driver.status()) == "32x32 (2x 16x32), 1/16 scan, 6-bit, 6,510 Hz, 32% duty (LCD_CAM)");
    CHECK(rig->driver.dynamicBytes() == 2u * 16u * 32u * 3u);
    rig->layouts.removeChild(&wall);
}

TEST_CASE("Hub75Driver on ESP32 drives a single 90-degree rotated panel and folded-scan panels") {
    mm::PortGuard guard;
    {
        // A 32x16 PanelLayout walked YX (rows along Y of length 16, 32 columns) derives 16x32, 1/16 scan.
        mm::PanelLayout rotated;
        rotated.panelWidth = 32;
        rotated.panelHeight = 16;
        rotated.wiringOrder = 1;
        rotated.snake = false;
        auto rig = makeBusRig([&](mm::Layouts& l) { l.addChild(&rotated); });
        CHECK(rig->driver.severity() == mm::MoonModule::Severity::Status);
        CHECK(std::string(rig->driver.status()) == "16x32, 1/16 scan, 6-bit, 11,160 Hz, 54% duty (LCD_CAM)");
        rig->layouts.removeChild(&rotated);
    }
    {
        // Folded scan: 64-row panel at explicit 1/16 scan.
        mm::PanelLayout folded;
        folded.panelWidth = 16;
        folded.panelHeight = 64;
        folded.snake = false;
        auto rig = makeBusRig([&](mm::Layouts& l) { l.addChild(&folded); });
        rig->driver.scanSel = mm::Hub75Driver::kScan16;
        rig->driver.prepare();
        CHECK(rig->driver.severity() == mm::MoonModule::Severity::Status);
        CHECK(std::string(rig->driver.status()) == "16x64, 1/16 scan, 6-bit, 6,510 Hz, 32% duty (LCD_CAM)");
        rig->layouts.removeChild(&folded);
    }
}

TEST_CASE("Hub75Driver on ESP32 refuses unequal panels, unmarked oversized walls with nextPanel() hint, and non-rectangular layouts") {
    mm::PortGuard guard;
    {
        mm::PanelLayout a, b;
        a.panelWidth = 16; a.panelHeight = 32; a.snake = false;
        b.panelWidth = 32; b.panelHeight = 32; b.snake = false;
        auto rig = makeBusRig([&](mm::Layouts& l) {
            l.addChild(&a);
            l.addChild(&b);
        });
        CHECK(rig->driver.severity() == mm::MoonModule::Severity::Error);
        CHECK(std::string(rig->driver.status()).find("every panel on a lane must have the same size") != std::string::npos);
        rig->layouts.removeChild(&a);
        rig->layouts.removeChild(&b);
    }
    {
        // Unmarked 16x128 wall: auto scan gives 1/64 (unsupported), hinting nextPanel().
        auto w = std::make_unique<WiredDriver>(128);
        CHECK(w->driver.severity() == mm::MoonModule::Severity::Error);
        CHECK(std::string(w->driver.status()).find("call nextPanel() between chained panels") != std::string::npos);
    }
    {
        mm::RingLayout ring;
        ring.nrOfLEDs = 32;
        auto rig = makeBusRig([&](mm::Layouts& l) { l.addChild(&ring); });
        CHECK(rig->driver.severity() == mm::MoonModule::Severity::Error);
        CHECK(std::string(rig->driver.status()).find("does not form rectangular panels") != std::string::npos);
        rig->layouts.removeChild(&ring);
    }
    {
        // Serpentine panel opens with a clear plain-rows warning.
        mm::PanelLayout snakePanel;
        snakePanel.panelWidth = 16;
        snakePanel.panelHeight = 32;
        snakePanel.snake = true;
        auto rig = makeBusRig([&](mm::Layouts& l) { l.addChild(&snakePanel); });
        CHECK(rig->driver.severity() == mm::MoonModule::Severity::Warning);
        CHECK(std::string(rig->driver.status()).find("does not run in plain rows of 16") != std::string::npos);
        rig->layouts.removeChild(&snakePanel);
    }
}

TEST_CASE("Hub75Driver derives clean chains from a rotated, circle-shaped Panels wall and from rotated placed panels") {
    mm::PortGuard guard;
    const auto checkOpenChain = [](auto setup) {
        auto rig = makeBusRig(setup);
        CHECK(rig->driver.severity() == mm::MoonModule::Severity::Status);
        CHECK(std::string(rig->driver.status()).find("32x32 (2x 16x32), 1/16 scan") != std::string::npos);
        CHECK(rig->driver.dynamicBytes() == 2u * 16u * 32u * 3u);
        return rig;
    };
    {
        // 1x2 U-loop stack of 16x32 panels, serpentine from the top left, with rotateP and a circle shape on Layouts.
        mm::PanelsLayout wall;
        wall.horizontalPanels = 1; wall.verticalPanels = 2;
        wall.snakeP = true;
        wall.rotateP = true;
        wall.panelWidth = 16; wall.panelHeight = 32; wall.snake = false;
        auto rig = checkOpenChain([&](mm::Layouts& l) { l.shape = mm::kShapeCircle; l.addChild(&wall); });
        rig->layouts.removeChild(&wall);
    }
    {
        // Two 16x32 panels placed individually with mixed 0 deg and 90 deg rotation.
        mm::PanelLayout a, b;
        a.panelWidth = b.panelWidth = 16; a.panelHeight = b.panelHeight = 32;
        a.snake = b.snake = false;
        b.positionX = 16; b.rotate = mm::kRot90;
        auto rig = checkOpenChain([&](mm::Layouts& l) { l.addChild(&a); l.addChild(&b); });
        rig->layouts.removeChild(&b);
        rig->layouts.removeChild(&a);
    }
}

TEST_CASE("Hub75Driver refuses incomplete panel geometry until the layout records the whole chain") {
    mm::PortGuard guard;
    struct RestoreAlloc { ~RestoreAlloc() { mm::platform::setTestMaxAllocBlock(0); } } restore;
    mm::PanelsLayout wall;
    wall.horizontalPanels = 3;
    wall.verticalPanels = 2;
    wall.snake = false;
    auto rig = makeBusRig([&](mm::Layouts& l) { l.addChild(&wall); });
    REQUIRE(rig->driver.severity() == mm::MoonModule::Severity::Status);

    rig->layouts.release();
    mm::platform::setTestMaxAllocBlock(4 * sizeof(mm::LayoutPanel));
    rig->layouts.prepare();
    mm::platform::setTestMaxAllocBlock(0);
    rig->driver.prepare();
    CHECK(rig->driver.severity() == mm::MoonModule::Severity::Error);
    CHECK(std::string(rig->driver.status()).find("not enough memory to record") != std::string::npos);

    rig->layouts.prepare();
    rig->driver.prepare();
    CHECK(rig->driver.severity() == mm::MoonModule::Severity::Status);
    rig->layouts.removeChild(&wall);
}

// A dragged minRefresh passes hundreds of values, and two quick re-inits of the peripheral can fail: only a value that picks another drive reopens the bus.
TEST_CASE("Hub75Driver reopens its bus for a minimum refresh that picks another drive, and keeps it for one that picks the same") {
    mm::PortGuard guard;
    auto w = std::make_unique<WiredDriver>();
    REQUIRE(w->driver.severity() == mm::MoonModule::Severity::Status);
    const uint16_t opened = w->driver.minRefresh;   // the top: the fastest drive
    w->driver.minRefresh = mm::kHub75MinRefreshMin;   // the brightest drive, a lower transition bit on this wall
    CHECK(w->driver.affectsPrepare("minRefresh"));
    w->driver.minRefresh = opened;
    CHECK_FALSE(w->driver.affectsPrepare("minRefresh"));   // back to the drive the bus runs
    w->driver.minRefresh = mm::kHub75MinRefreshMin;
    w->driver.prepare();
    w->driver.minRefresh = static_cast<uint16_t>(mm::kHub75MinRefreshMin + 1);   // a neighbor the brightest drive meets too
    CHECK_FALSE(w->driver.affectsPrepare("minRefresh"));
}

// When memory steps the depth down, the fit picks again at the depth that fits: a dial value that keeps the asked depth's pick can still change the drive that runs.
TEST_CASE("Hub75Driver reopens for a minimum refresh that changes the pick at the depth memory stepped down to") {
    mm::PortGuard guard;
    struct FreeInternal { explicit FreeInternal(size_t b) { mm::platform::setTestFreeInternalHeap(b); } ~FreeInternal() { mm::platform::setTestFreeInternalHeap(0); } };
    FreeInternal free(mm::platform::internalFreeFloor() + 3072 + 5900);   // the correction buffer, then room for 5-bit's 5,120 bytes, short of 6-bit's 6,144
    auto w = std::make_unique<WiredDriver>(64);
    REQUIRE(w->driver.severity() == mm::MoonModule::Severity::Warning);   // running a stepped-down depth
    mm::Hub75Geometry asked;
    asked.width = 16; asked.height = 64; asked.scanRate = 32; asked.bitDepth = 6;
    mm::Hub75Geometry fitted = asked;
    fitted.bitDepth = 5;
    // Two neighboring dial values whose pick is the same at 6-bit and differs at 5-bit.
    uint16_t a = 0;
    for (uint16_t m = mm::kHub75MinRefreshMin; m + 1 < mm::kHub75MinRefreshMax && !a; m++)
        if (mm::hub75TransitionFor(asked, mm::kHub75PclkHz, m) == mm::hub75TransitionFor(asked, mm::kHub75PclkHz, m + 1)
            && mm::hub75TransitionFor(fitted, mm::kHub75PclkHz, m) != mm::hub75TransitionFor(fitted, mm::kHub75PclkHz, m + 1))
            a = m;
    REQUIRE(a != 0);
    w->driver.minRefresh = a;
    w->driver.prepare();
    w->driver.minRefresh = static_cast<uint16_t>(a + 1);
    CHECK(w->driver.affectsPrepare("minRefresh"));
}

TEST_CASE("HUB75 prices the first lit step and the last affordable brightness on a short repeated window") {
    mm::PortGuard guard;
    auto w = std::make_unique<WiredDriver>(32, 32);
    auto& d = w->driver;
    d.minRefresh = 60;
    d.blankBefore = 14;
    d.blankAfter = 13;
    d.setMaxCurrentForTest(24);
    d.prepare();
    REQUIRE(mm::platform::hub75TestPort().transitionBit == 1);
    REQUIRE(d.outputForTest()->budgetPulse(255) * 32 == 4 * d.outputForTest()->budgetPeriod());   // 4 lit clocks in 32 per address
    auto& output = *d.outputForTest();
    auto share = [&](uint8_t level) { return static_cast<double>(output.budgetPulse(level)) / static_cast<double>(output.budgetPeriod()); };
    CHECK(output.budgetPulse(31) == 0);
    CHECK(share(32) == doctest::Approx(1.0 / 32));
    CHECK(d.brightnessCeiling() == 95);   // 32 through 95 all light one clock
    CHECK(d.litLights() == 512);
    CHECK(std::string(d.status()).find("at 25%") != std::string::npos);
    d.setMaxCurrentForTest(98);
    d.prepare();
    d.rampBrightness(255);
    CHECK(d.effectiveBrightness() == 159);
    CHECK(share(159) * 24 * 1024 / 16 <= 98);
    CHECK(share(160) * 24 * 1024 / 16 > 98);
    d.setMaxCurrentForTest(0);
    d.prepare();
    CHECK(d.brightnessCeiling() == 255);
}

TEST_CASE("HUB75 accepts the last affordable level at exact pulse costs") {
    mm::PortGuard guard;
    auto w = std::make_unique<WiredDriver>(64, 32);
    auto& d = w->driver;
    auto ceiling = [&](int budget) {
        d.setMaxCurrentForTest(budget);
        d.prepare();
        d.rampBrightness(255);
        return d.effectiveBrightness();
    };
    d.bitDepth = 5;
    d.minRefresh = 1500;
    d.blankBefore = d.blankAfter = 6;
    CHECK(ceiling(79) == 20);
    CHECK(ceiling(80) == 26);
    CHECK(ceiling(81) == 26);
    d.bitDepth = 6;
    d.minRefresh = 60;
    d.blankBefore = d.blankAfter = 4;
    for (int budget : {335, 336, 337}) {
        const auto level = ceiling(budget);
        const auto& out = *d.outputForTest();
        CHECK(static_cast<double>(out.budgetPulse(level)) / static_cast<double>(out.budgetPeriod()) * 1536 == doctest::Approx(budget < 336 ? 288 : 336));
    }
}

TEST_CASE("HUB75 counts lights at the quantized floor and keeps both warnings visible") {
    mm::PortGuard guard;
    auto w = std::make_unique<WiredDriver>(64, 32);
    auto& d = w->driver;
    d.bitDepth = 6;
    d.minRefresh = 60;
    d.blankBefore = d.blankAfter = 6;
    d.setMaxCurrentForTest(80);
    d.prepare();
    CHECK(d.brightnessCeiling() == 20);
    CHECK(d.currentLimit() == doctest::Approx(1.0 / 19));
    CHECK(d.litLights() >= 2048);
    CHECK(std::string(d.status()).find("lights lit") == std::string::npos);
    d.minRefresh = 2000;
    d.blankBefore = d.blankAfter = 8;
    d.setMaxCurrentForTest(12);
    d.prepare();
    for (int tick = 0; tick < 2; ++tick) {
        CHECK(d.litLights() == 1024);
        CHECK(d.severity() == mm::MoonModule::Severity::Warning);
        CHECK(std::string(d.status()).find("1024 of 2048 lights lit") != std::string::npos);
        CHECK(std::string(d.status()).find("merges gray levels at full brightness. Reduce blanking or bit depth.") != std::string::npos);
        d.tick1s();
    }
    d.setMaxCurrentForTest(0);
    d.prepare();
    CHECK(std::string(d.status()).find("lights lit") == std::string::npos);
    CHECK(std::string(d.status()).find("merges gray") != std::string::npos);
}
