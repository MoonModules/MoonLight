/// @module LissajousEffect

/// A comet on a Lissajous curve, one algorithm on every layout: a thin unbroken line on a panel, one sweeping bar on a strip, a lit single light, a thin knot in a cube, a dot at a density of 0 and the whole figure at 100%.

#include "doctest.h"
#include "golden_frame.h"
#include "light/effects/LissajousEffect.h"

#include <cstddef>
#include <cstdint>
#include <vector>

using mm::golden::LayerFixture;
using mm::golden::ScopedEffectsCommon;
using mm::golden::ScopedTestClock;
using mm::LissajousEffect;

namespace {

// Which lights of the fixture's frame at `t` ms show any color.
std::vector<bool> litAt(LayerFixture& fx, uint32_t t) {
    fx.tickAt(t);
    const std::vector<uint8_t> bytes = fx.frame();
    std::vector<bool> lit(bytes.size() / 3);
    for (size_t i = 0; i < lit.size(); i++) lit[i] = (bytes[i * 3] | bytes[i * 3 + 1] | bytes[i * 3 + 2]) != 0;
    return lit;
}

size_t count(const std::vector<bool>& lit) {
    size_t n = 0;
    for (const bool b : lit) n += b ? 1 : 0;
    return n;
}

// The index of (x, y, z) on a w x h x d grid, or -1 outside it.
int indexOf(int x, int y, int z, int w, int h, int d) {
    const bool inside = x >= 0 && y >= 0 && z >= 0 && x < w && y < h && z < d;
    return inside ? x + y * w + z * w * h : -1;
}

// Clear the lit group `start` belongs to, a light touching its 26 neighbors.
void clearGroup(std::vector<bool>& lit, int start, int w, int h, int d) {
    std::vector<int> stack{start};
    lit[start] = false;
    while (!stack.empty()) {
        const int i = stack.back();
        stack.pop_back();
        for (int n = 0; n < 27; n++) {
            const int j = indexOf(i % w + n % 3 - 1, (i / w) % h + (n / 3) % 3 - 1, i / (w * h) + n / 9 - 1, w, h, d);
            if (j < 0 || !lit[j]) continue;
            lit[j] = false;
            stack.push_back(j);
        }
    }
}

// The lit lights' groups on a w x h x d grid: an unbroken line is one.
size_t groups(std::vector<bool> lit, int w, int h, int d) {
    size_t n = 0;
    for (int i = 0; i < static_cast<int>(lit.size()); i++) {
        if (!lit[i]) continue;
        n++;
        clearGroup(lit, i, w, h, d);
    }
    return n;
}

// Whether any light of a w x h x d grid is lit where `on(x, y, z)` holds.
template <typename On>
bool anyLit(const std::vector<bool>& lit, int w, int h, On on) {
    for (int i = 0; i < static_cast<int>(lit.size()); i++)
        if (lit[i] && on(i % w, (i / w) % h, i / (w * h))) return true;
    return false;
}

// A Lissajous on a fresh grid, with its controls set by `set`.
template <typename Set>
void lissajousOn(LayerFixture& fx, Set set) {
    LissajousEffect& e = fx.own<LissajousEffect>();
    set(e);
    fx.add(e);
    fx.layouts.prepare();
}

}  // namespace

TEST_CASE("Lissajous on a panel draws a thin unbroken line, the whole figure at a density of 100%") {
    ScopedEffectsCommon common;
    ScopedTestClock clock(1000);
    for (const uint32_t t : {1000u, 7300u, 25000u}) {
        LayerFixture fx(32, 32);
        common.values.density = 100;
        lissajousOn(fx, [](LissajousEffect&) {});
        const std::vector<bool> lit = litAt(fx, t);
        CAPTURE(t);
        CHECK(count(lit) > 60);     // a closed 3:2 figure across 32 x 32 runs well over a hundred lights
        CHECK(count(lit) < 400);    // and stays a line, not a field
        CHECK(groups(lit, 32, 32, 1) == 1);
    }
}

TEST_CASE("Lissajous lights the density's share of the curve: a dot at 0, more at 50%, most at 100%") {
    ScopedEffectsCommon common;
    ScopedTestClock clock(1000);
    size_t lit[3];
    const uint8_t densities[3] = {0, 50, 100};
    for (int i = 0; i < 3; i++) {
        LayerFixture fx(32, 32);
        common.values.density = densities[i];
        lissajousOn(fx, [](LissajousEffect&) {});
        lit[i] = count(litAt(fx, 3000));
    }
    CHECK(lit[0] >= 1);
    CHECK(lit[0] <= 6);
    CHECK(lit[1] > lit[0]);
    CHECK(lit[2] > lit[1]);
}

TEST_CASE("Lissajous on a strip lights one sweeping bar, not the whole strip") {
    ScopedEffectsCommon common;
    ScopedTestClock clock(1000);
    for (const uint32_t t : {1000u, 4000u, 9000u}) {
        LayerFixture fx(1, 64);   // a strip runs along y
        common.values.density = 6;
        lissajousOn(fx, [](LissajousEffect&) {});
        const std::vector<bool> lit = litAt(fx, t);
        CAPTURE(t);
        CHECK(count(lit) >= 1);
        CHECK(count(lit) < 64);
        CHECK(groups(lit, 1, 64, 1) == 1);
    }
}

TEST_CASE("Lissajous on a single light lights it, the curve passing through its one cell always") {
    ScopedEffectsCommon common;
    ScopedTestClock clock(1000);
    LayerFixture fx(1, 1);
    common.values.density = 0;
    lissajousOn(fx, [](LissajousEffect&) {});
    CHECK(count(litAt(fx, 2000)) == 1);
}

TEST_CASE("Lissajous in a cube draws a thin unbroken knot through the volume") {
    ScopedEffectsCommon common;
    ScopedTestClock clock(1000);
    LayerFixture fx(16, 16, 16);
    common.values.density = 100;
    lissajousOn(fx, [](LissajousEffect&) {});
    const std::vector<bool> lit = litAt(fx, 5000);
    CHECK(count(lit) > 40);
    CHECK(count(lit) < 4096 / 10);   // a line through the volume, under a tenth of the voxels
    CHECK(groups(lit, 16, 16, 16) == 1);
    // It reaches into depth: the front and the back layers are both lit.
    CHECK(anyLit(lit, 16, 16, [](int, int, int z) { return z == 0; }));
    CHECK(anyLit(lit, 16, 16, [](int, int, int z) { return z == 15; }));
}

TEST_CASE("Lissajous on a 0x0x0 grid renders nothing and does not crash") {
    ScopedTestClock clock(1000);
    LayerFixture fx(0, 0, 0);
    lissajousOn(fx, [](LissajousEffect&) {});
    CHECK(count(litAt(fx, 1000)) == 0);
}

TEST_CASE("Lissajous at a high frequency ratio keeps its line unbroken and reaches every edge") {
    ScopedEffectsCommon common;
    ScopedTestClock clock(1000);
    LayerFixture fx(32, 32);
    common.values.density = 100;
    lissajousOn(fx, [](LissajousEffect& e) { e.xFrequency = 8; e.yFrequency = 1; });
    const std::vector<bool> lit = litAt(fx, 4000);
    CHECK(groups(lit, 32, 32, 1) == 1);
    CHECK(anyLit(lit, 32, 32, [](int x, int, int) { return x == 0; }));
    CHECK(anyLit(lit, 32, 32, [](int x, int, int) { return x == 31; }));
    CHECK(anyLit(lit, 32, 32, [](int, int y, int) { return y == 0; }));
    CHECK(anyLit(lit, 32, 32, [](int, int y, int) { return y == 31; }));
}

TEST_CASE("Lissajous in a cube with a fast z keeps its knot unbroken through the volume") {
    ScopedEffectsCommon common;
    ScopedTestClock clock(1000);
    LayerFixture fx(16, 16, 16);
    common.values.density = 100;
    lissajousOn(fx, [](LissajousEffect& e) { e.zFrequency = 8; });
    const std::vector<bool> lit = litAt(fx, 4000);
    CHECK(groups(lit, 16, 16, 16) == 1);
    CHECK(anyLit(lit, 16, 16, [](int, int, int z) { return z == 0; }));
    CHECK(anyLit(lit, 16, 16, [](int, int, int z) { return z == 15; }));
}

TEST_CASE("Lissajous draws the same picture when memory refuses its chord table, each light computing its row's chords") {
    struct CapGuard { ~CapGuard() { mm::platform::setTestMaxAllocBlock(0); } } guard;
    ScopedTestClock clock(1000);
    LayerFixture held(32, 32);
    LissajousEffect& e = held.own<LissajousEffect>();
    e.yFrequency = 3;
    held.add(e);
    held.tickAt(3000);
    CHECK(e.dynamicBytes() > 0);   // the table is in use
    const std::vector<uint8_t> withTable = held.frame();

    LayerFixture refused(32, 32);
    LissajousEffect& r = refused.own<LissajousEffect>();
    mm::platform::setTestNowMs(1000);   // added at the first one's time, so both run the same elapsed time
    refused.add(r);
    r.yFrequency = 3;                        // a larger table than the one it holds
    mm::platform::setTestMaxAllocBlock(1);   // every allocation refused while the effect prepares for it
    r.prepare();
    mm::platform::setTestMaxAllocBlock(0);
    refused.tickAt(3000);
    CHECK(r.frame().chords == nullptr);   // each light computed its row's chords
    CHECK(refused.frame() == withTable);
}

TEST_CASE("Lissajous colors a light left of the picture as its first row, reading no row before the table") {
    ScopedEffectsCommon common;
    ScopedTestClock clock(1000);
    LayerFixture fx(16, 16);
    LissajousEffect& e = fx.own<LissajousEffect>();
    common.values.density = 100;
    fx.add(e);
    fx.tickAt(2000);
    const LissajousEffect::Frame f = e.frame();
    REQUIRE(f.chords != nullptr);
    // A wall's origin can trail a moved device by a second, so a coordinate can be negative: the row, along y here, holds to the first.
    for (int16_t x = 0; x < 16; x++) {
        const mm::RGB first = LissajousEffect::light(mm::Coord3D{x, 0, 0}, f);
        for (int16_t y = -40; y < 0; y++) {
            const mm::RGB before = LissajousEffect::light(mm::Coord3D{x, y, 0}, f);
            CHECK((before.r == first.r && before.g == first.g && before.b == first.b));
        }
    }
}
