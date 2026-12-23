#pragma once

#include "core/util/math16.h"            // hashInt: a light's own twinkle, BeatPhase: the fleet-time clock
#include "light/effects/LightEffectBase.h"   // frame() once a frame, light() once a light

namespace mm {

/// Lights twinkle on their own clocks in palette colors: sparkles, a twinkling field or a night sky, on any layout.
/// @card TwinkleEffect.gif
///
/// Each light twinkles on its own clock, and each cycle the twinkles land on other lights. A mode is the curve over a cycle: random flashes and fades fast, twinklefox swells and fades, twinklecat snaps on and fades slowly, colortwinkles rises and falls evenly.
///
/// `density` is the share of lights that twinkle in a cycle, and `floor` the glow of as many fixed lights. A night sky: twinklefox, a low `bpm`, `density` near 10, `floor` near 40, the Starlight palette, and a Rotate modifier to turn it.
///
/// @attribution Mark Kriegsman, Limpkin
///
/// @technical
///
/// ## A light's twinkle is a function of its place and the time
///
/// Hashes of the light's position decide whether it glows at the floor, its palette color, its rate (8/8 to 23/8 of `bpm`, as TwinkleFox draws it) and its start; with the cycle's count, whether it twinkles in this cycle, as TwinkleFox's twinkles move.
///
/// So the effect holds no state, reads no neighbor, and a sparse layout shows the same lights as a dense one; a light keeps its color.
///
/// The floor is the brighter of the fixed glow and the curve, so a glowing light rises out of its glow and returns to it, with no step at a cycle's edge.
class TwinkleEffect : public LightEffectBase<TwinkleEffect> {
public:
    /// Catalog tags: MoonLight origin, a shader, SuperSync, and a reference effect.
    const char* tags() const override { return "💫🖌️🧩⭐"; }

    /// The brightness curves over a light's cycle.
    enum Mode : uint8_t { kRandom, kTwinklefox, kTwinklecat, kColortwinkles, kModeCount };

    /// The curve over each light's cycle.
    uint8_t mode = kRandom;
    /// Twinkles per minute, before each light's own rate.
    uint8_t bpm = 30;
    /// The share of lights that twinkle each cycle and glow at the floor.
    uint8_t density = 128;
    /// The glow of the fixed lights between their twinkles.
    uint8_t floor = 0;

    /// Publish the curve, the rate, the share and the floor.
    void defineControls() override {
        static constexpr const char* kModes[] = {"random", "twinklefox", "twinklecat", "colortwinkles"};
        controls_.addSelect("mode", mode, kModes, kModeCount);
        controls_.addControl("bpm", bpm, 1, 255);
        controls_.addControl("density", density, 0, 255);
        controls_.addControl("floor", floor, 0, 255);
    }

    /// What every light of a frame reads.
    struct Frame {
        uint32_t clock;        ///< fleet time at `bpm`, 2^21 a beat, so a light of rate 8 runs one cycle (2^24) a beat; wrapping
        uint8_t mode;          ///< the curve
        uint8_t density;       ///< the share that twinkles
        uint8_t floor;         ///< the brightness between twinkles
        const Palette* pal;    ///< the palette
    };

    /// Take the clock from fleet time, once a frame.
    Frame frame() MM_NONBLOCKING {
        clock_.advanceTo(elapsed(), bpm);
        // Kept modulo 2^32, which a light's rate multiplies exactly, so a cycle runs on across the wrap.
        return Frame{clock_.phase(1u << 21), mode, density, floor, Palettes::active()};
    }

    /// One light's color: its glow, where it is in its cycle, whether it twinkles in this one, and the brighter of the two: @xref{a-lights-twinkle-is-a-function-of-its-place-and-the-time}.
    static RGB light(Coord3D p, const Frame& f) MM_NONBLOCKING {
        const uint32_t x = static_cast<uint32_t>(p.x), y = static_cast<uint32_t>(p.y), z = static_cast<uint32_t>(p.z);
        const uint16_t who = hashInt(x, y, z);       // low byte: whether it glows, high byte: its color
        const uint16_t when = hashInt(x, y, z, 1);   // low nibble: its rate, high byte: its start
        // The cycle's position in bits 16 to 23 and its count in 24 to 31, the start added below the count so a cycle ends where the next begins.
        const uint32_t run = f.clock * (8u + (when & 0x0Fu)) + (static_cast<uint32_t>(when >> 8) << 16);
        const uint8_t glow = chosen(static_cast<uint8_t>(who), f.density) ? f.floor : 0;
        const uint8_t twinkle = chosen(static_cast<uint8_t>(hashInt(x, y, z, 2 + (run >> 24))), f.density)
                                    ? curve(f.mode, static_cast<uint8_t>(run >> 16)) : 0;
        const uint8_t level = twinkle > glow ? twinkle : glow;
        if (level == 0) return RGB{0, 0, 0};
        return scale8(colorFromPalette(*f.pal, static_cast<uint8_t>(who >> 8)), level);
    }

    /// Whether a light whose hash byte is `h` falls in the share `density` of 255: none at 0, all at 255.
    static constexpr bool chosen(uint8_t h, uint8_t density) { return static_cast<uint16_t>(h) * 255u < static_cast<uint16_t>(density) * 256u; }

    /// The brightness at `at` of a cycle, for `mode`.
    static constexpr uint8_t curve(uint8_t mode, uint8_t at) {
        switch (mode) {
            case kRandom:     return at < 32 ? static_cast<uint8_t>(255 - at * 8) : 0;   // a flash an eighth of the cycle long
            case kTwinklecat: return static_cast<uint8_t>(255 - at);                     // on at once, fading the whole cycle
            case kColortwinkles: return triwave8(at);                                    // an even rise and fall
            default:          return at < 86 ? static_cast<uint8_t>(at * 3)              // TwinkleFox's attack-decay wave
                                             : static_cast<uint8_t>(255 - (at - 86) - (at - 86) / 2);
        }
    }

private:
    BeatPhase clock_;   ///< fleet time times `bpm`
};

} // namespace mm
