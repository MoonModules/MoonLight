/// @module NoiseEffect

#include "doctest.h"
#include "golden_frame.h"
#include "light/effects/NoiseEffect.h"

#include <vector>

namespace {

using mm::NoiseEffect;

/// A grid with Noise on it under a fixed clock, the Effects card's two seated, and the palette put back after.
struct Field {
    mm::golden::ScopedTestClock clock{1000};
    mm::golden::ScopedEffectsCommon common;
    mm::golden::LayerFixture fx;
    NoiseEffect& effect = fx.own<NoiseEffect>();
    mm::Palette saved = *mm::Palettes::active();

    explicit Field(mm::lengthType w, mm::lengthType h = 1, mm::lengthType d = 1) : fx(w, h, d) { fx.add(effect); }
    ~Field() { mm::Palettes::setActiveDirect(saved); }

    /// The frame at `ms` with the card's density at `density` percent, set on the seated values: of two fields alive, the first holds the seat both read.
    std::vector<uint8_t> frameAt(uint32_t ms, uint8_t density = 100) {
        mm::ActiveInstance<mm::EffectsCommon>::active()->density = density;
        fx.tickAt(ms);
        return fx.frame();
    }
    /// How many lights of `frame` are lit.
    static size_t lit(const std::vector<uint8_t>& frame) {
        size_t n = 0;
        for (size_t i = 0; i + 2 < frame.size(); i += 3) n += (frame[i] | frame[i + 1] | frame[i + 2]) != 0;
        return n;
    }
};

}  // namespace

// The Effects card's density is how much of the field shows, from every light down to none, so one control thins any reference effect.
TEST_CASE("Noise lights every light at 100% density, about half at 50% and none at 0%") {
    Field f(32, 32);
    mm::Palette white;
    for (auto& e : white.entry) e = mm::RGB{255, 255, 255};
    mm::Palettes::setActiveDirect(white);
    const size_t lights = 32 * 32;
    CHECK(Field::lit(f.frameAt(1000, 100)) == lights);
    const size_t half = Field::lit(f.frameAt(1000, 50));
    CHECK(half > lights / 4);
    CHECK(half < lights * 3 / 4);
    CHECK(Field::lit(f.frameAt(1000, 0)) == 0);
}

// Lower density only takes lights away: the islands are the brightest part of the same field, and a light at an island's edge dims. Told on a white palette, since the lights lit spread over the palette.
TEST_CASE("Noise at a lower density shows a part of the same field, its edges dimmed") {
    Field f(32, 32);
    mm::Palette white;
    for (auto& e : white.entry) e = mm::RGB{255, 255, 255};
    mm::Palettes::setActiveDirect(white);
    const std::vector<uint8_t> full = f.frameAt(1000, 100), part = f.frameAt(1000, 40);
    size_t dimmed = 0;
    for (size_t i = 0; i < full.size(); i++) {
        CHECK(part[i] <= full[i]);
        dimmed += part[i] != 0 && part[i] < full[i];
    }
    CHECK(dimmed > 0);   // an edge fades in rather than cutting
}

// The edge an island fades over is a quarter of what is lit and what is dark at most, so a small island keeps a full core and a full field has no edge.
TEST_CASE("Noise's edge narrows with the island and is gone on a full field") {
    CHECK(NoiseEffect::litRanks(0) == 0);
    CHECK(NoiseEffect::litRanks(50) == 128);
    CHECK(NoiseEffect::litRanks(100) == 256);
    CHECK(NoiseEffect::litRanks(200) == 256);   // a density past 100% is 100%
    CHECK(NoiseEffect::edge(128) == NoiseEffect::kEdge);
    CHECK(NoiseEffect::edge(24) == 6);
    CHECK(NoiseEffect::edge(250) == 6);
    CHECK(NoiseEffect::edge(256) == 0);
}

// Whatever the density, the lights lit run through the whole palette, so a palette's first and last colors both show: here a palette from red to blue.
TEST_CASE("Noise shows the palette from its first color to its last, at any density") {
    Field f(128, 128);
    f.effect.scale = 64;
    mm::Palette redToBlue;
    for (uint8_t i = 0; i < 16; i++) redToBlue.entry[i] = mm::RGB{static_cast<uint8_t>(255 - i * 17), 0, static_cast<uint8_t>(i * 17)};
    mm::Palettes::setActiveDirect(redToBlue);
    for (const int percent : {100, 50, 15}) {
        CAPTURE(percent);
        const std::vector<uint8_t> frame = f.frameAt(1000, static_cast<uint8_t>(percent));
        size_t red = 0, blue = 0;
        for (size_t i = 0; i + 2 < frame.size(); i += 3) {
            red += frame[i] > 3 * frame[i + 2];    // the palette's first quarter
            blue += frame[i + 2] > 3 * frame[i];   // and its last
        }
        const size_t lit = Field::lit(frame);
        REQUIRE(lit > 0);
        CHECK(red * 8 > lit);   // each end of the palette holds about a quarter of the lights lit
        CHECK(blue * 8 > lit);
    }
}

// The density is a percentage a user reads as one: at 10% a tenth of the lights are lit, at 50% half, on a picture with enough blobs to count.
TEST_CASE("Noise lights the share of its lights the density says") {
    Field f(128, 128);
    f.effect.scale = 64;   // 4,096 blobs, so the share lit is the field's own and not one frame's luck
    for (const int percent : {0, 10, 25, 50, 75, 90, 100}) {
        CAPTURE(percent);
        const size_t lit = Field::lit(f.frameAt(1000, static_cast<uint8_t>(percent)));
        const int share = static_cast<int>(lit * 100 / (128 * 128));
        CAPTURE(share);
        CHECK(share >= percent - 3);
        CHECK(share <= percent + 3);
    }
}

// The Effects card's tempo moves the field, a beat a blob, and 0 holds it still, as every reference effect follows it.
TEST_CASE("Noise moves with the card's tempo and stands still at 0, in both motions") {
    for (uint8_t motion : {NoiseEffect::kMotionDrift, NoiseEffect::kMotionMorph}) {
        Field f(16, 16);
        f.effect.motion = motion;
        f.common.values.tempo = 60;
        CHECK(f.frameAt(1000) != f.frameAt(1500));
        f.common.values.tempo = 0;
        CHECK(f.frameAt(1000) == f.frameAt(1500));
    }
}

// `scale` counts the blobs across the picture's longest side, so more of them change more from a light to the next.
TEST_CASE("Noise's scale sets how many blobs the picture holds") {
    auto roughness = [](uint8_t scale) {
        Field f(64);
        f.effect.scale = scale;
        const std::vector<uint8_t> frame = f.frameAt(1000);
        long sum = 0;
        for (size_t i = 3; i < frame.size(); i++) sum += std::abs(static_cast<int>(frame[i]) - static_cast<int>(frame[i - 3]));
        return sum;
    };
    CHECK(roughness(2) < roughness(16));
}

// The scale is a share of the picture, so a strip twice as long shows the same field in twice the lights: one setting looks alike on every size.
TEST_CASE("Noise shows the same field on a picture of any size") {
    Field small(32), large(64);
    const std::vector<uint8_t> a = small.frameAt(1000), b = large.frameAt(1000);
    for (size_t i = 0; i < 32; i++)
        for (size_t c = 0; c < 3; c++) CHECK(a[i * 3 + c] == b[i * 6 + c]);
}

// A blob spans at least two lights, so a strip too short for the blobs asked shows as many as fit, each still a fade.
TEST_CASE("Noise keeps a blob at least two lights wide") {
    Field most(8), fitting(8);
    most.effect.scale = 255;
    fitting.effect.scale = 4;   // 8 lights hold 4 blobs of two
    CHECK(most.frameAt(1000) == fitting.frameAt(1000));
}

// Drift and morph read the field differently, which is what the control is for.
TEST_CASE("Noise's two motions show different fields") {
    Field drift(24, 24), morph(24, 24);
    morph.effect.motion = NoiseEffect::kMotionMorph;
    CHECK(drift.frameAt(3000) != morph.frameAt(3000));
}

// A layout of no lights gives an empty frame, as any size must.
TEST_CASE("Noise on a grid of no lights draws an empty frame") {
    CHECK(Field(0, 0).frameAt(1000).empty());
}

// A reference effect runs on every layout, the single light and the volume included, and on a strip of thousands.
TEST_CASE("Noise renders a single light, a strip of 3,000 and a cube") {
    CHECK(Field::lit(Field(1).frameAt(1000)) == 1);
    CHECK(Field::lit(Field(1, 3000).frameAt(1000)) == 3000);
    Field cube(8, 8, 8);
    const std::vector<uint8_t> frame = cube.frameAt(1000);
    CHECK(Field::lit(frame) == 512);
    // Drift spends the third axis on depth, so two slices differ; morph shows one field in every slice.
    const size_t slice = 8 * 8 * 3;
    CHECK(std::vector<uint8_t>(frame.begin(), frame.begin() + slice) != std::vector<uint8_t>(frame.begin() + slice, frame.begin() + 2 * slice));
    cube.effect.motion = NoiseEffect::kMotionMorph;
    const std::vector<uint8_t> morph = cube.frameAt(1000);
    CHECK(std::vector<uint8_t>(morph.begin(), morph.begin() + slice) == std::vector<uint8_t>(morph.begin() + slice, morph.begin() + 2 * slice));
}

// The card of a reference effect says which of the Effects card's two it follows, read from what its frame asked for.
TEST_CASE("Noise's card says it follows the tempo and the density") {
    Field f(8, 8);
    f.frameAt(1000);
    REQUIRE(f.effect.status() != nullptr);
    CHECK(std::string(f.effect.status()) == "follows tempo and density");
}

// Disabling an effect clears its status line, so the note is read from the card and comes back with the first frame after.
TEST_CASE("Noise's card says what it follows again after the effect was disabled and enabled") {
    Field f(8, 8);
    f.frameAt(1000);
    REQUIRE(f.effect.status() != nullptr);
    f.effect.release();   // as disabling it does
    REQUIRE(f.effect.status() == nullptr);
    f.frameAt(2000);
    REQUIRE(f.effect.status() != nullptr);
    CHECK(std::string(f.effect.status()) == "follows tempo and density");
}

// The status line is the effect's own first: the note of what it follows leaves a line the effect set itself.
TEST_CASE("the follows note leaves a status line an effect set itself") {
    Field f(8, 8);
    f.effect.setStatus("its own line");
    f.frameAt(1000);
    CHECK(std::string(f.effect.status()) == "its own line");
}
