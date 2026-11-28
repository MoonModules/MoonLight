#pragma once

#include "core/services/picture/PictureSource.h"
#include "core/util/GifDecoder.h"
#include "core/util/ScratchBuffer.h"
#include "platform/platform_fs.h"

#include <cstdint>

namespace mm {

/// Recorded picture source decoding animated GIF87a/GIF89a files from flash or /sd in tick20ms().
///
/// Runs without a worker task (zero internal task stack, single canvas buffer) and frees decoder
/// workspace immediately when idle or after showing a single-frame static GIF.
class GifSource final : public PictureSource {
public:
    explicit GifSource(MoonModule& owner);
    ~GifSource() override;

    bool runsInTask() const override { return false; }
    bool isLive() const override { return false; }
    bool ownsCanvasSize() const override { return true; }

    void defineControls(ControlList& controls, PictureSourceHost& host) override;
    bool affectsPrepare(const char* controlName) const override;
    void onControlChanged(const char* controlName, PictureSourceHost& host) override;
    void onFileChanged(const char* path, PictureSourceHost& host) override;

    bool open(PictureSourceHost& host) override;
    void close(PictureSourceHost& host) override;
    void releaseResources() override;
    void tick20ms(PictureSourceHost& host) override;

    /// Direct playback knobs exposed for unit tests alongside control descriptors.
    uint8_t fileIndex() const { return fileIndex_; }
    uint16_t speed() const { return speed_; }
    bool loop() const { return loop_; }
    bool paused() const { return paused_; }
    bool isStatic() const { return isStatic_; }
    uint8_t scannedFileCount() const { return fileCount_; }
    const char* scannedFile(uint8_t idx) const { return idx < fileCount_ ? fileName(idx) : nullptr; }
    size_t decoderWorkspaceBytes() const { return decoder_.workspaceBytes(); }

    void setFileIndexForTest(uint8_t idx) { fileIndex_ = idx; }
    void setSpeedForTest(uint16_t pct) { speed_ = pct; }
    void setLoopForTest(bool on) { loop_ = on; }
    void setPausedForTest(bool on) { paused_ = on; }

private:
    static constexpr uint8_t kMaxFiles = 64;
    static constexpr size_t kPathCap = 128;
    static constexpr uint8_t kMaxScanDepth = 6;
    static constexpr uint16_t kMaxSide = 512;
    static constexpr uint32_t kDefaultDelayMs = 100;
    static constexpr uint32_t kMinDelayMs = 20;

    static int streamReadCb(void* ctx, uint8_t* dst, size_t maxLen);
    static bool hasGifExtension(const char* path);
    static const char* baseName(const char* path);

    const char* fileName(uint8_t i) const;
    void restoreSelection(const char* previous);
    void rescanFiles();
    void scanDir(const char* dir, uint8_t depth);
    void closeStreamAndDecoder();
    bool openStreamAtStart(const char* path, PictureSourceHost& host);
    void handleEndOfFile(PictureSourceHost& host, uint8_t* canvas, uint32_t now);
    void failDecode(PictureSourceHost& host);
    uint32_t scaledDelayMs(uint32_t rawDelayMs) const;
    void updateStatus(PictureSourceHost& host, const char* verb);

    GifDecoder decoder_;
    platform::FsReadStream stream_{};
    ScratchBuffer<char> fileNames_;
    ScratchBuffer<const char*> fileOpts_;

    uint8_t fileIndex_ = 0;
    uint16_t speed_ = 100;
    bool loop_ = true;
    bool paused_ = false;

    uint32_t nextFrameDueMs_ = 0;
    uint16_t loopsDone_ = 0;
    uint16_t gifW_ = 0;
    uint16_t gifH_ = 0;
    uint8_t fileCount_ = 0;
    bool streamOpen_ = false;
    bool active_ = false;
    bool isStatic_ = false;
    bool scanned_ = false;
    bool scanSkipped_ = false;
    char status_[96] = {};
};

static_assert(sizeof(GifSource) <= PictureSource::kMaxInlineBytes,
              "GifSource exceeds PictureSource::kMaxInlineBytes");

}  // namespace mm
