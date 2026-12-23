/// @module ProjectionModifier
/// @also Layer, ModifierBase, RubiksCubeEffect

#include "doctest.h"
#include "light/layers/Layer.h"
#include "light/modifiers/ProjectionModifier.h"
#include "light/effects/RubiksCubeEffect.h"
#include "light/effects/EffectBase.h"
#include "golden_frame.h"   // LayerFixture, the shared grid and layer

#include <set>
#include <cstring>

// A projection gives the effects a cube of their own and shows it on the panel: these pin the box the effects see, and where the cube lands on the frame.

namespace {

// Lights the cells `lit` picks in whatever box the layer gives it, white, and records that box.
enum class Lit : uint8_t { kNone, kCenter, kAll };
class BoxEffect : public mm::EffectBase {
public:
    Lit lit = Lit::kNone;
    mm::Coord3D seen{};
    void tick() MM_NONBLOCKING override {
        seen = {width(), height(), depth()};
        uint8_t* buf = buffer();
        if (!buf) return;
        const uint8_t cpl = channelsPerLight();
        for (mm::lengthType z = 0; z < seen.z; z++)
            for (mm::lengthType y = 0; y < seen.y; y++)
                for (mm::lengthType x = 0; x < seen.x; x++) {
                    const bool center = 2 * x + 1 == seen.x && 2 * y + 1 == seen.y && 2 * z + 1 == seen.z;
                    const uint8_t v = lit == Lit::kAll || (lit == Lit::kCenter && center) ? 255 : 0;
                    std::memset(buf + mm::Coord3D{x, y, z}.indexIn(seen) * cpl, v, cpl);
                }
    }
};

// A panel of `w` × `h` showing a cube of `size` through a still camera.
struct Projected {
    mm::golden::LayerFixture fx;
    BoxEffect& effect = fx.own<BoxEffect>();
    mm::ProjectionModifier& projection = fx.own<mm::ProjectionModifier>();
    Projected(mm::lengthType w, mm::lengthType h, uint8_t size) : fx(w, h) {
        projection.size = size;
        fx.add(effect);
        fx.add(projection);
    }
    // The frame's light at (x, y), its first channel.
    uint8_t at(mm::lengthType x, mm::lengthType y) const {
        return fx.layer.buffer().data()[(static_cast<size_t>(y) * fx.layer.width() + x) * fx.layer.channelsPerLight()];
    }
};

}  // namespace

TEST_CASE("ProjectionModifier gives the effects a cube of its size while the frame stays the panel") {
    Projected p(32, 16, 10);
    p.fx.tickAt(0);
    CHECK(p.effect.seen == mm::Coord3D{10, 10, 10});
    CHECK(p.fx.layer.width() == 32);
    CHECK(p.fx.layer.height() == 16);
    CHECK(p.fx.layer.depth() == 1);
}

TEST_CASE("ProjectionModifier switched off gives the effects the panel back") {
    Projected p(32, 16, 10);
    p.projection.setEnabled(false);
    p.fx.layer.applyState();
    p.fx.tickAt(0);
    CHECK(p.effect.seen == mm::Coord3D{32, 16, 1});
}

TEST_CASE("ProjectionModifier shows an empty cube as a dark panel") {
    Projected p(16, 16, 8);
    p.fx.tickAt(0);
    for (mm::lengthType y = 0; y < 16; y++)
        for (mm::lengthType x = 0; x < 16; x++) CHECK(p.at(x, y) == 0);
}

TEST_CASE("ProjectionModifier shows the cube's center light on the panel's center") {
    Projected p(15, 15, 5);
    p.effect.lit = Lit::kCenter;
    p.fx.tickAt(0);
    CHECK(p.at(7, 7) > 0);
    CHECK(p.at(0, 0) == 0);
    CHECK(p.at(14, 14) == 0);
}

TEST_CASE("ProjectionModifier shows a full cube centered, inside the panel, nearer faces brighter") {
    Projected p(32, 32, 8);
    p.effect.lit = Lit::kAll;
    p.fx.tickAt(0);
    int minX = 32, maxX = -1, minY = 32, maxY = -1;
    for (int y = 0; y < 32; y++)
        for (int x = 0; x < 32; x++) {
            if (!p.at(x, y)) continue;
            minX = x < minX ? x : minX; maxX = x > maxX ? x : maxX;
            minY = y < minY ? y : minY; maxY = y > maxY ? y : maxY;
        }
    REQUIRE(maxX >= 0);
    CHECK(minX > 0);       // the cube's diagonal spans the panel, so a turned cube stays inside it
    CHECK(maxX < 31);
    CHECK(minY > 0);
    CHECK(maxY < 31);
    CHECK(std::abs((minX + maxX) - 31) <= 1);   // centered across, the camera at a corner
    CHECK(p.at(16, 16) > 0);
    CHECK(p.at(16, minY + 1) < p.at(16, (minY + maxY) / 2));   // the top's far edge lies further back than the corner nearest the camera
}

TEST_CASE("ProjectionModifier shows a Rubik's cube as three faces of three colors and more") {
    mm::golden::LayerFixture fx(64, 64);
    auto& cube = fx.own<mm::RubiksCubeEffect>();
    cube.randomTurning = false;
    auto& projection = fx.own<mm::ProjectionModifier>();
    fx.add(cube);
    fx.add(projection);
    fx.tickAt(0);
    std::set<uint32_t> colors;
    const uint8_t* b = fx.layer.buffer().data();
    for (size_t i = 0; i < 64 * 64; i++) {
        const uint8_t* c = b + i * 3;
        if (c[0] || c[1] || c[2]) colors.insert((uint32_t{c[0]} << 16) | (uint32_t{c[1]} << 8) | c[2]);
    }
    CHECK(colors.size() >= 3);
}
