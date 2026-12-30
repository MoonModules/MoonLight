/// @module TwinkleEffect

/// Lights twinkling on their own clocks: the share that twinkles, twinkles moving from cycle to cycle, the curve over a cycle, the floor's fixed glow, and a light that is the same wherever the rest of the layout is.

#include "doctest.h"
#include "golden_frame.h"
#include "light/effects/TwinkleEffect.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <set>
#include <vector>

using mm::golden::LayerFixture;
using mm::golden::ScopedEffectsCommon;
using mm::golden::ScopedTestClock;
using mm::TwinkleEffect;

namespace {

// The lights of one w x h frame at `t` ms that show any color.
size_t litAt(LayerFixture& fx, uint32_t t) {
    fx.tickAt(t);
    const std::vector<uint8_t> bytes = fx.frame();
    size_t n = 0;
    for (size_t i = 0; i + 2 < bytes.size(); i += 3) n += (bytes[i] | bytes[i + 1] | bytes[i + 2]) ? 1 : 0;
    return n;
}

// A Twinkle on a fresh w x h grid, with its controls set by `set`.
template <typename Set>
TwinkleEffect& twinkleOn(LayerFixture& fx, Set set) {
    TwinkleEffect& e = fx.own<TwinkleEffect>();
    set(e);
    fx.add(e);
    fx.layouts.prepare();
    return e;
}

}  // namespace

TEST_CASE("Twinkle lights the density's share of the lights, and none at density 0") {
    ScopedEffectsCommon common;
    ScopedTestClock clock(1000);
    LayerFixture full(32, 32);
    common.values.density = 50;
    twinkleOn(full, [](TwinkleEffect& e) { e.mode = TwinkleEffect::kTwinklecat; });   // twinklecat is lit all its cycle but its last step
    const size_t lit = litAt(full, 1000);
    CHECK(lit > 400);   // half of 1,024
    CHECK(lit < 624);

    LayerFixture none(32, 32);
    common.values.density = 0;
    twinkleOn(none, [](TwinkleEffect& e) { e.floor = 255; });
    CHECK(litAt(none, 1000) == 0);
}

TEST_CASE("Twinkle keeps each light's color, so with every light glowing at the full floor the picture holds still") {
    ScopedEffectsCommon common;
    ScopedTestClock clock(1000);
    LayerFixture fx(16, 16);
    common.values.density = 100;
    twinkleOn(fx, [](TwinkleEffect& e) { e.floor = 255; });
    fx.tickAt(1000);
    const std::vector<uint8_t> first = fx.frame();
    fx.tickAt(61000);
    CHECK(fx.frame() == first);
}

TEST_CASE("Twinkle draws a light the same on a small grid and inside a larger one, since a light reads only its own place") {
    ScopedTestClock clock(1000);
    LayerFixture small(8, 8), large(16, 16);
    twinkleOn(small, [](TwinkleEffect& e) { e.mode = TwinkleEffect::kTwinklefox; });
    twinkleOn(large, [](TwinkleEffect& e) { e.mode = TwinkleEffect::kTwinklefox; });
    for (uint32_t t : {1000u, 2345u, 9999u}) {
        small.tickAt(t);
        large.tickAt(t);
        const std::vector<uint8_t> a = small.frame(), b = large.frame();
        for (size_t y = 0; y < 8; y++) CHECK(std::equal(a.begin() + y * 24, a.begin() + y * 24 + 24, b.begin() + y * 48));   // a row of 8 lights, 3 bytes each
    }
}

TEST_CASE("Twinkle's lights keep no step: at one moment the twinklers stand at many brightnesses") {
    ScopedEffectsCommon common;
    ScopedTestClock clock(1000);
    LayerFixture fx(16, 16);
    common.values.density = 100;
    twinkleOn(fx, [](TwinkleEffect& e) { e.mode = TwinkleEffect::kColortwinkles; });
    fx.tickAt(5000);
    const std::vector<uint8_t> bytes = fx.frame();
    std::set<unsigned> levels;
    for (size_t i = 0; i + 2 < bytes.size(); i += 3) levels.insert(static_cast<unsigned>(bytes[i]) + bytes[i + 1] + bytes[i + 2]);
    CHECK(levels.size() > 64);
}

TEST_CASE("Twinkle's curves: random flashes an eighth of the cycle, twinklecat fades the whole cycle, colortwinkles rises and falls evenly, twinklefox swells fast and fades slow") {
    CHECK(TwinkleEffect::curve(TwinkleEffect::kRandom, 0) == 255);
    CHECK(TwinkleEffect::curve(TwinkleEffect::kRandom, 32) == 0);
    CHECK(TwinkleEffect::curve(TwinkleEffect::kRandom, 200) == 0);
    CHECK(TwinkleEffect::curve(TwinkleEffect::kTwinklecat, 0) == 255);
    CHECK(TwinkleEffect::curve(TwinkleEffect::kTwinklecat, 255) == 0);
    CHECK(TwinkleEffect::curve(TwinkleEffect::kColortwinkles, 0) == 0);
    CHECK(TwinkleEffect::curve(TwinkleEffect::kColortwinkles, 127) == 254);
    CHECK(TwinkleEffect::curve(TwinkleEffect::kTwinklefox, 85) == 255);
    CHECK(TwinkleEffect::curve(TwinkleEffect::kTwinklefox, 0) == 0);
    CHECK(TwinkleEffect::curve(TwinkleEffect::kTwinklefox, 255) < 8);
}

TEST_CASE("Twinkle's floor keeps the density's share of lights glowing between their twinkles") {
    ScopedEffectsCommon common;
    ScopedTestClock clock(1000);
    LayerFixture dark(16, 16), floored(16, 16);
    common.values.density = 100;
    twinkleOn(dark, [](TwinkleEffect& e) { e.mode = TwinkleEffect::kRandom; });
    twinkleOn(floored, [](TwinkleEffect& e) { e.mode = TwinkleEffect::kRandom; e.floor = 40; });
    const size_t darkLit = litAt(dark, 3000), flooredLit = litAt(floored, 3000);
    CHECK(darkLit < 128);      // random mode: a flash an eighth of each cycle
    CHECK(flooredLit > 240);   // every twinkler of 256 glows between its flashes, all but the palette's black
}

TEST_CASE("Twinkle's twinkles land on other lights from cycle to cycle") {
    ScopedEffectsCommon common;
    ScopedTestClock clock(1000);
    LayerFixture fx(16, 16);
    common.values.density = 25;
    common.values.tempo = 120;
    twinkleOn(fx, [](TwinkleEffect& e) { e.mode = TwinkleEffect::kTwinklecat; });
    std::vector<std::set<size_t>> lit;
    for (uint32_t t : {1000u, 21000u}) {   // twenty seconds apart: twenty cycles and more at a tempo of 120, two beats a cycle
        fx.tickAt(t);
        const std::vector<uint8_t> bytes = fx.frame();
        std::set<size_t> on;
        for (size_t i = 0; i + 2 < bytes.size(); i += 3)
            if (bytes[i] | bytes[i + 1] | bytes[i + 2]) on.insert(i / 3);
        lit.push_back(on);
    }
    size_t same = 0;
    for (size_t i : lit[0]) same += lit[1].count(i);
    CHECK(same < lit[0].size() / 2);   // most of the first moment's twinklers are elsewhere twenty seconds on
}
