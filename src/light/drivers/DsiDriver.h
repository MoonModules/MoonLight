#pragma once
#include "core/module/Scheduler.h"   // requestPrepare: a refused output is opened again
#include "core/util/format.h"        // formatTo: the status line
#include "light/drivers/DriverBase.h"
#include "platform/platform_clock.h"   // millis
#include "platform/platform_video.h"   // DsiPanel, dsiOpen, the panel seam

#include <atomic>
#include <cstring>

namespace mm {

/// Shows the layer on a MIPI-DSI panel. The platform enlarges the grid onto the glass and turns it.
///
/// `panel` selects the controller table. `resetPin` and `backlightPin` are the board's GPIOs, and unset pins leave the panel closed.
///
/// The HDMI output uses this same DSI PHY. A second open is refused, and the status names the holder.
///
/// @attribution Espressif, ESPHome, Guition
/// @card DsiDriver.png
///
/// @guide
///
/// ## The panel
///
/// The control lists each controller in the platform table. JD9365 v1 scans 800 by 1280 on two lanes, at 60 MHz for RGB565 and 40 MHz for RGB888.
///
/// ## Color
///
/// RGB565 uses the table's 16-bit clock. RGB888 uses its 24-bit clock, which is 40 MHz for JD9365 v1, so the bridge can fetch the frame from PSRAM. The effects render RGB either way. Changing the depth rebuilds the panel.
///
/// ## The mount
///
/// 90 and 270 are clockwise from the portrait scan. 90 puts the glass's native top edge on the left.
///
/// ## The rate
///
/// `fps` is the most frames a second handed to the panel. `shown` is how many it took in the last second. A frame the panel is still taking is tried on the next tick. The glass keeps two scan buffers and reads the one the enlargement is not writing.
class DsiDriver : public DriverBase {
public:
    /// A screen draws from its own supply, so its card carries no current budget.
    bool limitsCurrent() const override { return false; }
    /// The catalog tag this driver carries.
    static constexpr const char* kTags = "🖥️";

    /// Bind the frame buffer to this module, so its registration puts its memory in the report.
    DsiDriver() : rgb_(*this), picture_(*this) {}

    /// The catalog tags shown on this driver's card.
    const char* tags() const override { return kTags; }

    /// Point the driver at the shared source buffer.
    void setSourceBuffer(Buffer* buf) override { sourceBuffer_ = buf; }

    /// The panel, the framebuffer depth, how the glass is turned, the board's pins, and the frame-rate ceiling.
    void defineDriverControls() override {
        if (panel >= platform::kDsiPanelCount) panel = 0;
        if (format >= kFormatCount) format = kFormat565;
        if (turn >= kTurnCount) turn = kTurn90;
        static const char* panelNames[platform::kDsiPanelCount];
        for (uint8_t i = 0; i < platform::kDsiPanelCount; i++) panelNames[i] = platform::kDsiPanels[i].name;
        controls_.addSelect("panel", panel, panelNames, platform::kDsiPanelCount);
        controls_.setPersistLabel(controls_.count() - 1);
        controls_.addSelect("format", format, kFormatOptions, kFormatCount);
        controls_.setPersistLabel(controls_.count() - 1);
        controls_.addSelect("turn", turn, kTurnOptions, kTurnCount);
        controls_.setPersistLabel(controls_.count() - 1);
        controls_.addPin("resetPin", resetPin);
        controls_.addPin("backlightPin", backlightPin);
        controls_.addControl("fps", fps, 1, 60);
        /// Frames the panel took in the last second. `fps` is the ceiling.
        controls_.addReadOnly("shown", shownStr_, sizeof(shownStr_));
    }

    /// Frames the panel took in the last second: `fps` caps it, and a busy panel takes fewer.
    std::optional<uint32_t> framesPerSecond() const override { return lastShown_; }

    /// A panel, format or pin change rebuilds the output. A turn waits for the next frame.
    bool affectsPrepare(const char* name) const override {
        return std::strcmp(name, "panel") == 0 || std::strcmp(name, "format") == 0 || std::strcmp(name, "resetPin") == 0
            || std::strcmp(name, "backlightPin") == 0 || isWindowControl(name) || isCorrectionControl(name);
    }

    /// Open the selected panel and size the frame to the grid.
    void prepare() override {
        if (!layer_) { release(); return; }
        if (resetPin < 0 || backlightPin < 0) { refusePins(); return; }
        if (!openPanel()) return;
        placeWindowed(picture_, *layer_, sourceBuffer_);
        width_ = picture_.width();
        height_ = picture_.height();
        if (!rgb_.resize(static_cast<size_t>(width_) * height_ * 3)) {
            release();
            setStatus("out of memory for the panel frame", Severity::Error);
            return;
        }
        if (!sizeLightScratch()) {
            release();
            return;
        }
        unsent_ = false;
        formatLiveLine();
        writeStatus();
    }

    /// The PHY while this driver's panel is open, so a second panel or HDMI driver waits rather than reopen it.
    LedHwBlock hwBlock() const override { return open_ ? LedHwBlock::Dsi : LedHwBlock::None; }

    /// Stop the panel, so the backlight goes out and its memory is freed.
    void release() override {
        if (open_) { platform::dsiClose(); open_ = false; }
        framesHanded_.store(0, std::memory_order_relaxed);
        unsent_ = false;
        framesAtSecond_ = 0;
        lastShown_ = 0;
        mm::formatTo(shownStr_, sizeof(shownStr_), "0 fps");
        DriverBase::release();
    }

    /// Follow the glass coming up, and try a refused open again.
    void tick1s() MM_NONBLOCKING override {
        DriverBase::tick1s();
        publishShown();
        if (!open_) {
            if (layer_ && ++retryIn_ >= kRetrySeconds) {
                retryIn_ = 0;
                if (Scheduler* s = Scheduler::instance()) s->requestPrepare(this);
            }
            return;
        }
        const bool up = platform::dsiUp();
        if (up != up_) writeStatus();
    }

    /// Hand a corrected frame to the panel, at most `fps` times a second.
    void tick() MM_NONBLOCKING override {
        if (!open_ || fps == 0) return;
        const uint32_t now = platform::millis();
        if (unsent_) {
            if (!platform::dsiWrite(&rgb_[0], static_cast<uint16_t>(width_), static_cast<uint16_t>(height_), quarter(), true)) return;
            unsent_ = false;
            lastSendMs_ = now;
            framesHanded_.fetch_add(1, std::memory_order_relaxed);
            return;
        }
        if (!sourceBuffer_ || !sourceBuffer_->data()) return;
        if (now - lastSendMs_ < 1000u / fps) return;

        const uint8_t srcCh = sourceBuffer_->channelsPerLight();
        if (srcCh < 3 || width_ == 0 || height_ == 0) return;
        const size_t bytes = static_cast<size_t>(width_) * height_ * 3;
        if (rgb_.count() < bytes) return;
        uint8_t* dst = &rgb_[0];
        const bool ordered = rgbOrdered();
        picture_.draw(sourceBuffer_->data(), srcCh, sourceBuffer_->count(), 1, dst,
                      [&](const uint8_t* s, uint8_t* rgb) MM_NONBLOCKING { correctToRgb(s, srcCh, rgb, ordered); });
        // A busy panel keeps this frame. The next tick hands it over and leaves the lights for the effects.
        if (!platform::dsiWrite(dst, static_cast<uint16_t>(width_), static_cast<uint16_t>(height_), quarter(), true)) { unsent_ = true; return; }
        lastSendMs_ = now;
        framesHanded_.fetch_add(1, std::memory_order_relaxed);
    }

    /// The ways `format` stores the scan.
    enum Format : uint8_t { kFormat565, kFormat888, kFormatCount };
    /// RGB565 until changed.
    uint8_t format = kFormat565;
    /// The ways `turn` mounts the glass, clockwise from the portrait scan.
    enum Turn : uint8_t { kTurn90, kTurn270, kTurnCount };
    /// 90 degrees clockwise, the landscape mount.
    uint8_t turn = kTurn90;
    /// Which entry of the platform panel table to bring up.
    uint8_t panel = 0;
    /// The glass reset GPIO. Unset until a board's device model or the user sets it.
    int8_t resetPin = -1;
    /// The backlight GPIO. Unset until a board's device model or the user sets it.
    int8_t backlightPin = -1;
    /// The most frames a second handed to the panel. The glass refreshes on its own.
    uint8_t fps = 30;

private:
    static constexpr uint8_t kRetrySeconds = 5;
    static constexpr const char* kFormatOptions[kFormatCount] = {"RGB565", "RGB888"};
    static constexpr const char* kTurnOptions[kTurnCount] = {"90", "270"};

    /// Clockwise quarter turns for the seam: 90 is 1, 270 is 3.
    uint8_t quarter() const MM_NONBLOCKING { return turn == kTurn270 ? 3 : 1; }

    /// Open the panel the controls name, or keep the open one when they still match; false, with the status saying why, when it stays shut.
    bool openPanel() {
        const auto depth = static_cast<platform::DsiFormat>(format);
        if (open_ && reopenNeeded(depth)) { platform::dsiClose(); open_ = false; }
        if (open_) return true;
        if (siblingClaims(LedHwBlock::Dsi)) { setStatus(kBlockInUse, Severity::Error); return false; }   // the tick retries once the holder lets go
        if (!platform::dsiOpen(panel, depth, resetPin, backlightPin)) { refuseOpen(); return false; }
        open_ = true;
        openFormat_ = depth;
        openPanel_ = panel;
        openReset_ = resetPin;
        openBacklight_ = backlightPin;
        return true;
    }

    /// True when the open panel, depth or pins differ from the controls.
    bool reopenNeeded(platform::DsiFormat depth) const MM_NONBLOCKING {
        return openFormat_ != depth || openPanel_ != panel || openReset_ != resetPin || openBacklight_ != backlightPin;
    }

    /// Close a running panel and say the pins are unset.
    void refusePins() {
        if (open_) { platform::dsiClose(); open_ = false; }
        setStatus("set the reset and backlight pins", Severity::Error);
    }

    /// Say which output holds the PHY, that our own close has not finished, or that this board has no panel.
    void refuseOpen() {
        const char* who = platform::dsiBusHolder();
        if (who && std::strcmp(who, platform::kDsiOwner) == 0) {
            setStatus("panel is still closing", Severity::Warning);
            return;
        }
        if (who) {
            mm::formatTo(statusBuf_, sizeof(statusBuf_), "DSI bus held by %s", who);
            setStatus(statusBuf_, Severity::Error);
            return;
        }
        setStatus("no DSI panel on this board", Severity::Error);
    }

    /// The live line: the grid, the depth and the turn.
    void formatLiveLine() MM_NONBLOCKING {
        const char* depth = format == kFormat888 ? "RGB888" : "RGB565";
        const unsigned degrees = turn == kTurn270 ? 270u : 90u;
        mm::formatTo(statusBuf_, sizeof(statusBuf_), "%ux%u %s at %u%s", static_cast<unsigned>(width_),
                     static_cast<unsigned>(height_), depth, degrees, picture_.note());
    }

    /// Publish how many frames the panel took since the last second.
    void publishShown() MM_NONBLOCKING {
        const uint32_t handed = framesHanded_.load(std::memory_order_relaxed);
        const uint32_t shown = handed - framesAtSecond_;
        framesAtSecond_ = handed;
        if (shown == lastShown_) return;
        lastShown_ = shown;
        mm::formatTo(shownStr_, sizeof(shownStr_), "%u fps", static_cast<unsigned>(shown));
    }

    /// Coming up until the glass scans, then the live line.
    void writeStatus() MM_NONBLOCKING {
        up_ = platform::dsiUp();
        if (!up_) { setStatus("panel coming up", Severity::Warning); return; }
        setStatus(statusBuf_, picture_.placed() ? Severity::Status : Severity::Warning);
    }

    Buffer*    sourceBuffer_ = nullptr;
    lengthType width_ = 0;
    lengthType height_ = 0;
    bool       open_ = false;
    platform::DsiFormat openFormat_ = platform::DsiFormat::Rgb565;
    uint8_t    openPanel_ = 0;
    int8_t     openReset_ = -1;
    int8_t     openBacklight_ = -1;
    bool       up_ = false;
    uint32_t   lastSendMs_ = 0;
    bool       unsent_ = false;                   ///< rgb_ holds a frame the panel has not taken
    uint8_t    retryIn_ = 0;
    std::atomic<uint32_t> framesHanded_{0};   ///< frames the seam accepted, counted on the encode task
    uint32_t   framesAtSecond_ = 0;           ///< framesHanded_ at the last tick1s
    uint32_t   lastShown_ = 0;                ///< the rate last written, so an unchanged second does not rewrite
    char       shownStr_[16] = "0 fps";
    ScratchBuffer<uint8_t> rgb_;
    LayoutPicture picture_;
    char       statusBuf_[80]{};
};

}  // namespace mm
