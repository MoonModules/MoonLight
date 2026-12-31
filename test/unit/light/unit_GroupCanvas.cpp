/// @module Layouts
/// @also Layer, RainEffect, PlanesEffect, LinesEffect, TruchetEffect, RaymarchEffect, PlasmaEffect, SphereMoveEffect, LissajousEffect, GradientEffect, NoiseEffect, RipplesEffect, BouncingBallsEffect, PaintBrushEffect, TwinkleEffect, MoonLiveEffect

/// A device placed in a wall of several, its position and the wall's size on its Layouts: a region effect's tiles rendered apart, each only its own lights, equal the whole wall rendered at once, and a mirrored effect draws as it always has.

#include "doctest.h"
#include "light/effects/BouncingBallsEffect.h"
#include "golden_frame.h"
#include "light/effects/LinesEffect.h"
#include "light/effects/LissajousEffect.h"
#include "light/effects/PaintBrushEffect.h"
#include "light/effects/PlanesEffect.h"
#include "light/effects/PlasmaEffect.h"
#include "light/effects/GradientEffect.h"
#include "light/effects/NoiseEffect.h"
#include "light/effects/RainEffect.h"
#include "light/effects/RaymarchEffect.h"
#include "light/effects/RipplesEffect.h"
#include "light/effects/SphereMoveEffect.h"
#include "light/effects/TruchetEffect.h"
#include "MoonLiveEffectScene.h"
#include "moonlive_script_files.h"   // scriptRoot, readText: the shipped scripts as files
#include "core/services/AudioService.h"
#include "core/util/ModuleFactory.h"
#include "module_types.h"

#include <algorithm>
#include <cstring>
#include <string>
#include <memory>
#include <vector>

using namespace mm;
using mm::golden::LayerFixture;
using mm::golden::ScopedTestClock;

namespace {

constexpr lengthType kTile = 16;   ///< one bench board's panel
constexpr int kTiles = 3;          ///< the 3x3 wall
constexpr lengthType kWall = kTile * kTiles;

/// A device's size, its place in the wall and the wall's size, 0 for a device alone; the depth axis defaults to a flat panel in a flat wall.
struct Spot {
    lengthType w, h, x, y, wallW, wallH;
    lengthType d = 1, z = 0, wallD = 1;
};

bool anyLit(const std::vector<uint8_t>& bytes) {
    return std::ranges::any_of(bytes, [](uint8_t b) { return b != 0; });
}

/// Render `frames` ticks 20 ms apart of `effect` on a device at `at`, and return its bytes.
std::vector<uint8_t> renderAt(MoonModule& effect, Spot at, uint16_t frames) {
    LayerFixture fx(at.w, at.h, at.d);
    Devices devices;   // the wall the group sync would derive, set as it would set it
    devices.setWall(WallPlace{0, 0, 0, static_cast<uint16_t>(at.wallW), static_cast<uint16_t>(at.wallH), static_cast<uint16_t>(at.wallD)});
    fx.layouts.useDevices(&devices);
    fx.layouts.superSync = at.wallW > 0;
    fx.layouts.positionX = at.x;
    fx.layouts.positionY = at.y;
    fx.layouts.positionZ = at.z;
    fx.add(effect);
    fx.layouts.prepare();   // its own size, which the place carries
    for (uint16_t f = 0; f < frames; f++) fx.tickAt(1000 + static_cast<uint32_t>(f) * 20);
    std::vector<uint8_t> bytes = fx.frame();
    fx.layer.removeChild(&effect);
    return bytes;
}

/// Render an effect of type `EffectT`, set up by `setup`, as `renderAt` does.
template <typename EffectT, typename Setup>
std::vector<uint8_t> render(Setup setup, Spot at, uint16_t frames) {
    auto effect = std::make_unique<EffectT>();
    setup(*effect);
    return renderAt(*effect, at, frames);
}

/// Render a registered effect type, its controls at their defaults, as `renderAt` does.
std::vector<uint8_t> renderType(const char* type, Spot at, uint16_t frames) {
    std::unique_ptr<MoonModule> effect(ModuleFactory::create(type));
    REQUIRE(effect);
    return renderAt(*effect, at, frames);
}

/// Whether every tile of the wall, rendered alone at its place by `draw`, equals its part of the whole wall rendered at once.
template <typename Draw>
void checkTilesEqualWall(Draw draw, uint16_t frames) {
    ScopedTestClock clock(1000);
    const std::vector<uint8_t> wall = draw(Spot{kWall, kWall, 0, 0, 0, 0}, frames);
    CHECK(anyLit(wall));   // a dark picture would split into dark parts and prove nothing
    for (int ty = 0; ty < kTiles; ty++)
        for (int tx = 0; tx < kTiles; tx++) {
            const lengthType ox = static_cast<lengthType>(tx * kTile), oy = static_cast<lengthType>(ty * kTile);
            const std::vector<uint8_t> tile = draw(Spot{kTile, kTile, ox, oy, kWall, kWall}, frames);
            REQUIRE(tile.size() == static_cast<size_t>(kTile) * kTile * 3);
            for (lengthType y = 0; y < kTile; y++) {
                const size_t mine = static_cast<size_t>(y) * kTile * 3;
                const size_t there = (static_cast<size_t>(oy + y) * kWall + ox) * 3;
                CAPTURE(tx); CAPTURE(ty); CAPTURE(y);
                CHECK(std::memcmp(tile.data() + mine, wall.data() + there, static_cast<size_t>(kTile) * 3) == 0);
            }
        }
}

/// Whether two cubes stacked in depth, each rendered alone at its place by `draw`, equal one cube twice as deep rendered at once.
template <typename Draw>
void checkCubesEqualStack(Draw draw, uint16_t frames) {
    ScopedTestClock clock(1000);
    Spot deep{kTile, kTile, 0, 0, 0, 0};
    deep.d = 2 * kTile;
    const std::vector<uint8_t> whole = draw(deep, frames);
    CHECK(anyLit(whole));
    const size_t layer = static_cast<size_t>(kTile) * kTile * kTile * 3;   // one cube's bytes, z the outermost axis
    REQUIRE(whole.size() == 2 * layer);
    for (lengthType z = 0; z < 2 * kTile; z += kTile) {
        Spot cube{kTile, kTile, 0, 0, kTile, kTile};
        cube.d = kTile; cube.z = z; cube.wallD = 2 * kTile;
        const std::vector<uint8_t> part = draw(cube, frames);
        REQUIRE(part.size() == layer);
        CAPTURE(z);
        CHECK(std::memcmp(part.data(), whole.data() + static_cast<size_t>(z / kTile) * layer, layer) == 0);
    }
}

/// The nine-board check for an effect of type `EffectT`, set up by `setup`.
template <typename EffectT, typename Setup>
void checkSplitEqualsWhole(Setup setup, uint16_t frames) {
    checkTilesEqualWall([&](Spot at, uint16_t n) { return render<EffectT>(setup, at, n); }, frames);
}

/// The stacked-cubes check for an effect of type `EffectT`, set up by `setup`.
template <typename EffectT, typename Setup>
void checkStackEqualsWhole(Setup setup, uint16_t frames) {
    checkCubesEqualStack([&](Spot at, uint16_t n) { return render<EffectT>(setup, at, n); }, frames);
}

}  // namespace

TEST_CASE("Lines on each of nine boards draws its part of one red and one green line sweeping the whole wall") {
    checkSplitEqualsWhole<LinesEffect>([](LinesEffect& e) { e.axis = LinesEffect::kAxisAll; }, 120);
}

TEST_CASE("Lines leaves a board dark while the wall's lines are elsewhere, rather than drawing lines of its own") {
    ScopedTestClock clock(1000);
    // One second into speed 30's two-second sweep both lines sit at the wall's index 24, crossing the middle board and missing the corners.
    const auto corner = render<LinesEffect>([](LinesEffect& e) { e.axis = LinesEffect::kAxisAll; },
                                            Spot{kTile, kTile, 2 * kTile, 2 * kTile, kWall, kWall}, 1);
    CHECK_FALSE(anyLit(corner));
    const auto middle = render<LinesEffect>([](LinesEffect& e) { e.axis = LinesEffect::kAxisAll; },
                                            Spot{kTile, kTile, kTile, kTile, kWall, kWall}, 1);
    CHECK(anyLit(middle));
}

TEST_CASE("Every effect carries the SuperSync tag exactly when it draws its part of the wall's one picture") {
    registerModuleTypes();
    int effects = 0;
    for (uint8_t i = 0; i < ModuleFactory::typeCount(); i++) {
        // The registry's own effects, each with its doc page: a test elsewhere registers stubs of the role.
        if (ModuleFactory::typeRole(i) != ModuleRole::Effect || !ModuleFactory::typeDocPath(i)[0]) continue;
        MoonModule* m = ModuleFactory::create(ModuleFactory::typeName(i));
        REQUIRE(m != nullptr);
        const bool region = static_cast<EffectBase*>(m)->footprint() == EffectBase::Footprint::Region;
        const bool tagged = std::strstr(ModuleFactory::typeTags(i), "🧩") != nullptr;
        CHECK_MESSAGE(region == tagged, std::string(ModuleFactory::typeName(i)));
        effects++;
        delete m;
    }
    CHECK(effects > 0);
}

TEST_CASE("A device with SuperSync on publishes its place, its own size from its layouts") {
    LayerFixture fx(kTile, kTile);
    Devices devices;
    fx.layouts.useDevices(&devices);
    fx.layouts.superSync = true;
    fx.layouts.positionX = 32;
    fx.layouts.positionY = 16;
    fx.layouts.positionZ = 8;
    fx.layouts.prepare();
    CHECK(devices.place() == WallPlace{32, 16, 8, kTile, kTile, 1});
    fx.layouts.superSync = false;
    CHECK_FALSE(devices.place().placed());   // off: no part of a wall, whatever its position
}

// The wall has one home, the Devices card the group sync derives it on, so a layer draws against a new wall on its next frame.
TEST_CASE("A device reads its groups' wall where the group sync derives it, at once, and none with SuperSync off") {
    LayerFixture fx(kTile, kTile);
    Devices devices;
    fx.layouts.useDevices(&devices);
    fx.layouts.superSync = true;
    fx.layouts.positionX = kTile;
    fx.layouts.prepare();
    devices.setWall(WallPlace{0, 0, 0, kWall, kTile, 1});
    CHECK(fx.layouts.whole() == Coord3D{kWall, kTile, 1});
    CHECK(fx.layouts.origin() == Coord3D{kTile, 0, 0});
    devices.setWall(WallPlace{0, 0, 0, kWall, kWall, 1});   // a member joined: no tick between
    CHECK(fx.layouts.whole() == Coord3D{kWall, kWall, 1});
    fx.layouts.superSync = false;
    CHECK(fx.layouts.whole() == Coord3D{0, 0, 0});
}

TEST_CASE("A device alone in no wall draws Lines over its own lights, as it always has") {
    ScopedTestClock clock(1000);
    const auto alone = render<LinesEffect>([](LinesEffect& e) { e.axis = LinesEffect::kAxisAll; }, Spot{kTile, kTile, 0, 0, 0, 0}, 60);
    const auto ownWall = render<LinesEffect>([](LinesEffect& e) { e.axis = LinesEffect::kAxisAll; }, Spot{kTile, kTile, 0, 0, kTile, kTile}, 60);
    CHECK(alone == ownWall);
}

TEST_CASE("Truchet on each of nine boards shades its part of one tiling, its arcs meeting across every seam") {
    checkSplitEqualsWhole<TruchetEffect>([](TruchetEffect&) {}, 120);
}

TEST_CASE("Plasma on each of nine boards draws its part of one field") {
    checkSplitEqualsWhole<PlasmaEffect>([](PlasmaEffect&) {}, 120);
}

TEST_CASE("Two cubes stacked in depth draw their parts of one deeper picture, Lines' blue plane passing from one into the other") {
    checkStackEqualsWhole<LinesEffect>([](LinesEffect& e) { e.axis = LinesEffect::kAxisAll; }, 120);
}

TEST_CASE("Two cubes stacked in depth draw their parts of one plasma volume") {
    checkStackEqualsWhole<PlasmaEffect>([](PlasmaEffect&) {}, 120);
}

TEST_CASE("SphereMove on each of nine boards draws its part of one shell, its shimmer alike across every seam") {
    checkSplitEqualsWhole<SphereMoveEffect>([](SphereMoveEffect&) {}, 120);
}

TEST_CASE("Two cubes stacked in depth draw their parts of one moving sphere") {
    checkStackEqualsWhole<SphereMoveEffect>([](SphereMoveEffect&) {}, 120);
}

TEST_CASE("Lissajous on each of nine boards traces its part of one comet on one figure") {
    checkSplitEqualsWhole<LissajousEffect>([](LissajousEffect&) {}, 120);
}

TEST_CASE("Gradient on each of nine boards shows its part of one palette spread across the wall, along either axis and on a diagonal") {
    const int16_t repeats[][2] = {{1, 0}, {0, 1}, {2, 1}, {-1, -3}};
    for (const auto& r : repeats)
        checkSplitEqualsWhole<GradientEffect>([&r](GradientEffect& e) { e.xRepeat = r[0]; e.yRepeat = r[1]; }, 40);
}

TEST_CASE("Noise on each of nine boards shows its part of one field, drifting or morphing") {
    for (uint8_t motion : {NoiseEffect::kMotionDrift, NoiseEffect::kMotionMorph})
        checkSplitEqualsWhole<NoiseEffect>([motion](NoiseEffect& e) { e.motion = motion; }, 40);
}

TEST_CASE("Two cubes stacked in depth show their parts of one noise field") {
    checkStackEqualsWhole<NoiseEffect>([](NoiseEffect&) {}, 40);
}

TEST_CASE("Two cubes stacked in depth show their parts of one palette spread through the depth") {
    checkStackEqualsWhole<GradientEffect>([](GradientEffect& e) { e.yRepeat = 0; e.zRepeat = 1; }, 40);
}

TEST_CASE("Ripples on each of nine boards draws its part of one surface around the wall's center") {
    checkSplitEqualsWhole<RipplesEffect>([](RipplesEffect&) {}, 120);
}

TEST_CASE("Rain on each of nine boards draws its part of one shower, a drop and its splash crossing from one board to the next") {
    checkSplitEqualsWhole<RainEffect>([](RainEffect& e) { e.density = 120; }, 90);
}

TEST_CASE("Planes on each of nine boards draws its part of one turning plane") {
    checkSplitEqualsWhole<PlanesEffect>([](PlanesEffect& e) { e.mode = PlanesEffect::kRotate; e.axis = PlanesEffect::kZ; }, 60);
}

TEST_CASE("Two cubes stacked in depth draw their parts of one sweeping plane") {
    checkStackEqualsWhole<PlanesEffect>([](PlanesEffect& e) { e.axis = PlanesEffect::kZ; }, 60);
}

TEST_CASE("Two cubes stacked in depth draw their parts of one shower") {
    checkStackEqualsWhole<RainEffect>([](RainEffect& e) { e.density = 120; }, 90);
}

TEST_CASE("Two cubes stacked in depth draw their parts of one rippling surface") {
    checkStackEqualsWhole<RipplesEffect>([](RipplesEffect&) {}, 120);
}

TEST_CASE("Bouncing Balls on each of nine boards draws its part of one forest, a ball crossing from one board to the next") {
    checkSplitEqualsWhole<BouncingBallsEffect>([](BouncingBallsEffect&) {}, 120);
}

// A plane effect draws one plane, which the layer copies through the depth, so both cubes of a stack show the plane the whole shows.
TEST_CASE("Two cubes stacked in depth each show the one forest of Bouncing Balls, a plane effect's picture copied through the depth") {
    checkStackEqualsWhole<BouncingBallsEffect>([](BouncingBallsEffect&) {}, 120);
}

#if MM_HEAVY_COMPUTE
TEST_CASE("Raymarch on each of nine boards marches its share of one scene") {
    checkSplitEqualsWhole<RaymarchEffect>([](RaymarchEffect&) {}, 30);
}
#endif

TEST_CASE("A mirrored effect's surface carries no place in the wall, a region effect's does") {
    LayerFixture fx(kTile, kTile);
    Devices devices;
    devices.setWall(WallPlace{0, 0, 0, kWall, kWall, 1});
    fx.layouts.useDevices(&devices);
    fx.layouts.superSync = true;
    fx.layouts.positionX = kTile;
    fx.layouts.positionY = 2 * kTile;
    struct Plain : EffectBase { void tick() MM_NONBLOCKING override {} } mirrored;   // declares no footprint, so it is mirrored
    LinesEffect region;
    fx.add(mirrored);
    fx.add(region);
    fx.layouts.prepare();
    const draw::Canvas own = mirrored.canvas();
    CHECK(own.origin == Coord3D{0, 0, 0});
    CHECK(own.extent() == own.dims);
    const draw::Canvas part = region.canvas();
    CHECK(part.origin == Coord3D{kTile, 2 * kTile, 0});
    CHECK(part.extent() == Coord3D{kWall, kWall, 1});
    fx.layer.removeChild(&mirrored);
    fx.layer.removeChild(&region);
}

// The strokes follow the bands, so one music frame, frozen, feeds every board alike.
struct FrozenMusic {
    AudioService mic;
    FrozenMusic() {
        mic.defineControls();
        mic.simulate = AudioService::kSimMusic;   // every band carries a magnitude
        platform::setTestNowMs(500);
        mic.setup();
        for (int i = 0; i < 8; i++) mic.tick();   // the frame filled, then left as it is
    }
    ~FrozenMusic() { mic.release(); platform::setTestNowMs(0); }
};

TEST_CASE("PaintBrush on each of nine boards draws its part of one painting, a stroke crossing from one board to the next") {
    FrozenMusic music;
    checkSplitEqualsWhole<PaintBrushEffect>([](PaintBrushEffect& e) { e.antiAlias = false; }, 60);
}

TEST_CASE("PaintBrush's smoothed strokes and its jitter draw alike on each of nine boards") {
    FrozenMusic music;
    checkSplitEqualsWhole<PaintBrushEffect>([](PaintBrushEffect& e) { e.phase_chaos = true; }, 60);
}

TEST_CASE("PaintBrush's jitter depends on the time alone, so a board that rendered fewer frames lands its endpoints where the others do") {
    FrozenMusic music;
    ScopedTestClock clock(1000);
    // The endpoints after ticking at `times`, one board's render history.
    const auto endpoints = [](std::initializer_list<uint32_t> times) {
        PaintBrushEffect e;
        e.phase_chaos = true;
        LayerFixture fx(kTile, kTile);
        fx.add(e);
        fx.layouts.prepare();
        for (uint32_t t : times) fx.tickAt(t);
        std::vector<int> at;
        at.reserve(6);
        for (uint8_t k = 0; k < 6; k++) at.push_back(e.endpointForTest(k, 100, kTile));
        fx.layer.removeChild(&e);
        return at;
    };
    CHECK(endpoints({1000, 1040, 1080}) == endpoints({1000, 1080}));
}

TEST_CASE("Every region effect draws its part of one picture, on each of nine boards and in each of two stacked cubes") {
    registerModuleTypes();
    FrozenMusic music;
    int regions = 0;
    for (uint8_t i = 0; i < ModuleFactory::typeCount(); i++) {
        if (ModuleFactory::typeRole(i) != ModuleRole::Effect || !ModuleFactory::typeDocPath(i)[0]) continue;
        const char* type = ModuleFactory::typeName(i);
        std::unique_ptr<MoonModule> probe(ModuleFactory::create(type));
        REQUIRE(probe);
        if (static_cast<EffectBase*>(probe.get())->footprint() != EffectBase::Footprint::Region) continue;
        CAPTURE(std::string(type));
        const auto draw = [type](Spot at, uint16_t frames) { return renderType(type, at, frames); };
        checkTilesEqualWall(draw, 40);
        checkCubesEqualStack(draw, 40);
        regions++;
    }
    CHECK(regions > 0);
}

#if MM_MOONLIVE_HAS_HOST_JIT

namespace {

/// A script effect on `source`, set up as a prepare finds it.
auto scripted(const char* source) {
    return [source](MoonLiveEffect& e) {
        e.defineControls();
        e.setScript(mmWriteScript(source));
    };
}

/// A dotted field, a line sweeping the picture and a circle around its middle, each sized by `width` and `height`.
constexpr const char* kPicture = R"(
  void tick() {
    fill(0, 0, 0);
    for (int y = 0; y < height; y = y + 4) {
      for (int x = 0; x < width; x = x + 3) { setPaletteColor(x, y, x * 255 / width, 255); }
    }
    int at = scale(beat(30, t), width);
    line(at, 0, width - 1 - at, height - 1, 255, 255, 255);
    circle(width / 2, height / 2, width / 3, 2, 0, 0, 255);
  }
})";

}  // namespace

TEST_CASE("A script carrying the SuperSync tag draws its part of one picture on each of nine boards, sized by the wall") {
    const std::string source = std::string("class T {\n  string tags() { return \"🧩\"; }") + kPicture;
    checkSplitEqualsWhole<MoonLiveEffect>(scripted(source.c_str()), 30);
}

TEST_CASE("A script without the SuperSync tag shows its whole picture on a board of a wall, as on a board alone") {
    const std::string source = std::string("class T {") + kPicture;
    ScopedTestClock clock(1000);
    const std::vector<uint8_t> alone = render<MoonLiveEffect>(scripted(source.c_str()), Spot{kTile, kTile, 0, 0, 0, 0}, 30);
    const std::vector<uint8_t> placed = render<MoonLiveEffect>(scripted(source.c_str()), Spot{kTile, kTile, kTile, kTile, kWall, kWall}, 30);
    CHECK(anyLit(alone));
    CHECK(placed == alone);
}

TEST_CASE("A tagged particle script throws one fountain across nine boards, its sparks bouncing off the wall's edges") {
    checkSplitEqualsWhole<MoonLiveEffect>(scripted(R"(class T {
  string tags() { return "🧩"; }
  void defineControls() { pool(120); }
  void tick() {
    fill(0, 0, 0);
    emit(width / 2, height - 1, 47152 + beatsin(9, t, 9000), 90 * height / 4, 4, 160, scale(beat(4, t), 256));
    gravity(18 * height / 16);
    step();
    bounce(200);
    age(1);
    render(160);
  }
})"), 60);
}

TEST_CASE("A script's light() colors each light from its place in the picture, one gradient across nine boards") {
    checkSplitEqualsWhole<MoonLiveEffect>(scripted(R"(class T {
  string tags() { return "🧩"; }
  RGB light() { return RGB(xPos * 255 / width, yPos * 255 / height, scale(beat(30, t), 256)); }
})"), 20);
}

TEST_CASE("A script's random16 in light() sparkles one picture across nine boards, each light's draw the same on every board") {
    checkSplitEqualsWhole<MoonLiveEffect>(scripted(R"(class T {
  string tags() { return "🧩"; }
  RGB light() {
    int v = random16(256);
    if (random16(8) == 0) { return RGB(v, v, 255); }
    return RGB(0, 0, v / 4);
  }
})"), 20);
}

TEST_CASE("A tagged script's emitTrail throws one moving head into the trail across nine boards, each board keeping its part") {
    checkSplitEqualsWhole<MoonLiveEffect>(scripted(R"(class T {
  string tags() { return "🧩"; }
  void defineControls() { trail(1); }
  void tick() {
    trailDecay(400);
    emitTrail(scale(beat(40, t), width), scale(beat(25, t), height), 0, scale(beat(10, t), 256), 255, 3);
  }
})"), 40);
}

TEST_CASE("Every shipped script carrying the SuperSync tag draws its part of one picture, on each of nine boards and in each of two stacked cubes" * doctest::skip(!scriptsPresent())) {
    FrozenMusic music;
    int tagged = 0;
    for (const auto& e : std::filesystem::recursive_directory_iterator(scriptRoot() / "effects")) {
        if (!e.is_regular_file()) continue;
        const std::string src = readText(e.path());
        const size_t tags = src.find("tags()");
        if (tags == std::string::npos || src.substr(tags, src.find('\n', tags) - tags).find("🧩") == std::string::npos) continue;
        CAPTURE(e.path().filename().string());
        checkSplitEqualsWhole<MoonLiveEffect>(scripted(src.c_str()), 40);
        checkStackEqualsWhole<MoonLiveEffect>(scripted(src.c_str()), 40);
        tagged++;
    }
    CHECK(tagged > 0);
}

#endif  // MM_MOONLIVE_HAS_HOST_JIT
