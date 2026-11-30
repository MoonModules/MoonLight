/// @module PlanesEffect

/// A thin plane sweeping along an axis or spinning around it: a slab on a cube, a line on a panel, a dot on a strip, the rest dark.

#include "doctest.h"
#include "golden_frame.h"
#include "light/effects/PlanesEffect.h"

#include <cstddef>
#include <cstdint>
#include <vector>

using mm::golden::LayerFixture;
using mm::golden::ScopedTestClock;

namespace {

// The lit lights of one frame at `t` ms, as a 0/1 mask in buffer order.
std::vector<uint8_t> litAt(LayerFixture& fx, uint32_t t) {
    fx.tickAt(t);
    const std::vector<uint8_t> bytes = fx.frame();
    std::vector<uint8_t> lit;
    for (size_t i = 0; i + 2 < bytes.size(); i += 3) lit.push_back((bytes[i] | bytes[i + 1] | bytes[i + 2]) ? 1 : 0);
    return lit;
}

size_t count(const std::vector<uint8_t>& lit) {
    size_t n = 0;
    for (uint8_t v : lit) n += v;
    return n;
}

}  // namespace

TEST_CASE("Planes sweeping a cube lights at most two layers at a time, so the volume stays see-through") {
    ScopedTestClock clock(1000);
    mm::PlanesEffect e;
    LayerFixture fx(7, 7, 7);
    fx.add(e);
    fx.layouts.prepare();
    size_t most = 0, least = 343;
    for (uint32_t t = 1000; t < 4000; t += 37) {
        const size_t n = count(litAt(fx, t));
        most = n > most ? n : most;
        least = n < least ? n : least;
    }
    CHECK(most <= 2 * 49);   // the plane between two layers lights both, dimmed
    CHECK(least >= 49);      // and never goes out between them
    fx.layer.removeChild(&e);
}

TEST_CASE("Planes on a strip is one dot running from end to end and back") {
    ScopedTestClock clock(1000);
    mm::PlanesEffect e;
    e.axis = mm::PlanesEffect::kX;
    e.bpm = 60;   // one sweep there and back a second
    LayerFixture fx(30, 1, 1);
    fx.add(e);
    fx.layouts.prepare();
    std::vector<uint8_t> visited(30, 0);
    for (uint32_t t = 1000; t < 2000; t += 10) {
        const std::vector<uint8_t> lit = litAt(fx, t);
        CHECK(count(lit) >= 1);
        CHECK(count(lit) <= 2);
        for (size_t i = 0; i < lit.size(); i++) visited[i] |= lit[i];
    }
    CHECK(count(visited) == 30);   // it reached both ends
    fx.layer.removeChild(&e);
}

TEST_CASE("Planes rotating on a panel draws a line through the center, turning") {
    ScopedTestClock clock(3000);
    mm::PlanesEffect e;
    e.mode = mm::PlanesEffect::kRotate;
    e.axis = mm::PlanesEffect::kZ;
    LayerFixture fx(16, 16);
    fx.add(e);
    fx.layouts.prepare();
    const std::vector<uint8_t> first = litAt(fx, 3000);
    // At 20 bpm a turn takes 3 s, so at 3000 ms the angle is 0 and the normal is x: the line is the two middle columns, top to bottom.
    for (int y = 0; y < 16; y++) {
        CHECK(first[static_cast<size_t>(y) * 16 + 7] == 1);
        CHECK(first[static_cast<size_t>(y) * 16 + 8] == 1);
        CHECK(first[static_cast<size_t>(y) * 16 + 0] == 0);
    }
    CHECK(litAt(fx, 3700) != first);   // and it turns
    fx.layer.removeChild(&e);
}
