#pragma once

#include "core/module/Control.h"
#include "core/module/MoonModule.h"

#include <cstddef>
#include <cstdint>

namespace mm {

/// The narrow bridge a PictureSource uses to allocate buffers, publish frames, and report status on its owning PictureService.
class PictureSourceHost {
public:
    /// Virtual destructor for host interface.
    virtual ~PictureSourceHost() = default;

    /// The owning PictureService module, for ScratchBuffer registration.
    virtual MoonModule& owner() = 0;

    /// Target picture width configured on the service.
    virtual uint16_t targetWidth() const = 0;
    /// Target picture height configured on the service.
    virtual uint16_t targetHeight() const = 0;

    /// Shared live-capture frames-per-second control reference.
    virtual uint8_t& fpsControl() = 0;
    /// Shared live-capture noise-floor control reference.
    virtual uint8_t& noiseFloorControl() = 0;
    /// Shared live-capture stale-timeout control reference in milliseconds.
    virtual uint16_t& staleMsControl() = 0;
    /// Active capture noise-floor threshold snapshot.
    virtual uint8_t captureFloor() const = 0;

    /// Size one buffer (or two when `writerTask` is true) to `w` x `h` RGB888; returns false if out of memory.
    virtual bool prepareBuffers(uint16_t w, uint16_t h, bool writerTask) = 0;
    /// Direct pointer to the front buffer right after a synchronous `prepareBuffers(w, h, false)` call.
    virtual uint8_t* frontBuffer() = 0;
    /// Whether double-buffering succeeded.
    virtual bool twoBuffers() const = 0;
    /// Buffer width allocated by the last `prepareBuffers`.
    virtual uint16_t bufWidth() const = 0;
    /// Buffer height allocated by the last `prepareBuffers`.
    virtual uint16_t bufHeight() const = 0;

    /// Acquire the write buffer (back buffer, or locked single buffer).
    virtual uint8_t* beginWrite() = 0;
    /// Publish the write buffer at `w` x `h` and bump the frame generation.
    virtual void endWrite(uint16_t w, uint16_t h) = 0;
    /// Release the write buffer while leaving the published frame unchanged.
    virtual void abortWrite() = 0;

    /// Record the clock time of the latest live frame arrival (for stale-picture dropping).
    virtual void markFrameArrived() = 0;
    /// Whether the worker task is active.
    virtual bool workerRunning() const = 0;

    /// Surface status text and severity on the owning PictureService card.
    virtual void setSourceStatus(const char* text, MoonModule::Severity sev) = 0;
    /// Clear the status message on the owning PictureService card.
    virtual void clearSourceStatus() = 0;
    /// Schedule a re-prepare of the owning PictureService on the next frame boundary.
    virtual void requestServicePrepare() = 0;
    /// Rebuild the owning PictureService's controls (e.g. after a file list rescan).
    virtual void rebuildServiceControls() = 0;
};

/// Interface implemented by every picture source (test pattern, USB capture, GIF, and local video).
///
/// Each source is constructed in-place inside PictureService's inline storage (`kMaxInlineBytes`), so switching sources or disabling the service releases all transient buffers cleanly.
class PictureSource {
public:
    /// Inline storage ceiling in bytes for any registered PictureSource subclass.
    static constexpr size_t kMaxInlineBytes = 512;

    /// Virtual destructor for in-place source cleanup.
    virtual ~PictureSource() = default;

    /// True when the source blocks on I/O or heavy decode and runs on PictureService's pinned worker task.
    virtual bool runsInTask() const = 0;
    /// True for live push sources (USB capture, network streams) whose picture drops after `staleMs` of silence.
    virtual bool isLive() const = 0;
    /// True when the source sets the picture dimensions from its media (GIF, local video) rather than the service's width/height controls.
    virtual bool ownsCanvasSize() const { return false; }
    /// Stack size in bytes for PictureService's pinned worker task when `runsInTask()` is true.
    virtual uint32_t workerStackBytes() const { return 4096; }

    /// Append source-specific controls to `controls`.
    virtual void defineControls(ControlList& /*controls*/, PictureSourceHost& /*host*/) {}
    /// Whether changing `controlName` requires re-opening the source in `prepare()`.
    virtual bool affectsPrepare(const char* /*controlName*/) const { return true; }
    /// Handle live changes that skip a full re-prepare (e.g. pause/resume).
    virtual void onControlChanged(const char* /*controlName*/, PictureSourceHost& /*host*/) {}
    /// React to a file uploaded, edited, or deleted through the File Manager.
    virtual void onFileChanged(const char* /*path*/, PictureSourceHost& /*host*/) {}

    /// Open the source, size the service's picture buffers, and produce an initial frame when synchronous.
    virtual bool open(PictureSourceHost& host) = 0;
    /// Stop decoding, close any device or file handle, and release transient playback state.
    virtual void close(PictureSourceHost& host) = 0;
    /// Free all dynamic buffers (such as file scan caches) when the service itself is released/disabled.
    virtual void releaseResources() {}

    /// Worker-task body for `runsInTask() == true` sources: await up to `waitMs`, decode into `beginWrite()`, publish.
    virtual void stepTask(PictureSourceHost& /*host*/, uint32_t /*waitMs*/) {}
    /// Periodic 50 Hz tick for `runsInTask() == false` recorded sources (such as GIF) paced by the device clock.
    virtual void tick20ms(PictureSourceHost& /*host*/) {}
    /// Once-a-second housekeeping (capture stats, hotplug detection).
    virtual void tick1s(PictureSourceHost& /*host*/) {}
};

/// One flash-resident entry in the picture source registry.
struct PictureSourceEntry {
    /// Display label shown in PictureService's source selector.
    const char* name;
    /// Return true when this source is supported on the active hardware target.
    bool (*available)();
    /// Construct the source in-place at `storage` bound to `owner`.
    PictureSource* (*construct)(void* storage, MoonModule& owner);
};

}  // namespace mm
