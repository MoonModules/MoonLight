#pragma once
#include "core/util/ScratchBuffer.h"
#include "light/drivers/DriverBase.h"
#include "light/drivers/LayoutPicture.h"   // which light each pixel shows

#include <cstdint>

namespace mm {

/// The base of every driver that shows the layer as a picture, on a screen or as a video stream: HDMI, DSI, HLS, RTSP and NDI.
///
/// It holds what they share: the source buffer, the RGB staging and the layout's picture, the screen tag, no current budget, and the linear curve.
class ScreenDriverBase : public DriverBase {
public:
    /// The catalog tag every screen and stream carries.
    static constexpr const char* kTags = "🖥️";

    /// Bind the staging and the picture to this module, so its memory is accounted for, and start on RGB and the linear curve as a network output does: a screen applies its own gamma, so an LED curve on top darkens every mid-tone twice.
    ScreenDriverBase() : rgb_(*this), picture_(*this) {
        setDefaultCurve(Correction::Curve::Linear);
        setDefaultFixtureName("RGB");   // named, so the start holds whatever order the built-in profiles take
    }

    /// A screen or a stream draws from its own supply, so its card carries no current budget.
    bool limitsCurrent() const override { return false; }

    /// The catalog tags shown on this driver's card.
    const char* tags() const override { return kTags; }

    /// Point the driver at the shared source buffer.
    void setSourceBuffer(Buffer* buf) override { sourceBuffer_ = buf; }

protected:
    Buffer* sourceBuffer_ = nullptr;   ///< the layer's pixels, set by the layer
    ScratchBuffer<uint8_t> rgb_;       ///< tight three-channel staging in the profile's order, sized in prepare()
    LayoutPicture picture_;            ///< which light each pixel shows
};

}  // namespace mm
