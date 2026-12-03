/// @module RingLayout
/// @also CarLightsLayout, Rings241Layout, SingleColumnLayout, TubesLayout, PanelLayout, PanelsLayout, GridLayout, GridBlacksLayout

#include "doctest.h"
#include "light/layouts/CarLightsLayout.h"
#include "light/layouts/GridBlacksLayout.h"
#include "light/layouts/GridLayout.h"
#include "light/layouts/PanelsLayout.h"
#include "light/layouts/Rings241Layout.h"
#include "light/layouts/TubesLayout.h"
#include "layout_lights.h"   // Light, lightsOf

#include <tuple>
#include <vector>

// A layout built from another layout's geometry places exactly what that layout places: these pin the reuse, so a change to a part's geometry reaches every layout made of it.

namespace {

using mm::test::Light;
using mm::test::lightsOf;
std::vector<Light> ring(mm::lengthType cx, mm::lengthType cy, uint8_t n, uint16_t angleFirst, uint16_t rotation, bool clockwise, uint8_t scale) {
    mm::RingLayout r;
    r.centerX = cx;
    r.centerY = cy;
    r.nrOfLEDs = n;
    r.angleFirst = angleFirst;
    r.rotation = rotation;
    r.clockwise = clockwise;
    r.scale = scale;
    return lightsOf(r);
}

} // namespace

TEST_CASE("a Ring layout without a center places itself by its own size, and one with a center is shifted there") {
    mm::RingLayout r;
    r.nrOfLEDs = 24;
    r.rotation = 90;   // a partial arc, so the count is the filter's
    const auto own = lightsOf(r);
    CHECK(own.size() == r.lightCount());
    const mm::lengthType c = static_cast<mm::lengthType>(1.1f * mm::RingLayout::radius(24));
    CHECK(own == ring(c, c, 24, 0, 90, true, 1));
    const auto moved = ring(c + 5, c + 2, 24, 0, 90, true, 1);
    REQUIRE(moved.size() == own.size());
    for (size_t i = 0; i < own.size(); i++)
        CHECK(moved[i] == Light{static_cast<mm::lengthType>(own[i].x + 5), static_cast<mm::lengthType>(own[i].y + 2), 0});
}

TEST_CASE("car lights are Ring layouts' rings and two strips, each with a quarter arc and an upright") {
    for (uint8_t scale : {1, 2, 3}) {
        mm::CarLightsLayout car;
        car.scale = scale;
        std::vector<Light> want;
        const auto add = [&](const std::vector<Light>& part) { want.insert(want.end(), part.begin(), part.end()); };
        const auto at = [](int x, int y) { return Light{static_cast<mm::lengthType>(x), static_cast<mm::lengthType>(y), 0}; };
        // The four lamps: rings from 90 degrees about each lamp's center, the outer two with a ring of 32 more.
        for (auto [cx, cy, rings] : {std::tuple{20, 8, 5}, std::tuple{9, 6, 6}, std::tuple{34, 8, 5}, std::tuple{45, 6, 6}})
            for (uint8_t n : {1, 8, 12, 16, 24, 32}) {
                if (rings-- == 0) break;
                add(ring(static_cast<mm::lengthType>(cx), static_cast<mm::lengthType>(cy), n, 90, 360, true, scale));
            }
        // The left strip walks back, its arc turns clockwise, and its upright stands at x 0.
        for (int x = 25 * scale; x >= 9 * scale; x--) want.push_back(at(x, 15 * scale));
        add(ring(9, 6, 52, 180, 90, true, scale));
        for (int y = 5; y >= 1; y--) want.push_back(at(0, y * scale));
        // The right strip walks out, its arc turns counter-clockwise, and its upright stands at the far edge.
        for (int x = 28 * scale; x <= 44 * scale; x++) want.push_back(at(x, 15 * scale));
        add(ring(45, 6, 52, 180, 90, false, scale));
        for (int y = 5; y >= 1; y--) want.push_back(at(53 * scale, y * scale));
        const auto v = lightsOf(car);
        CHECK(v.size() == car.lightCount());
        CHECK(v == want);
    }
}

TEST_CASE("the 241 disc is nine Ring layout rings about one center") {
    mm::Rings241Layout disc;
    const auto v = lightsOf(disc);
    REQUIRE(v.size() == 241);
    const auto outer = ring(static_cast<mm::lengthType>(static_cast<uint8_t>(1.1f * mm::RingLayout::radius(60))),
                            static_cast<mm::lengthType>(static_cast<uint8_t>(1.1f * mm::RingLayout::radius(60))), 60, 0, 360, true, disc.scale);
    CHECK(std::vector<Light>(v.end() - 60, v.end()) == outer);
}

TEST_CASE("a tube is a Single Column layout's column at the tube's x") {
    mm::TubesLayout tubes;
    tubes.nrOfTubes = 2;
    tubes.ledsPerTube = 5;
    tubes.tubeDistance = 3;
    tubes.reversed = true;
    mm::SingleColumnLayout column;
    column.height = 5;
    column.xposition = 3;
    column.reversed_order = true;
    const auto v = lightsOf(tubes);
    REQUIRE(v.size() == 10);
    CHECK(std::vector<Light>(v.begin() + 5, v.end()) == lightsOf(column));
}

TEST_CASE("a Panels tile is a Panel layout shifted to its place in the grid") {
    mm::PanelsLayout wall;
    wall.horizontalPanels = 2;
    wall.verticalPanels = 1;
    wall.panelWidth = 4;
    wall.panelHeight = 3;
    mm::PanelLayout panel;
    panel.panelWidth = 4;
    panel.panelHeight = 3;
    const auto v = lightsOf(wall);
    const auto one = lightsOf(panel);
    REQUIRE(v.size() == 2 * one.size());
    for (size_t i = 0; i < one.size(); i++) {
        CHECK(v[i] == one[i]);
        CHECK(v[one.size() + i] == Light{static_cast<mm::lengthType>(one[i].x + 4), one[i].y, one[i].z});
    }
}

TEST_CASE("a GridBlacks without dark columns places what a Grid places") {
    mm::GridBlacksLayout blacks;
    blacks.width = 5;
    blacks.height = 3;
    blacks.serpentine = true;
    mm::GridLayout grid;
    grid.width = 5;
    grid.height = 3;
    grid.serpentine = true;
    CHECK(lightsOf(blacks) == lightsOf(grid));
}

TEST_CASE("a later part continues the numbering and stops at the light cap, the safe-mode boot's 1024") {
    mm::GridLayout first;  first.width = 1023; first.height = 1;
    mm::GridLayout second; second.width = 2;   second.height = 1;
    std::vector<std::tuple<mm::nrOfLightsType, mm::lengthType>> placed;
    mm::CoordSink sink{[](void* c, mm::nrOfLightsType i, mm::lengthType x, mm::lengthType, mm::lengthType) {
        static_cast<std::vector<std::tuple<mm::nrOfLightsType, mm::lengthType>>*>(c)->emplace_back(i, x);
    }, nullptr, &placed};
    mm::LightEmitter e{&sink, 1024};
    e.place(first);
    e.place(second, 0, 1);
    REQUIRE(placed.size() == 1024);
    CHECK(placed.back() == std::make_tuple(mm::nrOfLightsType(1023), mm::lengthType(0)));   // the second part's first light
    for (const auto& [i, x] : placed) CHECK(i < 1024);
}

TEST_CASE("PanelsLayout rotateP rotates every odd panel pass 180 degrees, walking from the opposite corner") {
    // Stacked 1x2 panels (like two 128x64 panels in a 1x2 chain) with plain rows inside each panel.
    mm::PanelsLayout stack;
    stack.horizontalPanels = 1;
    stack.verticalPanels = 2;
    stack.panelWidth = 4;
    stack.panelHeight = 3;
    stack.snake = false;
    stack.rotateP = true;

    const auto v = lightsOf(stack);
    REQUIRE(v.size() == 24);
    // Pass 0 (top panel, y = 0..2): upright from (0, 0) to (3, 2).
    CHECK(v[0] == Light{0, 0, 0});
    CHECK(v[1] == Light{1, 0, 0});
    CHECK(v[4] == Light{0, 1, 0});
    CHECK(v[11] == Light{3, 2, 0});
    // Pass 1 (bottom panel, y = 3..5): rotated 180 degrees from (3, 5) back to (0, 3).
    CHECK(v[12] == Light{3, 5, 0});
    CHECK(v[13] == Light{2, 5, 0});
    CHECK(v[16] == Light{3, 4, 0});
    CHECK(v[23] == Light{0, 3, 0});

    // In YX outer order, the pass axis is x, so column 1 rotates 180 degrees while column 0 stays upright.
    mm::PanelsLayout side;
    side.horizontalPanels = 2;
    side.verticalPanels = 1;
    side.wiringOrderP = 1;
    side.panelWidth = 4;
    side.panelHeight = 3;
    side.snake = false;
    side.rotateP = true;
    const auto h = lightsOf(side);
    REQUIRE(h.size() == 24);
    CHECK(h[0] == Light{0, 0, 0});
    CHECK(h[12] == Light{7, 2, 0});
    CHECK(h[13] == Light{6, 2, 0});
    CHECK(h[23] == Light{4, 0, 0});
}

TEST_CASE("PanelsLayout rotateP rotates even-sized serpentine panels 180 degrees in both XY and YX wiring") {
    // 4x2 panel with snake=true in XY: pass 1 must start at (3, 3) (rotated 180 deg of (0, 0)), not (0, 3) (mirrored).
    mm::PanelsLayout xy;
    xy.horizontalPanels = 1;
    xy.verticalPanels = 2;
    xy.panelWidth = 4;
    xy.panelHeight = 2;
    xy.wiringOrder = 0;
    xy.snake = true;
    xy.rotateP = true;
    const auto v = lightsOf(xy);
    REQUIRE(v.size() == 16);
    CHECK(v[8] == Light{3, 3, 0});
    for (size_t k = 0; k < 8; k++) {
        CHECK(v[8 + k] == Light{static_cast<mm::lengthType>(3 - v[k].x), static_cast<mm::lengthType>(2 + (1 - v[k].y)), 0});
    }

    // 2x4 panel with snake=true in YX: pass 1 (x = 2..3) must be an exact 180-degree rotation of pass 0.
    mm::PanelsLayout yx;
    yx.horizontalPanels = 2;
    yx.verticalPanels = 1;
    yx.wiringOrderP = 1;
    yx.panelWidth = 2;
    yx.panelHeight = 4;
    yx.wiringOrder = 1;
    yx.snake = true;
    yx.rotateP = true;
    const auto h = lightsOf(yx);
    REQUIRE(h.size() == 16);
    CHECK(h[8] == Light{3, 3, 0});
    for (size_t k = 0; k < 8; k++) {
        CHECK(h[8 + k] == Light{static_cast<mm::lengthType>(2 + (1 - h[k].x)), static_cast<mm::lengthType>(3 - h[k].y), 0});
    }
}

// The per-axis controls reach every wall pattern in mrcodetastic's chain list: the start corner from X++P and Y++P, serpentine or rows from snakeP, and rotateP turning every second pass from the start.
TEST_CASE("PanelsLayout's per-axis controls walk the eight wall patterns from any corner, serpentine or in rows") {
    struct Case {
        const char* pattern;
        bool incXP, incYP, snakeP;
        std::vector<std::tuple<int, int>> tiles;   // expected (px, py) tile order on a 2x3 wall
    };
    const std::vector<Case> cases = {
        {"top-left serpentine",     true,  true,  true,  {{0,0},{1,0}, {1,1},{0,1}, {0,2},{1,2}}},
        {"top-right serpentine",    false, true,  true,  {{1,0},{0,0}, {0,1},{1,1}, {1,2},{0,2}}},
        {"bottom-left serpentine",  true,  false, true,  {{0,2},{1,2}, {1,1},{0,1}, {0,0},{1,0}}},
        {"bottom-right serpentine", false, false, true,  {{1,2},{0,2}, {0,1},{1,1}, {1,0},{0,0}}},
        {"top-left rows",           true,  true,  false, {{0,0},{1,0}, {0,1},{1,1}, {0,2},{1,2}}},
        {"top-right rows",          false, true,  false, {{1,0},{0,0}, {1,1},{0,1}, {1,2},{0,2}}},
        {"bottom-left rows",        true,  false, false, {{0,2},{1,2}, {0,1},{1,1}, {0,0},{1,0}}},
        {"bottom-right rows",       false, false, false, {{1,2},{0,2}, {1,1},{0,1}, {1,0},{0,0}}},
    };
    for (const auto& tc : cases) {
        CAPTURE(tc.pattern);
        mm::PanelsLayout wall;
        wall.horizontalPanels = 2; wall.verticalPanels = 3;
        wall.panelWidth = 4; wall.panelHeight = 2;
        wall.snake = false;
        wall.incXP = tc.incXP; wall.incYP = tc.incYP; wall.snakeP = tc.snakeP;
        wall.rotateP = true;
        const auto pts = lightsOf(wall);
        REQUIRE(pts.size() == 48);
        for (size_t i = 0; i < 6; i++) {
            const auto [px, py] = tc.tiles[i];
            const bool oddPass = ((i / 2) & 1) != 0;   // rotateP turns every second pass walked
            const mm::lengthType ex = static_cast<mm::lengthType>(px * 4 + (oddPass ? 3 : 0));
            const mm::lengthType ey = static_cast<mm::lengthType>(py * 2 + (oddPass ? 1 : 0));
            CHECK(pts[i * 8] == Light{ex, ey, 0});
        }
    }
}

// On an even number of rows the first pass still runs the way X++P says and stays upright: the walk counts passes from where the data enters, not rows from the top.
TEST_CASE("A Panels wall entered at the bottom-left of an even number of rows starts left, upright") {
    mm::PanelsLayout wall;
    wall.horizontalPanels = 2; wall.verticalPanels = 2;
    wall.panelWidth = 4; wall.panelHeight = 2;
    wall.snake = false;
    wall.incXP = true; wall.incYP = false; wall.snakeP = true;
    wall.rotateP = true;
    const auto pts = lightsOf(wall);
    REQUIRE(pts.size() == 32);
    CHECK(pts[0]  == Light{0, 2, 0});   // panel 1: bottom-left, upright, the first pass
    CHECK(pts[8]  == Light{4, 2, 0});   // panel 2: bottom-right, the same pass
    CHECK(pts[16] == Light{7, 1, 0});   // panel 3: top-right, the second pass, turned 180 degrees
    CHECK(pts[24] == Light{3, 1, 0});   // panel 4: top-left, turned
}

// A serpentine panel walked from the bottom runs its first row the way X++ says, whatever its height.
TEST_CASE("A serpentine Panel walked from the bottom starts its first row the way X++ says, on an even height") {
    mm::PanelLayout panel;
    panel.panelWidth = 4; panel.panelHeight = 2;
    panel.incX = true; panel.incY = false; panel.snake = true;
    const auto pts = lightsOf(panel);
    REQUIRE(pts.size() == 8);
    CHECK(pts[0] == Light{0, 1, 0});
    CHECK(pts[3] == Light{3, 1, 0});
    CHECK(pts[4] == Light{3, 0, 0});   // the second pass comes back
    CHECK(pts[7] == Light{0, 0, 0});
}

// Columns first from the right: the first column walked stays upright and the second turns, counted from where the data enters.
TEST_CASE("A Panels wall walked in columns from the right turns its second pass, not its first") {
    mm::PanelsLayout wall;
    wall.horizontalPanels = 2; wall.verticalPanels = 1;
    wall.panelWidth = 4; wall.panelHeight = 2;
    wall.snake = false;
    wall.wiringOrderP = 1; wall.incXP = false;
    wall.rotateP = true;
    const auto pts = lightsOf(wall);
    REQUIRE(pts.size() == 16);
    CHECK(pts[0] == Light{4, 0, 0});   // panel 1: the right column, upright
    CHECK(pts[8] == Light{3, 1, 0});   // panel 2: the left column, turned 180 degrees
}

