#pragma once

#include "light/layouts/LayoutBase.h"  // LayoutBase and CoordCallback, which children are cast to
#include "light/layouts/LayoutPanels.h"  // LayoutPanel and PanelRecorder: single-pass panel geometry record
#include "core/module/MoonModule.h"
#include "core/module/Scheduler.h"  // topOfType: the Devices container, found once
#include "core/system/Devices.h"    // this device's place in a wall, and the wall its groups make
#include "light/util/light_types.h" // lengthType, nrOfLightsType

#include <cstdio>  // std::snprintf for the status line
#include <cstring> // std::strcmp in affectsPrepare
#include <limits>  // the most lights a boot outside safe mode places

namespace mm {


/// The container defining the installation's physical light topology.
///
/// One `Layouts` describes the setup, and every layer in `Effects` renders into it. Children stitch into one flat physical address space, in registration order.
/// @card Layouts.png
///
/// @guide
///
/// ## Order and universes
///
/// Disabling a layout removes its lights and the layouts after it shift down. Reordering by drag and drop shifts them too. Both move Art-Net universe assignments, so disable the driver to keep a mapping stable.
///
/// ## Whole-wall orientation and shape
///
/// In expert mode, `rotate` and `mirror` turn or flip the assembled wall around its bounding box at mapping-build time, at zero per-frame cost, and `shape` inscribes a rectangle, circle or ellipse in the wall's box and turns lights outside into dark gaps while keeping wire order intact.
///
/// ## The status line
///
/// It reports the total light count and the physical bounding box. A dense grid's count equals its box volume, so a smaller count signals a sparse layout.
///
/// ## A wall of several devices
///
/// In expert mode, turn on `superSync` and set `positionX`, `positionY` and `positionZ`, in lights, to place this device in a wall: its groups' devices with SuperSync on make one wall, the box around them all.
///
/// A 🧩 effect draws its part of the wall's picture, others their own lights; a restarting board keeps its place a minute.
///
/// @technical
///
/// ## The container owns coordinate iteration
///
/// `placeLights` walks each enabled child through `LightEmitter::placePlaced`, offsetting physical indices and applying each child's placement, then applies the container's whole-wall rotation, mirror and shape mask.
///
/// ## Disabling and reordering shift indices
///
/// Disabling a layout removes its lights and later layouts shift down; reordering sets each layout's physical range.
///
/// ## A device in two groups
///
/// The wall is the box around the places of every member of every group the device holds, so a device in two placed groups draws against both groups' box, and a member of one of them against its group's box alone: two overlapping groups with SuperSync on draw against two walls.
class Layouts : public MoonModule, public WallMember {
public:
    /// The tag the UI shows for this container.
    const char* tags() const override { return "💫"; }
    /// The child role this container accepts, which is layouts alone.
    const char* acceptsChildRoles() const override { return "layout"; }

    /// Whole-wall quarter-turn clockwise rotation around the wall's box.
    uint8_t rotate = kRot0;
    /// Whole-wall reflection across the wall's box after rotation.
    uint8_t mirror = kMirrorNone;
    /// Shape inscribed in the wall's box, masking outside lights as gaps.
    uint8_t shape = kShapeRectangle;

    /// Whether this device draws its part of its groups' wall: @xref{a-wall-of-several-devices}.
    bool superSync = false;
    /// This device's corner in the wall along x, in lights, which every layer and group reads.
    lengthType positionX = 0;
    /// The same along y.
    lengthType positionY = 0;
    /// The same along z, for devices stacked in depth.
    lengthType positionZ = 0;

    /// Whole-wall orientation and shape, plus SuperSync and this device's place in a multi-device wall.
    void defineControls() override {
        const uint8_t wall = controls_.count();
        controls_.addSelect("rotate", rotate, kRotateOptions, kRotateCount, /*optionsUnit=*/true);
        controls_.addSelect("mirror", mirror, kMirrorOptions, kMirrorCount);
        controls_.addSelect("shape", shape, kShapeOptions, kShapeCount);
        for (uint8_t i = wall; i < controls_.count(); i++) controls_.setAdvanced(i);   // a layout turns and flips itself; the whole wall seldom needs to
        controls_.addControl("superSync", superSync);
        controls_.setAdvanced(controls_.count() - 1);   // a wall of devices is an expert's setup
        controls_.addControl("positionX", positionX, 0, 3840);
        controls_.addControl("positionY", positionY, 0, 2160);
        controls_.addControl("positionZ", positionZ, 0, 2160);
        for (uint8_t i = controls_.count() - 3; i < controls_.count(); i++) {
            controls_.setNumberField(i);
            controls_.setAdvanced(i);
            controls_.setHidden(i, !superSync);   // defineControls reruns on a change, so the position shows once SuperSync is on
        }
        MoonModule::defineControls();   // the layouts' own controls
    }

    /// Orientation and shape rebuild the mapping; SuperSync coordinates are read live in tick1s.
    bool affectsPrepare(const char* controlName) const override {
        if (!controlName) return false;
        return std::strcmp(controlName, "rotate") == 0 ||
               std::strcmp(controlName, "mirror") == 0 ||
               std::strcmp(controlName, "shape") == 0;
    }

    /// Use `devices` for this device's place and its groups' wall, a test's; prepare finds the device's own otherwise.
    void useDevices(Devices* devices) { devices_ = devices; }

    /// This device's place in its groups' wall, its size from its layouts, which the group sync reads here: @xref{a-device-in-two-groups}.
    WallPlace place() const MM_NONBLOCKING override {
        if (!superSync) return {};
        return {positionX, positionY, positionZ, static_cast<uint16_t>(own_.x), static_cast<uint16_t>(own_.y), static_cast<uint16_t>(own_.z)};
    }
    /// The wall this device's groups make, read where the group sync derives it, unplaced outside a wall.
    WallPlace wall() const MM_NONBLOCKING { return superSync && devices_ ? devices_->wall() : WallPlace{}; }

    /// This device's corner in the wall, from the wall's own corner, zero outside a wall.
    Coord3D origin() const {
        const WallPlace w = wall();
        if (!w.placed()) return {0, 0, 0};
        return {static_cast<lengthType>(positionX - w.x), static_cast<lengthType>(positionY - w.y), static_cast<lengthType>(positionZ - w.z)};
    }
    /// The wall's extents, all zero outside a wall.
    Coord3D whole() const {
        const WallPlace w = wall();
        if (!w.placed()) return {0, 0, 0};
        return {static_cast<lengthType>(w.w), static_cast<lengthType>(w.h), static_cast<lengthType>(w.d)};
    }

    /// The lights safe mode places, since a layout too large for memory crashes the device at every boot.
    static constexpr nrOfLightsType kSafeModeLights = 1024;
    /// The most lights this boot places.
    static nrOfLightsType maxLights() {
        return MoonModule::safeMode() ? kSafeModeLights : std::numeric_limits<nrOfLightsType>::max();
    }

    /// The lights across every enabled child, zero when the container is disabled, which sizes the layer and output buffers: @xref{disabling-and-reordering-shift-indices}.
    nrOfLightsType totalLightCount() const {
        if (!enabled()) return 0;
        uint64_t total = 0;
        for (uint8_t i = 0; i < childCount(); i++) {
            if (!child(i)->enabled()) continue;
            total += static_cast<LayoutBase*>(child(i))->lightCount();
        }
        const nrOfLightsType cap = maxLights();
        return total < cap ? static_cast<nrOfLightsType>(total) : cap;
    }

    /// Emit every enabled child's positions into the sink, applying child placement and whole-wall orientation and shape: @xref{the-container-owns-coordinate-iteration}.
    void placeLights(const CoordSink& sink) const {
        if (!enabled()) return;
        if (rotate == kRot0 && mirror == kMirrorNone && shape == kShapeRectangle) {
            emitChildren(sink);
            return;
        }
        // Pass 1: measure the assembled wall's 2D box (including gaps) before rotating, mirroring or masking it.
        LayoutBox wallBox;
        emitChildren(CoordSink{
            [](void* c, nrOfLightsType, lengthType x, lengthType y, lengthType z) {
                if (validLayoutSlot(x, y, z)) static_cast<LayoutBox*>(c)->include(x, y);
            },
            nullptr, &wallBox});
        // Pass 2: transform every light and gap into the rotated wall box and mask outside lights as real-coordinate gaps.
        struct WallRelay { const CoordSink* out; LayoutBox wallBox; LayoutBox shapedBox; BoxTransform xform; uint8_t shape; };
        WallRelay relay{&sink, wallBox, wallBox.rotated(rotate), {rotate, mirror, 0, 0}, shape};
        emitChildren(CoordSink{
            [](void* c, nrOfLightsType idx, lengthType x, lengthType y, lengthType z) {
                auto* r = static_cast<WallRelay*>(c);
                if (validLayoutSlot(x, y, z)) applyBoxTransform(r->wallBox, r->xform, x, y);
                if (validLayoutSlot(x, y, z) && wallShapeContains(r->shape, r->shapedBox, x, y))
                    r->out->addLight(idx, x, y, z);
                else r->out->addGap(idx, x, y, z);
            },
            [](void* c, nrOfLightsType idx, lengthType x, lengthType y, lengthType z) {
                auto* r = static_cast<WallRelay*>(c);
                if (validLayoutSlot(x, y, z)) applyBoxTransform(r->wallBox, r->xform, x, y);
                r->out->addGap(idx, x, y, z);
            },
            &relay,
            [](void* c) {
                static_cast<WallRelay*>(c)->out->nextPanel();
            }, [](void* c, uint16_t cols, uint16_t rows) {
                static_cast<WallRelay*>(c)->out->beginPanel(cols, rows);
            }});
    }

    /// Whether the container's shape mask or any enabled child holds physical slots dark, turning the dense-identity fast path off.
    bool hasGaps() const {
        if (!enabled()) return false;
        if (shape != kShapeRectangle) return true;
        for (uint8_t i = 0; i < childCount(); i++) {
            if (child(i)->enabled() && static_cast<LayoutBase*>(child(i))->hasGaps()) return true;
        }
        return false;
    }

    /// How many physical panels the last prepare() recorded.
    size_t panelCount() const MM_NONBLOCKING { return panelCount_; }
    /// Whether the latest prepare recorded the entire panel chain.
    bool panelRecordComplete() const MM_NONBLOCKING { return panelRecordComplete_; }
    /// Whether every recorded slot has a representable position.
    bool panelPositionsValid() const MM_NONBLOCKING { return panelPositionsValid_; }
    /// Panel `i`'s recorded span and inferred geometry (`0 <= i < panelCount()`).
    const LayoutPanel& panel(size_t i) const MM_NONBLOCKING { return panels_[i]; }
    /// Whether any child emitted an explicit `nextPanel()` marker during the last prepare().
    bool hasPanelMarkers() const MM_NONBLOCKING { return hasPanelMarkers_; }

    /// Report the light count, physical bounding box, and per-panel geometry on rebuild, an empty setup flagging a warning: @xref{the-status-line}.
    void prepare() override {
        findDevices();
        placeSeat_.claim();
        const nrOfLightsType lights = totalLightCount();
        // One placeLights pass measures both the bounding box and every panel's light span and grid geometry.
        PanelRecorder rec(panels_);
        struct Record { PanelRecorder& panels; bool positionsValid = true; } record{rec};
        // A gap counts toward both the box and the panel's row walk, carrying its real position.
        placeLights(CoordSink{
            [](void* ctx, nrOfLightsType idx, lengthType x, lengthType y, lengthType z) {
                auto& r = *static_cast<Record*>(ctx);
                if (validLayoutSlot(x, y, z)) r.panels.onSlot(idx, x, y, z);
                else r.positionsValid = false;
            },
            nullptr, &record,
            [](void* ctx) {
                static_cast<Record*>(ctx)->panels.onNextPanel();
            }, [](void* ctx, uint16_t cols, uint16_t rows) {
                static_cast<Record*>(ctx)->panels.onBeginPanel(cols, rows);
            }});
        rec.finish();
        panelCount_ = record.positionsValid ? rec.panelCount() : 0;
        panelRecordComplete_ = rec.complete();
        panelPositionsValid_ = record.positionsValid;
        hasPanelMarkers_ = rec.hasMarkers();
        own_ = rec.extent();   // this device's size in a wall
        std::snprintf(statusBuf_, sizeof(statusBuf_), "%u lights · %u×%u×%u%s",
                      static_cast<unsigned>(lights),
                      static_cast<unsigned>(own_.x), static_cast<unsigned>(own_.y), static_cast<unsigned>(own_.z),
                      MoonModule::safeMode() ? " · safe mode" : "");
        if (!panelRecordComplete_) setStatus("not enough memory to record the layout's panels", Severity::Warning);
        else if (!panelPositionsValid_) setStatus("layout placement is out of range", Severity::Warning);
        else setStatus(statusBuf_, lights == 0 ? Severity::Warning : Severity::Status);
    }

    /// Free recorded panels and reset panel metadata on release.
    void release() override {
        panelCount_ = 0;
        hasPanelMarkers_ = false;
        panelRecordComplete_ = true;
        panelPositionsValid_ = true;
        MoonModule::release();
    }

private:
    /// Emit all enabled children in card order, applying each child's placement.
    void emitChildren(const CoordSink& sink) const {
        LightEmitter e{&sink, maxLights()};
        for (uint8_t i = 0; i < childCount(); i++)
            if (child(i)->enabled()) e.placePlaced(*static_cast<LayoutBase*>(child(i)));
    }

    /// The top-level Devices container, found once unless a test injected one, as Effects finds its Layouts.
    void findDevices() {
        if (devices_) return;
        if (Scheduler* s = Scheduler::instance()) devices_ = static_cast<Devices*>(s->topOfType("Devices"));
    }

    /// Backing store for the status line, which `setStatus` borrows rather than copies.
    char statusBuf_[64] = {};   ///< the widest line, a 10-digit count, three 5-digit sides and the safe-mode mark, is 59
    Coord3D own_{0, 0, 0};             ///< this device's own box, from the last prepare
    Devices* devices_ = nullptr;       ///< where its groups' wall is read
    ActiveInstance<WallMember> placeSeat_{*this};   ///< where core reads this device's place
    ScratchBuffer<LayoutPanel> panels_{*this};   ///< recorded panels from the last prepare, freed on release
    size_t panelCount_ = 0;            ///< valid entries in panels_
    bool panelRecordComplete_ = true; ///< whether all panels fit in the buffer
    bool panelPositionsValid_ = true; ///< whether all panel slots have a representable position
    bool hasPanelMarkers_ = false;     ///< whether any child emitted nextPanel() in the last prepare
};

} // namespace mm
