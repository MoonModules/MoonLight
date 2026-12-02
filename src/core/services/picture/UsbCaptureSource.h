#pragma once

#include "core/services/PictureService.h"
#include "core/services/picture/PictureSource.h"
#include "platform/platform_video.h"

#include <atomic>
#include <cstdint>
#include <new>

namespace mm {

/// Live MJPEG USB/HDMI capture source running on PictureService's pinned worker task.
class UsbCaptureSource final : public PictureSource {
public:
    /// Shut down USB capture resources when this source is destroyed.
    ~UsbCaptureSource() override;

    /// Blocks on USB/V4L2 frame capture on PictureService's pinned worker task.
    bool runsInTask() const override { return true; }
    /// Live capture source whose picture drops after the `stale` time of silence.
    bool isLive() const MM_NONBLOCKING override { return true; }

    /// Frames a second asked of a capture device, which streams the nearest rate it offers.
    uint8_t fps = 30;
    /// Source bytes at or below this read as black.
    /// @guide A grabber's black is rarely a 0: a dark frame decodes to a 1 or 2, which no screen shows and every LED does. Raise **noiseFloor** to the level its noise reaches.
    uint8_t noiseFloor = 1;

    /// Publish the capture controls.
    void defineControls(ControlList& controls, PictureSourceHost& /*host*/) override {
        controls.addControl("fps", fps, 1, 120);
        controls.addControl("noiseFloor", noiseFloor, 0, 64);
    }
    /// Allocate double buffers and open the USB/HDMI capture device.
    bool open(PictureSourceHost& host) override;
    /// Deinitialize the active capture handle while keeping the USB stack ready for re-open.
    void close(PictureSourceHost& host) override;
    /// Deinitialize the capture handle and shut down the USB capture subsystem when idle or released.
    void releaseResources() override;
    /// Wait up to `waitMs` for a captured MJPEG frame, decode it, and publish.
    void stepTask(PictureSourceHost& host, uint32_t waitMs) override;
    /// Refresh capture FPS/drop status and react to grabber hotplug events.
    void tick1s(PictureSourceHost& host) MM_NONBLOCKING override;

private:
    platform::VideoCaptureHandle capture_{};
    std::atomic<uint8_t> floor_{1};
    uint32_t openedGen_ = 0;
    uint32_t lastDecoded_ = 0;
    uint32_t lastDropped_ = 0;
    uint32_t lastFailed_ = 0;
    char status_[96] = {};
};

static_assert(sizeof(UsbCaptureSource) <= PictureSource::kMaxInlineBytes,
              "UsbCaptureSource exceeds PictureSource::kMaxInlineBytes");

/// Self-registers the USB capture source on PictureService when USB video is available.
inline const bool kUsbCaptureSourceRegistered = PictureService::registerSource(
    "usb capture",
    [](void* storage, MoonModule&) -> PictureSource* { return new (storage) UsbCaptureSource(); },
    []() -> bool { return platform::hasUsbVideo; }, 20);

}  // namespace mm
