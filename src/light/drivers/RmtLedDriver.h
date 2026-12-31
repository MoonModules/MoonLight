#pragma once

#include "light/drivers/DriverBase.h"

#include "light/drivers/LedDriverConfig.h"
#include "light/drivers/PinList.h"         // parsePinList / assignCounts (shared with I80Peripheral)
#include "light/drivers/RmtSymbol.h"       // makeRmtSymbol (the bit shapes the peripheral expands with)
#include "platform/platform_clock.h"   // delayUs
#include "platform/platform_heap.h"   // ptrIsPsram
#include "platform/platform_leds.h"   // rmtWs2812Transmit, rmtWs2812Wait, RmtWs2812Handle

namespace mm {

/// Addressable WS2812B-class LEDs on a handful of strands, clocked by the chip's RMT peripheral.
/// @card RmtLedDriver.png
///
/// The classic choice, and the one that needs no DMA peripheral: for more than a few strands see @ref ParallelLedDriver. Flicker on LEDs that should be off is signal integrity rather than firmware, and [the signal integrity playbook](https://moonmodules.org/MoonLight/reference/troubleshooting.html#stray-pixels-or-wrong-colors-on-lights-that-should-be-off) walks the checks.
///
/// @attribution hpwit, WLED, FastLED
///
/// @technical
///
/// **Wire contract.** One-wire NRZ at 800 kHz: each bit is a 1.25 µs cell, high then low, the high duration encoding the bit, MSB-first. A frame latches on 300 µs of idle-low. Timings convert to RMT ticks from the granted resolution, never hard-coded.
///
/// **RMT API.** The peripheral half uses the modern RMT driver, since the legacy channel-numbered one was removed in ESP-IDF v6. The presets are named by speed, not chipset, because chipset names do not partition the timings.
///
/// **Loopback.** RMT is a transceiver, so the driver verifies its own output and re-runs the test on every relevant change. The frame variant exists because a 24-bit burst passes through a wire that mangles a sustained frame.
class RmtLedDriver : public DriverBase {
public:
    /// Default to the GRB profile, which is how WS2812 and SK6812 strips are physically wired.
    RmtLedDriver() { setDefaultFixtureName("GRB"); }
    /// Hand the channels back on destruction too, so a removed driver always leaves its siblings the memory.
    ~RmtLedDriver() override { deinitAll(); }

    /// Hard cap on the pin arrays: the largest RMT TX group of any supported chip.
    static constexpr uint8_t kMaxPins = 8;

    /// Data GPIO list: `18,17,16` or ranges like `20-23`. Empty idles.
    char pins[24] = "";

    /// Lights per strand: blank splits evenly, a number, or a list.
    char ledsPerPin[48] = "";

    /// Wire bit rate: a 12V WS2811 needs 400kHz, most LEDs the faster.
    uint8_t timing = kTiming800k;

    /// Custom timing: how long a 0 bit stays high, in nanoseconds.
    uint16_t t0hNs = LedDriverConfig{}.t0h_ns;
    /// Custom timing: how long a 1 bit stays high, in nanoseconds.
    uint16_t t1hNs = LedDriverConfig{}.t1h_ns;
    /// Custom timing: the whole bit cell, in nanoseconds.
    uint16_t periodNs = LedDriverConfig{}.period_ns;

    /// The presets `timing` picks from, in the table's order; `kTimingCustom` is the one option that reads the three fields.
    enum Timing : uint8_t { kTiming800k, kTiming400k, kTiming800kFast, kTimingCustom, kTimingCount };

    /// The presets in the order the select lists them: 800kHz 350/700/1250 ns for most strips; 400kHz 500/1200/2500 for 12V WS2811 in low-speed mode. Then 800kHz WS2811 fast 250/600/1250, and custom from the three fields.
    static constexpr const char* kTimingOptions[] = {
        "800kHz WS2812B/SK6812",
        "400kHz WS2811",
        "800kHz WS2811 fast",
        "custom",
    };

    /// TX to RX self-test: send a known pattern, verify the capture.
    bool     loopbackTest = false;
    /// TX pin override for the test; unset uses the first data pin.
    int8_t   loopbackTxPin = -1;
    /// Jumper this to the TX pin: the test reads the pattern back here.
    int8_t   loopbackRxPin = -1;

    /// Send whole frames back to back and verify every bit.
    bool     loopbackFrame = false;

    /// The RMT tick clock this driver requests, 25 ns per tick: a clock, not a tick count, since the encoder converts via the granted resolution.
    static constexpr uint32_t kResolutionHz = 40'000'000;

    /// The memory blocks strand `i` of `strands` takes from `blocks`: an even split, the first strands taking the remainder, at least one each, so a lone strand's refill gets the longest deadline.
    static constexpr uint8_t blocksFor(uint8_t i, uint8_t strands, uint8_t blocks) {
        if (strands == 0 || strands >= blocks) return 1;
        return static_cast<uint8_t>(blocks / strands + (i < blocks % strands ? 1 : 0));
    }

    /// Bind the two pin text lists and the loopback self-test controls.
    void defineDriverControls() override {
        controls_.addText("pins", pins, sizeof(pins));
        controls_.addText("ledsPerPin", ledsPerPin, sizeof(ledsPerPin));
        controls_.addSelect("timing", timing, kTimingOptions,
                            static_cast<uint8_t>(sizeof(kTimingOptions) / sizeof(kTimingOptions[0])));
        // Ranges are the encodable window, not datasheet limits: a user types what theirs says.
        const bool custom = timing == kTimingCustom;
        controls_.addControl("t0h", t0hNs, 50, 4000);
        controls_.setUnit(controls_.count() - 1, "ns");
        controls_.setHidden(controls_.count() - 1, !custom);
        controls_.addControl("t1h", t1hNs, 50, 4000);
        controls_.setUnit(controls_.count() - 1, "ns");
        controls_.setHidden(controls_.count() - 1, !custom);
        controls_.addControl("period", periodNs, 200, 8000);
        controls_.setUnit(controls_.count() - 1, "ns");
        controls_.setHidden(controls_.count() - 1, !custom);
        controls_.addControl("loopbackTest", loopbackTest);
        controls_.setDeveloper(controls_.count() - 1);   // a bench self-test of the firmware, so the whole cluster is developer-only
        // Always bound so persistence can load them, but shown only while test mode is on.
        controls_.addPin("loopbackTxPin", loopbackTxPin);
        controls_.setHidden(controls_.count() - 1, !loopbackTest);
        controls_.setDeveloper(controls_.count() - 1);
        controls_.addPin("loopbackRxPin", loopbackRxPin);
        controls_.setHidden(controls_.count() - 1, !loopbackTest);
        controls_.setDeveloper(controls_.count() - 1);
        controls_.addControl("loopbackFrame", loopbackFrame);
        controls_.setHidden(controls_.count() - 1, !loopbackTest);
        controls_.setDeveloper(controls_.count() - 1);
    }

    /// Which controls re-parse and re-init the RMT channels live, through the prepare sweep.
    bool affectsPrepare(const char* name) const override {
        return std::strcmp(name, "pins") == 0 || std::strcmp(name, "ledsPerPin") == 0
            || std::strcmp(name, "timing") == 0 || std::strcmp(name, "t0h") == 0
            || std::strcmp(name, "t1h") == 0 || std::strcmp(name, "period") == 0
            // Not to rebuild: only a prepare sweep re-runs defineControls, which shows the pins.
            || std::strcmp(name, "loopbackTest") == 0
            || isLightsControl(name);
    }

    /// React to a control change off the render loop, in the API handler context, re-running the loopback while its mode is on; a blocking self-test is fine there.
    void onControlChanged(const char* name) override {
        const bool isTestControl = std::strcmp(name, "loopbackTest") == 0;
        const bool isPinControl  = std::strcmp(name, "pins") == 0
                                || std::strcmp(name, "loopbackTxPin") == 0
                                || std::strcmp(name, "loopbackRxPin") == 0
                                || std::strcmp(name, "loopbackFrame") == 0;
        if (isTestControl && !loopbackTest) {
            // Re-derive the real status afterwards: a config or init error must survive.
            clearFailBuf();
            clearStatus();
            parseConfig();
            reinit();
        } else if (loopbackTest && (isTestControl || isPinControl)) {
            // This runs BEFORE the prepare sweep re-parses, so refresh or the test uses stale pins.
            if (std::strcmp(name, "pins") == 0) { parseConfig(); reinit(); }
            runLoopbackSelfTest();
        }
        // Chain to the base, or this driver's own brightness and fixture controls are dead.
        DriverBase::onControlChanged(name);
    }

    /// One-time wiring: parse the pin lists; the acquire lives in prepare(), since a channel rebuild must not free the buffer.
    void setup() override { parseConfig(); }
    /// Release the RMT channels, free the frame buffer, and clear the shared error state.
    void release() override {
        if (inited_) markRepack();   // the channels it gives back go to the siblings
        deinitAll();
        freeFrame();
        DriverBase::release();   // clears the status lines and configErr_; the module's release frees the buffers
    }

    /// Re-parse, resize the frame buffer and re-init the channels, off the hot path.
    void prepare() override {
        // Still busy, so defer: rebuilding now would free the buffer the peripheral reads.
        if (!drain()) return;
        parseConfig();
        resizeFrame();
        reinit();
        showDriving();
        markRepack();
    }

    /// Re-pack the transmit memory once the rebuild's prepares are done: each driver claimed in list order, some before a sibling gave back its earlier share, so the first driver on re-claims for all of them when any holds less than its share.
    void onTreePrepared() override {
        DriverBase::onTreePrepared();
        if (repackPending_ && rmtStrands() > 0) repack();
    }

    /// The channels this driver drives while it is on.
    uint8_t rmtStrands() const override { return effectivelyEnabled() ? pinCount_ : 0; }

    /// Re-derive the per-pin offsets when the fixture profile changes the output channel count.
    void onCorrectionChanged() override {
        if (!effectivelyEnabled()) return;
        if (outChannelsChanged()) parseConfig();
        else if (!frameUnusable_) return;   // otherwise a retry of a frame that failed to allocate, which no transfer reads
        resizeFrame();
    }

    /// Point the driver at the source frame buffer, re-parsing and resizing to match.
    void setSourceBuffer(Buffer* buf) override {
        sourceBuffer_ = buf;
        parseConfig();      // counts derive from the buffer's light count
        if (effectivelyEnabled()) resizeFrame();
    }

    /// Fuse the correction and the encode in one pass, then start every pin before waiting.
    void tick() MM_NONBLOCKING override {
        if constexpr (platform::rmtTxChannels == 0) return;  // inert off RMT chips
        if (!inited_ || !sourceBuffer_ || !sourceBuffer_->data()) return;

        // A frame still on the wire OWNS the buffer: re-encoding now corrupts what it clocks out.
        if (txInFlight_) {
            txInFlight_ = !waitForPins();     // still busy: leave frame_ alone for another tick
            if (txInFlight_) return;
        }

        const nrOfLightsType n = txLightCount_ < winLen_ ? txLightCount_ : winLen_;
        const uint8_t outCh = correction_.outChannels;
        // Skip rather than overrun when the buffer is stale, the guard ArtNet uses.
        if (n == 0 || outCh == 0 || pinCount_ == 0
            || frame_.bytes() < frameBytesFor(n, outCh)) return;   // buffer not ready

        // One pass: correct a light into wire bytes and encode them straight into the buffer.
        const uint8_t* src = sourceBuffer_->data();
        const uint8_t srcCh = sourceBuffer_->channelsPerLight();
        // The bit expansion happens on the way out, so this buffer is outCh bytes per light.
        if (frameLayoutChanged()) std::memset(frame_.data(), 0, frame_.bytes());   // once per profile change: a channel with no role sends 0
        const nrOfLightsType lit = std::min(n, litLights());   // the current budget's lights; the rest are sent black
        for (nrOfLightsType i = 0; i < lit; i++) {
            correction_.apply(src + (winStart_ + i) * srcCh, frame_.data() + static_cast<size_t>(i) * outCh, srcCh);
        }
        if (lit < n) std::memset(frame_.data() + static_cast<size_t>(lit) * outCh, 0, static_cast<size_t>(n - lit) * outCh);
        // Start every pin before waiting on any, so the tick costs the longest strand not the sum.
        const size_t bytesPerLight = static_cast<size_t>(outCh);
        bool started[kMaxPins] = {};
        for (uint8_t i = 0; i < pinCount_; i++) {
            const nrOfLightsType pinStart = static_cast<nrOfLightsType>(pinOffsets_[i] / bytesPerLight);
            if (pinStart >= n) break;  // contiguous: this pin and all later ones are past the encoded lights
            const nrOfLightsType pinLights =
                (pinStart + pinCounts_[i] > n) ? static_cast<nrOfLightsType>(n - pinStart) : pinCounts_[i];
            if (pinLights == 0) continue;
            started[i] = platform::rmtWs2812Transmit(rmt_[i], frame_.data() + pinOffsets_[i],
                                        static_cast<size_t>(pinLights) * bytesPerLight);
        }
        for (uint8_t i = 0; i < pinCount_; i++) started_[i] = started[i];
        txInFlight_ = !waitForPins();
        if (cfg_.reset_us) platform::delayUs(cfg_.reset_us);
    }

    /// The worst pin's refill headroom over the last second: how early its slowest refill came against the half-block deadline.
    void tick1s() MM_NONBLOCKING override {
        DriverBase::tick1s();
        std::optional<uint8_t> worst;
        for (uint8_t i = 0; i < pinCount_; i++) {
            if (!rmt_[i].impl) continue;
            const platform::RmtRefillStats s = platform::rmtWs2812RefillStats(rmt_[i]);
            const std::optional<uint8_t> h = refillHeadroom(s.worstGap, s.period);
            if (h && (!worst || *h < *worst)) worst = h;
        }
        headroom_ = worst;
    }

    /// The refill's slack in percent: a gap of one half-block's wire time is all of it, a gap of two is none, the half replayed stale; none before a refill ran.
    static std::optional<uint8_t> refillHeadroom(uint32_t worstGap, uint32_t period) {
        if (worstGap == 0 || period == 0) return std::nullopt;
        if (worstGap <= period) return 100;
        if (worstGap >= 2 * static_cast<uint64_t>(period)) return 0;
        return static_cast<uint8_t>((2 * static_cast<uint64_t>(period) - worstGap) * 100 / period);
    }

    /// How close the slowest refill of the last second came to its deadline.
    std::optional<uint8_t> headroom() const override { return headroom_; }

    /// Wait on every pin that started, and report whether they all finished.
    bool waitForPins() MM_NONBLOCKING {
        bool allDone = true;
        for (uint8_t i = 0; i < pinCount_; i++) {
            if (!started_[i]) continue;
            if (platform::rmtWs2812Wait(rmt_[i], 1000 /* ms */)) started_[i] = false;
            else allDone = false;
        }
        return allDone;
    }

    /// Test-only accessors, which pin the buffer lifecycle and the multi-pin slice arithmetic.
    const uint8_t* frameBuffer() const { return frame_.data(); }
    /// Bytes allocated in the symbol buffer. Test-only.
    size_t frameCapacity() const { return frame_.bytes(); }
    /// Number of parsed output pins (0 = idle). Test-only.
    uint8_t pinCount() const { return pinCount_; }
    /// Lights on pin `i` (0 if out of range). Test-only.
    nrOfLightsType pinLightCount(uint8_t i) const { return i < pinCount_ ? pinCounts_[i] : 0; }
    /// Byte offset of pin `i`'s slice in the symbol buffer (0 if out of range). Test-only.
    size_t pinFrameOffsetBytes(uint8_t i) const { return i < pinCount_ ? pinOffsets_[i] : 0; }

private:
    /// The source frame; the correction lives on DriverBase, applied per light.
    Buffer* sourceBuffer_ = nullptr;

    LedDriverConfig cfg_;

public:
    /// The wire timing the `timing` control resolved to, in the nanoseconds a datasheet states.
    const LedDriverConfig& wireTimingForTest() const { return cfg_; }
    /// Test-only: the transmit memory blocks pin `i`'s channel holds.
    uint8_t blocksForTest(uint8_t i) const { return i < kMaxPins ? granted_[i] : 0; }

private:
    platform::RmtWs2812Handle rmt_[kMaxPins];
    std::optional<uint8_t> headroom_;          ///< the last second's refill headroom, the worst pin's, none before a refill ran
    uint16_t       pinList_[kMaxPins] = {};    ///< parsed pins, list order
    nrOfLightsType pinCounts_[kMaxPins] = {};  ///< lights per pin, the slice lengths
    size_t         pinOffsets_[kMaxPins] = {}; ///< slice start in frame_, in bytes
    nrOfLightsType txLightCount_ = 0;          ///< sum of pinCounts_: the lights encoded and transmitted
    nrOfLightsType winStart_ = 0;              ///< first source-buffer light this driver reads (the window)
    nrOfLightsType winLen_ = 0;                ///< window length in lights, clamped to the buffer
    uint8_t pinCount_ = 0;                     ///< 0 means idle: a parse error or no pins
    bool inited_ = false;                      ///< all-or-nothing across the pins
    uint8_t granted_[kMaxPins] = {};           ///< transmit memory blocks each pin's channel holds
    bool repackPending_ = false;               ///< an RMT driver claimed or released channels in this rebuild
    bool started_[kMaxPins] = {};              ///< which pins have a transmit still to be waited on
    bool frameUnusable_ = false;               ///< frame buffer missing, or in PSRAM where the refill cannot read
    bool txInFlight_ = false;                  ///< a frame is still clocking out of frame_
    ScratchBuffer<uint8_t> frame_{*this};      ///< the wire bytes for the whole frame, outChannels per light

    /// The RMT TX channel count, falling back to kMaxPins off RMT chips so the slicing stays host-testable.
    static constexpr uint8_t maxPinsForTarget() {
        return (platform::rmtTxChannels > 0 && platform::rmtTxChannels < kMaxPins)
                   ? platform::rmtTxChannels
                   : kMaxPins;
    }

    static size_t frameBytesFor(nrOfLightsType lights, uint8_t channels) {
        return static_cast<size_t>(lights) * channels;
    }

    /// Hand the peripheral the two symbols a data bit expands to, changed live between frames.
    bool pushBitTiming(uint8_t i) {
        const uint16_t t0h = nsToTicks(cfg_.t0h_ns, i);
        const uint16_t t1h = nsToTicks(cfg_.t1h_ns, i);
        const uint16_t period = nsToTicks(cfg_.period_ns, i);
        return platform::rmtWs2812SetBitTiming(rmt_[i],
            makeRmtSymbol(t0h, 1, static_cast<uint16_t>(period - t0h), 0),
            makeRmtSymbol(t1h, 1, static_cast<uint16_t>(period - t1h), 0));
    }

    /// Ticks for `ns` on channel `i`, read from that channel's own granted resolution.
    uint16_t nsToTicks(uint32_t ns, uint8_t i = 0) const MM_NONBLOCKING {
        uint32_t hz = platform::rmtWs2812Resolution(rmt_[i]);   // 0 before init: fall through
        if (hz == 0) hz = kResolutionHz;
        return static_cast<uint16_t>((static_cast<uint64_t>(ns) * hz) / 1'000'000'000ull);
    }

    /// Turn the `timing` selection into the wire timing the encoder reads.
    void applyTiming() {
        switch (timing) {
            // The 400 kHz WS2811 mode: twice the bit period, so a frame takes twice as long.
            case kTiming400k: cfg_.t0h_ns = 500; cfg_.t1h_ns = 1200; cfg_.period_ns = 2500; break;
            // WS2811 in high-speed mode: within the WS2812 decode window, so a refinement.
            case kTiming800kFast: cfg_.t0h_ns = 250; cfg_.t1h_ns = 600;  cfg_.period_ns = 1250; break;
            case kTimingCustom:
                // Trusted as typed, but ordered: no chip decodes a 1 shorter than a 0.
                cfg_.t0h_ns = t0hNs;
                cfg_.t1h_ns = t1hNs > t0hNs ? t1hNs : static_cast<uint16_t>(t0hNs + 50);
                cfg_.period_ns = periodNs > cfg_.t1h_ns ? periodNs
                                                        : static_cast<uint16_t>(cfg_.t1h_ns + 50);
                break;
            // The default, LedDriverConfig's own: satisfies WS2812, WS2812B and SK6812 at once.
            default: { const LedDriverConfig d; cfg_.t0h_ns = d.t0h_ns; cfg_.t1h_ns = d.t1h_ns; cfg_.period_ns = d.period_ns; break; }
        }
    }

    bool parseConfig() {
        applyTiming();
        pinCount_ = 0;
        uint8_t n = 0;
        const char* warn = nullptr;
        const char* err = parsePinList(pins, pinList_, maxPinsForTarget(), n);
        if (!err) {
            // Over the driver's window, not the whole buffer, so the remainder stays in slice.
            const nrOfLightsType bufN = sourceBuffer_ ? sourceBuffer_->count() : 0;
            windowSlice(bufN, winStart_, winLen_);
            err = assignCounts(ledsPerPin, n, winLen_, pinCounts_, kMaxWs2812LedsPerPin, &warn);
        }
        if (err) {
            setConfigErr(err);
            return false;
        }
        pinCount_ = n;
        const uint8_t outCh = correction_.outChannels;
        size_t off = 0;
        txLightCount_ = 0;
        for (uint8_t i = 0; i < pinCount_; i++) {
            pinOffsets_[i] = off;
            off += static_cast<size_t>(pinCounts_[i]) * outCh;   // BYTES: frame_ holds wire bytes
            txLightCount_ = static_cast<nrOfLightsType>(txLightCount_ + pinCounts_[i]);
        }
        applyCurrentLimit(std::min(txLightCount_, winLen_));
        clearConfigErr();
        // A clamp is a Warning, not an idling error: the output still runs, so it says so.
        setConfigWarn(warn);
        // Real consumption, not a grid times pins guess; an idle driver stays statusless.
        if (!warn && txLightCount_ > 0) setDrivingInfo(txLightCount_, winLen_, outCh);
        return true;
    }

    /// Size the frame buffer to what the pins clock out; grow-only, keeping a big-enough existing allocation, off the hot path.
    void resizeFrame() {
        if (!sourceBuffer_) return;
        // Sized to what the pins CLOCK OUT, not the window, which can be far larger.
        nrOfLightsType winStart, win;
        windowSlice(sourceBuffer_->count(), winStart, win);
        nrOfLightsType n = txLightCount_ > 0 ? txLightCount_ : win;
        if (n > win) n = win;               // never exceed the window's own light count
        const uint8_t ch = correction_.outChannels;
        if (n == 0 || ch == 0) { frameUnusable_ = false; return; }
        // Sized to outChannels, so a correction wider than RGBW cannot overflow it.
        const size_t need = frameBytesFor(n, ch);
        if (frame_.bytes() >= need) { frameUnusable_ = false; return; }
        // INTERNAL RAM deliberately: the refill reads these with the flash cache possibly off.
        frame_.resize(need, ScratchRam::Internal);
        frameReplaced();
        // A failed or PSRAM allocation must SAY so, or the strip freezes under a healthy status.
        frameUnusable_ = !frame_ || platform::ptrIsPsram(frame_.data());
        if (frameUnusable_) {
            if (failBufEnsure()) {
                std::snprintf(failBuf(), kFailBufLen, frame_
                                  ? "%u lights need %u KB of internal RAM"
                                  : "out of memory for %u lights (%u KB)",
                              static_cast<unsigned>(n),
                              static_cast<unsigned>((need + 1023) / 1024));
                setStatus(failBuf(), Severity::Error);
            } else {
                setStatus(kNoFrameMemMsg, Severity::Error);
            }
            if (frame_) freeFrame();   // hand back memory the transmit will never read
        } else if (status() == failBuf() || status() == kNoFrameMemMsg) {
            clearStatus();   // the count came back down (or the heap freed up): retract our error
        }
    }

    void freeFrame() { frame_.resize(0); }

private:

    /// Run the loopback self-test: the status slot holds a pointer, not a copy, so only the FAIL case needs a buffer.
    void runLoopbackSelfTest() {
        if constexpr (platform::rmtTxChannels == 0) {
            clearFailBuf();
            setStatus("loopback: not supported on this platform", Severity::Warning);
            return;
        }
        if (pinCount_ == 0) {
            clearFailBuf();
            setStatus("loopback: no valid pins", Severity::Warning);
            return;
        }
        // Guard before the cast below, which would turn an unset -1 into GPIO 255.
        if (loopbackRxPin < 0) {
            clearFailBuf();
            setStatus("loopback: set loopbackRxPin (jumper it to the TX pin)", Severity::Status);
            return;
        }
        // Release every TX channel first, so the test's RX channel can always allocate.
        deinitAll();
        // Falls back to the first data pin when the override is unset.
        const uint8_t txPin = loopbackTxPin >= 0
            ? static_cast<uint8_t>(loopbackTxPin)
            : static_cast<uint8_t>(pinList_[0]);
        const uint8_t rxPin = static_cast<uint8_t>(loopbackRxPin);
        platform::RmtLoopbackResult r;
        if (loopbackFrame) {
            // The first pin's slice, or 64 lights: the size that exposes frame-rate corruption.
            const uint16_t lights = pinCounts_[0] > 0
                ? static_cast<uint16_t>(pinCounts_[0]) : 64;
            const uint8_t ch = correction_.outChannels ? correction_.outChannels : 3;
            r = platform::rmtWs2812LoopbackFrame(txPin, rxPin, lights, ch);
        } else {
            r = platform::rmtWs2812Loopback(txPin, rxPin);
        }
        reinit();
        if (!r.jumperDetected) {
            clearFailBuf();
            setStatus("loopback: jumper not detected", Severity::Warning);
        } else if (r.pass) {
            // A static literal: setStatus holds the pointer, so the string must outlive the call.
            clearFailBuf();
            setStatus("loopback PASS", Severity::Status);
        } else {
            failBufEnsure();
            if (failBuf() && loopbackFrame) {
                // From the channel count the frame was built with, so RGBW indexes right too.
                const unsigned bitsPerLight =
                    (correction_.outChannels ? correction_.outChannels : 3u) * 8u;
                std::snprintf(failBuf(), kFailBufLen,
                              "loopback FAIL: bad bit %u/%u (light %u)",
                              static_cast<unsigned>(r.firstBadBit),
                              static_cast<unsigned>(r.bitsChecked),
                              static_cast<unsigned>(r.firstBadBit / bitsPerLight));
                setStatus(failBuf(), Severity::Error);
            } else if (failBuf()) {
                std::snprintf(failBuf(), kFailBufLen, "loopback FAIL: sent %02X%02X%02X got %02X%02X%02X",
                              r.sent[0], r.sent[1], r.sent[2], r.got[0], r.got[1], r.got[2]);
                setStatus(failBuf(), Severity::Error);
            } else {
                setStatus("loopback FAIL", Severity::Error);
            }
        }
    }

    static constexpr const char* kInitFailMsg = "RMT init failed, check the pins";
    static constexpr const char* kNoFrameMemMsg = "out of memory for this many lights";

    /// Show "driving N lights" once the channels and the frame are ready; gated on both, since a false line over a real error hides a dark strip.
    void showDriving() {
        if (inited_ && !frameUnusable_ && !configErr_ && !configWarn_ && txLightCount_ > 0)
            setDrivingInfo(txLightCount_, winLen_, correction_.outChannels);
    }

    /// The strands of the RMT drivers on before this one, and of all of them with this one: the transmit memory splits over every strand on the device.
    void strandsAround(uint8_t& before, uint8_t& total) const {
        before = 0;
        total = pinCount_;
        bool past = false;
        forEachDriverSibling([&](const DriverBase* sib) {
            if (sib == this) { past = true; return; }
            const uint8_t n = sib->rmtStrands();
            total = static_cast<uint8_t>(total + n);
            if (!past) before = static_cast<uint8_t>(before + n);
        });
    }

    /// Visit every RMT driver beside this one that is on, this one included: only an RMT driver answers rmtStrands() above 0, so the cast is exact.
    template <class Visit> void forEachRmtDriver(Visit&& visit) const {
        forEachDriverSibling([&](DriverBase* sib) { if (sib->rmtStrands() > 0) visit(static_cast<RmtLedDriver*>(sib)); });
    }

    /// Flag every RMT driver on for a re-pack after this rebuild.
    void markRepack() {
        repackPending_ = true;
        forEachRmtDriver([](RmtLedDriver* d) { d->repackPending_ = true; });
    }

    /// Does every channel hold the blocks the even split gives it now? A fallback to one block, or a sibling's strands changing since the claim, says no.
    bool holdsFairShare() const {
        if (!inited_) return false;
        uint8_t before = 0, total = 0;
        strandsAround(before, total);
        for (uint8_t i = 0; i < pinCount_; i++)
            if (granted_[i] != blocksFor(static_cast<uint8_t>(before + i), total, platform::rmtTxBlocks)) return false;
        return true;
    }

    /// Release every RMT driver's channels, then claim them again in list order, so each claim meets the memory free; deferred while a frame still clocks out.
    void repack() {
        bool fair = true, drained = true;
        forEachRmtDriver([&](RmtLedDriver* d) { fair = fair && d->holdsFairShare(); });
        if (!fair) forEachRmtDriver([&](RmtLedDriver* d) { drained = d->drain() && drained; });
        if (!drained) return;   // the flags stay, so the next rebuild re-packs
        forEachRmtDriver([](RmtLedDriver* d) { d->repackPending_ = false; });
        if (fair) return;
        forEachRmtDriver([](RmtLedDriver* d) { d->deinitAll(); });
        forEachRmtDriver([](RmtLedDriver* d) { d->reinit(); d->showDriving(); });
    }

    /// Wait out a frame still clocking out of the buffer, a few tries; false while it still runs.
    bool drain() {
        for (uint8_t attempt = 0; attempt < 4 && txInFlight_; attempt++)
            txInFlight_ = !waitForPins();
        return !txInFlight_;
    }

    /// Init every channel or none: one clear error beats some strands dark and some lit.
    void reinit() {
        if constexpr (platform::rmtTxChannels == 0) return;
        deinitAll();
        if (pinCount_ == 0) return;   // parse error: already in the status slot
        uint8_t before = 0, total = 0;
        strandsAround(before, total);
        for (uint8_t i = 0; i < pinCount_; i++) {
            const uint8_t share = blocksFor(static_cast<uint8_t>(before + i), total, platform::rmtTxBlocks);
            const auto initWith = [&](uint8_t blocks) {
                return platform::rmtWs2812Init(rmt_[i], static_cast<uint8_t>(pinList_[i]), kResolutionHz, cfg_.invert, blocks);
            };
            // Another RMT user, an IR receiver or a second driver, can hold the channels the share needs: one block is the floor.
            const uint8_t granted = initWith(share) ? share : (share > 1 && initWith(1)) ? 1 : 0;
            if (granted && pushBitTiming(i)) {   // the expander needs the bit shapes before the first frame
                granted_[i] = granted;
                continue;
            }
            // Name the failing pin, rather than going dark with no explanation.
            deinitAll();
            clearFailBuf();
            if (failBufEnsure()) {
                std::snprintf(failBuf(), kFailBufLen, "RMT init failed on pin %u",
                              static_cast<unsigned>(pinList_[i]));
                setStatus(failBuf(), Severity::Error);
            } else {
                setStatus(kInitFailMsg, Severity::Error);
            }
            return;
        }
        inited_ = true;
        // Guarded on the buffer error: an unguarded clear retracts it microseconds after it is set.
        if (failBuf() && status() == failBuf() && !frameUnusable_) clearFailBuf();
        if (status() == kInitFailMsg) clearStatus();
    }

    /// Release the channels only, not the buffer: reinit calls this, so freeing the buffer here would strand tick().
    void deinitAll() {
        if constexpr (platform::rmtTxChannels == 0) return;
        for (uint8_t i = 0; i < kMaxPins; i++) {
            if (rmt_[i].impl) platform::rmtWs2812Deinit(rmt_[i]);
        }
        inited_ = false;
    }
};

} // namespace mm
