#pragma once

#include "core/services/picture/PictureSource.h"
#include "platform/platform_video.h"

#include <cstdint>

namespace mm {

/// Live MJPEG USB/HDMI capture source running on PictureService's pinned worker task.
class UsbCaptureSource final : public PictureSource {
public:
    /// Blocks on USB/V4L2 frame capture on PictureService's pinned worker task.
    bool runsInTask() const override { return true; }
    /// Live capture source whose picture drops after `staleMs` of silence.
    bool isLive() const override { return true; }

    /// Register fps, noiseFloor, and staleMs capture controls.
    void defineControls(ControlList& controls, PictureSourceHost& host) override;
    /// Allocate double buffers and open the USB/HDMI capture device.
    bool open(PictureSourceHost& host) override;
    /// Deinitialize the active capture handle.
    void close(PictureSourceHost& host) override;
    /// Wait up to `waitMs` for a captured MJPEG frame, decode it, and publish.
    void stepTask(PictureSourceHost& host, uint32_t waitMs) override;
    /// Refresh capture FPS/drop status and react to grabber hotplug events.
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
