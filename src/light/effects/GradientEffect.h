#pragma once

#include "core/util/math16.h"                 // BeatPhase: the palette's turn on fleet time; Random: the shuffle
#include "light/effects/LightEffectBase.h"   // frame() once a frame, light() once a light

#include <cstring>   // std::memcmp: has the palette changed
#include <utility>   // std::swap: the shuffle

namespace mm {

/// The palette spread across the picture and moving through it: a rainbow along a strip, bands across a panel, a diagonal, layers through a cube.
/// @card GradientEffect.gif
///
/// `xRepeat`, `yRepeat` and `zRepeat` say how often the palette repeats across each axis: 1 shows it once, 2 twice, 0 gives every light along that axis the same color, and a negative count runs it the other way. On a wall of devices the palette spreads across the whole wall.
///
/// @technical
///
/// ## One wheel, read by every light
///
/// The palette's entries bright enough for `minRGB` are resampled into a wheel of 256 colors, shuffled first when `randomColors` asks, on a fixed generator so the order reproduces. So a dark gradient still shows its colors. A palette or filter change rebuilds it.
///
/// A light's place picks its spot on the wheel and blends the two colors it falls between, so shuffled colors fade into each other. The spot is a dot product of the place and a step per axis, which `frame()` works out once: an axis's repeats of a whole turn, divided over its lights, so the last light meets the first where the wheel wraps and a wall of panels tiles.
///
/// The Effects card's `tempo` turns the wheel through the lights, a turn in 8 beats on fleet time, 0 holding it still. The colors travel toward the far end of an axis with a positive count and toward its start with a negative one.
class GradientEffect : public LightEffectBase<GradientEffect> {
public:
    /// Catalog tags: MoonLight origin, a shader, SuperSync, and a reference effect.
    const char* tags() const override { return "💫🖌️🧩⭐"; }

    /// How often the palette repeats across x; negative reverses it.
    /// @guide All three start at 1: a strip shows the palette along its length, a panel on the diagonal, a cube through its depth too.
    int16_t xRepeat = 1;
    /// How often the palette repeats across y.
    int16_t yRepeat = 1;
    /// How often the palette repeats through the depth.
    int16_t zRepeat = 1;
    /// Palette entries darker than this on every channel are left out.
    uint8_t minRGB = 10;
    /// Shuffle the palette's entries, reproducibly.
    bool    randomColors = false;

    /// The most repeats across an axis, either way.
    static constexpr int16_t kMaxRepeat = 8;

    /// Publish the repeats per axis, then the floor and the shuffle.
    void defineControls() override {
        controls_.addControl("xRepeat", xRepeat, -kMaxRepeat, kMaxRepeat);
        controls_.addControl("yRepeat", yRepeat, -kMaxRepeat, kMaxRepeat);
        controls_.addControl("zRepeat", zRepeat, -kMaxRepeat, kMaxRepeat);
        controls_.addControl("minRGB", minRGB, 0, 255);
        controls_.addControl("randomColors", randomColors);
    }

    /// Allocate the wheel and its index table, kept off the inline footprint.
    void prepare() override {
        const bool held = valid_.resize(kWheel) && wheel_.resize(kWheel);
        built_ = false;
        if (!held) wheel_.resize(0);
    }

    /// What every light of a frame reads.
    struct Frame {
        const RGB* wheel;   ///< 256 colors, or null while the wheel has no memory
        uint32_t step[3];   ///< how far along the wheel one light moves on x, y and z, a turn being the whole 32 bits
        uint32_t turn;      ///< where the wheel's turn stands, in the same unit
    };

    /// Rebuild the wheel when the palette changed, and set the step per axis and the turn.
    Frame frame() MM_NONBLOCKING {
        Frame f{nullptr, {0, 0, 0}, 0};
        if (!wheel_) return f;
        buildWheel();
        const Coord3D& w = whole();
        const int32_t repeats[3] = {xRepeat, yRepeat, zRepeat}, size[3] = {w.x, w.y, w.z};
        // A turn is the whole 32 bits, so the last light of the longest strip meets the first; a step against an axis is negative, which the wrap turns into a step the other way round.
        for (int i = 0; i < 3; i++)
            if (size[i] > 0) f.step[i] = static_cast<uint32_t>((static_cast<int64_t>(repeats[i]) << 32) / size[i]);
        turn_.advanceTo(elapsed(), tempo());
        f.turn = 0u - (turn_.phase(kTurn / 8) << 16);   // a turn in 8 beats, taken off the place so a color moves toward the far end
        f.wheel = wheel_.data();
        return f;
    }

    /// One light's color: its spot on the wheel, blended between the two colors it falls between; dark while the wheel has no memory. @xref{one-wheel-read-by-every-light}
    static RGB light(Coord3D p, const Frame& f) MM_NONBLOCKING {
        if (!f.wheel) return RGB{0, 0, 0};
        const uint32_t at = static_cast<uint32_t>(p.x) * f.step[0] + static_cast<uint32_t>(p.y) * f.step[1] + static_cast<uint32_t>(p.z) * f.step[2] + f.turn;
        const uint8_t spot = static_cast<uint8_t>(at >> 24), between = static_cast<uint8_t>(at >> 16);
        return between ? blend(f.wheel[spot], f.wheel[static_cast<uint8_t>(spot + 1)], between) : f.wheel[spot];
    }

private:
    static constexpr uint32_t kWheel = 256;     ///< the wheel's colors
    static constexpr uint32_t kShuffleSeed = 12345;   ///< the shuffle's fixed seed
    static constexpr uint32_t kTurn = 65536;    ///< one turn of the wheel as the beat phase counts it, 256 steps between two colors

    ScratchBuffer<uint8_t> valid_{*this};   ///< the palette indices that reach the floor, in wheel order
    ScratchBuffer<RGB> wheel_{*this};       ///< the wheel every light of a frame reads
    Palette builtFrom_{};                   ///< the palette the wheel was built from
    BeatPhase turn_;                        ///< the wheel's turn on fleet time
    uint8_t builtMinRGB_ = 0;               ///< the floor the wheel was built with
    bool builtRandom_ = false;              ///< whether it was shuffled
    bool built_ = false;                    ///< whether the wheel holds anything yet

    /// Rebuild the wheel when the palette or a filter changed: the entries that reach the floor, shuffled when asked, resampled to 256 colors.
    void buildWheel() MM_NONBLOCKING {
        const Palette& pal = *Palettes::active();
        if (built_ && builtMinRGB_ == minRGB && builtRandom_ == randomColors && std::memcmp(pal.entry, builtFrom_.entry, sizeof(pal.entry)) == 0) return;
        builtFrom_ = pal;
        builtMinRGB_ = minRGB;
        builtRandom_ = randomColors;
        built_ = true;
        const uint32_t n = collect(pal);
        if (randomColors) shuffle(n);
        for (uint32_t i = 0; i < kWheel; i++) {
            const uint32_t at = i * n;   // the entry this color falls on, in 256ths
            const RGB c = colorFromPalette(pal, valid_[at >> 8]);
            const uint8_t between = static_cast<uint8_t>(at);
            wheel_[i] = between ? blend(c, colorFromPalette(pal, valid_[((at >> 8) + 1) % n]), between) : c;
        }
    }

    /// List the palette indices that reach the floor; how many there are, every index when the floor would drop them all, so the lights stay lit.
    uint32_t collect(const Palette& pal) MM_NONBLOCKING {
        uint32_t n = 0;
        for (uint32_t i = 0; i < kWheel; i++)
            if (reachesFloor(colorFromPalette(pal, static_cast<uint8_t>(i)), minRGB)) valid_[n++] = static_cast<uint8_t>(i);
        if (n == 0) for (; n < kWheel; n++) valid_[n] = static_cast<uint8_t>(n);
        return n;
    }

    /// Shuffle the first `n` entries: Fisher-Yates on a fixed seed, so the order reproduces.
    void shuffle(uint32_t n) MM_NONBLOCKING {
        for (uint32_t i = n - 1; i > 0; i--) std::swap(valid_[i], valid_[(Random::at(kShuffleSeed, i) * (i + 1)) >> 16]);
    }
};

} // namespace mm
