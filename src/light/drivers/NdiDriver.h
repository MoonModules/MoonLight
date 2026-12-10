#pragma once
#include "core/module/Control.h"
#include "core/util/ScratchBuffer.h"
#include "light/drivers/DriverBase.h"
#include "light/drivers/LayoutPicture.h"   // which light each pixel shows
#include "platform/platform_clock.h"   // millis
#include "platform/platform_video.h"   // ndiAvailable, ndiSenderOpen, ndiSenderClose

#include <cstdio>
#include <cstring>

namespace mm {

/// Publishes the layer as an NDI video source that OBS, Resolume, TouchDesigner or any NDI receiver finds by name on the network.
/// @card NdiDriver.png
///
/// One light per pixel, placed where the layout puts it and corrected as the wall is. Where @ref PreviewDriver draws the lights for a person, this hands the same frame to a production tool.
///
/// Host only, as no NDI runtime exists for the ESP32 chips. A board reaches the same tools over Art-Net, sACN or DDP with @ref NetworkSendDriver, and takes them in with @ref NetworkReceiveEffect.
///
/// @attribution NDI, Delphium
///
/// @guide
///
/// ## The NDI runtime
///
/// You install it yourself; until then the driver says so and runs on. The steps: [installing the NDI runtime](https://moonmodules.org/MoonLight/reference/watching-the-output.html#installing-the-ndi-runtime).
///
/// ## Receivers
///
/// NDI Video Monitor, part of NDI Tools, is the simplest receiver; OBS gains an NDI Source through the DistroAV plugin. MoonLight appears under the name in `sourceName`, or the device's own name when that is blank.
///
/// ## Status line
///
/// | It says | It means |
/// |---|---|
/// | `NDI runtime not installed` | Install it: [Watch the output as video](https://moonmodules.org/MoonLight/moonwalk.html#watch-output) |
/// | `could not create the NDI source` | The runtime is there but refused, usually a name clash with another source |
/// | `sending <w>x<h> at <n> fps` | Live; look for it in your receiver |
///
/// @technical
///
/// **Why NDI.** One implementation covers every host platform, discovers by name and crosses machines, where Spout and Syphon do not. At LED-wall pixel counts the latency difference sits far below one frame.
///
/// **The runtime is the user's.** MoonLight is GPL-3.0 and the runtime is a proprietary closed binary, so it is never bundled or linked. The platform layer resolves it on demand, and no NDI type appears in this header.
class NdiDriver : public DriverBase {
public:
    /// A stream is pictures on the network, so its card carries no current budget.
    bool limitsCurrent() const override { return false; }
    /// The catalog tag this driver carries.
    static constexpr const char* kTags = "🖥️";

    /// Bind the frame buffer to this module, so its registration puts its memory in the report.
    NdiDriver() : rgb_(*this), picture_(*this) {}

    /// The catalog tags shown on this driver's card.
    const char* tags() const override { return kTags; }

    /// Point the driver at the shared source buffer.
    void setSourceBuffer(Buffer* buf) override { sourceBuffer_ = buf; }

    /// Bind the source name a receiver lists, and the frame-rate ceiling.
    void defineDriverControls() override {
        // Blank means the device's own name, which is what a user scanning a source list expects.
        controls_.addText("sourceName", sourceName, sizeof(sourceName));
        controls_.addControl("fps", fps, 1, 120);
    }

    /// A geometry change resizes the frame; a name change re-creates the sender (NDI has no rename).
    bool affectsPrepare(const char* name) const override {
        return std::strcmp(name, "sourceName") == 0 || isWindowControl(name) || isCorrectionControl(name);
    }

    /// Open the sender and size the staging buffers for the current geometry.
    void prepare() override {
        release();
        if (!layer_) return;

        placeWindowed(picture_, *layer_, sourceBuffer_);
        width_  = picture_.width();
        height_ = picture_.height();

        if (!platform::ndiAvailable()) {
            // Not an error: the feature is not installed, and the fix is a user action.
            setStatus("NDI runtime not installed - see the docs", Severity::Warning);
            return;
        }
        if (!platform::ndiSenderOpen(sourceName[0] ? sourceName : nullptr)) {
            setStatus("could not create the NDI source", Severity::Error);
            return;
        }
        // Set BEFORE the staging, so release owns the sender from the moment it exists.
        open_ = true;

        // Sized off the hot path: one tight frame, plus a scratch for a wider wiring.
        const size_t pixels = static_cast<size_t>(width_) * height_;
        if (!rgb_.resize(pixels * 3)) {
            release();                       // closes the sender we opened
            setStatus("out of memory for the NDI frame", Severity::Error);
            return;
        }
        if (!sizeLightScratch()) {   // its status names the shortage
            release();
            return;
        }

        std::snprintf(statusBuf_, sizeof(statusBuf_), "sending %ux%u at %u fps%s",
                      static_cast<unsigned>(width_), static_cast<unsigned>(height_),
                      static_cast<unsigned>(fps), picture_.note());
        setStatus(statusBuf_, picture_.placed() ? Severity::Status : Severity::Warning);
    }

    /// Close the sender, so the source stops being advertised, and free the staging with it.
    void release() override {
        if (open_) { platform::ndiSenderClose(); open_ = false; }
        DriverBase::release();
    }

    /// Send a corrected frame to the NDI receivers, at most `fps` times a second.
    void tick() MM_NONBLOCKING override {
        if (!open_ || fps == 0 || !sourceBuffer_ || !sourceBuffer_->data()) return;

        // A CEILING: the protocol's own clock paces the receiver, this paces the build.
        const uint32_t now = platform::millis();
        if (now - lastSendMs_ < 1000u / fps) return;
        lastSendMs_ = now;

        const nrOfLightsType want = static_cast<nrOfLightsType>(width_) * height_;
        const nrOfLightsType have = sourceBuffer_->count();
        if (have == 0) return;

        // Corrected like every other driver, so a receiver sees what the wall sees.
        if (rgb_.count() < static_cast<size_t>(want) * 3) return;
        uint8_t* dst = &rgb_[0];
        const uint8_t* src   = sourceBuffer_->data();
        const uint8_t  srcCh = sourceBuffer_->channelsPerLight();
        if (srcCh < 3) return;   // a non-color buffer (DMX roles) has no frame to send

        // Each pixel from the light the layout puts there, RGB only as the protocol carries; a pixel no light reaches is black.
        const bool ordered = rgbOrdered();
        picture_.draw(src, srcCh, have, 1, dst, [&](const uint8_t* s, uint8_t* rgb) MM_NONBLOCKING { correctToRgb(s, srcCh, rgb, ordered); });

        platform::ndiSendFrame(dst, static_cast<uint16_t>(width_),
                               static_cast<uint16_t>(height_), fps);
    }

    /// The name a receiver lists; blank uses the device's own.
    char    sourceName[32] = "";
    /// Frame-rate ceiling, declared in every frame.
    uint8_t fps            = 30;

private:
    Buffer*        sourceBuffer_ = nullptr;
    lengthType     width_  = 0;
    lengthType     height_ = 0;
    bool           open_   = false;
    uint32_t       lastSendMs_ = 0;
    ScratchBuffer<uint8_t> rgb_;          ///< tight RGB staging, sized in prepare()
    char           statusBuf_[96]{};
    LayoutPicture  picture_;              ///< which light each pixel shows
};

}  // namespace mm
