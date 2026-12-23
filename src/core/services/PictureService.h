#pragma once

#include "core/module/Demand.h"     // the picture, while a reader shows it
#include "core/module/MoonModule.h"
#include "core/services/picture/PictureSource.h"
#include "core/util/PictureFrame.h"
#include "core/util/ScratchBuffer.h"
#include "core/util/TryLock.h"          // the swap a reader holds off for its gather
#include "platform/platform_tasks.h"    // WorkerTask

#include <atomic>
#include <cstddef>
#include <cstdint>

namespace mm {

/// A reader's need for a picture, as Demand.h describes: PictureService draws or decodes only while a reader demands it.
class PictureDemand : public Demand {
public:
    /// Provider type name addressed by picture readers.
    static constexpr const char* kProvider = "PictureService";
    /// Feature bit demanded by readers showing a picture.
    static constexpr uint8_t kPicture = 1;
    /// `owner`'s need for a picture, off until the owner turns it on.
    explicit PictureDemand(MoonModule& owner) : Demand(owner, kProvider, kPicture) {}
};

/// The picture PictureEffect samples onto the lights, fed by a self-registered PictureSource.
/// @card PictureService.png
///
/// Multiple PictureService instances can be added under Services, each with its own name and source, and each PictureEffect picks which Picture service to display.
class PictureService : public MoonModule, private PictureSourceHost {
public:
    /// Maximum number of self-registered sources shown in the dropdown.
    static constexpr uint8_t kMaxSources = 8;
    /// Maximum width or height in pixels.
    static constexpr uint16_t kMaxSide = 512;

    /// Capability predicate returning true when a source can run on this target.
    using SourceAvailable = bool (*)();
    /// Placement-new factory constructing a PictureSource in `storage` bound to `owner`.
    using SourceFactory = PictureSource* (*)(void* storage, MoonModule& owner);
    /// One registered source entry stored in static registry storage.
    struct SourceEntry {
        /// Display label shown in the `source` dropdown and persisted in state.
        const char* label;
        /// Optional availability predicate (always available when null).
        SourceAvailable available;
        /// Factory constructing the source in-place.
        SourceFactory make;
        /// Deterministic sort key, so the default source is the same whatever order translation units initialize in.
        uint8_t order;
    };

    /// Register a picture source under `label`, once per linked source at static-init.
    static bool registerSource(const char* label, SourceFactory make, SourceAvailable available = nullptr, uint8_t order = 100);
    /// Return the total number of registered picture sources.
    static uint8_t registeredSourceCount();
    /// Return the registered source entry at `index`, or nullptr if out of range.
    static const SourceEntry* registeredSource(uint8_t index);

    /// Return the number of live PictureService instances.
    static uint8_t instanceCount() MM_NONBLOCKING;
    /// Return the live PictureService instance at `index`, or nullptr if out of range.
    static PictureService* instanceAt(uint8_t index) MM_NONBLOCKING;
    /// Find a live PictureService by module name, or the first live instance when `target` is null or empty.
    static PictureService* findByName(const char* target) MM_NONBLOCKING;

    /// A service, the source half of the picture pipeline.
    ModuleRole role() const MM_NONBLOCKING override { return ModuleRole::Service; }

    /// Construct a PictureService, register it in the live instance list, and discover visible sources.
    PictureService();
    /// Stop the worker, close the active source, release buffers, and unlink from the live instance list.
    ~PictureService() override;

    /// Where the picture comes from.
    /// @guide The test pattern is a test card in the layout of Philips' PM5544, drawn at any size. With **usb capture**, MJPEG from an HDMI grabber fills the picture; the status names the grabber's mode. **gif** and **video** play a file from the filesystem. On a computer, **video** plays through ffmpeg ([Installing ffmpeg](https://moonmodules.org/MoonLight/reference/watching-the-output.html#installing-ffmpeg)), and a GIF plays either way.
    uint8_t source = 0;
    /// Gap tolerated before the picture is dropped, in milliseconds.
    /// @guide A source that stops leaves its last picture on the lights, which reads as the room lit from a frozen frame. Past **stale** the picture goes, and the lights with it.
    uint16_t staleMs = 2000;
    /// The picture's width in pixels, and the most a capture scales its frames to.
    uint16_t width = 64;
    /// The picture's height in pixels, under the same ceiling as the width.
    uint16_t height = 48;

    /// Return this instance's module name, falling back to "Picture" when unnamed in standalone tests.
    const char* displayName() const MM_NONBLOCKING {
        return (name() && name()[0]) ? name() : "Picture";
    }

    /// Publish the source selector, the active source's own controls, and the canvas size; in the header, so the help reads each source's controls beside it.
    void defineControls() override {
        buildVisibleSources();
        syncSourceSelection();
        controls_.addSelect("source", source, visibleNames_, visibleCount_);
        controls_.setPersistLabel(static_cast<uint8_t>(controls_.count() - 1));
        if (activeSource_) activeSource_->defineControls(controls_, *this);
        controls_.addControl("stale", staleMs, 100, 10000);
        controls_.setUnit(controls_.count() - 1, "ms");
        controls_.setHidden(static_cast<uint8_t>(controls_.count() - 1), !activeSource_ || !activeSource_->isLive());   // a file source plays from storage, so staleness is a live source's
        const bool hideSize = activeSource_ && activeSource_->ownsCanvasSize();
        controls_.addControl("width", width, 1, kMaxSide);
        controls_.setHidden(static_cast<uint8_t>(controls_.count() - 1), hideSize);
        controls_.addControl("height", height, 1, kMaxSide);
        controls_.setHidden(static_cast<uint8_t>(controls_.count() - 1), hideSize);
    }
    /// Return true when changing `controlName` requires re-opening the active source.
    bool affectsPrepare(const char* controlName) const override;
    /// Forward live control changes that skip a full re-prepare to the active source.
    void onControlChanged(const char* controlName) override;
    /// Notify the active source when a file is uploaded, edited, or deleted.
    void onFileChanged(const char* path) override;
    /// Open or close the selected source based on enabled state and reader demand.
    void prepare() override;
    /// Schedule a prepare pass when readers begin or stop demanding pictures.
    void onDemandChanged() override;
    /// Short of memory: close the source and free the pictures at the next prepare, which says why; the prepare after it opens again.
    void onLowMemory() MM_NONBLOCKING override;
    /// Drop stale live frames and run once-a-second source housekeeping.
    void tick1s() MM_NONBLOCKING override;
    /// Stop the worker, close the active source, and free its resources; a worker still in its step after kExitGraceMs keeps them until the next prepare or the destructor.
    void release() override;

    /// True when a reader demands pictures (or test override is active).
    bool shown() const;
    /// Show the picture on its own in unit tests, bypassing Demand.
    void setShownForTest(bool on) { shownForTest_ = on; }
    /// Keep one picture, as a board short of memory for the second does, for a test whose limit on the heap would refuse the GIF's own needs first.
    void setOnePictureForTest(bool on) { onePictureForTest_ = on; }
    /// Return the active constructed PictureSource for unit tests.
    PictureSource* activeSourceForTest() { return activeSource_; }
    /// Whether a writer waits for the frame lock now, for a test that must reach that wait.
    bool waitingForLockForTest() const { return lockWaiting_.load(std::memory_order_relaxed); }
    /// Whether the worker task has left its loop, for a test.
    bool workerExitedForTest() const { return workerExited_.load(std::memory_order_acquire); }
    /// Select a registered source by its label (e.g. "gif", "test pattern", "usb capture", "video"); returns true if found.
    bool selectSourceByName(const char* name);

    /// Free the picture buffers while idle.
    void freePictures();
    /// Size one picture (or two for a writer task) to `w` x `h`, degrading to one when the second does not fit.
    bool prepareBuffers(uint16_t w, uint16_t h, bool writerTask) override;
    /// Convenience overload using the service's `width` and `height`.
    bool prepareBuffers(bool writerTask) { return prepareBuffers(width, height, writerTask); }
    /// True when a second picture buffer is held (reads b_, which only changes while the worker is stopped).
    bool twoBuffers() const MM_NONBLOCKING override { return b_.data() != nullptr; }

    /// Picture buffer a source fills: the back one, or the only one, locked until endWrite.
    uint8_t* beginWrite() override;
    /// Publish what beginWrite handed out at `w` x `h`, clamping to the allocated buffer size.
    void endWrite(uint16_t w, uint16_t h) override;
    /// Publish at the allocated buffer dimensions.
    void endWrite() { endWrite(bufW_, bufH_); }
    /// Give back what beginWrite handed out, under the generation the frame had.
    void abortWrite() override;

    /// Drop a live source's picture past `staleMs` of silence.
    void dropStalePicture() MM_NONBLOCKING;

    /// Empty frame returned when no matching PictureService is active.
    static constexpr PictureFrame kNone{};

    /// Lock-guarded view of a named PictureService's frame (or the first live service when `pictureName` is null/empty).
    class Reader {
    public:
        /// Acquire the read lock for the PictureService named `pictureName` (or the first live instance when null/empty).
        explicit Reader(const char* pictureName = nullptr)
            : svc_(findByName(pictureName)),
              held_(!svc_ || svc_->lock_.tryAcquire()) {}
        /// Release the read lock held by this Reader.
        ~Reader() { if (svc_ && held_) svc_->lock_.release(); }
        /// Non-copyable: the lock handle is tied to one scope.
        Reader(const Reader&) = delete;
        Reader& operator=(const Reader&) = delete;
        /// True when the read lock was acquired (or no matching service exists).
        explicit operator bool() const { return held_; }
        /// Return the locked PictureFrame, or `kNone` when no matching service exists.
        const PictureFrame& frame() const { return svc_ ? svc_->frame_ : kNone; }
        /// Whether a service by that name exists, so a reader with no picture can say which of the two it lacks.
        bool hasService() const { return svc_ != nullptr; }
    private:
        PictureService* svc_;
        bool held_;
    };

private:
    static constexpr uint32_t kFrameWaitMs = 50;
    static constexpr uint32_t kExitGraceMs = 2000;   ///< how long a release waits for the worker's step to end, well inside the watchdog

    MoonModule& owner() override { return *this; }
    uint16_t targetWidth() const override { return width; }
    uint16_t targetHeight() const override { return height; }
    uint8_t* frontBuffer() override { return front_; }
    uint16_t bufWidth() const MM_NONBLOCKING override { return bufW_; }
    uint16_t bufHeight() const MM_NONBLOCKING override { return bufH_; }
    void markFrameArrived() override;
    bool workerRunning() const MM_NONBLOCKING override { return task_.impl != nullptr; }
    void setSourceStatus(const char* text, Severity sev) MM_NONBLOCKING override { setStatus(text, sev); }
    void clearSourceStatus() MM_NONBLOCKING override { clearStatus(); }
    void requestServicePrepare() MM_NONBLOCKING override;
    void rebuildServiceControls() override { rebuildControls(); }

    void linkInstance();
    void unlinkInstance();
    void buildVisibleSources();
    uint8_t resolvedRegistryId() const;
    void destroyActiveSource();
    void syncSourceSelection();
    void allocateBackBuffer(size_t bytes, bool writerTask);
    void dropPictures();
    /// Open the active source, once more with the pictures dropped when it failed while they were held; whether it opened.
    bool openSource();
    /// Close down to the file list and free the pictures, the state with no reader; `trimmed` says the board ran short of memory.
    void parkSource(bool trimmed);
    /// Start the worker task, false when the platform has none to give: the source is closed and the status says so.
    bool startWorker();
    /// Stop the worker, true once its loop is gone; false leaves the source and buffers untouched, for tick1s to retry.
    bool stopWorker();
    /// Stop for the destructor: the worker's exit awaited, since what it reads is freed next.
    void stopWorkerAndWait();
    /// Take the frame lock, sleeping between tries; false when a stop cancels the wait.
    bool waitForLock();
    static void workerTrampoline(void* self);
    void runWorker();

    PictureService* nextInstance_ = nullptr;

    alignas(8) uint8_t sourceStorage_[PictureSource::kMaxInlineBytes] = {};
    PictureSource* activeSource_ = nullptr;
    uint8_t activeSourceId_ = 0xFF;
    uint8_t forcedSourceId_ = 0xFF;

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
    TryLock lock_;
    platform::WorkerTask task_{};
    std::atomic<bool> stop_{false};
    std::atomic<bool> workerExited_{true};   // the worker's last act, so a stop that detached frees a source or buffer only once the worker is gone
    std::atomic<bool> lockWaiting_{false};   // a writer waits for the frame lock, which a test reaches before it stops the worker
    bool stopPending_ = false;
    std::atomic<uint32_t> lastFrameMs_{0};
    bool shownForTest_ = false;
    bool onePictureForTest_ = false;
    bool shownApplied_ = false;
    bool trimAsked_ = false;   ///< the next prepare closes the source, the board being short of memory
    bool parkedShort_ = false; ///< closed for memory until the next change, so a heap still short leaves it closed
};

}  // namespace mm
