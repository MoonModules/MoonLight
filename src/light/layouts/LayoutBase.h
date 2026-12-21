#pragma once

/// One include writes a layout: the base plus the maths a coordinate placement reaches for.

#include "core/module/MoonModule.h"
#include "light/layouts/LayoutTransform.h"  // LayoutBox, BoxTransform, kRotateOptions, kMirrorOptions
#include "light/util/light_types.h"         // lengthType, nrOfLightsType, Coord3D
#include "core/util/math8.h"                // sin8/cos8/atan2_8, integer trig for circular layouts

#include <cmath>              // sinf/cosf/fmodf, float trig where a layout needs it
#include <cstdint>          // fixed-width ints
#include <cstring>          // strcmp, for the placement control names
#include <limits>          // std::numeric_limits, the lightCount clamp GridLayout uses
#include <numbers>       // std::numbers::pi_v, portable pi for ring layouts

namespace mm {

/// The per-light function a `CoordSink` carries, taking a physical index and a position.
using CoordCallback = void(*)(void* ctx, nrOfLightsType idx, lengthType x, lengthType y, lengthType z);
/// The panel-boundary marker a `CoordSink` carries, fired when the lights since the previous marker form one physical panel.
using PanelCallback = void(*)(void* ctx);
/// The panel-start marker a `CoordSink` carries, fired before a panel whose `cols` x `rows` slots follow in row-major wiring order.
using BeginPanelCallback = void(*)(void* ctx, uint16_t cols, uint16_t rows);

/// The sink a layout emits its positions into, with one named method per kind of light in the builder and visitor shape, avoiding a boolean parameter.
struct CoordSink {
    /// The light handler, which every layout reaches.
    CoordCallback cb;
    /// The gap handler, or null to let a gap fall back to `cb`.
    CoordCallback gapCb;
    /// The consumer's own state, handed back to whichever handler runs.
    void* ctx;
    /// The panel-boundary handler, or null when the consumer does not track panels.
    PanelCallback panelCb = nullptr;
    /// The panel-start handler, or null when the consumer reads only boundaries.
    BeginPanelCallback beginCb = nullptr;

    /// Start a panel of `cols` x `rows` slots, a plain boundary for a consumer that reads only boundaries.
    void beginPanel(uint16_t cols, uint16_t rows) const {
        if (beginCb) beginCb(ctx, cols, rows);
        else nextPanel();
    }

    /// A normal light at physical index `idx`, position (x,y,z). What every layout calls.
    void addLight(nrOfLightsType idx, lengthType x, lengthType y, lengthType z) const {
        cb(ctx, idx, x, y, z);
    }
    /// A gap light: a physical slot that stays black, for a layout with dark regions.
    void addGap(nrOfLightsType idx, lengthType x, lengthType y, lengthType z) const {
        (gapCb ? gapCb : cb)(ctx, idx, x, y, z);
    }
    /// Mark that the lights emitted since the previous marker form one physical panel.
    void nextPanel() const {
        if (panelCb) panelCb(ctx);
    }
};

class LayoutBase;

/// The running index a layout emits through, so a layout built from other layouts appends each part after the last. It stops at the light count, and with no sink it only counts.
struct LightEmitter {
    /// Where the lights go, or null to count them.
    const CoordSink* sink = nullptr;
    /// The light count, past which nothing is emitted.
    uint32_t limit = std::numeric_limits<uint32_t>::max();
    /// The next physical index, and so the count so far.
    uint32_t idx = 0;
    /// Emit the next light, false once the bound is reached.
    bool addLight(lengthType x, lengthType y, lengthType z) {
        if (idx >= limit) return false;
        if (sink) sink->addLight(static_cast<nrOfLightsType>(idx), x, y, z);
        idx++;
        return true;
    }
    /// Emit the next light as a gap that stays black, false once the bound is reached.
    bool addGap(lengthType x, lengthType y, lengthType z) {
        if (idx >= limit) return false;
        if (sink) sink->addGap(static_cast<nrOfLightsType>(idx), x, y, z);
        idx++;
        return true;
    }
    /// Declare the physical dimensions before emitting projected coordinates.
    void beginPanel(uint16_t cols, uint16_t rows) {
        if (sink) sink->beginPanel(cols, rows);
    }
    /// Close the preceding panel, ignoring an empty run.
    void nextPanel() {
        if (sink) sink->nextPanel();
    }
    /// Place a whole layout as the next part, shifted by (dx, dy, dz), its numbering continuing this one's and its gaps and panel markers forwarded.
    void place(const LayoutBase& part, lengthType dx = 0, lengthType dy = 0, lengthType dz = 0);
    /// Place a layout applying its own placement (position, rotation, mirror) over its whole counted range; a rotated or mirrored one measures its box first.
    void placePlaced(const LayoutBase& part);

private:
    void emitPart(const LayoutBase& part, const LayoutBox& box, const BoxTransform& xform, lengthType oz, bool rotated);
};

/// A layout says where the lights physically are: it maps each light's index to an (x, y, z) position, the shape an [effect](https://moonmodules.org/MoonLight/moonmodules/light/effects.html) draws onto and a [driver](https://moonmodules.org/MoonLight/moonmodules/light/drivers.html) sends out.
/// @video 05-layouts.webm Layouts: a grid, a ring, a spiral, a cube, tubes, and two written in MoonLive.
///
/// The @ref Layouts container holds one or more layouts and composes them into one coordinate space, which a @ref Layer renders over. Each layout carries expert-mode placement controls so separate layouts sit side by side in the same coordinate space.
///
/// Each card's emoji are its tags, as the [tag emoji legend](https://moonmodules.org/MoonLight/explanation/architecture/index.html#tag-emoji-legend) explains.
///
/// @technical
///
/// A concrete layout implements `lightCount`, `placeLights`, and `defineLayoutControls`. Every layout control changes the mapping, so any change rebuilds the pipeline.
///
/// A wiring control, reversed, serpentine or an axis order, changes only the order the lights are emitted in, never a light's coordinate: the order is what the driver's index means. A layout counts by running its own walk without a sink, so the count and the lights cannot disagree. Float trig is fine here, since placement runs at rebuild, never in the render loop.
///
/// A layout can be built from others: it makes one, sets its public settings and places it through `LightEmitter::place` as the next part, its numbering continuing. The Layouts container places its children through `LightEmitter::placePlaced`, applying each child's placement at build time. CarLights and Rings241 are made of rings, Tubes of columns, Panels of panels and GridBlacks of a grid.
///
/// Shapes come in three tiers. A common shape is a precompiled layout with simple controls, and earns its place by being a shape many people build. Different layouts combine by placement in the container.
///
/// An exotic shape is a MoonLive layout on the same `CoordSink` calls, a large irregular wall being one script looping over its panels. A per-panel table layout stays out: placement covers a few panels and a script covers many.
class LayoutBase : public MoonModule {
public:
    /// Placement offset along x, in lights.
    lengthType positionX = 0;
    /// Placement offset along y, in lights.
    lengthType positionY = 0;
    /// Placement offset along z, in lights.
    lengthType positionZ = 0;
    /// Clockwise quarter-turns around the layout box.
    uint8_t rotate = kRot0;
    /// Reflect the layout after rotation.
    uint8_t mirror = kMirrorNone;

    /// A layout, so the Layouts container accepts it as a child.
    ModuleRole role() const MM_NONBLOCKING override { return ModuleRole::Layout; }
    /// The placement controls every layout carries, in card order.
    static constexpr const char* kPlacementControls[] = {"positionX", "positionY", "positionZ", "rotate", "mirror"};
    /// Whether `name` is a placement control, which a layout's own controls may not reuse.
    static bool isPlacementControl(const char* name) {
        for (const char* p : kPlacementControls) if (std::strcmp(p, name) == 0) return true;
        return false;
    }
    /// Publish this layout's own controls followed by the expert-mode placement controls.
    void defineControls() final {
        defineLayoutControls();
        const uint8_t first = controls_.count();
        // Literal names, which the help generator reads; the placement-controls test holds them to kPlacementControls.
        controls_.addControl("positionX", positionX, 0, 3840);
        controls_.addControl("positionY", positionY, 0, 2160);
        controls_.addControl("positionZ", positionZ, 0, 2160);
        for (uint8_t i = first; i < controls_.count(); i++) controls_.setNumberField(i);
        controls_.addSelect("rotate", rotate, kRotateOptions, kRotateCount, /*optionsUnit=*/true);
        controls_.addSelect("mirror", mirror, kMirrorOptions, kMirrorCount);
        for (uint8_t i = first; i < controls_.count(); i++) controls_.setAdvanced(i);
    }
    /// A layout's own controls, added ahead of placement; this is what each concrete layout overrides.
    virtual void defineLayoutControls() {}
    /// Whether this layout rotates or mirrors around its own box and therefore needs a box-measuring pass.
    bool hasPlacementTransform() const { return rotate != kRot0 || mirror != kMirrorNone; }
    /// How many physical lights this layout places.
    virtual nrOfLightsType lightCount() const = 0;
    /// Emit every light's position into the sink, in physical index order.
    virtual void placeLights(const CoordSink& sink) const = 0;

    /// The shape this layout lays out, a line, a picture or a volume: advisory only, since nothing in the render path reads it.
    virtual Dim dimensions() const { return Dim::D2; }

    /// Whether this layout holds any physical slots dark, which turns the dense-identity fast path off, since an identity map would light a gap.
    virtual bool hasGaps() const { return false; }

    /// Whether a control change rebuilds the pipeline, which every layout control does.
    bool affectsPrepare(const char* /*controlName*/) const override { return true; }
    /// A light count clamped to what the index type holds, so an oversized layout clamps rather than wrapping.
    static nrOfLightsType clampedCount(uint64_t n) {
        constexpr uint64_t kMax = std::numeric_limits<nrOfLightsType>::max();
        return static_cast<nrOfLightsType>(n > kMax ? kMax : n);
    }
};

inline void LightEmitter::emitPart(const LayoutBase& part, const LayoutBox& box,
                                   const BoxTransform& xform, lengthType oz, bool rotated) {
    struct Relay {
        LightEmitter* out;           ///< downstream builder
        const LayoutBox& box;        ///< the child's measured bounds
        const BoxTransform& xform;   ///< placement to apply
        lengthType oz;               ///< depth offset
        bool rotated;                ///< whether the child needs a box transform
        bool declared = false;       ///< whether the child declared a panel, whose last one ends with the child

        /// Forward a slot, keeping invalid coordinates dark.
        void emit(lengthType x, lengthType y, lengthType z, bool gap) const {
            if (validLayoutSlot(x, y, z)) {
                mapPartCoord(box, xform, rotated, x, y);
                z = placedLayoutCoord(z + oz);
            }
            if (gap || !validLayoutSlot(x, y, z)) out->addGap(x, y, z);
            else out->addLight(x, y, z);
        }
    };
    Relay relay{this, box, xform, oz, rotated};
    part.placeLights(CoordSink{
        [](void* c, nrOfLightsType, lengthType x, lengthType y, lengthType z) {
            static_cast<Relay*>(c)->emit(x, y, z, false);
        },
        [](void* c, nrOfLightsType, lengthType x, lengthType y, lengthType z) {
            static_cast<Relay*>(c)->emit(x, y, z, true);
        },
        &relay,
        [](void* c) {
            static_cast<Relay*>(c)->out->nextPanel();
        }, [](void* c, uint16_t cols, uint16_t rows) {
            auto* r = static_cast<Relay*>(c);
            r->declared = true;
            r->out->beginPanel(cols, rows);
        }});
    // A declared panel belongs to the layout declaring it, so the next part's lights start a panel of their own.
    if (relay.declared) nextPanel();
}

inline void LightEmitter::place(const LayoutBase& part, lengthType dx, lengthType dy, lengthType dz) {
    const uint64_t rawEnd = static_cast<uint64_t>(idx) + part.lightCount();
    const uint32_t end = rawEnd < limit ? static_cast<uint32_t>(rawEnd) : limit;
    if (sink) emitPart(part, LayoutBox{}, {kRot0, kMirrorNone, dx, dy}, dz, false);
    if (idx < end) idx = end;
}

inline void LightEmitter::placePlaced(const LayoutBase& part) {
    const uint64_t rawEnd = static_cast<uint64_t>(idx) + part.lightCount();
    const uint32_t end = rawEnd < limit ? static_cast<uint32_t>(rawEnd) : limit;
    if (sink) {
        const BoxTransform transform{part.rotate, part.mirror, part.positionX, part.positionY};
        LayoutBox box;
        if (part.hasPlacementTransform()) {
            // Pass 1: measure the child's own 2D box (including gaps) so rotation and mirror stay anchored at its corner.
            part.placeLights(CoordSink{
                [](void* c, nrOfLightsType, lengthType x, lengthType y, lengthType z) {
                    if (validLayoutSlot(x, y, z)) static_cast<LayoutBox*>(c)->include(x, y);
                },
                nullptr, &box});
        }
        emitPart(part, box, transform, part.positionZ, box.any);
    }
    if (idx < end) idx = end;   // a child that emits fewer lights than it counts still takes its whole range, as place() does
}

} // namespace mm
