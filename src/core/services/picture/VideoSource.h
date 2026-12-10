#pragma once

#include "core/services/PictureService.h"
#include "core/services/picture/MediaFileList.h"
#include "core/services/picture/PictureSource.h"
#include "core/util/VideoDemux.h"
#include "platform/platform_fs.h"
#include "platform/platform_video.h"

#include <atomic>
#include <cstdint>
#include <new>

namespace mm {

/// Recorded local video file source decoding on PictureService's pinned worker task.
///
/// Decodes MJPEG (.avi, .mjpeg, .mjpg) via core VideoDemux and the platform JPEG decoder on embedded boards, and uses a long-lived host ffmpeg decoder for arbitrary video containers on computers.
class VideoSource final : public RecordedPictureSource {
public:
    /// Construct a VideoSource bound to `owner` for ScratchBuffer accounting.
    explicit VideoSource(MoonModule& owner);
    /// Close any open video decoder and release scratch memory.
    ~VideoSource() override;

    /// Scales decoded frames to the service's configured width and height controls.
    bool ownsCanvasSize() const override { return false; }

    /// Rescan the files when the list is stale, then publish the playback controls.
    void defineControls(ControlList& controls, PictureSourceHost& host) override {
        if (host.owner().effectivelyEnabled() && !host.workerRunning() && files_.needsScan()) files_.rescan(&hasVideoExtension, knobs_.fileIndex);
        addPlaybackControls(controls);
    }
    /// Return true when changing `controlName` requires re-opening the video file.
    bool affectsPrepare(const char* controlName) const override;
    /// Apply live speed, loop, or pause changes via atomics.
    void onControlChanged(const char* controlName, PictureSourceHost& host) override;
    /// Scan the video files again when a supported media file changes on disk.
    void onFileChanged(const char* path, PictureSourceHost& host) override;

    /// Open the selected video file, allocate double buffers, and prepare playback.
    bool open(PictureSourceHost& host) override;
    /// Stop playback and close the active decoder backend.
    void close(PictureSourceHost& host) override;
    /// Close the active decoder backend and free the scanned file list.
    void releaseResources() override;
    /// Decode and publish the next video frame on the worker task paced by MediaClock.
    void stepTask(PictureSourceHost& host, uint32_t waitMs) override;
    /// Refresh main-thread status text from worker state atomics.
    void tick1s(PictureSourceHost& host) MM_NONBLOCKING override;

    /// Return true when decoding through the external host platform decoder.
    bool usingExternalDecoder() const { return backend_.load(std::memory_order_relaxed) == Backend::External; }

private:
    enum class Backend : uint8_t { None, External, Demux };

    static bool hasVideoExtension(const char* path);

    void closeBackend();
    bool openExternal(const char* path, const char*& outErr);
    bool openDemux(const char* path, VideoDemux::Format fmt, const char*& outErr);
    bool reopenCurrent(const char*& outErr);
    bool decodeOneFrame(PictureSourceHost& host, bool& outEof, const char*& outErr);
    bool decodeDemuxFrame(PictureSourceHost& host, uint8_t* buf, bool& outEof, const char*& outErr);
    void handleEndOfFile(uint64_t posMs, uint32_t now);
    void failWorker(const char* err);
    void publishStatus(PictureSourceHost& host) MM_NONBLOCKING;

    VideoDemux demux_;
    platform::FsReadStream stream_{};
    platform::VideoFileHandle video_{};

    uint64_t clipFrameIdx_ = 0;
    uint32_t frameDelayMs_ = 40;
    uint16_t dstW_ = 0;
    uint16_t dstH_ = 0;
    std::atomic<Backend> backend_{Backend::None};
    bool streamOpen_ = false;
    bool active_ = false;
    bool finished_ = false;
    char status_[80] = {};
};

static_assert(sizeof(VideoSource) <= PictureSource::kMaxInlineBytes,
              "VideoSource exceeds PictureSource::kMaxInlineBytes");

/// Self-registers the local video source on PictureService at static-init.
inline const bool kVideoSourceRegistered = PictureService::registerSource(
    "video",
    [](void* storage, MoonModule& owner) -> PictureSource* { return new (storage) VideoSource(owner); },
    nullptr, 30);

}  // namespace mm
