#pragma once

#include "core/module/Demand.h"     // the picture, while a reader shows it
#include "core/module/MoonModule.h"
#include "core/services/picture/PictureSource.h"
#include "core/services/picture/PictureSourceRegistry.h"
#include "core/services/picture/TestPatternSource.h"
#include "core/util/ActiveInstance.h"   // per-channel active-source election
#include "core/util/PictureFrame.h"
#include "core/util/ScratchBuffer.h"
#include "core/util/TryLock.h"          // the swap a reader holds off for its gather
#include "platform/platform_tasks.h"    // WorkerTask

#include <atomic>
#include <cstddef>
#include <cstdint>

namespace mm {

/// A reader's need for a picture channel, as Demand.h describes: PictureService draws or decodes only while a reader demands its channel.
class PictureDemand : public Demand {
public:
    /// The provider's type name, the one readers address.
    static constexpr const char* kProvider = "PictureService";
    /// Channel 1's demand bit (default when a caller omits the channel).
    static constexpr uint8_t kPicture = 1;
    /// Demand bit for 1-based picture channel `channel` (1..8).
    static constexpr uint8_t channelBit(uint8_t channel) {
        const uint8_t idx = (channel >= 1 && channel <= 8) ? static_cast<uint8_t>(channel - 1) : 0;
        return static_cast<uint8_t>(1u << idx);
    }
    /// `owner`'s need for `channel`, off until the owner turns it on.
    explicit PictureDemand(MoonModule& owner, uint8_t channel = 1)
        : Demand(owner, kProvider, channelBit(channel)) {}
    /// Move this demand to a different 1-based channel (1..8).
    void setChannel(uint8_t channel) { setFeature(channelBit(channel)); }
};

/// The picture PictureEffect samples onto the lights, fed by a registered PictureSource on one of up to 8 independent channels.
/// @card PictureService.png
///
/// Up to eight PictureService instances can run side by side on channels 1..8 so multiple layers play independent GIFs, captures, or local videos simultaneously. Each instance draws or decodes only while at least one PictureEffect demands its channel.
class PictureService : public MoonModule, private PictureSourceHost {
public:
    /// Number of independent picture channels (matches Demand's 8-bit feature mask).
    static constexpr uint8_t kMaxChannels = 8;
    /// Maximum number of sources shown in the dropdown.
    static constexpr uint8_t kMaxSources = 8;
    /// Maximum width or height in pixels.
    static constexpr uint16_t kMaxSide = 512;

    /// Registry-aligned source IDs for programmatic setup and tests.
    enum Source : uint8_t {
        kTestPattern = kPictureSourceTestPattern,
        kGif = kPictureSourceGif,
        kUsbCapture = kPictureSourceUsbCapture,
        kVideo = kPictureSourceVideo,
        kSourceCount = kPictureSourceCount,
    };

    /// A service, the source half of the picture pipeline.
    ModuleRole role() const MM_NONBLOCKING override { return ModuleRole::Service; }

    /// Construct a PictureService with default controls and no active source.
    PictureService();
    /// Stop the worker, close the active source, and release picture buffers.
    ~PictureService() override;

    /// Which picture channel (1..8) this service publishes on; PictureEffect picks the matching channel.
    uint8_t channel = 1;
    /// Selected source index in the visible source list (persisted by label).
    uint8_t source = kTestPattern;
    /// Frames a second asked of a capture device.
    uint8_t fps = 30;
    /// Source bytes at or below this read as black on capture sources.
    uint8_t noiseFloor = 1;
    /// Gap tolerated before a live picture is dropped, in milliseconds.
    uint16_t staleMs = 2000;
    /// Picture width in pixels for sources that take an explicit size.
    uint16_t width = 64;
    /// Picture height in pixels for sources that take an explicit size.
    uint16_t height = 48;

    /// Register channel, source, and active-source controls.
    void defineControls() override;
    /// Return whether changing `controlName` requires re-opening the active source.
    bool affectsPrepare(const char* controlName) const override;
    /// Forward live control changes that skip a full re-prepare to the active source.
    void onControlChanged(const char* controlName) override;
    /// Notify the active source when a file is uploaded, edited, or deleted.
    void onFileChanged(const char* path) override;
    /// Open or close the selected source based on enabled state and channel demand.
    void prepare() override;
    /// Schedule a prepare pass when readers begin or stop demanding this channel.
    void onDemandChanged() override;
    /// Claim this channel's active-instance seat on each frame tick.
    void tick() MM_NONBLOCKING override { seat_.claim(channelIndex()); }
    /// Advance non-task recorded sources such as GIF at 50 Hz.
    void tick20ms() MM_NONBLOCKING override;
    /// Drop stale live frames and run once-a-second source housekeeping.
    void tick1s() MM_NONBLOCKING override;
    /// Stop the worker, close the active source, and free all dynamic resources.
    void release() override;

    /// Whether a reader demands this service's channel.
    bool shown() const;
    /// Show the picture on its own in unit tests, bypassing Demand.
    void setShownForTest(bool on) { shownForTest_ = on; }
    /// Return the active constructed PictureSource for unit tests.
    PictureSource* activeSourceForTest() { return activeSource_; }
    /// Select a source by its registry label (e.g. "gif", "test pattern", "usb capture"); returns true if found.
    bool selectSourceByName(const char* name);

    /// Free the picture buffers while idle.
    void freePictures();
    /// Size one picture (or two for a writer task) to `w` x `h`, degrading to one when the second does not fit.
    bool prepareBuffers(uint16_t w, uint16_t h, bool writerTask) override;
    /// Convenience overload using the service's `width` and `height`.
    bool prepareBuffers(bool writerTask) { return prepareBuffers(width, height, writerTask); }
    /// Whether a second picture buffer is held (reads b_, which only changes while the worker is stopped).
    bool twoBuffers() const override { return b_.data() != nullptr; }

    /// The picture a source fills: the back one, or the only one, locked until endWrite.
    uint8_t* beginWrite() override;
    /// Publish what beginWrite handed out at `w` x `h`, clamping to the allocated buffer size.
    void endWrite(uint16_t w, uint16_t h) override;
    /// Publish at the allocated buffer dimensions.
    void endWrite() { endWrite(bufW_, bufH_); }
    /// Give back what beginWrite handed out while leaving the published frame unchanged.
    void abortWrite() override;

    /// Drop a live source's picture past `staleMs` of silence.
    void dropStalePicture() MM_NONBLOCKING;

    /// What a consumer reads with no source on the requested channel.
    static constexpr PictureFrame kNone{};

    /// The active service's picture on 1-based `channel` (default 1) held still for one read.
    class Reader {
    public:
        /// Acquire the read lock for 1-based `ch` if an active service is seated there.
        explicit Reader(uint8_t ch = 1)
            : svc_(ActiveInstance<PictureService, kMaxChannels>::active(slotOf(ch))),
              held_(!svc_ || svc_->lock_.tryAcquire()) {}
        /// Release the read lock held by this Reader.
        ~Reader() { if (svc_ && held_) svc_->lock_.release(); }
        /// Non-copyable: the lock handle is tied to one scope.
        Reader(const Reader&) = delete;
        Reader& operator=(const Reader&) = delete;
        /// True when the read lock was acquired (or no service is active on the channel).
        explicit operator bool() const { return held_; }
        /// Return the locked PictureFrame, or `kNone` when no service is active.
        const PictureFrame& frame() const { return svc_ ? svc_->frame_ : kNone; }
    private:
        PictureService* svc_;
        bool held_;
    };

    /// Philips PM5544 test card helper kept for direct callers.
    static void drawTestPattern(uint8_t* rgb, uint16_t w, uint16_t h) { TestPatternSource::draw(rgb, w, h); }

private:
    static constexpr uint32_t kFrameWaitMs = 50;

    static uint8_t slotOf(uint8_t ch) MM_NONBLOCKING {
        return (ch >= 1 && ch <= kMaxChannels) ? static_cast<uint8_t>(ch - 1) : 0;
    }
    uint8_t channelIndex() const MM_NONBLOCKING { return slotOf(channel); }

    MoonModule& owner() override { return *this; }
    uint16_t targetWidth() const override { return width; }
    uint16_t targetHeight() const override { return height; }
    uint8_t& fpsControl() override { return fps; }
    uint8_t& noiseFloorControl() override { return noiseFloor; }
    uint16_t& staleMsControl() override { return staleMs; }
    uint8_t captureFloor() const override { return floor_; }
    uint8_t* frontBuffer() override { return front_; }
    uint16_t bufWidth() const override { return bufW_; }
    uint16_t bufHeight() const override { return bufH_; }
    void markFrameArrived() override;
    bool workerRunning() const override { return task_.impl != nullptr; }
    void setSourceStatus(const char* text, Severity sev) override { setStatus(text, sev); }
    void clearSourceStatus() override { clearStatus(); }
    void requestServicePrepare() override;
    void rebuildServiceControls() override { rebuildControls(); }

    void buildVisibleSources();
    uint8_t resolvedRegistryId() const;
    void destroyActiveSource();
    void syncSourceSelection();
    void allocateBackBuffer(size_t bytes, bool writerTask);
    void startWorker();
    void stopWorker();
    static void workerTrampoline(void* self);
    void runWorker();

    alignas(8) uint8_t sourceStorage_[PictureSource::kMaxInlineBytes] = {};
    PictureSource* activeSource_ = nullptr;
    uint8_t activeSourceId_ = 0xFF;

    const char* visibleNames_[kMaxSources] = {};
    uint8_t visibleIds_[kMaxSources] = {};
    uint8_t visibleCount_ = 0;

    ScratchBuffer<uint8_t> a_{*this};
    ScratchBuffer<uint8_t> b_{*this};
    uint8_t* front_ = nullptr;
    uint8_t* back_ = nullptr;
    PictureFrame frame_{};
    uint16_t bufW_ = 0;
    uint16_t bufH_ = 0;
    uint8_t floor_ = 0;
    TryLock lock_;
    platform::WorkerTask task_{};
    std::atomic<bool> stop_{false};
    std::atomic<uint32_t> lastFrameMs_{0};
    ActiveInstance<PictureService, kMaxChannels> seat_{*this};
    bool shownForTest_ = false;
    bool shownApplied_ = false;
};

}  // namespace mm
