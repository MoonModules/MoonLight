#pragma once

#include "core/util/math16.h"                 // BeatPhase: the field's motion on fleet time
#include "light/effects/LightEffectBase.h"   // frame() once a frame, light() once a light

#include <algorithm>   // std::max, std::min

namespace mm {

/// A noise field in palette colors, from a full wash down to islands of light: clouds, lava, a slow sea, on any layout.
/// @card NoiseEffect.gif
///
/// `scale` is how many blobs of the field the picture holds across its longest side, the same on a strip, a panel and a wall, and `motion` what moves: `drift` slides the field across the lights like weather, `morph` holds it in place and changes it.
///
/// The Effects card's `density` is the share of the lights lit: at 100% every light is lit, and lower leaves the brightest part of the field as islands with soft edges, at 10% a tenth of the lights. The lights lit show the whole palette, its first color at an island's edge and its last at the core. The card's `tempo` paces it, a beat moving the field one blob.
///
/// @attribution Mark Kriegsman
///
/// @technical
///
/// A light reads the shared gradient noise at its place in the whole picture, scaled and moved by what `frame()` works out once, so a wall of devices shows one field and the effect holds no state.
///
/// The scale divides the picture's longest side, so a blob is as wide as it is high, and a blob spans at least two lights: a short strip shows fewer blobs than asked, each still a fade from light to light.
///
/// Drift adds the beat's travel to each axis, x whole, y a third and z a fifth, so the field flows rather than slides. Morph spends the third axis on time, so every slice of a volume shows the same field.
///
/// ## Density is a threshold with a soft edge
///
/// The kernel's values bunch around the middle, so a light reads its value's rank in the field's own spread, `kRank`, which runs evenly from 0 to 255. That makes a share of the ranks a share of the lights: a density of 10% lights the top tenth of the ranks.
///
/// A light over the threshold comes up to full over the next ranks, a linear ramp, so an island's edge fades and stays calm while the field moves. The edge is `kEdge` ranks, a quarter of the ranks lit and the ranks dark at most: a small island keeps a full core, and at 100% every light is full.
///
/// The ranks lit spread across the palette from its first entry to its last, so every density shows every color.
class NoiseEffect : public LightEffectBase<NoiseEffect> {
public:
    /// Catalog tags: FastLED origin, the noise kernel, a shader, SuperSync, and a reference effect.
    const char* tags() const override { return "⚡️🌫️🖌️🧩⭐"; }

    /// The motion choices, in option order.
    enum Motion : uint8_t { kMotionDrift, kMotionMorph, kMotionCount };

    /// Whether the field drifts across the lights or morphs in place.
    uint8_t motion = kMotionDrift;
    /// How many blobs of the field span the picture's longest side.
    uint8_t scale = 4;

    /// How many ranks an island's edge fades over, at most.
    static constexpr int16_t kEdge = 32;
    /// The palette position of its last entry: past it the palette blends back to its first, which a field has no use for.
    static constexpr int16_t kLastEntry = 240;

    /// Publish the motion and the field's scale.
    void defineControls() override {
        static constexpr const char* kMotionOptions[] = {"drift", "morph"};
        controls_.addSelect("motion", motion, kMotionOptions, kMotionCount);
        controls_.addControl("scale", scale, 1, 255);
    }

    /// What every light of a frame reads.
    struct Frame {
        uint32_t step;        ///< the field's travel per light, 16.16 of a blob, half a blob at most
        uint32_t stepZ;       ///< the same through the depth, 0 where the third axis is time
        uint32_t at[3];       ///< where the field stands on each axis, 256 a blob
        int16_t threshold;    ///< the rank a light comes up over
        uint8_t edge;         ///< how many ranks over it a light fades in
        uint16_t ramp;        ///< the brightness a rank of that fade adds, in 256ths
        uint16_t spread;      ///< the palette steps a rank over the threshold adds, in 256ths
        bool flat;            ///< one slice that drifts, read as a 2D field
        const Palette* pal;   ///< the palette
    };

    /// Take the field's place from fleet time and the threshold from the density, once a frame.
    Frame frame() MM_NONBLOCKING {
        clock_.advanceTo(elapsed(), tempo());
        const uint32_t t = clock_.phase(256);   // a blob a beat
        const bool morph = motion == kMotionMorph;
        Frame f;
        const Coord3D& w = whole();
        const uint32_t side = static_cast<uint32_t>(std::max({w.x, w.y, w.z, lengthType{1}}));
        f.step = std::min<uint32_t>(scale * 65536u / side, 32768u);
        f.stepZ = morph ? 0 : f.step;
        f.at[0] = morph ? 0 : t;
        f.at[1] = morph ? 0 : t / 3u;
        f.at[2] = morph ? t : t / 5u;
        const int16_t lit = litRanks(density());
        f.threshold = static_cast<int16_t>(255 - lit);
        f.edge = edge(lit);
        f.ramp = static_cast<uint16_t>(f.edge ? 65280 / f.edge : 0);
        f.spread = static_cast<uint16_t>(kLastEntry * 256 / std::max<int16_t>(lit - 1, 1));
        f.flat = !morph && w.z <= 1;
        f.pal = Palettes::active();
        return f;
    }

    /// One light's color: dark under the threshold, fading in over it, and across the palette above it: @xref{density-is-a-threshold-with-a-soft-edge}.
    static RGB light(Coord3D p, const Frame& f) MM_NONBLOCKING {
        const uint32_t x = ((static_cast<uint32_t>(p.x) * f.step) >> 8) + f.at[0];
        const uint32_t y = ((static_cast<uint32_t>(p.y) * f.step) >> 8) + f.at[1];
        const uint8_t rank = kRank[f.flat ? inoise8(x, y) : inoise8(x, y, ((static_cast<uint32_t>(p.z) * f.stepZ) >> 8) + f.at[2])];
        const int16_t over = static_cast<int16_t>(rank - f.threshold);
        if (over <= 0) return RGB{0, 0, 0};
        const RGB c = colorFromPalette(*f.pal, static_cast<uint8_t>((static_cast<uint32_t>(over - 1) * f.spread) >> 8));
        return over >= f.edge ? c : scale8(c, static_cast<uint8_t>((static_cast<uint32_t>(over) * f.ramp) >> 8));
    }

    /// Each field value's rank in the field's own spread, 0 the lowest and 255 the highest, read once from 60 million samples of the kernel in two and three dimensions.
    static constexpr uint8_t kRank[256] = {
        0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
        0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
        0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 1, 1, 1,
        1, 1, 2, 2, 2, 2, 3, 3, 3, 4, 4, 4, 5, 5, 6, 6,
        7, 8, 9, 9, 10, 11, 12, 13, 14, 14, 15, 16, 17, 18, 19, 20,
        22, 23, 24, 25, 26, 28, 29, 31, 32, 34, 36, 37, 39, 41, 43, 45,
        47, 50, 52, 54, 56, 58, 61, 63, 65, 67, 70, 72, 74, 77, 80, 83,
        85, 88, 91, 93, 96, 99, 101, 104, 107, 110, 112, 115, 118, 121, 124, 127,
        130, 133, 136, 139, 142, 145, 147, 150, 153, 155, 158, 161, 164, 166, 169, 172,
        174, 177, 180, 182, 185, 187, 189, 192, 194, 196, 198, 200, 203, 205, 207, 209,
        211, 213, 215, 217, 219, 221, 222, 224, 225, 227, 228, 230, 231, 232, 233, 234,
        235, 236, 237, 238, 239, 240, 241, 242, 243, 244, 245, 245, 246, 247, 248, 248,
        249, 250, 250, 251, 251, 251, 252, 252, 252, 253, 253, 253, 253, 254, 254, 254,
        254, 254, 254, 254, 254, 254, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255,
        255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255,
        255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255};

    /// How many of the 256 ranks a density of `percent` lights.
    static constexpr int16_t litRanks(uint8_t percent) { return static_cast<int16_t>(std::min<int>(percent, 100) * 256 / 100); }

    /// How many ranks the edge fades over with `lit` ranks lit: a quarter of them and the ranks dark at most.
    static constexpr uint8_t edge(int16_t lit) { return static_cast<uint8_t>(std::min<int16_t>({kEdge, static_cast<int16_t>(lit / 4), static_cast<int16_t>(256 - lit)})); }

private:
    BeatPhase clock_;   ///< fleet time times `tempo`
};

} // namespace mm
