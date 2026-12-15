/// @module Layouts

#include "doctest.h"
#include "light/layers/Layer.h"
#include "light/layouts/Layouts.h"
#include "light/layouts/GridLayout.h"
#include "light/layouts/PanelLayout.h"
#include "light/layouts/PanelsLayout.h"
#include "light/layouts/RingLayout.h"
#include "light/layouts/SingleRowLayout.h"
#include "platform/platform_heap.h"
#include "platform/platform_system.h"   // setTestBootRecord

#include <algorithm>
#include <cstring>
#include <limits>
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

TEST_CASE("Layouts clamps the combined count before narrowing it to the light index type") {
    struct MaximumLayout : mm::LayoutBase {
        mm::nrOfLightsType lightCount() const override {
            return std::numeric_limits<mm::nrOfLightsType>::max();
        }
        void placeLights(const mm::CoordSink&) const override {}
    } largest;
    mm::GridLayout one;
    one.width = one.height = one.depth = 1;
    mm::Layouts layouts;
    layouts.addChild(&largest);
    layouts.addChild(&one);
    CHECK(layouts.totalLightCount() == mm::Layouts::maxLights());
}

TEST_CASE("Layer::cellCount clamps oversized boxes and returns zero on non-positive axes") {
    CHECK(mm::Layer::cellCount({0, 8, 1}) == 0);
    CHECK(mm::Layer::cellCount({-1, 8, 1}) == 0);
    CHECK(mm::Layer::cellCount({256, 256, 1}) == mm::LayoutBase::clampedCount(uint64_t{256} * 256));
    CHECK(mm::Layer::cellCount({2000, 2000, 2000}) == std::numeric_limits<mm::nrOfLightsType>::max());
}

// @covers rule:moonlight#invariants
TEST_CASE("Layer shrinks an oversized sparse box so its dimensions never exceed the allocated buffer") {
    struct ResetAlloc {
        ~ResetAlloc() { mm::platform::setTestAllocRefusedFrom(0); }
    } reset;
    // Cap allocations so the host test exercises reduction without allocating gigabytes.
    mm::platform::setTestAllocRefusedFrom(4096);
    mm::GridLayout corner;
    corner.width = corner.height = corner.depth = 1;
    corner.positionX = 3840;
    corner.positionY = 2160;
    corner.positionZ = 2160;
    mm::Layouts layouts;
    layouts.addChild(&corner);
    mm::Layer layer;
    layer.setLayouts(&layouts);
    layer.applyState();
    CHECK(layer.lutSkipped());
    CHECK(mm::Layer::exactCellCount({layer.width(), layer.height(), layer.depth()}) <= layer.buffer().count());
}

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

namespace {

struct TaggedSample {
    mm::nrOfLightsType idx;
    mm::lengthType x, y, z;
    bool gap;
};

std::vector<TaggedSample> collectTagged(const mm::Layouts& layouts) {
    std::vector<TaggedSample> out;
    layouts.placeLights(mm::CoordSink{
        [](void* c, mm::nrOfLightsType i, mm::lengthType x, mm::lengthType y, mm::lengthType z) {
            static_cast<std::vector<TaggedSample>*>(c)->push_back({i, x, y, z, false});
        },
        [](void* c, mm::nrOfLightsType i, mm::lengthType x, mm::lengthType y, mm::lengthType z) {
            static_cast<std::vector<TaggedSample>*>(c)->push_back({i, x, y, z, true});
        },
        &out});
    return out;
}

const mm::ControlDescriptor* findControl(const mm::MoonModule& m, const char* name) {
    for (uint8_t i = 0; i < m.controls().count(); i++) {
        if (std::strcmp(m.controls()[i].name, name) == 0) return &m.controls()[i];
    }
    return nullptr;
}

struct CountingPanelLayout : mm::LayoutBase {
    mutable int passes = 0;
    mm::nrOfLightsType lightCount() const override { return 6; }
    void placeLights(const mm::CoordSink& sink) const override {
        passes++;
        mm::LightEmitter e{&sink, 6};
        for (mm::lengthType y = 0; y < 2; y++)
            for (mm::lengthType x = 0; x < 3; x++) e.addLight(x, y, 0);
        e.nextPanel();
    }
};

} // namespace

TEST_CASE("Every layout and the Layouts container keep placement, orientation and shape for expert mode") {
    mm::PanelLayout panel;
    mm::RingLayout ring;
    mm::SingleRowLayout row;
    for (mm::LayoutBase* l : std::initializer_list<mm::LayoutBase*>{&panel, &ring, &row}) {
        l->defineControls();
        for (const char* name : mm::LayoutBase::kPlacementControls) REQUIRE(findControl(*l, name) != nullptr);   // the names the help reads are the names a script may not take
        for (const char* pos : {"positionX", "positionY", "positionZ"}) {
            const auto* c = findControl(*l, pos);
            REQUIRE(c != nullptr);
            CHECK(c->minMode == mm::kModeExpert);
            CHECK(c->numberField);
        }
        for (const char* xform : {"rotate", "mirror"}) {
            const auto* c = findControl(*l, xform);
            REQUIRE(c != nullptr);
            CHECK(c->minMode == mm::kModeExpert);
        }
    }
    // RingLayout keeps its own arc-sweep "rotation" control beside placement's "rotate".
    CHECK(findControl(ring, "rotation") != nullptr);

    mm::Layouts layouts;
    layouts.defineControls();
    for (const char* name : {"rotate", "mirror", "shape"}) {
        const auto* c = findControl(layouts, name);
        REQUIRE(c != nullptr);
        CHECK(c->minMode == mm::kModeExpert);
        CHECK(layouts.affectsPrepare(name));
    }
    CHECK_FALSE(layouts.affectsPrepare("superSync"));
    CHECK_FALSE(layouts.affectsPrepare("positionX"));
}

TEST_CASE("Per-layout placement positions, rotates around the child box, mirrors, and runs one pass when untransformed") {
    mm::Layouts layouts;
    CountingPanelLayout a;
    a.positionX = 2; a.positionY = 3; a.positionZ = 1;
    CountingPanelLayout b;
    b.positionX = 6; b.positionY = 3; b.rotate = mm::kRot90;
    layouts.addChild(&a);
    layouts.addChild(&b);

    const auto out = collectTagged(layouts);
    REQUIRE(out.size() == 12);
    CHECK(a.passes == 1);   // offset only: single pass
    CHECK(b.passes == 2);   // rotated: pass 1 measures box, pass 2 emits
    // Child A: 3x2 shifted to (2, 3, 1).
    CHECK(out[0].x == 2); CHECK(out[0].y == 3); CHECK(out[0].z == 1);
    CHECK(out[5].x == 4); CHECK(out[5].y == 4); CHECK(out[5].z == 1);
    // Child B: 3x2 rotated 90 deg CW into 2x3 anchored at (6, 3).
    CHECK(out[6].x == 7); CHECK(out[6].y == 3); CHECK(out[6].z == 0);
    CHECK(out[7].x == 7); CHECK(out[7].y == 4);
    CHECK(out[8].x == 7); CHECK(out[8].y == 5);
    CHECK(out[9].x == 6); CHECK(out[9].y == 3);
    CHECK(out[11].x == 6); CHECK(out[11].y == 5);

    // PanelRecorder still infers both 3x2 panels even though panel B is rotated 90 degrees.
    layouts.prepare();
    REQUIRE(layouts.panelCount() == 2);
    CHECK(layouts.panel(0).rowLen == 3); CHECK(layouts.panel(0).rows == 2); CHECK(layouts.panel(0).plainRows);
    CHECK(layouts.panel(1).rowLen == 3); CHECK(layouts.panel(1).rows == 2); CHECK(layouts.panel(1).plainRows);
    layouts.removeChild(&b);
    layouts.removeChild(&a);
}

TEST_CASE("Per-layout 270-degree rotation, mirror, and strip beside a panel keep child box corners anchored") {
    mm::Layouts layouts;
    mm::PanelLayout panel;
    panel.panelWidth = 4; panel.panelHeight = 2; panel.snake = false;
    panel.rotate = mm::kRot270;
    panel.mirror = mm::kMirrorX;
    mm::SingleRowLayout strip;
    strip.width = 4; strip.yPosition = 5;
    strip.positionX = 4;
    strip.mirror = mm::kMirrorX;
    layouts.addChild(&panel);
    layouts.addChild(&strip);

    const auto out = collectTagged(layouts);
    REQUIRE(out.size() == 12);
    // 4x2 rotated 270 CW: (0,0) -> (0,3), (3,0) -> (0,0), (0,1) -> (1,3); mirrored X across 2-wide box swaps x=0 and x=1.
    CHECK(out[0].x == 1); CHECK(out[0].y == 3);
    CHECK(out[3].x == 1); CHECK(out[3].y == 0);
    CHECK(out[4].x == 0); CHECK(out[4].y == 3);
    // SingleRow at yPosition=5, shifted +4 in X and mirrored X around its own [0..3]x[5..5] box stays at y=5.
    CHECK(out[8].x == 7);  CHECK(out[8].y == 5);
    CHECK(out[11].x == 4); CHECK(out[11].y == 5);
    layouts.removeChild(&strip);
    layouts.removeChild(&panel);
}

TEST_CASE("Layouts container whole-wall rotate, mirror, and inscribed circle/ellipse mask outside pixels as real-coordinate gaps") {
    mm::Layouts layouts;
    mm::PanelsLayout wall;
    wall.horizontalPanels = 2; wall.verticalPanels = 1;
    wall.panelWidth = 4; wall.panelHeight = 4; wall.snake = false;
    layouts.addChild(&wall);

    // Whole-wall 90 deg rotation turns an 8x4 wall into 4x8 while preserving both 4x4 panels.
    layouts.rotate = mm::kRot90;
    layouts.prepare();
    REQUIRE(layouts.panelCount() == 2);
    CHECK(layouts.panel(0).rowLen == 4); CHECK(layouts.panel(0).rows == 4); CHECK(layouts.panel(0).plainRows);
    CHECK(layouts.panel(1).rowLen == 4); CHECK(layouts.panel(1).rows == 4); CHECK(layouts.panel(1).plainRows);
    const auto rotOut = collectTagged(layouts);
    REQUIRE(rotOut.size() == 32);
    CHECK(rotOut[0].x == 3); CHECK(rotOut[0].y == 0);    // (0,0) -> (3,0)
    CHECK(rotOut[16].x == 3); CHECK(rotOut[16].y == 4);  // panel 1's (4,0) -> (3,4)

    layouts.rotate = mm::kRot0;
    layouts.mirror = mm::kMirrorX;
    const auto mirrored = collectTagged(layouts);
    REQUIRE(mirrored.size() == 32);
    CHECK(mirrored[0].x == 7); CHECK(mirrored[0].y == 0);
    CHECK(mirrored[16].x == 3); CHECK(mirrored[16].y == 0);
    layouts.mirror = mm::kMirrorNone;

    // Whole-wall circle inscribed in 8x4 (diameter 4 centered at (4, 2)) masks wings as gaps with real coordinates.
    layouts.rotate = mm::kRot0;
    layouts.shape = mm::kShapeCircle;
    CHECK(layouts.hasGaps());
    layouts.prepare();
    REQUIRE(layouts.panelCount() == 2);
    CHECK(layouts.panel(0).rowLen == 4); CHECK(layouts.panel(0).rows == 4); CHECK(layouts.panel(0).plainRows);
    const auto circOut = collectTagged(layouts);
    REQUIRE(circOut.size() == 32);
    CHECK(std::count_if(circOut.begin(), circOut.end(), [](const TaggedSample& s) { return s.gap; }) == 20);
    CHECK(circOut[0].gap);   CHECK(circOut[0].x == 0); CHECK(circOut[0].y == 0);   // far left corner masked
    CHECK_FALSE(circOut[7].gap);  CHECK(circOut[7].x == 3); CHECK(circOut[7].y == 1);  // near center (3,1) lit
    CHECK_FALSE(circOut[20].gap); CHECK(circOut[20].x == 4); CHECK(circOut[20].y == 1); // near center (4,1) lit

    // Ellipse inscribed in 8x4 lights the left/right midpoints (0,1) and masks corners (0,0).
    layouts.shape = mm::kShapeEllipse;
    const auto ellOut = collectTagged(layouts);
    CHECK(ellOut[0].gap);          // corner (0,0) outside ellipse
    CHECK_FALSE(ellOut[4].gap);    // (0,1): dx2=-7, dy2=-1 -> 49*16 + 1*64 = 848 <= 1024 -> inside
    CHECK_FALSE(ellOut[2].gap);    // top midpoint (2,0): dx2=-3, dy2=-3 -> 9*16 + 9*64 = 720 <= 1024 -> inside

    // Layer drops outside gaps in its LUT while preserving the 8x4 physical box.
    mm::Layer layer;
    layer.setLayouts(&layouts);
    layer.prepare();
    CHECK(layer.width() == 8);
    CHECK(layer.height() == 4);
    CHECK(layer.lut().hasLUT());
    int cornerHits = 0, insideHits = 0;
    layer.lut().forEachDestination(0, [&](mm::nrOfLightsType) { cornerHits++; });   // (0,0) masked outside ellipse
    layer.lut().forEachDestination(2, [&](mm::nrOfLightsType) { insideHits++; });   // (2,0) inside ellipse
    CHECK(cornerHits == 0);
    CHECK(insideHits == 1);
    layer.release();
    layouts.removeChild(&wall);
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

TEST_CASE("Layout placement turns a Ring around its own box and preserves wire order") {
    mm::RingLayout ring;
    ring.centerX = 20;
    ring.centerY = 30;
    mm::Layouts layouts;
    layouts.addChild(&ring);
    const auto original = collectTagged(layouts);
    REQUIRE(original.size() > 1);
    const auto x = std::min_element(original.begin(), original.end(), [](auto a, auto b) { return a.x < b.x; })->x;
    const auto [lowY, highY] = std::minmax_element(original.begin(), original.end(), [](auto a, auto b) { return a.y < b.y; });
    ring.rotate = mm::kRot90;
    ring.positionX = 5;
    const auto rotated = collectTagged(layouts);
    REQUIRE(rotated.size() == original.size());
    for (size_t i = 0; i < rotated.size(); i++) {
        CHECK(rotated[i].idx == original[i].idx);
        CHECK(rotated[i].x == x + 5 + highY->y - original[i].y);
        CHECK(rotated[i].y == lowY->y + original[i].x - x);
    }
    layouts.removeChild(&ring);
}

TEST_CASE("Out-of-range placement preserves dark slots and refuses the recorded panel geometry") {
    mm::SingleRowLayout row;
    row.width = 4;
    row.positionX = std::numeric_limits<mm::lengthType>::max() - 2;
    mm::Layouts layouts;
    layouts.addChild(&row);
    layouts.prepare();
    CHECK_FALSE(layouts.panelPositionsValid());
    CHECK(layouts.panelCount() == 0);
    const auto out = collectTagged(layouts);
    REQUIRE(out.size() == 4);
    CHECK_FALSE(out[1].gap);
    CHECK(out[2].gap);
    CHECK(out[3].gap);
    CHECK(out[3].idx == 3);
    layouts.removeChild(&row);
}

TEST_CASE("Ellipse containment is exact across the full coordinate range") {
    using Limits = std::numeric_limits<mm::lengthType>;
    const mm::LayoutBox square{Limits::min(), Limits::min(), Limits::max(), Limits::max(), true};
    CHECK_FALSE(mm::wallShapeContains(mm::kShapeEllipse, square, Limits::max(), Limits::max()));
    CHECK(mm::wallShapeContains(mm::kShapeEllipse, square, Limits::max(), 0));
    auto unequal = square;
    unequal.maxY--;
    CHECK_FALSE(mm::wallShapeContains(mm::kShapeEllipse, unequal, Limits::min(), Limits::min()));
    CHECK(mm::wallShapeContains(mm::kShapeEllipse, unequal, Limits::max(), 0));
    CHECK_FALSE(mm::wallShapeContains(mm::kShapeEllipse, unequal, 0, Limits::max()));
}

namespace {

// Counts four lights but places two, as a layout whose walk falls short of its count does.
struct ShortLayout : mm::LayoutBase {
    mm::nrOfLightsType lightCount() const override { return 4; }
    void placeLights(const mm::CoordSink& sink) const override {
        mm::LightEmitter e{&sink, lightCount()};
        e.addLight(0, 0, 0);
        e.addLight(1, 0, 0);
    }
};

}  // namespace

// A layout's range is what it counts, so the next layout starts at the same index in the counting pass and the emitting pass.
TEST_CASE("A layout that places fewer lights than it counts still takes its whole range, so the next one keeps its index") {
    ShortLayout shortOne;
    mm::GridLayout grid;
    grid.width = 2; grid.height = 1; grid.depth = 1;
    shortOne.positionY = 1;
    mm::Layouts layouts;
    layouts.addChild(&shortOne);
    layouts.addChild(&grid);
    REQUIRE(layouts.totalLightCount() == 6);
    std::vector<mm::nrOfLightsType> gridIdx;
    struct Ctx { std::vector<mm::nrOfLightsType>* out; } ctx{&gridIdx};
    layouts.placeLights(mm::CoordSink{
        [](void* c, mm::nrOfLightsType idx, mm::lengthType, mm::lengthType y, mm::lengthType) {
            if (y == 0) static_cast<Ctx*>(c)->out->push_back(idx);   // the grid's row; the short layout sits at y 1
        }, nullptr, &ctx});
    REQUIRE(gridIdx.size() == 2);
    CHECK(gridIdx[0] == 4);
    CHECK(gridIdx[1] == 5);
    layouts.removeChild(&grid);
    layouts.removeChild(&shortOne);
}
