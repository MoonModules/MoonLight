#pragma once

#include "core/util/ThreadSlot.h"            // the per-thread table the sinks live in
#include "light/powerfunctions/draw.h"       // draw::Canvas, the picture the draw builtins render into
#include "light/powerfunctions/particles.h"  // particles::Pool, the pool the particle builtins drive

#include <atomic>
#include <cstdint>

namespace mm::moonlive {

/// Stream one light per call to save the 48 KB needed to stage a 16k fixture on the classic ESP32.
using AddLightFn = void (*)(void* ctx, uint16_t x, uint16_t y, uint16_t z);
/// Where beginPanel(cols, rows) declares the physical panel a scripted layout emits next.
using BeginPanelFn = void (*)(void* ctx, uint16_t cols, uint16_t rows);
/// Where nextPanel() closes the physical panel emitted so far.
using NextPanelFn = void (*)(void* ctx);

/// The addLight sink for one thread, installed by the binding around each run and keyed on the task handle, since `thread_local` dies on an ESP32 task lacking TLS. `gapFn` takes addGap, `panelFn` nextPanel() and `beginFn` beginPanel().
struct AddLightSink {
    /// Emit a light at its logical coordinates.
    AddLightFn fn = nullptr;
    /// Opaque state shared by the layout callbacks.
    void* ctx = nullptr;
    /// Reserve an unlit wire slot.
    AddLightFn gapFn = nullptr;
    /// Close the current physical panel.
    NextPanelFn panelFn = nullptr;
    /// Declare the dimensions of the next physical panel.
    BeginPanelFn beginFn = nullptr;
};

/// Where fade(amt) sends its request, forwarded to the layer, which applies one amount per frame, so the longest trail wins.
using FadeFn = void (*)(void* ctx, uint8_t amt);
struct FadeSink { FadeFn fn = nullptr; void* ctx = nullptr; };

/// Where setXYZ sends the coordinate a modifier folded.
using CoordFn = void (*)(void* ctx, uint32_t x, uint32_t y, uint32_t z);
struct CoordSink { CoordFn fn = nullptr; void* ctx = nullptr; };

/// Where setPalEntry writes, carrying an index rather than a light.
using PalFn = void (*)(void* ctx, uint8_t index, uint8_t r, uint8_t g, uint8_t b);
struct PalSink { PalFn fn = nullptr; void* ctx = nullptr; };

/// The five fixture roles, in the order FixtureChannels declares them.
enum class MotionAxis : uint8_t { Pan = 0, Tilt = 1, Zoom = 2, Rotate = 3, Gobo = 4 };
/// Where the motion setters send their writes, a sink rather than an inline store, since the channel map is invisible to the engine.
using MotionFn = void (*)(void* ctx, MotionAxis axis, uint32_t index, uint8_t value);
struct MotionSink { MotionFn fn = nullptr; void* ctx = nullptr; };

/// Where trail(1) sends its request for a plane.
using TrailSizeFn = bool (*)(void* ctx, bool want);
/// Where trail(1) sends its request for a plane.
struct TrailSizeSink { TrailSizeFn fn = nullptr; void* ctx = nullptr; };

/// Where pool(n) sends its sizing request; sizing and the per-frame handle are two sinks, since sizing allocates and the handle must not.
using PoolSizeFn = uint16_t (*)(void* ctx, uint16_t count);
/// Where pool(n) sends its sizing request.
struct PoolSizeSink { PoolSizeFn fn = nullptr; void* ctx = nullptr; };
/// Where the per-frame particle builtins find the pool.
struct PoolSink { particles::Pool* pool = nullptr; uint32_t scale = particles::FrameTime::kOne; };

/// The trail plane a script advects and decays, and the frame's delta; a data handle rather than a function sink, since the binding owns the planes and the ping-pong.
struct FlowSink {
    uint16_t* a = nullptr;          ///< one of the two planes, three uint16 per light
    uint16_t* b = nullptr;          ///< the other; which one holds the trail is `front`
    bool* front = nullptr;          ///< true: `a` holds the trail; false: `b` does; points at the binding's own flag, since a copy would hold only for an even number of swaps
    const uint32_t* frame = nullptr;   ///< the binding's frame counter, for fieldRate
    lengthType w = 0, h = 0, d = 0;    ///< the plane's extent
    uint32_t dtMs = 0;                 ///< milliseconds this frame covered
    /// The plane holding the trail.
    uint16_t* live() const { return !front ? nullptr : (*front ? a : b); }
    /// The plane the next advect writes into.
    uint16_t* spare() const { return !front ? nullptr : (*front ? b : a); }
};

namespace detail {
/// Every sink one run installs, in the slot its thread claims (ThreadSlot.h).
struct SinkSlot { std::atomic<uintptr_t> owner{0}; AddLightSink sink; draw::Canvas canvas;
                  FadeSink fade;             ///< where fade sends its request
                  MotionSink motion;         ///< where the motion setters send their writes
                  CoordSink coord;           ///< where setXYZ sends a folded coordinate
                  PalSink pal;               ///< where setPalEntry writes
                  PoolSizeSink poolSize;     ///< where pool(n) sends its sizing request
                  PoolSink pool;             ///< the live particle pool
                  FlowSink flow;             ///< the trail planes this run may advect
                  TrailSizeSink trailSize;   ///< where trail(1) asks for a plane
                };
/// A slot for each thread that may render layers at once, and one for a script compiled or tested off the render path; constinit rather than function-local statics, whose thread-safe guard is a lock.
inline constinit SinkSlot gSinkSlots[platform::renderThreads + 1]{};
/// Permanently empty, so a third concurrent runner's addLight calls no-op; a sink is installed only into an owned slot, since a shared one would let two overflow threads alias each other.
inline const AddLightSink& sinkOverflow() { static const AddLightSink s; return s; }
/// The canvas twin of sinkOverflow, whose data stays null.
inline const draw::Canvas& canvasOverflow() { static const draw::Canvas c{}; return c; }

/// The slot this thread owns, taking a free one when `claim` is set.
inline SinkSlot* ownedSlot(bool claim) MM_NONBLOCKING { return ownedThreadSlot(gSinkSlots, claim); }
/// Release the slot once every sink it carries is detached; the halves detach independently, so an early release hands a live context to the next claimer.
inline void releaseIfEmpty(SinkSlot* s) MM_NONBLOCKING {
    // Every sink the slot carries, since one unnamed here lets a claimer reach an ended run.
    if (s && !s->sink.fn && !s->sink.ctx && !s->canvas.data && !s->fade.fn &&
        !s->motion.fn && !s->coord.fn && !s->pal.fn && !s->poolSize.fn && !s->pool.pool &&
        !s->flow.a && !s->trailSize.fn)
        releaseThreadSlot(s);
}
}  // namespace detail

/// The addLight sink for this thread, or an empty one; a read leaves the table alone, since a slot claimed here would stay claimed for the thread's life.
inline const AddLightSink& addLightSink() {
    detail::SinkSlot* s = detail::ownedSlot(false);
    return s ? s->sink : detail::sinkOverflow();
}

/// The fade sink for this thread, or an empty one; reading claims no slot.
inline const FadeSink& fadeSink() MM_NONBLOCKING {
    detail::SinkSlot* s = detail::ownedSlot(false);
    static constexpr FadeSink none{};
    return s ? s->fade : none;
}

/// Point fade() at the layer for one run, nullptr to detach; installed with the draw canvas, so fade from a layout or a modifier reaches no sink.
inline void setFadeSink(FadeFn fn, void* ctx) MM_NONBLOCKING {
    detail::SinkSlot* s = detail::ownedSlot(fn != nullptr);
    if (!s) return;
    s->fade = {fn, ctx};
    if (!fn) detail::releaseIfEmpty(s);
}

/// The coordinate sink for this thread, or an empty one; reading claims no slot.
inline const CoordSink& coordSink() MM_NONBLOCKING {
    detail::SinkSlot* s = detail::ownedSlot(false);
    static constexpr CoordSink none{};
    return s ? s->coord : none;
}

/// Point setXYZ at the modifier for one run; nullptr to detach.
inline void setCoordSink(CoordFn fn, void* ctx) MM_NONBLOCKING {
    detail::SinkSlot* s = detail::ownedSlot(fn != nullptr);
    if (!s) return;
    s->coord = {fn, ctx};
    if (!fn) detail::releaseIfEmpty(s);
}

/// The palette sink for this thread, or an empty one; reading claims no slot.
inline const PalSink& palSink() MM_NONBLOCKING {
    detail::SinkSlot* s = detail::ownedSlot(false);
    static constexpr PalSink none{};
    return s ? s->pal : none;
}

/// Point setPalEntry at the palette binding for one run, nullptr to detach; installed around a single tick, so a script only writes the palette it was invoked to fill.
inline void setPalSink(PalFn fn, void* ctx) MM_NONBLOCKING {
    detail::SinkSlot* s = detail::ownedSlot(fn != nullptr);
    if (!s) return;
    s->pal = {fn, ctx};
    if (!fn) detail::releaseIfEmpty(s);
}

/// The motion sink for this thread, or an empty one; reading claims no slot.
inline const MotionSink& motionSink() MM_NONBLOCKING {
    detail::SinkSlot* s = detail::ownedSlot(false);
    static constexpr MotionSink none{};
    return s ? s->motion : none;
}

/// Point setPan and setTilt at the effect for one run, nullptr to detach; installed with the draw canvas, so setPan from a layout reaches no sink.
inline void setMotionSink(MotionFn fn, void* ctx) MM_NONBLOCKING {
    detail::SinkSlot* s = detail::ownedSlot(fn != nullptr);
    if (!s) return;
    s->motion = {fn, ctx};
    if (!fn) detail::releaseIfEmpty(s);
}

/// The pool sizing sink for this thread, or an empty one; reading claims no slot.
inline const PoolSizeSink& poolSizeSink() MM_NONBLOCKING {
    detail::SinkSlot* s = detail::ownedSlot(false);
    static constexpr PoolSizeSink none{};
    return s ? s->poolSize : none;
}

/// Point pool(n) at the binding that owns the buffers for one defineControls run, nullptr to detach; installed with the control sink, as sizing and declaring are one moment.
inline void setPoolSizeSink(PoolSizeFn fn, void* ctx) {
    detail::SinkSlot* s = detail::ownedSlot(fn != nullptr);
    if (!s) return;
    s->poolSize = {fn, ctx};
    if (!fn) detail::releaseIfEmpty(s);
}

/// The live pool for this thread, or an empty handle; reading claims no slot.
inline const PoolSink& poolSink() MM_NONBLOCKING {
    detail::SinkSlot* s = detail::ownedSlot(false);
    static constexpr PoolSink none{};
    return s ? s->pool : none;
}

/// Point the per-frame particle builtins at the pool for one run, nullptr to detach; installed with the draw canvas, so step() from a layout reaches no pool.
inline void setPoolSink(particles::Pool* pool, uint32_t scale) MM_NONBLOCKING {
    detail::SinkSlot* s = detail::ownedSlot(pool != nullptr);
    if (!s) return;
    s->pool = {pool, scale};
    if (!pool) detail::releaseIfEmpty(s);
}

/// Where trail() asks for its plane, during defineControls only.
inline const TrailSizeSink& trailSizeSink() MM_NONBLOCKING {
    detail::SinkSlot* s = detail::ownedSlot(false);
    static constexpr TrailSizeSink none{};
    return s ? s->trailSize : none;
}

/// Install the trail sizer for one defineControls() run; nullptr to detach.
inline void setTrailSizeSink(TrailSizeFn fn, void* ctx) MM_NONBLOCKING {
    detail::SinkSlot* s = detail::ownedSlot(fn != nullptr);
    if (!s) return;
    s->trailSize = {fn, ctx};
    if (!fn) detail::releaseIfEmpty(s);
}

/// The trail plane this run may advect and decay, or an empty handle.
inline FlowSink& flowSink() MM_NONBLOCKING {
    detail::SinkSlot* s = detail::ownedSlot(false);
    static constinit FlowSink none{};
    return s ? s->flow : none;
}

/// Hand the flow builtins their planes for one run, where a null plane detaches; the binding reads the flag afterwards to learn which plane holds the trail.
inline void setFlowSink(const FlowSink& f) MM_NONBLOCKING {
    detail::SinkSlot* s = detail::ownedSlot(f.a != nullptr);
    if (!s) return;
    s->flow = f;
    if (!f.a) detail::releaseIfEmpty(s);
}

/// Point addLight, addGap, and nextPanel at a consumer for one run, nullptr to detach; detaching releases the slot unless another half is live, so passing tasks do not exhaust it.
inline void setAddLightSink(AddLightFn fn, void* ctx, AddLightFn gapFn = nullptr, NextPanelFn panelFn = nullptr, BeginPanelFn beginFn = nullptr) {
    if (!fn && !ctx) {
        // Clear first, release last, so the slot looks free only once it holds no sink.
        detail::SinkSlot* s = detail::ownedSlot(false);
        if (s) { s->sink = {}; detail::releaseIfEmpty(s); }
        return;   // unowned: the overflow holds no sink to clear
    }
    // Only into an owned slot, since the shared overflow would alias two threads' contexts.
    detail::SinkSlot* s = detail::ownedSlot(true);
    if (s) s->sink = {fn, ctx, gapFn, panelFn, beginFn};
}

/// The canvas the draw builtins render into, valid for one run, or an empty one; it sits in the addLight sink's per-thread slot, since `thread_local` is unusable on the ESP32.
inline const draw::Canvas& drawCanvas() {
    detail::SinkSlot* s = detail::ownedSlot(false);   // a read leaves the table alone
    return s ? s->canvas : detail::canvasOverflow();
}
/// Point the draw builtins at a canvas for one run; an empty one detaches.
inline void setDrawCanvas(const draw::Canvas& cv) MM_NONBLOCKING {
    if (!cv.data) {
        // Clear first, release last, the order the sink detach keeps.
        detail::SinkSlot* s = detail::ownedSlot(false);
        if (s) { s->canvas = {}; detail::releaseIfEmpty(s); }
        return;
    }
    detail::SinkSlot* s = detail::ownedSlot(true);
    if (s) s->canvas = cv;
}

}  // namespace mm::moonlive
