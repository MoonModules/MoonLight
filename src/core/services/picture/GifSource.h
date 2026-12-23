#pragma once

#include "core/services/PictureService.h"
#include "core/services/picture/MediaFileList.h"
#include "core/services/picture/PictureSource.h"
#include "core/util/GifDecoder.h"
#include "core/util/ScratchBuffer.h"
#include "platform/platform_fs.h"

#include <atomic>
#include <cstdint>
#include <new>

namespace mm {

/// Recorded picture source decoding animated GIF87a/GIF89a files on PictureService's worker task.
///
/// Decodes off the render loop into a persistent compositing canvas paced by MediaClock, and releases decoder workspace when idle or after showing a single-frame static GIF.
class GifSource final : public RecordedPictureSource {
public:
    /// Construct a GifSource bound to `owner` for ScratchBuffer accounting.
    explicit GifSource(MoonModule& owner);
    /// Close any open GIF stream and release decoder workspace.
    ~GifSource() override;

    /// Sizes the service canvas to the GIF's own logical screen dimensions.
    bool ownsCanvasSize() const override { return true; }

    /// Rescan the files when the list is stale, then publish the playback controls.
    void defineControls(ControlList& controls, PictureSourceHost& host) override {
        if (host.owner().effectivelyEnabled() && !host.workerRunning() && files_.needsScan()) files_.rescan(&hasGifExtension, knobs_.fileIndex);
        addPlaybackControls(controls);
    }
    /// Return true when changing `controlName` requires re-opening the GIF stream.
    bool affectsPrepare(const char* controlName) const override;
    /// Apply live speed, loop, or pause changes via atomics.
    void onControlChanged(const char* controlName, PictureSourceHost& host) override;
    /// Scan the GIF files again when a `.gif` file changes on disk.
    void onFileChanged(const char* path, PictureSourceHost& host) override;

    /// Open the selected GIF, size buffers, and publish the first frame.
    bool open(PictureSourceHost& host) override;
    /// Close the active GIF stream and release decoder scratch memory.
    void close(PictureSourceHost& host) override;
    /// Release the active stream, decoder workspace, and scanned file list.
    void releaseResources() override;
    /// Advance animated GIF playback on the worker task using MediaClock arithmetic.
    void stepTask(PictureSourceHost& host, uint32_t waitMs) override;
    /// Refresh main-thread status text from worker state atomics.
    void tick1s(PictureSourceHost& host) MM_NONBLOCKING override;

    /// Return true when playback settled on a single static frame or finished non-looping.
    bool isStatic() const { return isStatic_.load(std::memory_order_acquire); }
    /// Return the bytes held by the GIF decoder workspace.
    size_t decoderWorkspaceBytes() const { return workspaceBytes_.load(std::memory_order_acquire); }

private:
    static constexpr uint16_t kMaxSide = 512;
    static constexpr uint32_t kDefaultDelayMs = 100;
    static constexpr uint32_t kMinDelayMs = 20;

    static bool hasGifExtension(const char* path);
    static uint32_t clampedDelayMs(uint32_t rawDelayMs);

    void closeStreamAndDecoder();
    /// Close the file stream alone, the decoder keeping its workspace.
    void closeStream();
    bool openStreamAtStart(const char* path, const char*& outErr);
    /// Size the canvas and the pictures to the open GIF, leaving the heap reserve; false, closed and the status set, when memory refuses.
    bool sizeCanvas(PictureSourceHost& host);
    void publishCanvas(PictureSourceHost& host, uint16_t w, uint16_t h);
    void handleEndOfFile(PictureSourceHost& host, uint64_t posMs, uint32_t now);
    void failWorker(const char* err);
    void publishStatus(PictureSourceHost& host) MM_NONBLOCKING;

    GifDecoder decoder_;
    ScratchBuffer<uint8_t> canvas_;
    platform::FsReadStream stream_{};

    std::atomic<bool> isStatic_{false};
    std::atomic<size_t> workspaceBytes_{0};
    uint64_t nextFrameMediaMs_ = 0;
    uint16_t gifW_ = 0;
    uint16_t gifH_ = 0;
    bool streamOpen_ = false;
    bool active_ = false;
    bool finished_ = false;
    char status_[80] = {};
};

static_assert(sizeof(GifSource) <= PictureSource::kMaxInlineBytes,
              "GifSource exceeds PictureSource::kMaxInlineBytes");

/// Self-registers the animated GIF source on PictureService at static-init.
inline const bool kGifSourceRegistered = PictureService::registerSource(
    "gif",
    [](void* storage, MoonModule& owner) -> PictureSource* { return new (storage) GifSource(owner); },
    nullptr, 10);

}  // namespace mm
