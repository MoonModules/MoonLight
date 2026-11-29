#pragma once

#include "core/services/picture/MediaFileList.h"
#include "core/services/picture/PictureSource.h"
#include "core/util/GifDecoder.h"
#include "platform/platform_fs.h"

#include <cstdint>

namespace mm {

/// Recorded picture source decoding animated GIF87a/GIF89a files from flash or /sd in tick20ms().
///
/// Runs inline on the main loop (zero task stack, single canvas buffer) and frees decoder workspace immediately when idle or after showing a single-frame static GIF.
class GifSource final : public PictureSource {
public:
    /// Construct a GifSource bound to `owner` for ScratchBuffer accounting.
    explicit GifSource(MoonModule& owner);
    /// Close any open GIF stream and release decoder workspace.
    ~GifSource() override;

    /// Runs synchronously in tick20ms() rather than on a worker task.
    bool runsInTask() const override { return false; }
    /// Recorded file source rather than a live capture stream.
    bool isLive() const override { return false; }
    /// Sizes the service canvas to the GIF's own logical screen dimensions.
    bool ownsCanvasSize() const override { return true; }

    /// Register file selector, speed, loop, and paused controls.
    void defineControls(ControlList& controls, PictureSourceHost& host) override;
    /// Return whether changing `controlName` requires re-opening the GIF stream.
    bool affectsPrepare(const char* controlName) const override;
    /// Apply live speed, loop, or pause changes on the active stream.
    void onControlChanged(const char* controlName, PictureSourceHost& host) override;
    /// Rescan available GIF files when a `.gif` file changes on disk.
    void onFileChanged(const char* path, PictureSourceHost& host) override;

    /// Open the selected GIF, size the canvas, and decode the first frame.
    bool open(PictureSourceHost& host) override;
    /// Close the active GIF stream and release decoder scratch memory.
    void close(PictureSourceHost& host) override;
    /// Release the active stream, decoder workspace, and scanned file list.
    void releaseResources() override;
    /// Advance animated GIF playback when the next frame delay elapses.
    void tick20ms(PictureSourceHost& host) override;

    /// Return the selected GIF index in the scanned file list.
    uint8_t fileIndex() const { return fileIndex_; }
    /// Return the playback speed percentage (10..400).
    uint16_t speed() const { return speed_; }
    /// Return whether looping is enabled.
    bool loop() const { return loop_; }
    /// Return whether playback is paused.
    bool paused() const { return paused_; }
    /// Return true when the opened GIF holds a single static frame.
    bool isStatic() const { return isStatic_; }
    /// Return the number of discovered `.gif` files.
    uint8_t scannedFileCount() const { return files_.count(); }
    /// Return the scanned file path at `idx`, or nullptr if out of range.
    const char* scannedFile(uint8_t idx) const { return files_.path(idx); }
    /// Return the bytes held by the GIF decoder workspace.
    size_t decoderWorkspaceBytes() const { return decoder_.workspaceBytes(); }

    /// Set the selected file index directly in unit tests.
    void setFileIndexForTest(uint8_t idx) { fileIndex_ = idx; }
    /// Set playback speed percentage directly in unit tests.
    void setSpeedForTest(uint16_t pct) { speed_ = pct; }
    /// Set loop mode directly in unit tests.
    void setLoopForTest(bool on) { loop_ = on; }
    /// Set paused state directly in unit tests.
    void setPausedForTest(bool on) { paused_ = on; }

private:
    static constexpr uint16_t kMaxSide = 512;
    static constexpr uint32_t kDefaultDelayMs = 100;
    static constexpr uint32_t kMinDelayMs = 20;

    static int streamReadCb(void* ctx, uint8_t* dst, size_t maxLen);
    static bool hasGifExtension(const char* path);

    void closeStreamAndDecoder();
    bool openStreamAtStart(const char* path, PictureSourceHost& host);
    void handleEndOfFile(PictureSourceHost& host, uint8_t* canvas, uint32_t now);
    void failDecode(PictureSourceHost& host);
    uint32_t scaledDelayMs(uint32_t rawDelayMs) const;
    void updateStatus(PictureSourceHost& host, const char* verb);

    GifDecoder decoder_;
    platform::FsReadStream stream_{};
    MediaFileList files_;

    uint8_t fileIndex_ = 0;
    uint16_t speed_ = 100;
    bool loop_ = true;
    bool paused_ = false;

    uint32_t nextFrameDueMs_ = 0;
    uint16_t loopsDone_ = 0;
    uint16_t gifW_ = 0;
    uint16_t gifH_ = 0;
    bool streamOpen_ = false;
    bool active_ = false;
    bool isStatic_ = false;
    char status_[96] = {};
};

static_assert(sizeof(GifSource) <= PictureSource::kMaxInlineBytes,
              "GifSource exceeds PictureSource::kMaxInlineBytes");

}  // namespace mm
