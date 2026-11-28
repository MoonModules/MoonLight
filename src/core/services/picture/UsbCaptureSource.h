#pragma once

#include "core/services/picture/PictureSource.h"
#include "platform/platform_video.h"

#include <cstdint>

namespace mm {

/// Live MJPEG USB/HDMI capture source running on PictureService's pinned worker task.
class UsbCaptureSource final : public PictureSource {
public:
    bool runsInTask() const override { return true; }
    bool isLive() const override { return true; }

    void defineControls(ControlList& controls, PictureSourceHost& host) override;
    bool open(PictureSourceHost& host) override;
    void close(PictureSourceHost& host) override;
    void stepTask(PictureSourceHost& host, uint32_t waitMs) override;
    void tick1s(PictureSourceHost& host) override;

private:
    platform::VideoCaptureHandle capture_{};
    uint32_t openedGen_ = 0;
    uint32_t lastDecoded_ = 0;
    uint32_t lastDropped_ = 0;
    uint32_t lastFailed_ = 0;
    char status_[96] = {};
};

static_assert(sizeof(UsbCaptureSource) <= PictureSource::kMaxInlineBytes,
              "UsbCaptureSource exceeds PictureSource::kMaxInlineBytes");

}  // namespace mm
