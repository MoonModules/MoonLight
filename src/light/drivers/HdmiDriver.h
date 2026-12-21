#pragma once
#include "core/module/Control.h"
#include "core/module/Scheduler.h"   // requestPrepare: a refused output is opened again
#include "core/util/format.h"   // formatTo: the monitor line, written once a second without blocking
#include "light/drivers/ScreenDriverBase.h"   // the shared picture, staging and screen defaults
#include "platform/edid.h"   // edid::Monitor, the monitor readout
#include "platform/platform_clock.h"   // millis
#include "platform/platform_video.h"   // HdmiMode, hdmiModes, hdmiClose

#include <cstdio>
#include <cstring>

namespace mm {

/// Shows the layer on a monitor through the board's HDMI port, scaled to the screen.
///
/// One light per pixel, placed where the layout puts it and corrected as the wall is, for a monitor, a projector or an LED wall's sending card (Novastar, ColorLight).
///
/// ESP32-P4 boards with an LT8912B bridge, such as the Olimex ESP32-P4-PC; a Linux console's HDMI port, such as a Raspberry Pi's; a Mac or Windows PC's second display, or its only one.
///
/// @attribution Espressif, Olimex
/// @card HdmiDriver.png
///
/// @guide
///
/// ## Connect the monitor
///
/// A monitor plugged in or woken is picked up within a second. Set its input to HDMI, not automatic. Noise after a cold start: reset the board.
///
/// ## Giving the screen back
///
/// Esc on a covered screen switches the driver off; click a second screen first, so it has the keyboard.
///
/// ## Status line
///
/// | It says | It means |
/// |---|---|
/// | `no HDMI output on this board` | No bridge bus, or no HDMI port it may open |
/// | `output did not come up, retrying` | No bridge answers, or a desktop holds it |
/// | `no monitor connected` | Plug one in, pick another `screen`, or set `ownScreen` |
/// | `<w>x<h> on <mode>` | Live; orange when the display lacks that size |
class HdmiDriver : public ScreenDriverBase {
public:
    /// Bind the display mode, fit or stretch, and the frame-rate ceiling.
    void defineDriverControls() override {
        const platform::HdmiMode* modes = nullptr;
        modeCount_ = static_cast<uint8_t>(platform::hdmiModes(&modes));
        if (modeCount_ > kMaxModes) modeCount_ = kMaxModes;
        for (uint8_t i = 0; i < modeCount_; i++) {
            if (modes[i].width == 0) std::snprintf(modeNames_[i], sizeof(modeNames_[i]), "display's own");
            else std::snprintf(modeNames_[i], sizeof(modeNames_[i]), "%ux%u %u Hz",
                               static_cast<unsigned>(modes[i].width), static_cast<unsigned>(modes[i].height),
                               static_cast<unsigned>(modes[i].hz));
            modeOptions_[i] = modeNames_[i];
        }
        if (mode >= modeCount_) mode = modeCount_ > platform::hdmiDefaultMode ? platform::hdmiDefaultMode : 0;
        controls_.addSelect("mode", mode, modeOptions_, modeCount_);
        controls_.setPersistLabel(controls_.count() - 1);   // by name, since the list differs per platform: a size this one lacks keeps its default
        controls_.addSelect("scaling", scaling, kScalingOptions, kScalingCount);
        controls_.addControl("fps", fps, 1, 60);
        controls_.addControl("ownScreen", ownScreen);
        controls_.setHidden(controls_.count() - 1, !platform::hasHdmiOwnScreen);   // a board or a Linux console has no desktop to cover
        listScreens();
        controls_.addSelect("screen", screen, screenOptions_, screenCount_);
        controls_.setPersistLabel(controls_.count() - 1);   // by name, since the displays connected decide the list
        controls_.setHidden(controls_.count() - 1, screenCount_ < 2);   // a board's one port, or no display, leaves no choice
        /// What the monitor says of itself in its EDID: name, preferred size, a mode it lacks.
        controls_.addReadOnly("monitor", monitorStr_, sizeof(monitorStr_));
        /// The bridge's synthesizer word against the one programmed, and the sync it measures.
        /// @guide **DDS** sits near the programmed value on a clean picture, further off in noise. **Sync**'s second number is lines per frame, 741 at 1280x720.
        controls_.addReadOnly("bridge", bridgeStr_, sizeof(bridgeStr_));
        controls_.setHidden(controls_.count() - 1, !platform::hasHdmiBridge);   // a platform without a bridge has nothing to read back
    }

    /// A screen saved by name and away at boot stays the pick, listed while away, so the next save keeps it.
    void onUnlistedLabel(const char* controlName, const char* label) override {
        if (std::strcmp(controlName, "screen") != 0) return;
        std::snprintf(wantedScreen_, sizeof(wantedScreen_), "%s", label);
        relistScreens();
    }

    /// A mode or screen change rebuilds the output; a geometry change resizes the frame.
    bool affectsPrepare(const char* name) const override {
        return std::strcmp(name, "mode") == 0 || std::strcmp(name, "ownScreen") == 0 || std::strcmp(name, "screen") == 0 || isWindowControl(name) || isCorrectionControl(name);
    }

    /// Start the output in the chosen mode and size the staging for the geometry; a re-prepare in the same mode on the same screen keeps the output, since every tree sweep reaches here and a monitor takes seconds to lock onto a restarted signal.
    void prepare() override {
        if (!layer_) { release(); return; }
        if (!openOutput()) return;
        // The window's lights, framed to where they sit, decide the frame's size, else the whole face.
        placeWindowed(picture_, *layer_, sourceBuffer_);   // a refused table keeps the raster order, and the status says why
        width_ = picture_.width();
        height_ = picture_.height();
        if (!rgb_.resize(static_cast<size_t>(width_) * height_ * 3)) {
            release();
            setStatus("out of memory for the HDMI frame", Severity::Error);
            return;
        }
        formatLiveLine();
        writeStatus();
    }

    /// Open the output in the mode, on the screen, that the controls name, keeping one already open so; false, with the status saying why, when it is refused.
    bool openOutput() {
        std::snprintf(wantedScreen_, sizeof(wantedScreen_), "%s", pickedScreen());
        const bool sameScreen = std::strcmp(openScreen_, wantedScreen_) == 0;
        if (open_ && (openMode_ != mode || openOwnScreen_ != ownScreen || !sameScreen)) { platform::hdmiClose(); open_ = false; }   // the output alone; the staging is resized after
        if (open_) return true;
        if (claimBlocked(LedHwBlock::Dsi)) { setStatus(kBlockInUse, Severity::Error); return false; }   // claimed again once the holder lets go
        if (!platform::hdmiOpen(mode, ownScreen, wantedScreen_)) { refuseOpen(); return false; }
        open_ = true;   // set BEFORE the staging, so release owns the output from the moment it exists
        openMode_ = mode;
        openOwnScreen_ = ownScreen;
        std::memcpy(openScreen_, wantedScreen_, sizeof(openScreen_));
        activeKnown_ = false;   // a new output reports its display's mode afresh
        return true;
    }

    /// The live status line, formatted when the layer or the display's mode changes, so the tick that shows it only points at it: the mode the display runs, and the size chosen where the display lacks it.
    void formatLiveLine() MM_NONBLOCKING {
        const platform::HdmiMode* modes = nullptr;
        const size_t count = platform::hdmiModes(&modes);
        if (mode >= count) { mm::formatTo(statusBuf_, sizeof(statusBuf_), "unknown mode"); return; }
        const platform::HdmiMode& shown = activeKnown_ ? active_ : modes[mode];
        if (shown.width == 0) {   // the display's own mode, before the display reported what it runs
            mm::formatTo(statusBuf_, sizeof(statusBuf_), "%ux%u%s", static_cast<unsigned>(width_), static_cast<unsigned>(height_), picture_.note());
            return;
        }
        char rate[12] = "";
        if (shown.hz) mm::formatTo(rate, sizeof(rate), " %u Hz", static_cast<unsigned>(shown.hz));   // a panel may name no rate
        if (sizeMatches())
            mm::formatTo(statusBuf_, sizeof(statusBuf_), "%ux%u on %ux%u%s", static_cast<unsigned>(width_), static_cast<unsigned>(height_),
                         static_cast<unsigned>(shown.width), static_cast<unsigned>(shown.height), rate);
        else
            mm::formatTo(statusBuf_, sizeof(statusBuf_), "%ux%u on %ux%u%s (no %ux%u)", static_cast<unsigned>(width_),
                         static_cast<unsigned>(height_), static_cast<unsigned>(shown.width), static_cast<unsigned>(shown.height), rate,
                         static_cast<unsigned>(modes[mode].width), static_cast<unsigned>(modes[mode].height));
        const size_t used = std::strlen(statusBuf_);
        mm::formatTo(statusBuf_ + used, sizeof(statusBuf_) - used, "%s", picture_.note());
    }

    /// The PHY while this driver's output is open, so a second HDMI or panel driver waits rather than reopen it.
    LedHwBlock hwBlock() const override { return open_ ? LedHwBlock::Dsi : LedHwBlock::None; }

    /// Stop the output, so the screen goes dark and its memory is freed.
    void release() override {
        if (open_) { platform::hdmiClose(); open_ = false; }
        dismissPending_ = false;   // the screen it asked for is uncovered
        DriverBase::release();
    }

    /// Follow the monitor coming and going, its EDID arriving, and the bridge's state.
    void tick1s() MM_NONBLOCKING override {
        DriverBase::tick1s();
        if (!open_) {
            // Refused while a slow bring-up still unwinds, or before the display's card is there: tried again, not left as the board's verdict.
            if (layer_ && ++retryIn_ >= kRetrySeconds) {
                retryIn_ = 0;
                if (Scheduler* s = Scheduler::instance()) s->requestPrepare(this);
            }
            return;
        }
        // Both rebuild the card, which a tick may not do, so they run at the frame boundary.
        Scheduler* s = Scheduler::instance();
        // A display plugged in or out lists the screens again; a call refused for want of a slot is asked again next second.
        if (const uint32_t seen = platform::hdmiScreensRevision(); seen != screensSeen_ && s && s->callAtFrameBoundary(*this, &rebuildAtBoundary))
            screensSeen_ = seen;
        // Esc on a covered screen switches the driver off, as its card's switch does, so the card shows what the screen does and a restart leaves the screen alone.
        dismissPending_ = platform::hdmiTakeDismiss() || dismissPending_;   // the key is taken once, so it waits here until a slot takes the switch
        if (dismissPending_ && s && s->callAtFrameBoundary(*this, &switchOff)) dismissPending_ = false;
        edid::Monitor m;
        const bool read = platform::hdmiMonitor(m);
        platform::HdmiMode a{};
        const bool known = platform::hdmiActiveMode(a);
        const bool modeChanged = known != activeKnown_ || (known && (a.width != active_.width || a.height != active_.height || a.hz != active_.hz));
        if (modeChanged) { active_ = a; activeKnown_ = known; formatLiveLine(); }
        if (modeChanged || platform::hdmiLink() != lastLink_ || read != monitorRead_ || (read && m.lists != monitor_.lists)) writeStatus();
        formatBridgeLine();
    }

    /// Hand a corrected frame to the output, at most `fps` times a second.
    void tick() MM_NONBLOCKING override {
        if (!open_ || fps == 0 || !sourceBuffer_ || !sourceBuffer_->data()) return;
        const uint32_t now = platform::millis();
        if (now - lastSendMs_ < 1000u / fps) return;
        lastSendMs_ = now;

        const nrOfLightsType want = static_cast<nrOfLightsType>(width_) * height_;
        const nrOfLightsType have = sourceBuffer_->count();
        if (have == 0 || rgb_.count() < static_cast<size_t>(want) * 3) return;
        const uint8_t srcCh = sourceBuffer_->channelsPerLight();
        if (srcCh < 3) return;   // a non-color buffer (DMX roles) has no picture
        uint8_t* dst = &rgb_[0];
        // Each pixel from the light the layout puts there, corrected like every other driver, so the screen shows what the wall shows.
        const bool straight = straightToPixel();
        picture_.draw(sourceBuffer_->data(), srcCh, have, 1, dst,
                      [&](const uint8_t* s, uint8_t* rgb) MM_NONBLOCKING { correctToPixel(s, srcCh, rgb, straight); });
        platform::hdmiWrite(dst, static_cast<uint16_t>(width_), static_cast<uint16_t>(height_), scaling == kScalingFit);
    }

    /// `display's own` keeps the display's mode; a fixed size suits a sending card.
    uint8_t mode    = platform::hdmiDefaultMode;
    /// The ways `scaling` places the layer, in option order.
    enum Scaling : uint8_t { kScalingFit, kScalingStretch, kScalingCount };
    /// Fit keeps the grid's shape with black bars, stretch fills the screen.
    uint8_t scaling = kScalingFit;
    /// Frame-rate ceiling; the screen refreshes on its own.
    uint8_t fps     = 30;
    /// Cover the computer's only screen; Esc on it switches the driver off.
    bool ownScreen  = false;
    /// The display to show on, by its system name; auto takes one beside the host's own.
    /// @guide A named display is covered even when it is the host's own; the output waits while it is unplugged.
    uint8_t screen  = 0;

private:
    /// Say which output holds the PHY, or that this board has no HDMI output.
    void refuseOpen() {
        const char* who = platform::dsiBusHolder();
        if (who && std::strcmp(who, platform::kHdmiOwner) != 0) {
            mm::formatTo(statusBuf_, sizeof(statusBuf_), "DSI bus held by %s", who);
            setStatus(statusBuf_, Severity::Error);
            return;
        }
        setStatus("no HDMI output on this board", Severity::Error);
    }

    static constexpr uint8_t kMaxModes = 9;

    static void rebuildAtBoundary(MoonModule& m) { m.rebuildControls(); }
    static void switchOff(MoonModule& m) {
        if (Scheduler* s = Scheduler::instance()) s->setControl(m.name(), "enabled", "{\"value\":false}");
    }

    /// The name of the screen `screen` picks, empty for auto. A board's one port lists auto alone, so its array has no second slot to read.
    const char* pickedScreen() const {
        if constexpr (platform::hdmiScreenSlots > 1) return screen > 0 && screen < screenCount_ ? screenOptions_[screen] : "";
        return "";
    }

    /// The `screen` options from the platform, the chosen one listed while it is away, so a rebuild keeps the choice; `screen` follows its name.
    void listScreens() {
        if (screen < screenCount_) std::snprintf(wantedScreen_, sizeof(wantedScreen_), "%s", pickedScreen());   // the choice made since the output opened, auto included
        relistScreens();
    }

    /// The `screen` options listed again around `wantedScreen_`, into this driver's own names, so another driver's list leaves this one alone.
    void relistScreens() {
        screenCount_ = static_cast<uint8_t>(platform::hdmiScreens(wantedScreen_, screenNames_));
        for (uint8_t i = 0; i < screenCount_; i++) screenOptions_[i] = screenNames_[i];
        screen = 0;
        for (uint8_t i = 1; wantedScreen_[0] && i < screenCount_; i++)
            if (std::strcmp(screenOptions_[i], wantedScreen_) == 0) screen = i;
    }
    static_assert(platform::hdmiDefaultMode < kMaxModes, "the platform's default mode is past the modes the driver lists");
    static constexpr uint8_t kRetrySeconds = 5;  // between tries to open a refused output
    static constexpr const char* kScalingOptions[kScalingCount] = {"fit", "stretch"};

    /// The status for the link's state now: the line prepare() formatted while a monitor is connected, a warning when that monitor does not list the mode.
    void writeStatus() MM_NONBLOCKING {
        lastLink_ = platform::hdmiLink();
        monitorRead_ = platform::hdmiMonitor(monitor_);
        formatMonitorLine();
        switch (lastLink_) {
            case platform::HdmiLink::Down:      setStatus("output did not come up, retrying", Severity::Error); return;
            case platform::HdmiLink::NoMonitor: setStatus("no monitor connected", Severity::Warning); return;
            case platform::HdmiLink::Monitor:   break;
        }
        setStatus(statusBuf_, modeListed() && sizeMatches() && picture_.placed() ? Severity::Status : Severity::Warning);
    }

    /// Whether the display runs the size chosen; true while its mode is not known yet.
    bool sizeMatches() const MM_NONBLOCKING {
        const platform::HdmiMode* modes = nullptr;
        const size_t count = platform::hdmiModes(&modes);
        return !activeKnown_ || mode >= count || modes[mode].width == 0 || (active_.width == modes[mode].width && active_.height == modes[mode].height);   // the display's own mode is whatever it runs
    }

    /// Whether the monitor lists the mode; true while nothing is known, so an unread EDID raises no warning.
    bool modeListed() const MM_NONBLOCKING {
        const platform::HdmiMode* modes = nullptr;
        const size_t count = platform::hdmiModes(&modes);
        return !monitorRead_ || (mode < count && modes[mode].width == 0) || (monitor_.lists >> mode) & 1;   // a monitor lists its own mode by running it
    }

    /// The bridge readout, as the platform last read it, or empty while there is nothing to read.
    void formatBridgeLine() MM_NONBLOCKING {
        platform::HdmiBridgeState b;
        if (!platform::hdmiBridge(b)) { bridgeStr_[0] = '\0'; return; }
        mm::formatTo(bridgeStr_, sizeof(bridgeStr_), "DDS %04x, wants %04x, sync %u/%u", static_cast<unsigned>(b.dds),
                     static_cast<unsigned>(b.ddsWant), static_cast<unsigned>(b.hsync), static_cast<unsigned>(b.vsync));
    }

    /// The monitor readout: empty without one, else its name, its preferred size and the mode it does not list.
    void formatMonitorLine() MM_NONBLOCKING {
        if (lastLink_ != platform::HdmiLink::Monitor) { monitorStr_[0] = '\0'; return; }
        if (!monitorRead_) { mm::formatTo(monitorStr_, sizeof(monitorStr_), "connected, no EDID read"); return; }
        const platform::HdmiMode* modes = nullptr;
        const size_t count = platform::hdmiModes(&modes);
        const char* name = monitor_.name[0] ? monitor_.name : "unnamed monitor";
        if (modeListed() || mode >= count)
            mm::formatTo(monitorStr_, sizeof(monitorStr_), "%s, prefers %ux%u", name,
                         static_cast<unsigned>(monitor_.preferredW), static_cast<unsigned>(monitor_.preferredH));
        else
            mm::formatTo(monitorStr_, sizeof(monitorStr_), "%s, prefers %ux%u, does not list %ux%u", name,
                         static_cast<unsigned>(monitor_.preferredW), static_cast<unsigned>(monitor_.preferredH),
                         static_cast<unsigned>(modes[mode].width), static_cast<unsigned>(modes[mode].height));
    }

    lengthType     width_  = 0;
    lengthType     height_ = 0;
    bool           open_   = false;
    uint8_t        openMode_ = 0;         ///< the mode the output runs in, so a re-prepare in that mode keeps it
    bool           openOwnScreen_ = false;   ///< whether the running output may cover the host's own screen
    platform::HdmiLink lastLink_ = platform::HdmiLink::NoMonitor;   ///< the link the status line describes
    platform::HdmiMode active_{};         ///< the mode the display runs, as the status line describes it
    bool           activeKnown_ = false;  ///< whether active_ holds one
    edid::Monitor monitor_;     ///< the monitor the readout describes
    bool           monitorRead_ = false;  ///< whether monitor_ holds a read EDID
    uint32_t       lastSendMs_ = 0;
    uint8_t        retryIn_ = 0;          ///< seconds since the output was last refused
    uint8_t        modeCount_ = 0;
    char           modeNames_[kMaxModes][20]{};
    const char*    modeOptions_[kMaxModes]{};
    char           screenNames_[platform::hdmiScreenSlots][platform::hdmiScreenNameLen]{};   ///< the `screen` options, this driver's own
    const char*    screenOptions_[platform::hdmiScreenSlots]{};   ///< screenNames_ as the select reads them
    uint8_t        screenCount_ = 0;
    char           wantedScreen_[platform::hdmiScreenNameLen]{};   ///< the display `screen` names, "" for auto, kept across a rebuild
    char           openScreen_[platform::hdmiScreenNameLen]{};     ///< the display the running output was opened on
    uint32_t       screensSeen_ = 0;      ///< the platform's screen revision the list was built at
    bool           dismissPending_ = false;   ///< Esc was pressed and the switch-off waits for a free boundary slot
    char           statusBuf_[112]{};
    char           monitorStr_[64]{};
    char           bridgeStr_[48]{};
};

}  // namespace mm
