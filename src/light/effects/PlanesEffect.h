#pragma once

#include "core/util/math16.h"                // BeatPhase, sin16 and cos16: the plane's place and turn from fleet time
#include "light/effects/LightEffectBase.h"   // frame() once a frame, light() once a light

namespace mm {

/// A thin plane of light sweeping through the picture along an axis, or spinning around it.
/// @card PlanesEffect.gif
///
/// On a cube it is a slab moving through the volume or a door turning around its middle, the rest dark so the cube stays see-through. On a panel the plane is a line, sweeping across or turning like a radar; on a strip, a dot running end to end.
///
/// @technical
///
/// ## A plane is a distance
///
/// A light is lit when its distance to the plane is under half the thickness, brighter nearer, so the plane moves smoothly between lights. The distance is the dot product of the light's place from the picture's center with the plane's normal, less the plane's offset.
///
/// `sweep` holds the normal on the axis and moves the offset; `rotate` turns the normal around the axis and holds the offset at the center. One formula serves both.
///
/// The place and the turn are functions of fleet time, so every device of a wall draws its part of the same plane.
class PlanesEffect : public LightEffectBase<PlanesEffect> {
public:
    /// Catalog tags: MoonLight origin, region-aware.
    const char* tags() const override { return "💫🧩"; }
    /// Volumetric: the plane cuts through all three axes, a line on a panel and a dot on a strip.
    Dim dimensions() const override { return Dim::D3; }

    /// How the plane moves, in option order.
    enum Mode : uint8_t { kSweep, kRotate, kModeCount };
    /// The axis the plane sweeps along or spins around, in option order.
    enum Axis : uint8_t { kX, kY, kZ, kAxisCount };

    /// Sweep along the axis, or spin around it.
    uint8_t mode = kSweep;
    /// The axis to sweep along or spin around: y is a floor, or a door.
    uint8_t axis = kY;
    /// Sweeps or turns a minute.
    uint8_t bpm = 20;
    /// The plane's thickness in lights.
    uint8_t thickness = 1;

    /// Publish the mode, the axis, the speed and the thickness.
    void defineControls() override {
        static constexpr const char* kModes[] = {"sweep", "rotate"};
        static constexpr const char* kAxes[] = {"x", "y", "z"};
        controls_.addSelect("mode", mode, kModes, kModeCount);
        controls_.addSelect("axis", axis, kAxes, kAxisCount);
        controls_.addControl("bpm", bpm, 1, 255);
        controls_.addControl("thickness", thickness, 1, 8);
    }

    /// What every light of a frame reads, in sixteenths of a light from the picture's center.
    struct Frame {
        int32_t cx, cy, cz;    ///< the picture's center
        int32_t nx, ny, nz;    ///< the plane's normal, 256 the unit
        int32_t offset;        ///< the plane's distance from the center along its normal
        int32_t half;          ///< the distance where a light goes dark: half a light past half the thickness, so a plane between two lights lights both
        uint8_t hue;           ///< the plane's color this frame
        const Palette* pal;    ///< the palette
    };

    /// The plane's normal and offset this frame, from fleet time: @xref{a-plane-is-a-distance}.
    Frame frame() MM_NONBLOCKING {
        phase_.advanceTo(elapsed(), bpm);
        const uint16_t p = static_cast<uint16_t>(phase_.phase(65536));
        const Coord3D& w = whole();
        Frame f{w.x * 8, w.y * 8, w.z * 8, 0, 0, 0, 0, (thickness + 1) * 8, static_cast<uint8_t>(p >> 8), Palettes::active()};
        if (mode == kSweep) {
            const int32_t tri = p < 32768 ? p * 2 : (65535 - p) * 2;   // there and back, 0..65534
            const int32_t extent = (axis == kX ? w.x : axis == kY ? w.y : w.z) * 16;
            f.offset = static_cast<int32_t>(static_cast<int64_t>(tri) * extent / 65536) - extent / 2;   // 64 bits once a frame, so a long axis keeps every step
            (axis == kX ? f.nx : axis == kY ? f.ny : f.nz) = 256;
        } else {
            const int32_t c = cos16(p) >> 7, s = sin16(p) >> 7;   // the turn, 256 the unit
            if (axis == kX) { f.ny = c; f.nz = s; }
            else if (axis == kY) { f.nx = c; f.nz = s; }
            else { f.nx = c; f.ny = s; }
        }
        return f;
    }

    /// One light: lit by its nearness to the plane.
    static RGB light(Coord3D p, const Frame& f) MM_NONBLOCKING {
        const int32_t ux = p.x * 16 + 8 - f.cx, uy = p.y * 16 + 8 - f.cy, uz = p.z * 16 + 8 - f.cz;   // the light's center, from the picture's
        int32_t d = ((ux * f.nx + uy * f.ny + uz * f.nz) >> 8) - f.offset;
        if (d < 0) d = -d;
        if (d >= f.half) return RGB{0, 0, 0};
        return colorFromPalette(*f.pal, f.hue, static_cast<uint8_t>(255 - d * 255 / f.half));
    }

private:
    BeatPhase phase_;   ///< the sweep or turn clock
};

} // namespace mm
