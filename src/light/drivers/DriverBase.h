#pragma once

#include <optional>   // framesPerSecond: a count of its own, or none

#include "core/module/MoonModule.h"
#include "core/util/ScratchBuffer.h"
#include "light/layers/Buffer.h"
#include "light/layers/Layer.h"
#include "light/drivers/Correction.h"
#include "light/drivers/LayoutPicture.h"   // a screen or stream driver's picture, cropped to the window
#include "light/drivers/LedPeripheral.h"         // LedHwBlock: the peripheral-block claim guard's vocabulary
#include "light/drivers/FixtureProfilesModule.h"   // the shared fixture-profile library a driver references by id

#include <cstdio>       // std::snprintf for status strings
#include <cstring>     // std::strcmp (onControlChanged) / memset (buffer clears)
#include <cstdint>    // fixed-width ints
#include <algorithm> // std::min / max / clamp (chunk loops, size clamps)

namespace mm {

/// A driver consumes the light output and sends it on: to LEDs on a wire, a HUB75 panel, the network, a smart-light bridge or the web UI.
/// @video 07-drivers-host.webm Drivers on a host: preview, NDI, RTSP, HLS, network send and Hue.
/// @video 07-drivers-esp32.webm Drivers on a device: RMT and parallel LED pins, HUB75, panel cards, and the network senders.
///
/// Each reads its own slice of the @ref Drivers container's buffer through the shared window controls. A physical output corrects it through the shared correction controls, while @ref PreviewDriver shows it as it is. A card's emoji are its [tags](https://moonmodules.org/MoonLight/explanation/architecture/index.html#tag-emoji-legend).
///
/// @technical
///
/// **Interface here, bodies in `DriverBase.cpp`.** About 48 drivers include this base, so its bodies with real logic live in the `.cpp` and an edit there rebuilds one object; the brightness and color-order helpers each driver calls per frame stay here (coding-standards.md, File shape).
///
/// ## The current limit
///
/// A supply sized below a strip's full white browns the board out, a USB-powered HUB75 panel at a low `minRefresh` draws more than its port gives, and an Art-Net receiver often has no limiter of its own, so the output caps itself.
///
/// - **Per driver**, since a budget belongs to the supply that feeds one output. Network outputs and panel cards start at 0, no budget, as their receivers and panels take their own supply; a board sold with a bigger supply sets `maxCurrent` in its device model's `state`.
/// - **From the settings alone**: the budget, the light count, a light's current and a panel's drive. It is computed when one of them changes and holds steady through a show, and assuming full white keeps it on the safe side, at the price of dimming dim content more than it needs.
/// - **A brightness ceiling**: up to what the budget carries, the slider acts as with no budget, then brightness holds, so an effect keeps its contrast.
/// - **Idle current first**: an addressable LED draws about 1 mA while black, which the budget pays before any light.
/// - **A floor, then fewer lights**: the cap stops at 10% of full white, or at the first lit step when a whole pulse costs more, and a smaller budget lights the first lights in wire order and names the count.
/// - **HUB75 by its scan and duty**: one row in its scan is lit, for the share of time its drive budgets, so a pixel counts `lightCurrent` (24 mA by default) times duty ÷ scan. A Pi 5 PIO budgets a full row, since its last word holds through a DMA stall.
class DriverBase : public MoonModule {
public:
    /// This module's role, which is what the container filters its children by.
    ModuleRole role() const MM_NONBLOCKING override { return ModuleRole::Driver; }
    /// Held from this many failed boots in a row, for a crash in the driver itself. Dark frames come first, since LEDs left without data hold their last frame and keep drawing current.
    static constexpr uint8_t kHeldAfter = 4;
    /// Held once safe mode has failed to stop the boots with dark frames.
    bool heldInSafeMode() const override { return MoonModule::failedBoots() >= kHeldAfter; }
    /// Point the driver at the buffer it reads its slice from.
    virtual void setSourceBuffer(Buffer* buf) = 0;
    /// Return once no reader remains of the source buffer outside tick(), such as a transfer's refill interrupt; core quiesces before a buffer frees or moves. Default: a driver reading only inside tick() returns at once.
    virtual void drainSource() {}

    /// The hardware block this driver claims, so two drivers cannot corrupt one peripheral; virtual rather than RTTI, which ESP32 builds compile without.
    virtual LedHwBlock hwBlock() const { return LedHwBlock::None; }
    /// Whether the driver holds hardware now: its block, or one unit of a pool the chip has several of, such as an SPI host, which answers no block.
    virtual bool holdsHardware() const { return hwBlock() != LedHwBlock::None; }
    /// The RMT transmit channels this driver drives, which every RMT driver beside it shares the chip's transmit memory with; virtual for the same reason.
    virtual uint8_t rmtStrands() const { return 0; }

    /// Lead every driver card with the correction block, then the window, then the driver's own controls; a driver overrides defineDriverControls, so the placement is never re-implemented.
    void defineControls() final {
        if (hasCorrectionControls()) defineCorrectionControls();
        if (hasWindowControls()) addWindowControls();
        defineDriverControls();
    }

    /// A driver's own controls, added after the correction block and the window; this is what a driver overrides.
    virtual void defineDriverControls() {}

    /// Whether this driver exposes the correction controls, which a raw-RGB sink opts out of.
    virtual bool hasCorrectionControls() const { return true; }
    /// Whether this driver reads a slice of the shared buffer, so its card shows start and count: every driver that lights something.
    virtual bool hasWindowControls() const { return drivesLights(); }
    /// Whether this driver lights something, which every output does and the preview, a picture of the output, does not.
    virtual bool drivesLights() const { return true; }
    /// Frames it sent last second where it counts them itself, a network output whose sends can fall behind the render; none means it sends every rendered frame.
    virtual std::optional<uint32_t> framesPerSecond() const { return std::nullopt; }
    /// Frames it dropped since it started, where it counts them: an output whose queue or wire falls behind; none means every frame it takes goes out.
    virtual std::optional<uint32_t> framesDropped() const { return std::nullopt; }
    /// The bytes its peripheral's DMA engine reads, a part of its heap shown on its own since that memory has to be DMA-capable and is scarce; 0 for an output with no DMA.
    virtual size_t dmaBytes() const { return 0; }
    /// The slack it had left over the last second before falling behind, in percent, 0 at the edge or behind; none where it measures none.
    virtual std::optional<uint8_t> headroom() const { return std::nullopt; }
    /// Its pace: its own frame count where it keeps one, else the render rate, since it sends every rendered frame.
    uint32_t paceFps() const;
    /// Set the Layer this driver reads its dimensions from: the active one, not a wiring constraint on how many layers feed it.
    void setLayer(Layer* layer) { layer_ = layer; }

    /// The first light of the configured window.
    int32_t windowStart() const { return start_; }
    /// Number of lights in the configured window (0 = to end of buffer).
    int32_t windowCount() const { return count_; }
    /// Set the window directly, which takes effect on the next parse as a control edit does.
    void setWindow(int32_t start, int32_t count) { start_ = start; count_ = count; }
    /// Place `picture` on `layer`'s physical front face, cropped to this driver's window of the `buffer`'s lights, else the whole face; false when its table finds no memory.
    bool placeWindowed(LayoutPicture& picture, const Layer& layer, const Buffer* buffer) const;
    /// How many lights this driver sends from a buffer of `bufN`: its window, clamped to the buffer.
    nrOfLightsType windowLength(nrOfLightsType bufN) const {
        nrOfLightsType outStart = 0, outLen = 0;
        windowSlice(bufN, outStart, outLen);
        return outLen;
    }
    /// The active Layer, which is null when none is wired, so a driver must tolerate that.
    Layer* layer() const { return layer_; }

    /// Rebuild this driver's correction, baking global times local brightness into one LUT, so the hot path stays one lookup per channel.
    void rebuildCorrection(uint8_t globalBrightness);

    /// Rebuild the correction when one of its own correction controls changed.
    void onControlChanged(const char* name) override;

    /// Re-resolve the fixture profile when the profile library's rows change, through the correction alone, since a prepare would reinitialize the output and blank it for a tick.
    void onListChanged(const MoonModule& owner) override;

    /// Notified when the output channel count may have changed without a structural rebuild.
    virtual void onCorrectionChanged() {}

    /// Whether the output channel count changed since the last time a driver asked, so it re-lays its frame only then. A brightness change re-bakes the table and never resizes the frame.
    bool outChannelsChanged() {
        if (correction_.outChannels == laidOutChannels_) return false;
        laidOutChannels_ = correction_.outChannels;
        return true;
    }

    /// Whether this driver dims by how long it lights rather than by scaling the values it sends, as HUB75 does: its panel shows a level only as time.
    virtual bool dimsByTime() const MM_NONBLOCKING { return false; }
    /// Global times local brightness, as last rebuilt, for a driver that dims by time.
    uint8_t effectiveBrightness() const { return effectiveBrightness_; }
    /// Rebake only the brightness table for a level that moves every tick, the soft start, leaving the resolved profile as it is.
    void rampBrightness(uint8_t globalBrightness) MM_NONBLOCKING { correction_.rebuildBrightness(adoptBrightness(globalBrightness)); }

    /// Whether this driver's lights draw a current worth a budget: every LED output, and no screen, stream or smart-light bridge.
    virtual bool limitsCurrent() const { return drivesLights(); }
    /// Whether the budget applies: a driver that limits current, on a fixture that draws from that supply rather than a DMX head's own.
    bool budgetsCurrent() const;
    /// The share of its lights lit at once at full white: 1 for a strip, while a HUB75 panel lights one row in its scan for its duty.
    virtual float load() const { return 1.0f; }
    /// One light's draw while black, in mA, which the budget pays before any light: an addressable LED draws about 1 mA dark.
    virtual uint16_t idleCurrent() const { return 1; }
    /// Recompute the current limit for `lights`, the count prepare resolved, from the settings rather than a per-frame estimate, so the brightness table carries the ceiling (@xref{the-current-limit}).
    void applyCurrentLimit(nrOfLightsType lights);
    /// How many lights of the window are lit: every one unless the budget carries fewer at the floor; a driver sends black past it.
    nrOfLightsType litLights() const MM_NONBLOCKING { return litLights_; }
    /// The share of full white the limit allows, 1 when the budget carries every light at full white.
    float currentLimit() const { return limit_; }
    /// The highest brightness whose full white the current limit allows, where brightness stops rising: a time driver prices its pulses and a table driver uses its curve.
    uint8_t brightnessCeiling() const MM_NONBLOCKING {
        if (limit_ >= 1.0f) return 255;
        return dimsByTime() ? timeCeiling_ : correction_.brightnessCeiling();
    }
    /// The nominal minimum is one tenth of full white. Time drivers fit a whole pulse to it.
    static constexpr uint32_t kLimitDivisor = 10;
    /// The same minimum for drivers that scale color tables.
    static constexpr float kLimitFloor = 1.0f / kLimitDivisor;

    /// Clear every shared status string, so a stopped driver leaves nothing behind; the owner calls it before destroying the driver, since a base destructor cannot prevent the vptr race.
    void release() override;
    /// Claim again what a sibling held during the rebuild's prepare: the sweep prepares in list order, so a holder later in the list releases after this driver asked.
    void onTreePrepared() override;

    /// Test-only: set the current budget as the card's control does, 0 for none, so a test of another behavior reads frames at full white.
    void setMaxCurrentForTest(int32_t milliamps) { maxCurrent_ = milliamps; }

    /// Test-only: the driver's own Correction, mutable so a test can set a wiring directly.
    Correction& correctionForTest() { return correction_; }

    /// The resolved correction, read-only, since the driver owns and rebuilds it.
    const Correction& correction() const { return correction_; }

    /// Park or release this driver's motion; the one correction field a container sets, as everything else is derived and would be overwritten.
    void setMotionHeld(bool held) { correction_.motionHeld = held; }
    /// Whether this driver's motion is currently parked.
    bool motionHeld() const { return correction_.motionHeld; }

    /// The profile a new driver of this type starts on, by name, or null for none.
    const char* defaultFixtureName() const { return defaultFixture_; }

protected:
    /// Why the budget lights fewer lights than the window holds.
    enum class LimitVerdict : uint8_t {
        None,    ///< every light is lit
        Floor,   ///< the budget carries fewer lights at the floor
        Idle,    ///< the budget is below the lights' idle draw, so it cannot be the supply's rating
    };
    /// What the budget allows `lights`: the share of full white, how many are lit, and why fewer.
    struct CurrentLimit {
        uint8_t ceiling = 255;   ///< highest time-dimmed brightness the supply carries
        float limit = 1.0f;   ///< the share of full white
        nrOfLightsType lit = static_cast<nrOfLightsType>(~nrOfLightsType{0});   ///< every light unless the floor says fewer
        LimitVerdict verdict = LimitVerdict::None;   ///< why fewer
    };
    /// Price a nonempty output with an active budget. A time driver prices the pulses it can show.
    virtual CurrentLimit priceLights(nrOfLightsType lights) const;
    Layer* layer_ = nullptr;

    /// Visit every driver under this one's parent, this one included, in list order; role() confirms each, so the cast needs no RTTI.
    template <class Visit> void forEachDriverSibling(Visit&& visit) const {
        const MoonModule* p = parent();
        if (!p) return;
        for (uint8_t i = 0; i < p->childCount(); i++) {
            MoonModule* sib = p->child(i);
            if (sib && sib->role() == ModuleRole::Driver) visit(static_cast<DriverBase*>(sib));
        }
    }
    /// The sibling drivers holding `block`, or for None the siblings holding a pool unit. Every driver answers only while it holds, so one switched off still counts until its release.
    uint8_t holdersOf(LedHwBlock block) const;
    /// Does a sibling driver hold `block`?
    bool siblingClaims(LedHwBlock block) const { return block != LedHwBlock::None && holdersOf(block) > 0; }
    /// Record a claim's outcome: a refused one runs again after the rebuild once fewer siblings hold what it asked for (onTreePrepared). `block` is None for a pool unit.
    void recordClaim(LedHwBlock block, bool refused) {
        claimRefused_ = refused;
        refusedBlock_ = block;
        holdersAtRefusal_ = refused ? holdersOf(block) : 0;
    }
    /// siblingClaims for a claim, its outcome recorded.
    bool claimBlocked(LedHwBlock block) {
        const bool held = siblingClaims(block);
        recordClaim(block, held);
        return held;
    }
    /// The status of a driver that stays idle because a sibling holds its block.
    static constexpr const char* kBlockInUse = "peripheral already in use by another driver: pick a different one";

    /// Whether the profile writes exactly a pixel's three bytes, red, green and blue in any order, so a light corrects straight into its pixel; asked once per frame.
    bool straightToPixel() const MM_NONBLOCKING {
        const Correction& c = correction_;
        return c.outChannels == 3 && c.offRed != Correction::kAbsent && c.offGreen != Correction::kAbsent && c.offBlue != Correction::kAbsent;
    }

    /// Correct one light onto a 3-byte pixel, the profile passed through as set: straight in when `straight`, else through a stack light whose first three channels go out, 0 where the profile writes none.
    void correctToPixel(const uint8_t* src, uint8_t srcCh, uint8_t* px, bool straight) MM_NONBLOCKING {
        if (straight) { correction_.apply(src, px, srcCh); return; }
        uint8_t light[256];   // the widest light any profile lays out, outChannels being a byte
        std::memset(light, 0, std::max<size_t>(correction_.outChannels, 3));   // a channel the profile leaves out stays dark, a profile narrower than a pixel included
        correction_.apply(src, light, srcCh);
        px[0] = light[0]; px[1] = light[1]; px[2] = light[2];
    }

    /// The same for `n` lights into a tight 3-byte frame at `dst`.
    void correctFrameToPixels(const uint8_t* src, uint8_t srcCh, uint8_t* dst, nrOfLightsType n) MM_NONBLOCKING {
        const bool straight = straightToPixel();
        for (nrOfLightsType i = 0; i < n; i++)
            correctToPixel(src + static_cast<size_t>(i) * srcCh, srcCh, dst + static_cast<size_t>(i) * 3, straight);
    }

    /// The correction scratch; the size differs per driver, so the caller passes the byte count, and the module's release frees it.
    ScratchBuffer<uint8_t> wire_{*this};

    /// Grow the correction scratch to at least `bytes`, keeping a big-enough existing block, placed as `ram` says: internal RAM for a small scratch an interrupt reads, above the floor for a frame-sized one the CPU alone reads.
    void ensureWire(size_t bytes, ScratchRam ram = ScratchRam::Internal);

    /// The heap bytes this driver holds beside its ScratchBuffers, which count themselves; one hook rather than setDynamicBytes at every alloc site, where one omission drifts the readout.
    virtual HeapBytes driverHeapBytes() const { return {}; }
    /// Move the readout by the change in driverHeapBytes() since the last report, so every ScratchBuffer's own count stays in it. A driver reports through this alone, which keeps the total in step.
    void publishHeapBytes();
    HeapBytes reportedHeapBytes_;   ///< what driverHeapBytes() read at the last publish

    /// The resolved correction: the wiring comes from a named profile by stable id, and the render loop never reads the library.
    Correction correction_;

    /// Whether the frame a driver keeps between ticks is a fresh block or was written under another channel layout, once per change: the driver zeroes it first, so a channel with no role reads 0 rather than the last profile's byte.
    bool frameLayoutChanged() MM_NONBLOCKING {
        if (!correction_.layoutChanged) return false;
        correction_.layoutChanged = false;
        return true;
    }
    /// Say the kept frame is another block now, so the next tick zeroes it.
    void frameReplaced() { correction_.layoutChanged = true; }
    ScratchBuffer<uint16_t> lut16_{*this};   // the correction's 16-bit table, allocated the first time it is wanted
    ScratchBuffer<uint8_t> gainLut_{*this};    // the gained tables, only for a profile whose LED type carries a gain
    ScratchBuffer<uint16_t> gainLut16_{*this};   // the same to 16 bits, only where a channel is read wide
    uint32_t profileId_ = 0;          // stable id into the FixtureProfiles library (0 → resolve to default)
    /// The fixture profile applied per light, for channel order and white.
    /// @guide A reorder or a reboot keeps it. After renaming the profile, re-pick it: the next reboot falls back to the default.
    uint8_t fixtureSel_ = 0;
    /// The white LED: off, added on top (paler), or carrying the color's white part.
    uint8_t whiteMode_ = static_cast<uint8_t>(WhiteMode::Accurate);
    /// The white LED's color temperature: 6,500 K cold, 4,000 neutral, 2,700 warm.
    uint16_t whiteTemperature_ = WhiteDie::kNeutralKelvin;
    /// The warm white LED's color temperature, where the profile carries two.
    uint16_t warmWhiteTemperature_ = 2700;
    /// This driver's dim, multiplied with the global brightness.
    uint8_t localBrightness_ = 255;
    /// How brightness maps to output: CIE 1931, a gamma, or linear.
    uint8_t curveSel_ = 0;
    static constexpr uint8_t kCurveCount = 4;
    static constexpr const char* kCurveOptions[kCurveCount] = {
        "CIE 1931",        // perceptual, the standard
        "gamma 2.2",       // the DISPLAY convention (sRGB's effective exponent)
        "gamma 2.8",       // the STAGE convention: emulates a tungsten dimmer's feel
        "linear"           // no curve: for a downstream device that corrects its own output
    };
    uint8_t lastGlobalBrightness_ = 0;  // last global brightness the container pushed (for self-rebuilds)
    uint8_t laidOutChannels_ = 0xFF;    // the channel count outChannelsChanged last saw, none yet
    uint8_t effectiveBrightness_ = 255; // global times local, for a driver that dims by time
    const char* defaultFixture_ = nullptr;   // the profile a new driver of this type starts on, by name

    /// Add the correction controls: brightness, the fixture selector, the curve and the white mode.
    void defineCorrectionControls();

    /// Set this driver's default referenced profile by name, from its constructor.
    void setDefaultFixtureName(const char* name) { defaultFixture_ = name; }
    /// Set this driver's default curve, from its constructor.
    void setDefaultCurve(Correction::Curve c) { curveSel_ = static_cast<uint8_t>(c); }

    /// Give the correction the gained tables its profile asks for, and take them back when it asks for none; true when one is new, which the rebuild before could not fill.
    bool resolveGainTables();

    /// Warn while a gain the profile asks for has no table to live in, so the strip shows ungained light visibly rather than silently; the next rebuild retries the allocation.
    void showGainShortage();

    /// Size one gained table to whether it is wanted, true when this call allocated it.
    template <typename T>
    static bool fitGainTable(ScratchBuffer<T>& table, bool wanted) {
        const bool fresh = wanted && !table;
        if (fresh) table.resize(Correction::kGainRows * 256);
        if (!wanted) table.resize(0);
        return fresh;
    }

    /// Whether `name` is one of the correction controls, for a driver's own prepare test.
    static bool isCorrectionControl(const char* name) {
        return std::strcmp(name, "fixture") == 0 || std::strcmp(name, "localBrightness") == 0
            || std::strcmp(name, "whiteMode") == 0 || std::strcmp(name, "curve") == 0
            || std::strcmp(name, "whiteTemperature") == 0 || std::strcmp(name, "warmWhiteTemperature") == 0;
    }
    /// Whether `name` is one of the current limit's controls.
    static bool isCurrentControl(const char* name) {
        return std::strcmp(name, "maxCurrent") == 0 || std::strcmp(name, "lightCurrent") == 0;
    }

    /// The supply's rating less the board's own draw, in mA, per output; 0 for no limit.
    int32_t maxCurrent_ = 2000;
    /// One light at full white in mA; higher acts sooner.
    /// @guide 42 mA for WS2812, 24 for a panel pixel, more for COB. Measure, limit off: (white − black) × scan ÷ lights, ÷ duty on HUB75 (0.33 for 33%).
    uint16_t lightCurrent_ = 42;
    /// A HUB75 pixel's draw while its row is lit, measured on a 64x64 1/32-scan indoor panel: 1.04 A at full white, 33% duty.
    static constexpr uint16_t kPanelLightCurrent = 24;

    /// Show the driver's healthy `line`: the current limit's warning or error takes its place when the budget lights fewer lights, and while only the ceiling holds brightness, the line ends with it.
    void showStatusLine(const char* line) MM_NONBLOCKING;
    /// Compose the driving line again with the ceiling a curve change moved, for the drivers that show it only at a build; the others re-show theirs every second.
    void recomposeDrivingLine();

private:
    bool claimRefused_ = false;                    ///< the last claim was refused while siblings held what it asked for
    LedHwBlock refusedBlock_ = LedHwBlock::None;   ///< what that claim asked for, None for a pool unit
    uint8_t holdersAtRefusal_ = 0;                 ///< the siblings holding it then

    /// Add the two window controls, which defineControls places after the correction block.
    void addWindowControls();

    /// The level the global brightness and this driver's own make together.
    uint8_t levelFor(uint8_t globalBrightness) const MM_NONBLOCKING { return static_cast<uint8_t>((globalBrightness * localBrightness_) / 255); }
    /// Take the global level, remembered for self-triggered rebuilds, and answer the level the table bakes.
    uint8_t adoptBrightness(uint8_t globalBrightness) MM_NONBLOCKING {
        lastGlobalBrightness_ = globalBrightness;
        // A driver that dims by on-time keeps full values in its table, so the colors keep every level, and holds its time under the current limit's ceiling.
        const bool byTime = dimsByTime();
        const uint8_t level = levelFor(globalBrightness);
        effectiveBrightness_ = byTime ? std::min(level, brightnessCeiling()) : level;   // one store, since the encode task reads it
        return byTime ? 255 : level;
    }
    /// The model: the idle draw first, then full white within what is left, the floor, then fewer lights.
    CurrentLimit currentLimitFor(nrOfLightsType lights) const;
    /// Write the verdict's status line for `lights`, or retract it from the status when no verdict stands.
    void writeLimitLine(nrOfLightsType lights);
    void retractLimitLine();
    /// The limit's status line, the second of the two status lines; null before they are taken.
    char* limitLine() { return lines_ ? lines_.data() + kFailBufLen : nullptr; }
    LimitVerdict limitVerdict_ = LimitVerdict::None;
    nrOfLightsType litLights_ = static_cast<nrOfLightsType>(~nrOfLightsType{0});   ///< every light until a budget says otherwise
    const char* composedFrom_ = nullptr;   ///< the driver's line the status last composed with the ceiling
    uint8_t timeCeiling_ = 255;   ///< resolved at prepare, read on each brightness change
    float limit_ = 1.0f;   ///< the share of full white the limit allows
    nrOfLightsType limitLights_ = 0;   ///< the lights the limit was last applied for, which a fixture change re-applies it to
    bool budgeted_ = true;   ///< whether the fixture was budgeted when the limit was last applied

    /// Borrowed pointers into the library's own name storage, which outlives the control list.
    const char* fixtureOptions_[FixtureProfilesModule::kMaxProfiles] = {};
    uint8_t fixtureOptionCount_ = 0;
    void buildFixtureOptions();

    /// Settle which profile the driver references: the row picked, else the type's default.
    void reconcileProfile(const FixtureProfilesModule& lib, uint8_t n);

    /// The id of the profile called `name`, or 0 when the library has none.
    static uint32_t profileNamed(const FixtureProfilesModule& lib, const char* name);

protected:

    /// The first light shown.
    int32_t start_ = 0;   // 32 bits, as is count: a wall with PSRAM holds more than 65535 lights
    /// How many, from `start`; 0 for the rest.
    /// @guide A status LED takes `start 0, count 1`, the strip `start 1`.
    int32_t count_ = 0;

    /// Whether `name` is one of the window controls, for a driver's own prepare test.
    static bool isWindowControl(const char* name) {
        return std::strcmp(name, "start") == 0 || std::strcmp(name, "count") == 0;
    }
    /// Whether `name` changes which lights a frame drives, the window or the current budget, which a driver's prepare derives with its status.
    static bool isLightsControl(const char* name) { return isWindowControl(name) || isCurrentControl(name); }

    /// Resolve the window against a buffer, writing the clamped first light and the length.
    void windowSlice(nrOfLightsType bufN, nrOfLightsType& outStart,
                     nrOfLightsType& outLen) const {
        // The controls' lower bound keeps both at 0 or above, so they compare as unsigned.
        const uint32_t start = static_cast<uint32_t>(start_), count = static_cast<uint32_t>(count_);
        outStart = start < bufN ? static_cast<nrOfLightsType>(start) : bufN;
        const nrOfLightsType avail = static_cast<nrOfLightsType>(bufN - outStart);
        outLen = (count == 0 || count > avail) ? avail : static_cast<nrOfLightsType>(count);
    }

    /// The status verdicts this driver set; each is cleared only when the status still shows the one this driver set.
    const char* configErr_ = nullptr;
    const char* configWarn_ = nullptr;
    /// The warning while a profile's gains have no table, which the driving line yields to.
    static constexpr const char* kNoGainMemory = "out of memory for the color balance, gains off";
    bool gainsDropped_ = false;
    /// The two status lines a driver formats, its own and the current limit's, kFailBufLen bytes each in one block taken on first use; the module's release frees it.
    ScratchBuffer<char> lines_{*this};
    /// The status buffer size: the widest verdict is the current limit's floor line, 111 bytes at its widest numbers.
    static constexpr size_t kFailBufLen = 112;

    /// Show an error status and remember it, so clearConfigErr can later retract exactly this one.
    void setConfigErr(const char* err);
    void clearConfigErr();

    /// Show a warning, or retract the earlier one when null; called unconditionally each parse, so the warning tracks the live state.
    void setConfigWarn(const char* warn);

    /// The status buffer, allocated on first use; null on an allocation failure, where the caller falls back to a literal status.
    char* failBufEnsure() { return ensureLines() ? failBuf() : nullptr; }
    /// The driver's own status line, the first of the two; null before they are taken.
    char* failBuf() { return lines_.data(); }
    void clearFailBuf();
    /// Take the two status lines on first use; false on an allocation failure.
    bool ensureLines() { return lines_ || lines_.resize(2 * kFailBufLen); }

    /// Show how many lights are driven, set last so an error or warning from earlier in the same parse still wins.
    void setDrivingInfo(unsigned driven, unsigned total, unsigned channels = 1,
                        const char* mode = nullptr);
};

} // namespace mm
