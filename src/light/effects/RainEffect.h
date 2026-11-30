#pragma once

#include "core/util/math16.h"            // hashInt: a drop schedule every device of a wall agrees on
#include "light/effects/LightEffectBase.h"   // frame() once a frame, light() once a light

namespace mm {

/// Raindrops falling down their columns, each landing in a ring that spreads across the floor.
/// @card RainEffect.gif
///
/// Most columns are dry at any moment, so the volume stays see-through: on a cube the drops fall through the space between the lights, and on a panel they fall down its rows.
///
/// @technical
///
/// ## A drop is a function of its column and the time
///
/// Each column runs a cycle of a fall the height of the picture, then a splash. A hash of the column offsets its cycle, and a hash of the column and the cycle number decides whether this cycle carries a drop, so `density` is the share of columns raining.
///
/// Each frame computes its drops afresh from the shared clock, so every device of a wall computes the same drops, each drawing its part, and the rain crosses from one device to the next.
///
/// ## The splash is a ring on the floor
///
/// A floor light is lit when a neighboring column within the splash radius splashed a ring that distance ago: the ring grows one light per step and fades as it spreads.
class RainEffect : public LightEffectBase<RainEffect> {
public:
    /// Catalog tags: MoonLight origin, region-aware.
    const char* tags() const override { return "💫🧩"; }
    /// Volumetric: drops fall along y and splash across the x-z floor.
    Dim dimensions() const override { return Dim::D3; }

    /// How fast a drop falls, in steps a second.
    uint8_t speed = 12;
    /// The share of columns raining, out of 255.
    uint8_t density = 40;
    /// The lights a drop's fading tail spans behind it.
    uint8_t tail = 2;
    /// Whether a landing drop spreads a ring across the floor.
    bool splash = true;

    /// Publish the fall speed, the density, the tail and the splash.
    void defineControls() override {
        controls_.addControl("speed", speed, 1, 60);
        controls_.addControl("density", density, 1, 255);
        controls_.addControl("tail", tail, 0, 6);
        controls_.addControl("splash", splash);
    }

    /// What every light of a frame reads.
    struct Frame {
        Coord3D whole;        ///< the whole picture's size
        uint32_t step;        ///< this frame's step on the shared clock
        uint32_t period;      ///< a column's cycle: the fall, then the splash
        uint8_t density;      ///< the share of columns raining
        uint8_t tail;         ///< the lights a drop's tail spans
        bool splash;          ///< whether a landing drop spreads a ring
        const Palette* pal;   ///< the palette
    };

    /// The step every light reads this frame, from the shared clock: @xref{a-drop-is-a-function-of-its-column-and-the-time}.
    Frame frame() MM_NONBLOCKING {
        const uint32_t step = static_cast<uint32_t>(static_cast<uint64_t>(elapsed()) * speed / 1000u);
        const uint32_t fall = whole().y ? static_cast<uint32_t>(whole().y) : 1u;   // at least one step, so the cycle divides on any picture
        const uint32_t period = fall + (splash ? kSplashSteps : 0u);
        return Frame{whole(), step, period, density, tail, splash, Palettes::active()};
    }

    /// One light: lit by a drop falling down its column, or by a neighbor's splash ring on the floor.
    static RGB light(Coord3D p, const Frame& f) MM_NONBLOCKING {
        const lengthType h = f.whole.y;
        uint8_t hue = 0;
        uint32_t age = 0;
        // The drop in this light's own column, its head at row `age` from the top (y 0), the floor row h - 1.
        if (raining(f, p.x, p.z, age, hue) && age < static_cast<uint32_t>(h)) {
            const int behind = static_cast<int>(age) - p.y;   // 0 at the head, rising up the tail
            if (behind >= 0 && behind <= f.tail) return colorFromPalette(*f.pal, hue, static_cast<uint8_t>(255 - behind * 255 / (f.tail + 1)));
        }
        if (!f.splash || p.y != h - 1) return RGB{0, 0, 0};
        return ring(f, p);
    }

private:
    static constexpr uint32_t kSplashSteps = 3;   ///< how many steps a splash ring spreads, its radius at the last

    /// Whether column (x, z) carries a drop in its current cycle, with how far into the cycle it is and its color.
    static bool raining(const Frame& f, lengthType x, lengthType z, uint32_t& age, uint8_t& hue) MM_NONBLOCKING {
        const uint32_t ux = static_cast<uint32_t>(x), uz = static_cast<uint32_t>(z);
        const uint32_t t = f.step + hashInt(ux, uz, 0, 1);   // each column's own phase
        const uint32_t cycle = t / f.period;
        age = t % f.period;
        const uint16_t h = hashInt(ux, uz, cycle, 2);
        hue = static_cast<uint8_t>(h >> 8);
        return (h & 0xFF) < f.density;
    }

    /// A floor light's color from the splash rings of the columns around it: @xref{the-splash-is-a-ring-on-the-floor}.
    static RGB ring(const Frame& f, Coord3D p) MM_NONBLOCKING {
        const int r = static_cast<int>(kSplashSteps);
        for (int dz = -r; dz <= r; dz++)
            for (int dx = -r; dx <= r; dx++) {
                RGB c;
                if (ringFrom(f, p.x + dx, p.z + dz, dx, dz, c)) return c;
            }
        return RGB{0, 0, 0};
    }

    /// Whether the column at (cx, cz), `dx`, `dz` from a floor light, has a splash ring passing through that light, and its color there.
    static bool ringFrom(const Frame& f, int cx, int cz, int dx, int dz, RGB& out) MM_NONBLOCKING {
        if (cx < 0 || cz < 0 || cx >= f.whole.x || cz >= f.whole.z) return false;   // a column outside the picture splashes nowhere
        const int h = f.whole.y;
        uint8_t hue = 0;
        uint32_t age = 0;
        if (!raining(f, static_cast<lengthType>(cx), static_cast<lengthType>(cz), age, hue) || age < static_cast<uint32_t>(h)) return false;
        const int radius = static_cast<int>(age) - h + 1;   // 1 on the first splash step
        const int d2x4 = 4 * (dx * dx + dz * dz);          // distance squared, times 4 so the ring's half-light bounds stay integers
        if (d2x4 < (2 * radius - 1) * (2 * radius - 1) || d2x4 > (2 * radius + 1) * (2 * radius + 1)) return false;
        out = colorFromPalette(*f.pal, hue, static_cast<uint8_t>(255 - (radius - 1) * 255 / static_cast<int>(kSplashSteps)));
        return true;
    }
};

} // namespace mm
