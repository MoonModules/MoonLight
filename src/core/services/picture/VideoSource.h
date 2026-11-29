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
/// Supports .mp4/.m4v/.webm/.mkv/.mov/.avi/.mjpeg/.mjpg via the host platform decoder when available,
/// and falls back to the zero-dependency in-core VideoDemux + platform JPEG decoder for .ppm,
/// .mjpeg/.mjpg, .avi (MJPEG), and faststart MJPEG .mp4 on ESP32-S3/ESP32-P4/ESP32.
class VideoSource final : public PictureSource {
public:
    explicit VideoSource(MoonModule& owner);
    ~VideoSource() override;

    bool runsInTask() const override { return true; }
    bool isLive() const override { return false; }
    bool ownsCanvasSize() const override { return false; }
    uint32_t workerStackBytes() const override { return 6144; }

    void defineControls(ControlList& controls, PictureSourceHost& host) override;
    bool affectsPrepare(const char* controlName) const override;
    void onControlChanged(const char* controlName, PictureSourceHost& host) override;
    void onFileChanged(const char* path, PictureSourceHost& host) override;

    bool open(PictureSourceHost& host) override;
    void close(PictureSourceHost& host) override;
    void releaseResources() override;
    void stepTask(PictureSourceHost& host, uint32_t waitMs) override;

    /// Direct playback inspection/knobs for unit tests alongside control descriptors.
    uint8_t fileIndex() const { return fileIndex_; }
    uint16_t speed() const { return speed_; }
    bool loop() const { return loop_; }
    bool paused() const { return paused_; }
    uint8_t scannedFileCount() const { return files_.count(); }
    const char* scannedFile(uint8_t idx) const { return files_.path(idx); }
    uint32_t framesDecoded() const { return framesDecoded_.load(std::memory_order_relaxed); }
    bool usingExternalDecoder() const { return backend_.load(std::memory_order_relaxed) == Backend::External; }

    void setFileIndexForTest(uint8_t idx) { fileIndex_ = idx; }
    void setSpeedForTest(uint16_t pct);
    void setLoopForTest(bool on);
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
