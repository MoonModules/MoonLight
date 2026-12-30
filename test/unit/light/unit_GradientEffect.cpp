/// @module GradientEffect

#include "doctest.h"
#include "platform/platform_clock.h"   // setTestNowMs
#include <cstdlib>
#include <string>
#include "light/layouts/Layouts.h"
#include "light/effects/GradientEffect.h"
#include "light/layouts/GridLayout.h"

namespace {

/// A grid of lights with Gradient on it, once along x, at a test clock a second in: a clock of 0 hands back the real one.
struct GradientGrid {
    mm::Layouts layouts;
    mm::GridLayout grid;
    mm::Layer layer;
    mm::GradientEffect gradient;
    mm::EffectsCommon common;                               ///< the tempo the effect reads, as the Effects card seats it
    mm::ActiveInstance<mm::EffectsCommon> seat{common};
    mm::Palette saved = *mm::Palettes::active();

    GradientGrid(mm::lengthType w, mm::lengthType h, mm::lengthType d = 1) {
        grid.width = w;
        grid.height = h;
        grid.depth = d;
        layouts.addChild(&grid);
        layer.setLayouts(&layouts);
        layer.setChannelsPerLight(3);
        seat.claim();
        repeats(1, 0, 0);   // once along x, unless a test asks otherwise
        common.tempo = 0;   // a still palette, unless a test turns it
        layer.addChild(&gradient);
        mm::platform::setTestNowMs(1000);
        layer.applyState();
    }
    ~GradientGrid() {
        mm::platform::setTestNowMs(0);
        mm::Palettes::setActiveDirect(saved);
    }

    void repeats(int16_t x, int16_t y, int16_t z) {
        gradient.xRepeat = x;
        gradient.yRepeat = y;
        gradient.zRepeat = z;
    }
    /// One frame at a time, as its bytes.
    std::string frameAt(uint32_t ms) {
        mm::platform::setTestNowMs(ms);
        layer.tick();
        return std::string(reinterpret_cast<const char*>(layer.buffer().data()), layer.buffer().count() * 3);
    }
    /// One light of the last frame, x the fastest axis.
    mm::RGB at(int x, int y, int z = 0) {
        const uint8_t* d = layer.buffer().data() + (static_cast<size_t>(z) * grid.height * grid.width + static_cast<size_t>(y) * grid.width + x) * 3;
        return mm::RGB{d[0], d[1], d[2]};
    }
};

bool same(mm::RGB a, mm::RGB b) { return a.r == b.r && a.g == b.g && a.b == b.b; }

}   // namespace

// The effect runs at a degenerate 0x0x0 grid without crashing.
TEST_CASE("GradientEffect survives a 0x0x0 grid") {
    GradientGrid g(0, 0, 0);
    g.repeats(1, 1, 1);
    g.frameAt(1000);
    CHECK(true);
}

// The card shows a repeat count per axis, then the floor and the shuffle.
TEST_CASE("GradientEffect shows a repeat count per axis, then the floor and the shuffle") {
    mm::GradientEffect gradient;
    gradient.rebuildControls();
    std::string names;
    for (uint8_t i = 0; i < gradient.controls().count(); i++) names += std::string(gradient.controls()[i].name) + " ";
    CHECK(names == "xRepeat yRepeat zRepeat minRGB randomColors ");
}

// A repeat count on one axis spreads the palette along that axis: every light across it shares its color, and the colors change along it.
TEST_CASE("GradientEffect spreads the palette along the axis that repeats, one color across the other two") {
    GradientGrid g(4, 4, 4);
    for (uint8_t axis = 0; axis < 3; axis++) {
        CAPTURE(axis);
        g.repeats(axis == 0, axis == 1, axis == 2);
        g.frameAt(1000);
        // A light by its place along the axis and its two places across it.
        const auto light = [&](int along, int a, int b) { return axis == 0 ? g.at(along, a, b) : axis == 1 ? g.at(a, along, b) : g.at(a, b, along); };
        for (int i = 0; i < 4 * 4 * 4; i++) CHECK(same(light(i / 16, i / 4 % 4, i % 4), light(i / 16, 0, 0)));
        for (int along = 1; along < 4; along++) CHECK_FALSE(same(light(along, 0, 0), light(along - 1, 0, 0)));
    }
}

// A fresh Gradient repeats once along every axis, so the colors move across whatever the layout has: along a strip, which an axis one light wide leaves as it is, and on the diagonal of a panel.
TEST_CASE("GradientEffect starts with one repeat along every axis: along a strip's length, on a panel's diagonal") {
    const mm::GradientEffect fresh;
    CHECK(fresh.xRepeat == 1);
    CHECK(fresh.yRepeat == 1);
    CHECK(fresh.zRepeat == 1);
    GradientGrid strip(1, 8);
    strip.repeats(fresh.xRepeat, fresh.yRepeat, fresh.zRepeat);
    strip.frameAt(1000);
    for (int y = 1; y < 8; y++) CHECK_FALSE(same(strip.at(0, y), strip.at(0, y - 1)));
    GradientGrid alongY(1, 8);
    alongY.repeats(0, 1, 0);
    alongY.frameAt(1000);
    for (int y = 0; y < 8; y++) CHECK(same(strip.at(0, y), alongY.at(0, y)));   // a strip is one light wide and deep, so only its y repeat shows
    GradientGrid panel(8, 8);
    panel.repeats(fresh.xRepeat, fresh.yRepeat, fresh.zRepeat);
    panel.frameAt(1000);
    CHECK(same(panel.at(1, 2), panel.at(2, 1)));
    CHECK_FALSE(same(panel.at(1, 2), panel.at(2, 2)));
}

// A repeat on two axes runs the spread on a diagonal: on a square, lights whose x and y add up the same share a color, the diagonal bands of a rainbow.
TEST_CASE("GradientEffect with a repeat on x and on y spreads the palette on the diagonal, one color where x plus y is the same") {
    GradientGrid g(8, 8);
    g.repeats(1, 1, 0);
    g.frameAt(1000);
    for (int sum = 0; sum < 15; sum++) {
        CAPTURE(sum);
        const int x0 = sum < 8 ? 0 : sum - 7;
        for (int x = x0; x < 8 && sum - x >= 0; x++) CHECK(same(g.at(x, sum - x), g.at(x0, sum - x0)));
    }
    CHECK_FALSE(same(g.at(0, 0), g.at(1, 0)));
    CHECK_FALSE(same(g.at(0, 0), g.at(0, 1)));
}

// A turn is counted finely enough that the far end of a long strip lands where the wheel wraps, with no jump back to the first light.
TEST_CASE("GradientEffect's last light meets the first on a strip of 3,000 lights") {
    GradientGrid strip(1, 3000);
    strip.repeats(0, 1, 0);
    strip.frameAt(1000);
    const mm::RGB first = strip.at(0, 0), last = strip.at(0, 2999), next = strip.at(0, 1);
    const auto apart = [](mm::RGB a, mm::RGB b) { return std::abs(a.r - b.r) + std::abs(a.g - b.g) + std::abs(a.b - b.b); };
    CHECK(apart(last, first) <= apart(first, next) + 3);   // a neighbor's step, where a coarse turn left 12 wheel colors between them
}

// The count is how often the palette shows: at 2 the second half of the lights repeats the first, at 1 it does not.
TEST_CASE("GradientEffect shows the palette as often as the repeat count says") {
    GradientGrid g(8, 1);
    g.frameAt(1000);
    CHECK_FALSE(same(g.at(4, 0), g.at(0, 0)));
    g.repeats(2, 0, 0);
    g.frameAt(1000);
    for (int x = 0; x < 4; x++) CHECK(same(g.at(x + 4, 0), g.at(x, 0)));
    CHECK_FALSE(same(g.at(2, 0), g.at(0, 0)));
}

// A count of 0 on every axis leaves one color on every light.
TEST_CASE("GradientEffect with every repeat at 0 shows one color") {
    GradientGrid g(4, 4, 2);
    g.repeats(0, 0, 0);
    g.frameAt(1000);
    for (int z = 0; z < 2; z++)
        for (int y = 0; y < 4; y++)
            for (int x = 0; x < 4; x++) CHECK(same(g.at(x, y, z), g.at(0, 0, 0)));
}

// A negative count runs the same colors the other way.
TEST_CASE("GradientEffect with a negative repeat runs the palette the other way, along x and through the depth") {
    for (uint8_t axis : {uint8_t{0}, uint8_t{2}}) {
        CAPTURE(axis);
        GradientGrid g(axis == 0 ? 8 : 1, 1, axis == 2 ? 8 : 1);
        const auto light = [&](int i) { return axis == 0 ? g.at(i, 0) : g.at(0, 0, i); };
        g.repeats(axis == 0, 0, axis == 2);
        g.frameAt(1000);
        mm::RGB forward[8];
        for (int i = 0; i < 8; i++) forward[i] = light(i);
        g.repeats(axis == 0 ? -1 : 0, 0, axis == 2 ? -1 : 0);
        g.frameAt(1000);
        for (int i = 0; i < 8; i++) CHECK(same(light(i), forward[(8 - i) % 8]));
    }
}

// A tempo of 0 holds the palette still; any other turns it through the lights once in 8 beats, back where it started after each whole turn.
TEST_CASE("GradientEffect turns the palette through the lights at the Effects card's tempo, and holds it still at 0") {
    for (uint8_t axis : {uint8_t{0}, uint8_t{1}}) {
        GradientGrid g(axis == 0 ? 8 : 1, axis == 0 ? 1 : 8);
        g.repeats(axis == 0, axis == 1, 0);
        g.common.tempo = 0;
        const std::string still = g.frameAt(1000);
        CHECK(g.frameAt(21000) == still);

        g.common.tempo = 60;   // a turn in 8 beats: 8 s
        const std::string start = g.frameAt(8000);
        CHECK(g.frameAt(10000) != start);    // a quarter turn on
        CHECK(g.frameAt(16000) == start);    // a whole turn on
    }
}

// The colors travel the way the count's sign points: on 8 lights at a tempo of 60 a turn takes 8 s, so a second later each color sits one light further along x, and at a negative count one light back.
TEST_CASE("GradientEffect moves its colors toward the far end at a positive repeat and back at a negative one, a light a second on 8 lights at a tempo of 60") {
    for (int16_t repeat : {int16_t{1}, int16_t{-1}}) {
        CAPTURE(repeat);
        GradientGrid g(8, 1);
        g.repeats(repeat, 0, 0);
        g.common.tempo = 60;
        g.frameAt(8000);
        mm::RGB before[8];
        for (int x = 0; x < 8; x++) before[x] = g.at(x, 0);
        g.frameAt(9000);
        const int step = repeat > 0 ? 1 : 7;   // one light on, or one light back around the ring
        for (int x = 0; x < 8; x++) CHECK(same(g.at((x + step) % 8, 0), before[x]));
    }
}

// With shuffled colors a moving light fades from one color into the next: between two frames a short step apart no channel jumps.
TEST_CASE("GradientEffect fades shuffled colors into each other as they move") {
    GradientGrid g(8, 1);
    g.gradient.randomColors = true;
    g.common.tempo = 8;   // a turn a minute
    int largest = 0;
    std::string last = g.frameAt(1000);
    for (uint32_t ms = 1001; ms <= 3000; ms++) {
        const std::string now = g.frameAt(ms);
        for (size_t i = 0; i < now.size(); i++) {
            const int step = std::abs(static_cast<uint8_t>(now[i]) - static_cast<uint8_t>(last[i]));
            if (step > largest) largest = step;
        }
        last = now;
    }
    CHECK(largest > 0);     // it moves
    CHECK(largest <= 8);    // a millisecond is a small step, where an unblended shuffle jumps a whole color
}

// The floor drops the palette's dark entries from the spread: a palette that is mostly black spreads only its lit entries.
TEST_CASE("GradientEffect drops palette entries under minRGB from the spread") {
    GradientGrid g(8, 1);
    mm::Palette half;   // red on the first eight entries, black on the rest
    for (uint8_t i = 0; i < mm::Palette::kEntries; i++) half.entry[i] = i < 8 ? mm::RGB{200, 0, 0} : mm::RGB{0, 0, 0};
    mm::Palettes::setActiveDirect(half);

    g.gradient.minRGB = 150;
    g.frameAt(1000);
    for (int x = 0; x < 8; x++) CHECK(g.at(x, 0).r >= 150);   // every light takes a lit entry
    g.gradient.minRGB = 0;
    g.frameAt(1000);
    CHECK(g.at(6, 0).r == 0);                                 // at a floor of 0 the black entries show
}

// A floor above every entry of the palette leaves the palette as it is, so the lights stay lit.
TEST_CASE("GradientEffect keeps the whole palette when the floor would drop every entry") {
    GradientGrid g(8, 1);
    mm::Palette dim;
    for (uint8_t i = 0; i < mm::Palette::kEntries; i++) dim.entry[i] = mm::RGB{40, static_cast<uint8_t>(i), 0};
    mm::Palettes::setActiveDirect(dim);
    g.gradient.minRGB = 255;
    g.frameAt(1000);
    for (int x = 0; x < 8; x++) CHECK(g.at(x, 0).r == 40);
}
