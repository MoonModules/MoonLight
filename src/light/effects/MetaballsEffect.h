#pragma once

#include "core/util/math16.h"            // BeatPhase: the phase of fleet time at a rate
#include "light/effects/EffectBase.h"

namespace mm {

/// Blobs orbit and merge smoothly, where the summed field of all balls picks each pixel's color and brightness.
/// @card MetaballsEffect.gif
///
/// Each ball contributes a field that falls off with distance, and the sum picks the color. Where two balls approach, their fields add and the blobs appear to merge.
///
/// `mode` lava is the lava lamp: up to three blobs on slow rising orbits, the field indexing the palette at full brightness, so a palette dark at its low end keeps the gaps dark. Set `bpm` near 8, `radius` near 36 and `intensity` near 200 for the lamp's own pace.
///
/// @attribution David Jupijn
class MetaballsEffect : public EffectBase {
public:
    /// Catalog tags: MoonLight origin, David Jupijn and Rising Step.
    const char* tags() const override { return "💫🦅"; }
    /// Iterates y and x, which extrude fills through a volume.
    Dim dimensions() const override { return Dim::D2; }

    /// How fast the balls orbit.
    uint8_t bpm = 30;
    /// How far each blob's influence reaches.
    uint8_t radius = 28;
    /// How many balls orbit.
    uint8_t count = 4;
    /// Rotates the palette index.
    uint8_t hue_shift = 0;
    /// The field's gain; a lower one keeps merged blobs from saturating.
    uint8_t intensity = 255;
    /// The look: balls that merge, or lava, the lamp's slow blobs.
    uint8_t mode = kBalls;

    /// The looks: balls reads the field as palette index and brightness, lava as the palette index alone on the lamp's own orbits.
    enum Mode : uint8_t { kBalls, kLava, kModeCount };

    /// The orbit table's size, and so the ball count's ceiling.
    static constexpr uint8_t MAX_BALLS = 8;
    /// How many blobs the lava lamp's orbits hold.
    static constexpr uint8_t LAVA_BLOBS = 3;

    /// Publish the look, the orbit speed, the ball size and count, the palette shift and the gain.
    void defineControls() override {
        static constexpr const char* kModes[] = {"balls", "lava"};
        controls_.addSelect("mode", mode, kModes, kModeCount);
        controls_.addControl("bpm", bpm, 1, 255);
        controls_.addControl("radius", radius, 4, 255);
        controls_.addControl("count", count, 1, MAX_BALLS);
        controls_.addControl("hue_shift", hue_shift, 0, 255);
        controls_.addControl("intensity", intensity, 1, 255);
    }

    /// This effect's own orbits, at class scope since a static local is flagged in a nonblocking function.
    static constexpr draw::BlobPath BLOB_PATHS[MAX_BALLS] = {
        {1,   0,  64}, {2,  30,  94}, {3,  60, 124}, {1, 120, 184},
        {2, 160,  16}, {3, 200, 210}, {1,  90, 150}, {2, 220,  40},
    };
    /// The orbits that make the field a lava lamp.
    static constexpr draw::BlobPath LAVA_PATHS[LAVA_BLOBS] = {
        {1,   0,  64},
        {2,  80, 200},
        {1, 160, 100},
    };

    /// The field under the gain, as 256ths, multiplied in 64 bits: the result is at most the field, and keeps every bit the palette index reads.
    static constexpr uint32_t gained(uint32_t field, uint32_t gain) {
        return static_cast<uint32_t>((static_cast<uint64_t>(field) * gain) >> 8);
    }

    /// Place each ball on its orbit, then color every pixel by the summed field.
    void tick() MM_NONBLOCKING override {
        uint8_t* buf = buffer();
        lengthType w = width();
        lengthType h = height();
        uint8_t cpl = channelsPerLight();
        uint32_t now = elapsed();
        // BeatPhase keeps its numerator wide until the read, so a fast frame cannot round to zero.
        phase_.advanceTo(now, bpm);
        const uint8_t t = static_cast<uint8_t>(phase_.phase(256));

        const bool lava = mode == kLava;
        const uint8_t most = lava ? LAVA_BLOBS : MAX_BALLS;
        const uint8_t n = count < most ? count : most;
        int16_t bx[MAX_BALLS] = {};
        int16_t by[MAX_BALLS] = {};
        draw::blobCenters(lava ? LAVA_PATHS : BLOB_PATHS, n, t, w, h, bx, by);
        const uint32_t gain = static_cast<uint32_t>(intensity) + 1;   // 256 at the top, the field as it is

        // The field's strength, which falls off with the squared distance.
        int32_t r2 = static_cast<int32_t>(radius) * radius;

        for (lengthType y = 0; y < h; y++) {
            uint8_t* row = buf + static_cast<size_t>(y) * w * cpl;
            for (lengthType x = 0; x < w; x++) {
                const uint32_t field = gained(draw::blobField(x, y, bx, by, n, r2), gain);
                const uint8_t level = field > 255 ? 255 : static_cast<uint8_t>(field);
                // Lava reads the field as the palette index alone, so the palette's low end colors the gaps; balls reads it as the brightness too.
                const RGB c = lava ? colorFromPalette(*Palettes::active(), static_cast<uint8_t>(level + hue_shift))
                                   : colorFromPalette(*Palettes::active(), static_cast<uint8_t>((field >> 1) + hue_shift), level);

                if (cpl >= 1) row[0] = c.r;
                if (cpl >= 2) row[1] = c.g;
                if (cpl >= 3) row[2] = c.b;
                row += cpl;
            }
        }
    }

private:
    BeatPhase phase_;   ///< the orbit clock
};

} // namespace mm
