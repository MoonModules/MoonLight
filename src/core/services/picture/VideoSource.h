#pragma once

#include "core/services/picture/MediaFileList.h"
#include "core/services/picture/PictureSource.h"
#include "core/util/VideoDemux.h"
#include "platform/platform_fs.h"
#include "platform/platform_video.h"

#include <atomic>
#include <cstdint>

namespace mm {

/// Recorded local video file source decoding on PictureService's pinned worker task.
///
/// Decodes .mp4/.m4v/.webm/.mkv/.mov/.avi/.mjpeg/.mjpg via the host platform decoder when available, and falls back to the in-core VideoDemux and platform JPEG decoder for .ppm, .mjpeg/.mjpg, .avi (MJPEG), and faststart MJPEG .mp4 on ESP32 targets.
class VideoSource final : public PictureSource {
public:
    /// Construct a VideoSource bound to `owner` for ScratchBuffer accounting.
    explicit VideoSource(MoonModule& owner);
    /// Close any open video decoder and release scratch memory.
    ~VideoSource() override;

    /// Decodes frames on PictureService's pinned worker task.
    bool runsInTask() const override { return true; }
    /// Recorded file source rather than a live capture stream.
    bool isLive() const override { return false; }
    /// Scales decoded frames to the service's configured width and height controls.
    bool ownsCanvasSize() const override { return false; }
    /// Worker stack size in bytes for container demux and JPEG frame decoding.
    uint32_t workerStackBytes() const override { return 6144; }

    /// Register file selector, speed, loop, and paused controls.
    void defineControls(ControlList& controls, PictureSourceHost& host) override;
    /// Return whether changing `controlName` requires re-opening the video file.
    bool affectsPrepare(const char* controlName) const override;
    /// Apply live speed, loop, or pause changes via atomics.
    void onControlChanged(const char* controlName, PictureSourceHost& host) override;
    /// Rescan available video files when a supported media file changes on disk.
    void onFileChanged(const char* path, PictureSourceHost& host) override;

    /// Open the selected video file, allocate double buffers, and prepare playback.
    bool open(PictureSourceHost& host) override;
    /// Stop playback and close the active decoder backend.
    void close(PictureSourceHost& host) override;
    /// Close the active decoder backend and free the scanned file list.
    void releaseResources() override;
    /// Decode and publish the next video frame on the worker task.
    void stepTask(PictureSourceHost& host, uint32_t waitMs) override;

    /// Return the selected video index in the scanned file list.
    uint8_t fileIndex() const { return fileIndex_; }
    /// Return the playback speed percentage (10..400).
    uint16_t speed() const { return speed_; }
    /// Return whether looping is enabled.
    bool loop() const { return loop_; }
    /// Return whether playback is paused.
    bool paused() const { return paused_; }
    /// Return the number of discovered video files.
    uint8_t scannedFileCount() const { return files_.count(); }
    /// Return the scanned file path at `idx`, or nullptr if out of range.
    const char* scannedFile(uint8_t idx) const { return files_.path(idx); }
    /// Return the total number of frames decoded since open().
    uint32_t framesDecoded() const { return framesDecoded_.load(std::memory_order_relaxed); }
    /// Return true when decoding through the external host platform decoder.
    bool usingExternalDecoder() const { return backend_.load(std::memory_order_relaxed) == Backend::External; }

    /// Set the selected file index directly in unit tests.
    void setFileIndexForTest(uint8_t idx) { fileIndex_ = idx; }
    /// Set playback speed percentage directly in unit tests.
    void setSpeedForTest(uint16_t pct);
    /// Set loop mode directly in unit tests.
    void setLoopForTest(bool on);
    /// Set paused state directly in unit tests.
    void setPausedForTest(bool on);

private:
    enum class Backend : uint8_t { None, External, Demux };

    static constexpr uint32_t kMinDelayMs = 10;

    static int streamReadCb(void* ctx, uint8_t* dst, size_t maxLen);
    static bool hasVideoExtension(const char* path);

    void closeBackend();
    bool openExternal(const char* path, PictureSourceHost& host);
    bool openDemux(const char* path, VideoDemux::Format fmt, PictureSourceHost& host);
    bool reopenCurrent(PictureSourceHost& host);
    bool decodeOneFrame(PictureSourceHost& host, uint32_t& outDelayMs, bool& outEof);
    bool decodeDemuxFrame(PictureSourceHost& host, uint8_t* buf, uint32_t& outDelayMs, bool& outEof);
    void handleEndOfFile(PictureSourceHost& host);
    uint32_t scaledDelayMs(uint32_t rawDelayMs) const;
    void setStatusFormatted(PictureSourceHost& host, const char* verb, MoonModule::Severity sev);

    VideoDemux demux_;
    MediaFileList files_;
    platform::FsReadStream stream_{};
    platform::VideoFileHandle video_{};

    uint8_t fileIndex_ = 0;
    uint16_t speed_ = 100;
    bool loop_ = true;
    bool paused_ = false;

    std::atomic<uint16_t> speedAtom_{100};
    std::atomic<bool> loopAtom_{true};
    std::atomic<bool> pausedAtom_{false};
    std::atomic<uint32_t> framesDecoded_{0};

    uint32_t nextFrameDueMs_ = 0;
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

}  // namespace mm
