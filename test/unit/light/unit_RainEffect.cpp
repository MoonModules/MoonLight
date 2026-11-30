/// @module RainEffect

/// Rain on a 7x7x7 cube: drops fall down their columns and splash on the floor, few at a time, so the cube stays see-through.

#include "doctest.h"
#include "golden_frame.h"
#include "light/effects/RainEffect.h"

#include <cstddef>
#include <cstdint>
#include <vector>

using mm::golden::LayerFixture;
using mm::golden::ScopedTestClock;

namespace {

// The share of lit voxels on a 7x7x7 cube over `frames` frames 50 ms apart, in percent.
int litPercent(uint8_t density, bool splash, int frames) {
    ScopedTestClock clock(1000);
    mm::RainEffect e;
    e.density = density;
    e.splash = splash;
    LayerFixture fx(7, 7, 7);
    fx.add(e);
    fx.layouts.prepare();
    size_t lit = 0, total = 0;
    for (int f = 0; f < frames; f++) {
        fx.tickAt(1000 + static_cast<uint32_t>(f) * 50);
        const std::vector<uint8_t> bytes = fx.frame();
        for (size_t i = 0; i + 2 < bytes.size(); i += 3) { total++; if (bytes[i] | bytes[i + 1] | bytes[i + 2]) lit++; }
    }
    fx.layer.removeChild(&e);
    return total ? static_cast<int>(lit * 100 / total) : 0;
}

}  // namespace

TEST_CASE("Rain at its default density lights a sparse share of a cube, so the volume stays see-through") {
    const int pct = litPercent(40, true, 80);
    CHECK(pct >= 2);
    CHECK(pct <= 20);
}

TEST_CASE("Rain falls from the top row, y 0, and splashes on the bottom row, the floor every effect stands on") {
    ScopedTestClock clock(1000);
    mm::RainEffect e;
    e.density = 255;   // every column rains, so each row sees the same drops and only the splash tells the floor apart
    e.tail = 0;
    LayerFixture fx(7, 7, 7);
    fx.add(e);
    fx.layouts.prepare();
    std::vector<size_t> litPerRow(7, 0);
    for (int f = 0; f < 200; f++) {
        fx.tickAt(1000 + static_cast<uint32_t>(f) * 23);
        const std::vector<uint8_t> bytes = fx.frame();
        for (size_t i = 0; i + 2 < bytes.size(); i += 3)
            if (bytes[i] | bytes[i + 1] | bytes[i + 2]) litPerRow[(i / 3 / 7) % 7]++;   // buffer order: x fastest, then y
    }
    CHECK(litPerRow[6] > litPerRow[0] * 2);   // the splash rings land on the bottom row
    CHECK(litPerRow[0] > 0);                  // and the drops start at the top
    fx.layer.removeChild(&e);
}

TEST_CASE("Rain's density sets how many columns rain, so a denser shower lights more of the cube") {
    CHECK(litPercent(200, false, 80) > litPercent(40, false, 80));
}
