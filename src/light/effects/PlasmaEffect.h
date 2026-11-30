#pragma once

#include "core/util/math16.h"            // BeatPhase: the phase of fleet time at a rate
#include "light/effects/LightEffectBase.h"   // frame() once a frame, light() once a light

namespace mm {

/// Summed sine waves on orthogonal and diagonal axes make large rolling blobs, in 3D on volumetric layouts.
/// @card PlasmaEffect.gif
///
/// Four sines are summed per pixel, or five in a volume, with their average picking the palette index. A larger scale means a smaller per-pixel step, so the blobs grow bigger and calmer.
///
/// @attribution FastLED, WLED, David Jupijn
class PlasmaEffect : public LightEffectBase<PlasmaEffect> {
public:
    /// Catalog tags: MoonLight origin, David Jupijn and Rising Step.
    const char* tags() const override { return "💫🦅🧩"; }
    /// Volumetric: a fifth sine varies the field along the depth axis.
    Dim dimensions() const override { return Dim::D3; }

    /// How fast the field rolls.
    uint8_t bpm = 30;
    /// Blob size along x; larger is bigger and calmer.
    uint8_t scale_x = 48;
    /// Blob size along y, which the depth axis reuses.
    uint8_t scale_y = 48;
    /// Rotates the palette index.
    uint8_t hue_shift = 0;

    /// Publish the roll speed, both scales and the palette shift.
    void defineControls() override {
        controls_.addControl("bpm", bpm, 1, 255);
        controls_.addControl("scale_x", scale_x, 1, 255);
        controls_.addControl("scale_y", scale_y, 1, 255);
        controls_.addControl("hue_shift", hue_shift, 0, 255);
    }

    /// What every light of a frame reads.
    struct Frame {
        uint8_t stepX, stepY;     ///< the per-light steps along x, and along y and z
        uint8_t t1, t2, t3;       ///< the three phases
        uint8_t hueShift;         ///< the palette rotation
        bool is3d;                ///< whether the fifth, depth sine runs
        const Palette* pal;       ///< the palette
    };

    /// Advance the roll clock and work out the frame's steps, once a frame.
    Frame frame() MM_NONBLOCKING {
        // The phase advances with time alone, not with the grid, so speed holds on any fixture.
        phase_.advanceTo(elapsed(), bpm);
        const uint32_t phase = phase_.phase(256);
        // A flat picture keeps the four-sine path, and a volume adds a fifth driven by depth: the whole picture's, so flat devices of a volume draw it alike.
        return Frame{static_cast<uint8_t>(256 / scale_x), static_cast<uint8_t>(256 / scale_y),
                     static_cast<uint8_t>(phase), static_cast<uint8_t>(phase * 2), static_cast<uint8_t>(phase * 3),
                     hue_shift, whole().z > 1, Palettes::active()};
    }

    /// Sum the sines at one light and read the palette at their average.
    static RGB light(Coord3D p, const Frame& f) MM_NONBLOCKING {
        const uint8_t wx = static_cast<uint8_t>(p.x), wy = static_cast<uint8_t>(p.y), wz = static_cast<uint8_t>(p.z);
        const uint8_t s1 = sin8(static_cast<uint8_t>(wx * f.stepX + f.t1));
        const uint8_t s2 = sin8(static_cast<uint8_t>(wy * f.stepY + f.t2));
        const uint8_t s3 = sin8(static_cast<uint8_t>(wx * f.stepX + wy * f.stepX - f.t3));
        const uint8_t s4 = sin8(static_cast<uint8_t>(wx * f.stepY + 128 - wy * f.stepY + f.t1));
        // Depth reuses the y scale, which keeps the control surface simple; the divide stays literal, since the compiler lowers it to a multiply.
        const uint8_t hue = f.is3d
            ? static_cast<uint8_t>(static_cast<uint16_t>(s1 + s2 + s3 + s4 + sin8(static_cast<uint8_t>(wz * f.stepY + f.t1))) / 5 + f.hueShift)
            : static_cast<uint8_t>(((s1 + s2 + s3 + s4) >> 2) + f.hueShift);
        return colorFromPalette(*f.pal, hue);
    }

private:
    BeatPhase phase_;   ///< the roll clock
};

} // namespace mm
