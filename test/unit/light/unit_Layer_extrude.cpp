/// @module Layer
/// @also RainbowEffect, NoiseEffect, PlasmaEffect, SpiralEffect, FireEffect, ParticlesEffect

#include "doctest.h"

#include <string>
#include <utility>
#include "light/layouts/Layouts.h"
#include "light/layers/Layer.h"
#include "light/layouts/GridLayout.h"
#include "unit/light/effect_grid_sweep.h"   // OneEffectLayer: the layer the status shows on
#include "light/effects/RainbowEffect.h"
#include "light/effects/NoiseEffect.h"
#include "light/effects/PlasmaEffect.h"
#include "light/effects/SpiralEffect.h"
#include "light/effects/FireEffect.h"
#include "light/effects/ParticlesEffect.h"

// Layer::extrude spreads a D2 effect's z=0 slice and a D1 effect's x=0 column across the axes they leave; the other way, a D3 effect on a 2D or 1D layer fills exactly that layer.

// A D2 effect (Rainbow) on a 3D layer writes z=0 once; Layer::extrude copies that slice across every z>0, slices are byte-identical.
// @covers rule:moonlight#dimensionality
TEST_CASE("D2 effect on 3D grid: z-slices are identical (Layer::extrude)") {
    mm::Layouts layouts;
    mm::GridLayout grid;
    grid.width = 8;
    grid.height = 8;
    grid.depth = 4;
    layouts.addChild(&grid);

    mm::Layer layer;
    layer.setLayouts(&layouts);
    layer.setChannelsPerLight(3);

    // Rainbow opts into D2, it writes only z=0 and trusts extrude to fill z. (The framework default is D3; D2 is the opt-in promise.)
    mm::RainbowEffect rainbow;
    layer.addChild(&rainbow);

    layer.applyState();
    layer.tick();

    auto* data = layer.buffer().data();
    const size_t sliceBytes = static_cast<size_t>(grid.width) * grid.height * 3;
    REQUIRE(layer.buffer().bytes() == sliceBytes * grid.depth);

    // Every z>0 slice must byte-equal z=0, proves extrude copied the plane.
    for (mm::lengthType z = 1; z < grid.depth; z++) {
        const uint8_t* z0 = data;
        const uint8_t* zn = data + z * sliceBytes;
        for (size_t i = 0; i < sliceBytes; i++) {
            REQUIRE(zn[i] == z0[i]);
        }
    }
}

// A D1 stub writing a gradient down the x=0 column alone, which extrude spreads across x and then z: the framework's contract, pinned apart from any production D1 effect.
class D1StubEffect : public mm::EffectBase {
public:
    mm::Dim dimensions() const override { return mm::Dim::D1; }
    void tick() MM_NONBLOCKING override {
        uint8_t* buf = buffer();
        mm::lengthType w = width();
        mm::lengthType h = height();
        uint8_t cpl = channelsPerLight();
        for (mm::lengthType y = 0; y < h; y++) {
            size_t offset = static_cast<size_t>(y) * w * cpl;   // the x=0 pixel of row y
            buf[offset + 0] = static_cast<uint8_t>(y * 4);
            buf[offset + 1] = static_cast<uint8_t>(255 - y * 4);
            buf[offset + 2] = 128;
        }
    }
};

// A D1 effect writes the x=0 column; extrude duplicates it across every x and every z-slice.
// @covers rule:moonlight#dimensionality
TEST_CASE("D1 effect on 3D grid: columns and z-slices are identical (Layer::extrude)") {
    mm::Layouts layouts;
    mm::GridLayout grid;
    grid.width = 8;
    grid.height = 4;
    grid.depth = 3;
    layouts.addChild(&grid);

    mm::Layer layer;
    layer.setLayouts(&layouts);
    layer.setChannelsPerLight(3);

    D1StubEffect d1;
    layer.addChild(&d1);

    layer.applyState();
    layer.tick();

    auto* data = layer.buffer().data();
    const size_t cpl = 3;
    const size_t rowBytes = static_cast<size_t>(grid.width) * cpl;
    const size_t sliceBytes = rowBytes * grid.height;

    // Within z=0: in every row, each x>0 pixel equals the x=0 pixel (column spread across x).
    for (mm::lengthType y = 0; y < grid.height; y++) {
        const uint8_t* x0 = data + static_cast<size_t>(y) * rowBytes;   // the x=0 pixel
        for (mm::lengthType x = 1; x < grid.width; x++) {
            const uint8_t* xn = x0 + static_cast<size_t>(x) * cpl;
            for (size_t c = 0; c < cpl; c++) REQUIRE(xn[c] == x0[c]);
        }
    }

    // Across z: every z>0 slice equals z=0 slice.
    for (mm::lengthType z = 1; z < grid.depth; z++) {
        const uint8_t* z0 = data;
        const uint8_t* zn = data + z * sliceBytes;
        for (size_t i = 0; i < sliceBytes; i++) {
            REQUIRE(zn[i] == z0[i]);
        }
    }
}

// --- D3 effects on lower-dimensional layers ---------------------------------
// EffectBase.h's contract: a D3 effect iterates the layer's runtime dimensions (depth 1 means z=0 alone), so Noise and Plasma fill a buffer of the expected size on 2D and 1D layers.

template<typename EffectT>
static void check_d3_on_2d(const char* tag) {
    mm::Layouts layouts;
    mm::GridLayout grid;
    grid.width = 8;
    grid.height = 8;
    grid.depth = 1;  // 2D layer
    layouts.addChild(&grid);

    mm::Layer layer;
    layer.setLayouts(&layouts);
    layer.setChannelsPerLight(3);

    EffectT effect;
    layer.addChild(&effect);

    layer.applyState();
    layer.tick();

    auto* data = layer.buffer().data();
    const size_t expectedBytes = static_cast<size_t>(grid.width) * grid.height * 3;
    REQUIRE_MESSAGE(layer.buffer().bytes() == expectedBytes, tag);

    // Some pixel must be non-zero, confirms the effect actually iterated and wrote (a buffer of all zeros would mean the loop skipped everything).
    bool anyNonZero = false;
    for (size_t i = 0; i < expectedBytes; i++) {
        if (data[i] != 0) { anyNonZero = true; break; }
    }
    REQUIRE_MESSAGE(anyNonZero, tag);
}

template<typename EffectT>
static void check_d3_on_1d(const char* tag) {
    mm::Layouts layouts;
    mm::GridLayout grid;
    grid.width = 16;
    grid.height = 1;  // 1D layer
    grid.depth = 1;
    layouts.addChild(&grid);

    mm::Layer layer;
    layer.setLayouts(&layouts);
    layer.setChannelsPerLight(3);

    EffectT effect;
    layer.addChild(&effect);

    layer.applyState();
    layer.tick();

    auto* data = layer.buffer().data();
    const size_t expectedBytes = static_cast<size_t>(grid.width) * 3;
    REQUIRE_MESSAGE(layer.buffer().bytes() == expectedBytes, tag);

    bool anyNonZero = false;
    for (size_t i = 0; i < expectedBytes; i++) {
        if (data[i] != 0) { anyNonZero = true; break; }
    }
    REQUIRE_MESSAGE(anyNonZero, tag);
}

// NoiseEffect declared D3 still produces a valid image on a depth=1 layer (it honours the runtime depth instead of hardcoding z).
namespace {
/// The status a layer of `w` by `h` shows with the D1 stub on it, and its severity.
std::pair<std::string, mm::MoonModule::Severity> d1StatusOn(mm::lengthType w, mm::lengthType h) {
    D1StubEffect d1;
    mm::sweep::OneEffectLayer one(&d1, w, h);
    const std::pair<std::string, mm::MoonModule::Severity> shown{one.layer.status() ? one.layer.status() : "", one.layer.severity()};
    one.layer.removeChild(&d1);
    return shown;
}
}  // namespace

// A 1D effect runs along y, so a strip laid out as a row lights as one color: the layer says so on its card when the effect is picked.
// @covers rule:moonlight#dimensionality
TEST_CASE("A 1D effect on a layout one light tall warns that 1D runs along y, and on a column it shows the box") {
    const auto row = d1StatusOn(60, 1);
    CHECK(row.second == mm::MoonModule::Severity::Warning);
    CHECK(row.first.find("along y") != std::string::npos);
    const auto column = d1StatusOn(1, 60);
    CHECK(column.second == mm::MoonModule::Severity::Status);
    CHECK(column.first == "1×60×1");
}

TEST_CASE("D3 effect on 2D layer: NoiseEffect produces a valid 2D image") {
    check_d3_on_2d<mm::NoiseEffect>("NoiseEffect on 2D layer");
}

// PlasmaEffect (D3) on a 2D layer same contract: valid 2D image, no buffer overrun.
TEST_CASE("D3 effect on 2D layer: PlasmaEffect produces a valid 2D image") {
    check_d3_on_2d<mm::PlasmaEffect>("PlasmaEffect on 2D layer");
}

// NoiseEffect (D3) on a 1D layer (height=depth=1) writes a valid strip and never overflows.
TEST_CASE("D3 effect on 1D layer: NoiseEffect produces a valid 1D strip") {
    check_d3_on_1d<mm::NoiseEffect>("NoiseEffect on 1D layer");
}

// PlasmaEffect (D3) on a 1D layer same contract: valid 1D strip, no overflow.
TEST_CASE("D3 effect on 1D layer: PlasmaEffect produces a valid 1D strip") {
    check_d3_on_1d<mm::PlasmaEffect>("PlasmaEffect on 1D layer");
}

// --- D2 effects on 3D layers: extrude must fill z ---------------------------
// A D2 effect's z>0 slices come from extrude: z=0 written and every slice filled, on one stateless effect (Checkerboard) and two stateful ones (Fire, Particles).

template<typename EffectT>
static void check_d2_on_3d(const char* tag) {
    mm::Layouts layouts;
    mm::GridLayout grid;
    grid.width = 8;
    grid.height = 8;
    grid.depth = 3;
    layouts.addChild(&grid);

    mm::Layer layer;
    layer.setLayouts(&layouts);
    layer.setChannelsPerLight(3);

    EffectT effect;
    layer.addChild(&effect);

    layer.applyState();
    // Some effects (Fire, particles with random sparks) need a few frames before they reliably produce visible output; one frame is enough for the deterministic effects we test here.
    layer.tick();

    auto* data = layer.buffer().data();
    const size_t sliceBytes = static_cast<size_t>(grid.width) * grid.height * 3;
    REQUIRE_MESSAGE(layer.buffer().bytes() == sliceBytes * grid.depth, tag);

    // Contract: extrude duplicates z=0 across every z>0. Byte-for-byte equal.
    for (mm::lengthType z = 1; z < grid.depth; z++) {
        const uint8_t* z0 = data;
        const uint8_t* zn = data + z * sliceBytes;
        for (size_t i = 0; i < sliceBytes; i++) {
            REQUIRE_MESSAGE(zn[i] == z0[i], tag);
        }
    }
}

// SpiralEffect (D2) on a 3D layer: extrude copies z=0 to every z>0 (stateless D2 contract).
TEST_CASE("D2 effect on 3D layer: Spiral extruded across z") {
    check_d2_on_3d<mm::SpiralEffect>("SpiralEffect on 3D layer");
}

// FireEffect (D2, stateful, heat buffer sized to w×h) extrudes cleanly across z on a 3D layer.
TEST_CASE("D2 effect on 3D layer: Fire extruded across z (heat sized to w*h)") {
    check_d2_on_3d<mm::FireEffect>("FireEffect on 3D layer");
}

// ParticlesEffect (D2, stateful, trail sized to w×h×cpl) extrudes cleanly across z on a 3D layer.
TEST_CASE("D2 effect on 3D layer: Particles extruded across z (trail sized to w*h*cpl)") {
    check_d2_on_3d<mm::ParticlesEffect>("ParticlesEffect on 3D layer");
}
