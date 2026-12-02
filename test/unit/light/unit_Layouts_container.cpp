/// @module Layouts

#include "doctest.h"
#include "light/layouts/Layouts.h"
#include "light/layouts/GridLayout.h"
#include "light/layouts/PanelLayout.h"
#include "light/layouts/PanelsLayout.h"
#include "platform/platform_heap.h"
#include "platform/platform_system.h"   // setTestBootRecord

#include <string>
#include <vector>

// Layouts skips disabled children in totalLightCount and placeLights, and later enabled children shift down to close the gap, as Layer, Effects and Drivers gate theirs.

namespace {

struct Sample {
    mm::nrOfLightsType idx;
    mm::lengthType x, y, z;
};

void collect(void* ctx, mm::nrOfLightsType idx, mm::lengthType x, mm::lengthType y, mm::lengthType z) {
    static_cast<std::vector<Sample>*>(ctx)->push_back({idx, x, y, z});
}

} // namespace

// Disabled layouts contribute nothing; enabled siblings shift down to close the gap (no index holes).
TEST_CASE("Layouts skips disabled children and shifts indices") {
    mm::Layouts layouts;
    mm::GridLayout a;
    a.width = 4; a.height = 1; a.depth = 1;   // 4 lights, indices 0..3 when active
    mm::GridLayout b;
    b.width = 2; b.height = 1; b.depth = 1;   // 2 lights, indices 4..5 when both active
    layouts.addChild(&a);
    layouts.addChild(&b);

    // Both enabled: 6 lights total, A occupies 0..3, B occupies 4..5.
    CHECK(layouts.totalLightCount() == 6);
    std::vector<Sample> samples;
    layouts.placeLights(mm::CoordSink{collect, nullptr, &samples});
    REQUIRE(samples.size() == 6);
    CHECK(samples[0].idx == 0);
    CHECK(samples[3].idx == 3);
    CHECK(samples[4].idx == 4);
    CHECK(samples[5].idx == 5);

    // Disable A: total drops to B's 2 lights and B shifts to indices 0..1.
    a.setEnabled(false);
    CHECK(layouts.totalLightCount() == 2);
    samples.clear();
    layouts.placeLights(mm::CoordSink{collect, nullptr, &samples});
    REQUIRE(samples.size() == 2);
    CHECK(samples[0].idx == 0);
    CHECK(samples[1].idx == 1);
    // Coordinates are B's (a 2-wide grid starting at x=0), not A's.
    CHECK(samples[0].x == 0);
    CHECK(samples[1].x == 1);

    // Disable B too: zero lights.
    b.setEnabled(false);
    CHECK(layouts.totalLightCount() == 0);
    samples.clear();
    layouts.placeLights(mm::CoordSink{collect, nullptr, &samples});
    CHECK(samples.empty());

    // Re-enable both: original layout restored.
    a.setEnabled(true);
    b.setEnabled(true);
    CHECK(layouts.totalLightCount() == 6);
    samples.clear();
    layouts.placeLights(mm::CoordSink{collect, nullptr, &samples});
    REQUIRE(samples.size() == 6);
    CHECK(samples[0].idx == 0);
    CHECK(samples[5].idx == 5);
}

// Disabling the Layouts container itself zeroes totalLightCount and yields no coordinates.
TEST_CASE("Disabling the Layouts container reports zero lights and an empty iteration") {
    // The Scheduler can't gate Layouts (no tick() to skip) so totalLightCount / placeLights apply the gate themselves. Same universal-enable intent as every other container: disabled means no contribution.
    mm::Layouts layouts;
    mm::GridLayout g;
    g.width = 3; g.height = 1; g.depth = 1;
    layouts.addChild(&g);

    CHECK(layouts.totalLightCount() == 3);

    layouts.setEnabled(false);
    CHECK(layouts.totalLightCount() == 0);
    std::vector<Sample> samples;
    layouts.placeLights(mm::CoordSink{collect, nullptr, &samples});
    CHECK(samples.empty());

    layouts.setEnabled(true);
    CHECK(layouts.totalLightCount() == 3);
}

// A layout too large for the device's memory crashes it at every boot, so safe mode places only the first 1,024 lights and says so.
TEST_CASE("safe mode places the first 1024 lights of a larger layout") {
    struct Record { ~Record() { mm::platform::setTestBootRecord({}); } } guard;
    mm::platform::setTestBootRecord({0, 2});
    mm::Layouts layouts;
    mm::GridLayout grid;
    grid.width = 64; grid.height = 64; grid.depth = 1;
    layouts.addChild(&grid);
    CHECK(layouts.totalLightCount() == mm::Layouts::kSafeModeLights);
    std::vector<Sample> samples;
    layouts.placeLights(mm::CoordSink{collect, nullptr, &samples});
    CHECK(samples.size() == mm::Layouts::kSafeModeLights);
    layouts.prepare();
    REQUIRE(layouts.status() != nullptr);
    CHECK(std::string(layouts.status()).find("safe mode") != std::string::npos);
    layouts.removeChild(&grid);
}

TEST_CASE("Layouts records per-panel span, rowLen, rows, and plainRows for Panel, Panels, and unmarked Grids") {
    {
        mm::Layouts layouts;
        mm::PanelsLayout wall;
        wall.horizontalPanels = 2;
        wall.verticalPanels = 3;
        wall.panelWidth = 16;
        wall.panelHeight = 8;
        wall.snake = false;
        layouts.addChild(&wall);
        layouts.prepare();

        CHECK(layouts.hasPanelMarkers());
        REQUIRE(layouts.panelCount() == 6);
        for (size_t i = 0; i < 6; i++) {
            CAPTURE(i);
            const mm::LayoutPanel& p = layouts.panel(i);
            CHECK(p.start == i * 128);
            CHECK(p.count == 128);
            CHECK(p.rowLen == 16);
            CHECK(p.rows == 8);
            CHECK(p.plainRows);
        }
        layouts.removeChild(&wall);
    }
    {
        mm::Layouts layouts;
        mm::PanelLayout panel;
        panel.panelWidth = 16;
        panel.panelHeight = 8;
        panel.snake = true;
        layouts.addChild(&panel);
        layouts.prepare();

        CHECK(layouts.hasPanelMarkers());
        REQUIRE(layouts.panelCount() == 1);
        CHECK(layouts.panel(0).rowLen == 16);
        CHECK(layouts.panel(0).rows == 8);
        CHECK_FALSE(layouts.panel(0).plainRows);
        layouts.removeChild(&panel);
    }
    {
        mm::Layouts layouts;
        mm::GridLayout grid;
        grid.width = 12; grid.height = 6; grid.depth = 1;
        layouts.addChild(&grid);
        layouts.prepare();

        CHECK_FALSE(layouts.hasPanelMarkers());
        REQUIRE(layouts.panelCount() == 1);
        CHECK(layouts.panel(0).rowLen == 12);
        CHECK(layouts.panel(0).rows == 6);
        CHECK(layouts.panel(0).plainRows);
        layouts.removeChild(&grid);
    }
}

namespace {

// A custom layout emitting two 4x4 panels with a masked pixel 0 (real-coordinate addGap) and duplicate/trailing nextPanel() calls.
struct MaskedPanelsLayout : mm::LayoutBase {
    mm::nrOfLightsType lightCount() const override { return 32; }
    bool hasGaps() const override { return true; }
    void placeLights(const mm::CoordSink& sink) const override {
        mm::LightEmitter e{&sink};
        e.nextPanel();   // empty leading marker: must be a no-op
        for (uint8_t p = 0; p < 2; p++) {
            for (mm::lengthType y = 0; y < 4; y++) {
                for (mm::lengthType x = 0; x < 4; x++) {
                    const mm::lengthType gx = static_cast<mm::lengthType>(p * 4 + x);
                    if (x == 0 && y == 0) e.addGap(gx, y, 0);
                    else e.addLight(gx, y, 0);
                }
            }
            e.nextPanel();
            e.nextPanel();   // duplicate trailing marker: must be a no-op
        }
    }
};

} // namespace

TEST_CASE("nextPanel() ignores empty runs and real-coordinate addGap() preserves row-length inference") {
    mm::Layouts layouts;
    MaskedPanelsLayout masked;
    layouts.addChild(&masked);
    layouts.prepare();

    CHECK(layouts.hasPanelMarkers());
    REQUIRE(layouts.panelCount() == 2);
    for (size_t i = 0; i < 2; i++) {
        CHECK(layouts.panel(i).start == i * 16);
        CHECK(layouts.panel(i).count == 16);
        CHECK(layouts.panel(i).rowLen == 4);
        CHECK(layouts.panel(i).rows == 4);
        CHECK(layouts.panel(i).plainRows);
    }
    layouts.removeChild(&masked);
}

TEST_CASE("Layouts hides partial panel records after allocation failure and retries on prepare") {
    struct RestoreAlloc { ~RestoreAlloc() { mm::platform::setTestMaxAllocBlock(0); } } restore;
    mm::Layouts layouts;
    mm::PanelsLayout wall;
    wall.horizontalPanels = 3;
    wall.verticalPanels = 2;
    layouts.addChild(&wall);
    mm::platform::setTestMaxAllocBlock(4 * sizeof(mm::LayoutPanel));
    layouts.prepare();
    CHECK_FALSE(layouts.panelRecordComplete());
    CHECK(layouts.panelCount() == 0);
    CHECK(std::string(layouts.status()).find("not enough memory") != std::string::npos);

    mm::platform::setTestMaxAllocBlock(0);
    layouts.prepare();
    CHECK(layouts.panelRecordComplete());
    REQUIRE(layouts.panelCount() == 6);
    CHECK(layouts.panel(4).start == 4 * wall.panelWidth * wall.panelHeight);
    layouts.release();
    CHECK(layouts.panelCount() == 0);
    layouts.removeChild(&wall);
}

namespace {

// One 16 by 8 panel emitted through a placement function, so a test can mount it any way round.
struct MountedPanelLayout : mm::LayoutBase {
    mm::lengthType (*x)(uint32_t);
    mm::lengthType (*y)(uint32_t);
    mm::nrOfLightsType lightCount() const override { return 128; }
    void placeLights(const mm::CoordSink& sink) const override {
        mm::LightEmitter e{&sink};
        for (uint32_t j = 0; j < 128; j++) e.addLight(x(j), y(j), 0);
        e.nextPanel();
    }
};

// Record one mounted panel and return it.
mm::LayoutPanel recordMounted(mm::lengthType (*x)(uint32_t), mm::lengthType (*y)(uint32_t)) {
    mm::Layouts layouts;
    MountedPanelLayout mounted;
    mounted.x = x;
    mounted.y = y;
    layouts.addChild(&mounted);
    layouts.prepare();
    REQUIRE(layouts.panelCount() == 1);
    const mm::LayoutPanel p = layouts.panel(0);
    layouts.removeChild(&mounted);
    return p;
}

} // namespace

TEST_CASE("a panel mounted mirrored or turned a quarter still records plain rows in its own orientation") {
    // Rows run right to left.
    const mm::LayoutPanel mirrored = recordMounted([](uint32_t j) { return static_cast<mm::lengthType>(15 - j % 16); },
                                                   [](uint32_t j) { return static_cast<mm::lengthType>(j / 16); });
    CHECK(mirrored.rowLen == 16);
    CHECK(mirrored.rows == 8);
    CHECK(mirrored.plainRows);
    // Portrait: a panel row runs down the picture.
    const mm::LayoutPanel portrait = recordMounted([](uint32_t j) { return static_cast<mm::lengthType>(7 - j / 16); },
                                                   [](uint32_t j) { return static_cast<mm::lengthType>(j % 16); });
    CHECK(portrait.rowLen == 16);
    CHECK(portrait.rows == 8);
    CHECK(portrait.plainRows);
}

TEST_CASE("a Panels stack with rotateP records each rotated panel as its own panel") {
    // Three panels stacked: the middle one runs upside down, and it still ends where the driver reads a panel boundary.
    mm::Layouts layouts;
    mm::PanelsLayout stack;
    stack.horizontalPanels = 1;
    stack.verticalPanels = 3;
    stack.panelWidth = 4;
    stack.panelHeight = 3;
    stack.snake = false;
    stack.rotateP = true;
    layouts.addChild(&stack);
    layouts.prepare();

    REQUIRE(layouts.panelCount() == 3);
    for (size_t i = 0; i < 3; i++) {
        CAPTURE(i);
        const mm::LayoutPanel& p = layouts.panel(i);
        CHECK(p.start == i * 12);
        CHECK(p.count == 12);
        CHECK(p.rowLen == 4);
        CHECK(p.rows == 3);
        CHECK(p.plainRows);
    }
    layouts.removeChild(&stack);
}
