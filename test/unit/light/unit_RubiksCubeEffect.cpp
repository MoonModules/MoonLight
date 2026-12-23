/// @module RubiksCubeEffect

#include "doctest.h"
#include "light/layouts/Layouts.h"
#include "light/effects/RubiksCubeEffect.h"
#include "light/layouts/GridLayout.h"
#include "platform/platform_clock.h"   // setTestNowMs

#include <cstring>
#include <vector>

// Restore the real clock after any test that froze it, so a frozen value can't leak into order-dependent neighbors.
namespace { struct ClockGuard { ~ClockGuard() { mm::platform::setTestNowMs(0); } }; }

// The six sticker colors drawCube() paints from (Red, DarkOrange, Blue, Green, Yellow, White), the only colors a lit voxel may carry.
static bool isRubiksFaceColor(uint8_t r, uint8_t g, uint8_t b) {
    static const mm::RGB kMap[6] = {
        {255, 0, 0}, {255, 140, 0}, {0, 0, 255}, {0, 128, 0}, {255, 255, 0}, {255, 255, 255}};
    for (const mm::RGB& c : kMap)
        if (r == c.r && g == c.g && b == c.b) return true;
    return false;
}

// The first frame scrambles a fresh cube and projects it onto the volume: with millis() past t=0 the init() path fires (doInit_ is set at construction), so the buffer holds a drawn cube, not black.
TEST_CASE("RubiksCubeEffect paints the cube on the first frame") {
    ClockGuard guard;
    mm::platform::setTestNowMs(1);  // non-zero millis() so `now > step_` (step_ starts at 0) triggers init

    mm::Layouts layouts;
    mm::GridLayout grid;
    grid.width = 8;
    grid.height = 8;
    grid.depth = 8;
    layouts.addChild(&grid);

    mm::Layer layer;
    layer.setLayouts(&layouts);
    layer.setChannelsPerLight(3);

    mm::RubiksCubeEffect cube;
    layer.addChild(&cube);

    layer.applyState();
    layer.tick();

    auto& buf = layer.buffer();
    REQUIRE(buf.count() == 8 * 8 * 8);

    bool anyLit = false;
    for (size_t i = 0; i < buf.bytes(); i++) {
        if (buf.data()[i] != 0) { anyLit = true; break; }
    }
    CHECK(anyLit);
}

// Every lit voxel carries exactly one of the six Rubik's face colors, the projection only ever writes COLOR_MAP entries, never a blended or arbitrary RGB.
TEST_CASE("RubiksCubeEffect only paints the six face colors") {
    ClockGuard guard;
    mm::platform::setTestNowMs(1);

    mm::Layouts layouts;
    mm::GridLayout grid;
    grid.width = 8;
    grid.height = 8;
    grid.depth = 8;
    layouts.addChild(&grid);

    mm::Layer layer;
    layer.setLayouts(&layouts);
    layer.setChannelsPerLight(3);

    mm::RubiksCubeEffect cube;
    layer.addChild(&cube);

    layer.applyState();
    layer.tick();

    auto& buf = layer.buffer();
    for (size_t i = 0; i + 2 < buf.bytes(); i += 3) {
        uint8_t r = buf.data()[i], g = buf.data()[i + 1], b = buf.data()[i + 2];
        if (r == 0 && g == 0 && b == 0) continue;  // interior/background voxel — drawCube leaves it black
        CHECK(isRubiksFaceColor(r, g, b));
    }
}

// turnsPerSecond=0 disables the turn pacing (tick() returns before rotating), but the cube is still drawn on the first frame, init() runs and paints before the turn gate is reached.
TEST_CASE("RubiksCubeEffect with turnsPerSecond=0 still draws but never turns") {
    ClockGuard guard;
    mm::platform::setTestNowMs(1);

    mm::Layouts layouts;
    mm::GridLayout grid;
    grid.width = 8;
    grid.height = 8;
    grid.depth = 8;
    layouts.addChild(&grid);

    mm::Layer layer;
    layer.setLayouts(&layouts);
    layer.setChannelsPerLight(3);

    mm::RubiksCubeEffect cube;
    cube.turnsPerSecond = 0;
    layer.addChild(&cube);

    layer.applyState();
    layer.tick();

    auto& buf = layer.buffer();
    bool anyLit = false;
    for (size_t i = 0; i < buf.bytes(); i++) {
        if (buf.data()[i] != 0) { anyLit = true; break; }
    }
    CHECK(anyLit);

    // Advancing time far past any turn interval must not change the drawn frame: no turn ever fires, so a full second later the buffer is byte-for-byte identical.
    std::vector<uint8_t> before(buf.data(), buf.data() + buf.bytes());
    mm::platform::setTestNowMs(2000);
    layer.tick();
    std::vector<uint8_t> after(buf.data(), buf.data() + buf.bytes());
    CHECK(before == after);
}

// The effect runs at a degenerate grid size without crashing (the "every grid size" hard rule): tick() bails on a zero extent and the buffer stays empty.
TEST_CASE("RubiksCubeEffect survives a 0x0x0 grid") {
    ClockGuard guard;
    mm::platform::setTestNowMs(1);

    mm::Layouts layouts;
    mm::GridLayout grid;
    grid.width = 0;
    grid.height = 0;
    grid.depth = 0;
    layouts.addChild(&grid);

    mm::Layer layer;
    layer.setLayouts(&layouts);
    layer.setChannelsPerLight(3);

    mm::RubiksCubeEffect cube;
    layer.addChild(&cube);

    layer.applyState();
    layer.tick();

    CHECK(layer.buffer().count() == 0);
}

// ---- The model: one turn function for every face, slice and order ----

namespace {
// Front, back, left, right, up, down: the face index each color starts on.
enum { kF, kB, kL, kR, kU, kD };

mm::rubiks::Cube solvedCube(uint8_t order) {
    mm::rubiks::Cube c;
    c.init(order);
    return c;
}

// Whether four quarter turns of each layer bring a cube of `order` back to its start, from a mixed pose so every turn moves stickers of different colors.
bool fourTurnsReturn(uint8_t order) {
    mm::rubiks::Cube c = solvedCube(order);
    c.apply("R U F'");
    const mm::rubiks::Cube start = c;
    for (int i = 0; i < 3 * order; i++) {
        const auto axis = static_cast<uint8_t>(i / order), layer = static_cast<uint8_t>(i % order);
        for (int k = 0; k < 4; k++) c.turn({axis, layer, layer, 1});
        if (std::memcmp(c.sticker, start.sticker, sizeof c.sticker) != 0) return false;
    }
    return true;
}

} // namespace

TEST_CASE("RubiksCube turns any face or slice four times back to where it started, on every order") {
    for (uint8_t order = 1; order <= mm::rubiks::Cube::kMaxOrder; order++) CHECK(fourTurnsReturn(order));
}

TEST_CASE("RubiksCube R lifts the front's right column onto the up face, as Singmaster's R does") {
    mm::rubiks::Cube c = solvedCube(3);
    CHECK(c.apply("R"));
    for (uint8_t row = 0; row < 3; row++) {
        CHECK(c.sticker[kU][row][2] == kF);
        CHECK(c.sticker[kU][row][0] == kU);
    }
}

TEST_CASE("RubiksCube U carries the front's top row to the left face, and F the up face's front row to the right") {
    mm::rubiks::Cube u = solvedCube(3);
    u.apply("U");
    for (uint8_t col = 0; col < 3; col++) CHECK(u.sticker[kL][0][col] == kF);

    mm::rubiks::Cube f = solvedCube(3);
    f.apply("F");
    for (uint8_t row = 0; row < 3; row++) CHECK(f.sticker[kR][row][0] == kU);
}

TEST_CASE("RubiksCube's beginner sequences return to solved after their textbook order") {
    struct Case { const char* seq; int order; };
    const Case cases[] = {
        {"R U R' U'", 6},          // the corner insert of the first layer
        {"R U R' U R U2 R'", 6},   // Sune, the yellow edges' core
        {"F R U R' U' F'", 6},     // the yellow cross
        {"U R U' L' U R' U' L", 3},// a three-corner cycle
        {"R' D' R D", 6},          // the corner twist
    };
    for (const Case& k : cases) {
        CAPTURE(k.seq);
        mm::rubiks::Cube c = solvedCube(3);
        for (int i = 0; i < k.order; i++) {
            CHECK(c.apply(k.seq));
            if (i < k.order - 1) CHECK_FALSE(c.solved());
        }
        CHECK(c.solved());
    }
}

TEST_CASE("RubiksCube's whole-cube y brings the right face's center to the front") {
    mm::rubiks::Cube c = solvedCube(3);
    c.apply("y");
    CHECK(c.solved());
    CHECK(c.sticker[kF][1][1] == kR);
    CHECK(c.sticker[kU][1][1] == kU);
}

TEST_CASE("RubiksCube reads ' and 2 and stops at a letter it does not know") {
    mm::rubiks::Cube a = solvedCube(3), b = solvedCube(3);
    a.apply("R2");
    b.apply("R R");
    CHECK(std::memcmp(a.sticker, b.sticker, sizeof a.sticker) == 0);
    a.apply("R'");
    b.apply("R R R");
    CHECK(std::memcmp(a.sticker, b.sticker, sizeof a.sticker) == 0);
    mm::rubiks::Cube bad = solvedCube(3);
    CHECK_FALSE(bad.apply("R Q"));
}

// ---- The picture: the outer layer of lights, equal stickers, the cube centered ----

namespace {
// One frame of an order-n cube on a w x h x d grid, scrambled, as rows of RGB.
std::vector<uint8_t> renderCube(mm::lengthType w, mm::lengthType h, mm::lengthType d, uint8_t order) {
    ClockGuard guard;
    mm::platform::setTestNowMs(1);
    mm::Layouts layouts;
    mm::GridLayout grid;
    grid.width = w;
    grid.height = h;
    grid.depth = d;
    layouts.addChild(&grid);
    mm::Layer layer;
    layer.setLayouts(&layouts);
    layer.setChannelsPerLight(3);
    mm::RubiksCubeEffect cube;
    cube.cubeSize = order;
    layer.addChild(&cube);
    layer.applyState();
    layer.tick();
    return std::vector<uint8_t>(layer.buffer().data(), layer.buffer().data() + layer.buffer().bytes());
}

struct Grid {
    std::vector<uint8_t> px;
    int w, h, d;
    uint32_t at(int x, int y, int z) const {
        const size_t i = 3 * ((static_cast<size_t>(z) * h + y) * w + x);
        return (uint32_t{px[i]} << 16) | (uint32_t{px[i + 1]} << 8) | px[i + 2];
    }
    bool lit(int x, int y, int z) const { return at(x, y, z) != 0; }
};

// Whether cube place (x, y, z), offset `o` into the box, lies on the outer layer of a cube `side` lights wide.
bool onShell(int x, int y, int z, int o, int side) {
    const int q[3] = {x - o, y - o, z - o};
    bool outer = false;
    for (int a = 0; a < 3; a++) {
        if (q[a] < 0 || q[a] >= side) return false;
        outer = outer || q[a] % (side - 1) == 0;
    }
    return outer;
}

// Whether every light of the cube's outer layer is lit and every other light dark, for a cube of `side` lights from `o` on each axis.
bool onlyTheShell(const Grid& g, int o, int side) {
    for (int i = 0; i < g.w * g.h * g.d; i++) {
        const int x = i % g.w, y = i / g.w % g.h, z = i / (g.w * g.h);
        if (g.lit(x, y, z) != onShell(x, y, z, o, side)) return false;
    }
    return true;
}
} // namespace

TEST_CASE("RubiksCube on a 7x7x7 cube is a 6x6x6 shell with the far plane of each axis dark") {
    const Grid g{renderCube(7, 7, 7, 3), 7, 7, 7};
    CHECK(onlyTheShell(g, 0, 6));
}

TEST_CASE("RubiksCube on an 8x8x8 cube sits centered, a dark plane on every side") {
    const Grid g{renderCube(8, 8, 8, 3), 8, 8, 8};
    CHECK(onlyTheShell(g, 1, 6));
}

TEST_CASE("RubiksCube's stickers on a 7x7x7 are 2x2 blocks of one color on the front face") {
    const Grid g{renderCube(7, 7, 7, 3), 7, 7, 7};
    for (int y = 0; y < 6; y++)
        for (int x = 0; x < 6; x++) {
            CAPTURE(x); CAPTURE(y);
            CHECK(g.at(x, y, 0) == g.at(x & ~1, y & ~1, 0));
        }
}

TEST_CASE("RubiksCube of order 7 on a 7x7x7 cube lights every light of the outer layer, one a sticker") {
    const Grid g{renderCube(7, 7, 7, 7), 7, 7, 7};
    CHECK(onlyTheShell(g, 0, 7));
}

// ---- Animated turns and the black plastic ----

namespace {
using Frame = mm::RubiksCubeEffect::Frame;

// A frame of a 6x6x6 cube of 2-light stickers, the given turn drawn at the given angle.
Frame cubeFrame(const mm::rubiks::Cube& c, mm::rubiks::Turn t, mm::angle16 angle, bool turning) {
    Frame f{};
    f.cube = &c;
    for (uint8_t i = 0; i < 6; i++) f.color[i] = mm::RGB{static_cast<uint8_t>(40 * (i + 1)), 0, 0};
    f.s = 2;
    f.side = 6;
    f.turn = t;
    f.cos = mm::cos16(angle);
    f.sin = mm::sin16(angle);
    f.turning = turning;
    return f;
}

bool sameColor(mm::RGB a, mm::RGB b) { return a.r == b.r && a.g == b.g && a.b == b.b; }

// How many lights of the 6 x 6 x 6 box the two frames color differently.
int lightsDiffering(const Frame& a, const Frame& b) {
    int differ = 0;
    for (int i = 0; i < 6 * 6 * 6; i++) {
        const mm::Coord3D p{static_cast<mm::lengthType>(i % 6), static_cast<mm::lengthType>(i / 6 % 6), static_cast<mm::lengthType>(i / 36)};
        differ += !sameColor(mm::RubiksCubeEffect::light(p, a), mm::RubiksCubeEffect::light(p, b));
    }
    return differ;
}
} // namespace

TEST_CASE("RubiksCube drawn at a turn's full angle shows the pose the turn lands in, for a quarter, a counter quarter and a half") {
    struct Case { const char* seq; mm::rubiks::Turn turn; mm::angle16 angle; };
    const Case cases[] = {
        {"R", {0, 2, 2, 3}, static_cast<mm::angle16>(-16384)},
        {"U", {1, 0, 0, 1}, 16384},
        {"F'", {2, 0, 0, 3}, static_cast<mm::angle16>(-16384)},
        {"D2", {1, 2, 2, 2}, 32768},
    };
    for (const Case& k : cases) {
        CAPTURE(k.seq);
        mm::rubiks::Cube before;
        before.init(3);
        before.apply("R U F' L");   // a mixed pose
        mm::rubiks::Cube after = before;
        after.apply(k.seq);
        const Frame turning = cubeFrame(before, k.turn, k.angle, true);
        const Frame landed = cubeFrame(after, k.turn, 0, false);
        CHECK(lightsDiffering(turning, landed) == 0);
    }
}

TEST_CASE("RubiksCube midway through R moves only the right slice") {
    mm::rubiks::Cube c;
    c.init(3);
    c.apply("U F");
    const mm::rubiks::Turn r{0, 2, 2, 3};
    const Frame still = cubeFrame(c, r, 0, false), midway = cubeFrame(c, r, static_cast<mm::angle16>(-8192), true);
    int movedInSlice = 0, movedOutside = 0;
    for (mm::lengthType z = 0; z < 6; z++)
        for (mm::lengthType y = 0; y < 6; y++)
            for (mm::lengthType x = 0; x < 6; x++) {
                const bool moved = !sameColor(mm::RubiksCubeEffect::light({x, y, z}, still), mm::RubiksCubeEffect::light({x, y, z}, midway));
                (x / 2 == 2 ? movedInSlice : movedOutside) += moved;
            }
    CHECK(movedInSlice > 0);
    CHECK(movedOutside == 0);
}

TEST_CASE("RubiksCube on a 64x64 panel draws 21-light stickers with a dark border, the black plastic") {
    const Grid g{renderCube(64, 64, 1, 3), 64, 64, 1};
    const int y = 10;   // inside the first row of stickers
    CHECK_FALSE(g.lit(0, y, 0));
    CHECK(g.lit(1, y, 0));
    CHECK(g.lit(19, y, 0));
    CHECK_FALSE(g.lit(20, y, 0));
    CHECK_FALSE(g.lit(21, y, 0));
    CHECK(g.lit(22, y, 0));
    CHECK_FALSE(g.lit(62, y, 0));
    CHECK_FALSE(g.lit(63, y, 0));   // past the 63-light cube
}

// ---- The solver: the beginner's method, one piece a plan ----

namespace {
// A scramble of 40 face turns from a seed, by a textbook linear congruential generator.
mm::rubiks::Cube scrambled(uint32_t seed) {
    mm::rubiks::Cube c;
    c.init(3);
    static constexpr const char* kTurns[] = {"U", "U'", "U2", "D", "D'", "D2", "L", "L'", "L2", "R", "R'", "R2", "F", "F'", "F2", "B", "B'", "B2"};
    for (int i = 0; i < 40; i++) {
        seed = seed * 1664525u + 1013904223u;
        c.apply(kTurns[(seed >> 16) % 18]);
    }
    return c;
}

// Turn the cube by the solver's plan; the number of turns.
int playPlan(mm::rubiks::Cube& c, mm::rubiks::Solver& solver) {
    int turns = 0;
    mm::rubiks::Turn t;
    while (solver.nextTurn(t)) { c.turn(t); turns++; }
    return turns;
}

// Solve by plans until the solver has none left; the number of turns, or -1 when it gives up unsolved.
int solveCount(mm::rubiks::Cube& c, mm::rubiks::Solver& solver) {
    int turns = 0;
    for (int plans = 0; plans < 64 && solver.next(c); plans++) turns += playPlan(c, solver);
    return c.solved() ? turns : -1;
}
} // namespace

TEST_CASE("RubiksCube's solver solves 1,000 seeded scrambles by the beginner's method, each in under 300 turns") {
    mm::rubiks::Solver solver;
    int worst = 0, failed = 0;
    for (uint32_t seed = 1; seed <= 1000; seed++) {
        mm::rubiks::Cube c = scrambled(seed);
        const int turns = solveCount(c, solver);
        if (turns < 0) failed++;
        if (turns > worst) worst = turns;
    }
    MESSAGE("longest solve: " << worst << " turns");
    CHECK(failed == 0);
    CHECK(worst < 300);
}

TEST_CASE("RubiksCube's solver has nothing to plan for a solved cube, or for any order but 3") {
    mm::rubiks::Solver solver;
    mm::rubiks::Cube c;
    c.init(3);
    CHECK_FALSE(solver.next(c));
    c.init(4);
    c.apply("R U");
    CHECK_FALSE(solver.next(c));
}

TEST_CASE("RubiksCube's solver builds the down cross first and keeps it through every later plan") {
    mm::rubiks::Solver solver;
    mm::rubiks::Cube c = scrambled(7);
    // The down face's edge stickers sit at (0,1), (1,0), (1,2) and (2,1) of face 5.
    auto crossDone = [&] { return c.sticker[5][0][1] == 5 && c.sticker[5][1][0] == 5 && c.sticker[5][1][2] == 5 && c.sticker[5][2][1] == 5; };
    int plans = 0, brokenAfter = 0;
    bool built = false;
    for (; plans < 64 && solver.next(c); plans++) {
        playPlan(c, solver);
        if (built && !crossDone()) brokenAfter++;
        built |= crossDone();
    }
    CHECK(built);
    CHECK(brokenAfter == 0);
    CHECK(c.solved());
}
