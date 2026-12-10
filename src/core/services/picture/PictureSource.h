#pragma once

#include "core/module/Control.h"
#include "core/module/MoonModule.h"

#include <cstddef>
#include <cstdint>

namespace mm {

/// Narrow bridge a PictureSource uses to allocate buffers, publish frames, and report status on its owning service.
class PictureSourceHost {
public:
    /// Virtual destructor for host interface.
    virtual ~PictureSourceHost() = default;

    /// Owning service module, for ScratchBuffer registration.
    virtual MoonModule& owner() = 0;

    /// Target picture width configured on the service.
    virtual uint16_t targetWidth() const = 0;
    /// Target picture height configured on the service.
    virtual uint16_t targetHeight() const = 0;


    /// Size one buffer (or two when `writerTask` is true) to `w` x `h` RGB888; returns false on allocation failure.
    virtual bool prepareBuffers(uint16_t w, uint16_t h, bool writerTask) = 0;
    /// Direct pointer to the front buffer right after a synchronous `prepareBuffers(w, h, false)` call.
    virtual uint8_t* frontBuffer() = 0;
    /// True when double-buffering succeeded.
    virtual bool twoBuffers() const MM_NONBLOCKING = 0;
    /// Buffer width allocated by the last `prepareBuffers`.
    virtual uint16_t bufWidth() const MM_NONBLOCKING = 0;
    /// Buffer height allocated by the last `prepareBuffers`.
    virtual uint16_t bufHeight() const MM_NONBLOCKING = 0;

    /// Acquire the write buffer (back buffer, or locked single buffer).
    virtual uint8_t* beginWrite() = 0;
    /// Publish the write buffer at `w` x `h` and bump the frame generation.
    virtual void endWrite(uint16_t w, uint16_t h) = 0;
    /// Release the write buffer under the generation the frame had. With two pictures the published one is untouched; with one, the pixels already written stay in it until the next publish.
    virtual void abortWrite() = 0;

    /// Record the clock time of the latest live frame arrival for stale-picture dropping.
    virtual void markFrameArrived() = 0;
    /// True while the worker task is active.
    virtual bool workerRunning() const MM_NONBLOCKING = 0;

    /// Surface status text and severity on the owning service card.
    virtual void setSourceStatus(const char* text, MoonModule::Severity sev) MM_NONBLOCKING = 0;
    /// Clear the status message on the owning service card.
    virtual void clearSourceStatus() MM_NONBLOCKING = 0;
    /// Schedule a re-prepare of the owning service on the next frame boundary.
    virtual void requestServicePrepare() MM_NONBLOCKING = 0;
    /// Rebuild the owning service's controls (e.g. after a file list rescan).
    virtual void rebuildServiceControls() = 0;
};

/// Interface implemented by every self-registered picture source.
///
/// Each source is constructed in-place inside the service's inline storage (`kMaxInlineBytes`), so switching sources or disabling the service releases all transient buffers cleanly.
class PictureSource {
public:
    /// Inline storage ceiling in bytes for any registered PictureSource subclass: the video source, its file list's kept path included, takes 600 on a 64-bit host.
    static constexpr size_t kMaxInlineBytes = 640;

    /// Virtual destructor for in-place source cleanup.
    virtual ~PictureSource() = default;

    /// True when the source blocks on I/O or decode and runs on the pinned worker task.
    virtual bool runsInTask() const = 0;
    /// True for live push sources (USB capture, network streams) whose picture drops after the `stale` time of silence.
    virtual bool isLive() const MM_NONBLOCKING = 0;
    /// True when the source sets picture dimensions from its media rather than the service's width and height controls.
    virtual bool ownsCanvasSize() const { return false; }
    /// Stack size in bytes for the pinned worker task when `runsInTask()` is true.
    virtual uint32_t workerStackBytes() const { return 4096; }

    /// Append source-specific controls to `controls`.
    virtual void defineControls(ControlList& /*controls*/, PictureSourceHost& /*host*/) {}
    /// True when changing `controlName` requires re-opening the source in `prepare()`.
    virtual bool affectsPrepare(const char* /*controlName*/) const { return true; }
    /// Handle live control changes that skip a full re-prepare (e.g. pause/resume).
    virtual void onControlChanged(const char* /*controlName*/, PictureSourceHost& /*host*/) {}
    /// React to a file uploaded, edited, or deleted through the File Manager.
    virtual void onFileChanged(const char* /*path*/, PictureSourceHost& /*host*/) {}

    /// Open the source, size the service's picture buffers, and produce an initial frame when synchronous.
    virtual bool open(PictureSourceHost& host) = 0;
    /// Stop decoding, close any device or file handle, and release transient playback state.
    virtual void close(PictureSourceHost& host) = 0;
    /// Free all dynamic resources and shut down hardware when idle, switching away, or released.
    virtual void releaseResources() {}

    /// Worker-task body for `runsInTask() == true` sources: await up to `waitMs`, decode into `beginWrite()`, publish.
    virtual void stepTask(PictureSourceHost& /*host*/, uint32_t /*waitMs*/) {}
    /// Once-a-second housekeeping on the main thread (status updates, hotplug detection).
    virtual void tick1s(PictureSourceHost& /*host*/) MM_NONBLOCKING {}
};

}  // namespace mm
