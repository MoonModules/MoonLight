/// @module MoonLiveLayout
/// @also LayoutBase, Layer

/// A scripted layout's gaps: `addGap` places a dark slot the driver clocks in wiring order, as a light behind a round frame stays dark under every layer.

#include "doctest.h"
#include "MoonLiveScriptFixture.h"
#include "light/moonlive/MoonLiveLayout.h"
#include "light/layers/Layer.h"
#include "light/layouts/Layouts.h"
#include "light/layouts/GridLayout.h"

#include <cstring>
#include <filesystem>
#include <set>
#include <vector>

using namespace mm;

// Every case compiles a script and runs its native code, so it needs a JIT backend for the host ISA, as unit_MoonLiveLayout does.
#if MM_MOONLIVE_HAS_HOST_JIT

namespace {
struct GapEntry { nrOfLightsType idx; lengthType x, y; bool gap; };

const char* const kCornerGaps =
    "class CornerGapsLayout {\n"
    "  byte gaps = 1;\n"
    "  void defineControls() { addControl(\"gaps\", gaps, 0, 1); }\n"
    "  void placeLights() {\n"
    "    for (int y = 0; y < 4; y = y + 1) {\n"
    "      for (int x = 0; x < 4; x = x + 1) {\n"
    "        int edgeX = 0; int edgeY = 0;\n"
    "        if (x == 0) { edgeX = 1; } if (x == 3) { edgeX = 1; }\n"
    "        if (y == 0) { edgeY = 1; } if (y == 3) { edgeY = 1; }\n"
    "        if (gaps == 1 && edgeX == 1 && edgeY == 1) { addGap(x, y, 0); } else { addLight(x, y, 0); }\n"
    "      }\n"
    "    }\n"
    "  }\n"
    "}\n";

bool isCorner(nrOfLightsType idx) { return idx == 0 || idx == 3 || idx == 12 || idx == 15; }
}  // namespace

TEST_CASE("addGap places a slot the driver clocks and nothing lights") {
    MoonLiveLayout l;
    l.defineControls();
    l.setScript(mmWriteScript(kCornerGaps));
    l.prepare();

    CHECK(l.lightCount() == 16);   // a gap is a wire slot, so it counts
    CHECK(l.hasGaps());

    std::vector<GapEntry> v;
    CoordSink sink{
        [](void* c, nrOfLightsType i, lengthType x, lengthType y, lengthType) {
            static_cast<std::vector<GapEntry>*>(c)->push_back({i, x, y, false});
        },
        [](void* c, nrOfLightsType i, lengthType x, lengthType y, lengthType) {
            static_cast<std::vector<GapEntry>*>(c)->push_back({i, x, y, true});
        },
        &v};
    l.placeLights(sink);
    REQUIRE(v.size() == 16);
    for (nrOfLightsType i = 0; i < 16; i++) {
        INFO("slot " << (int)i);
        CHECK(v[i].idx == i);     // indices run on through the gaps, in call order
        CHECK(v[i].x == i % 4);   // every slot keeps its true position
        CHECK(v[i].y == i / 4);
        CHECK(v[i].gap == isCorner(i));
    }
}

TEST_CASE("a scripted layout with gaps maps no light to them, and switching gaps off and on never leaves a stale map") {
    MoonLiveLayout layout;
    layout.defineControls();
    layout.setScript(mmWriteScript(kCornerGaps));
    layout.prepare();
    layout.rebuildControls();   // the script's `gaps` control exists once it has compiled

    Layouts group;
    group.addChild(&layout);
    Layer layer;
    layer.setLayouts(&group);
    layer.setChannelsPerLight(3);
    layer.defineControls();

    auto setGaps = [&](uint8_t v) {
        const auto& cs = layout.controls();
        for (uint8_t i = 0; i < cs.count(); i++)
            if (cs[i].name && std::strcmp(cs[i].name, "gaps") == 0) *static_cast<uint8_t*>(cs[i].ptr) = v;
    };
    // The physical slots any light reaches: a gap must be reached by none.
    auto litSlots = [&]() {
        std::set<nrOfLightsType> lit;
        const MappingLUT& lut = layer.lut();
        for (nrOfLightsType li = 0; li < lut.logicalCount(); li++)
            lut.forEachDestination(li, [&](nrOfLightsType d) { lit.insert(d); });
        return lit;
    };

    // Off, on, off, on: the flag the Layer reads comes from the count it took last.
    for (uint8_t gaps : {0, 1, 0, 1}) {
        INFO("gaps " << (int)gaps);
        setGaps(gaps);
        group.applyState();
        layer.applyState();
        CHECK(layer.physicalLightCount() == 16);
        CHECK(layout.hasGaps() == (gaps == 1));
        if (gaps == 0) {
            CHECK_FALSE(layer.lut().hasLUT());   // no gap: the dense identity fast path
        } else {
            REQUIRE(layer.lut().hasLUT());   // a gap needs the folded map, or identity would light it
            const auto lit = litSlots();
            CHECK(lit.size() == 12);
            for (nrOfLightsType c : {0, 3, 12, 15}) CHECK(lit.count(c) == 0);
        }
    }
}

namespace {

const char* const kTwoPanelsWithMaskedOrigin =
    "class TwoPanelsMaskedLayout {\n"
    "  void placeLights() {\n"
    "    nextPanel();\n"
    "    for (int p = 0; p < 2; p = p + 1) {\n"
    "      for (int y = 0; y < 4; y = y + 1) {\n"
    "        for (int x = 0; x < 6; x = x + 1) {\n"
    "          int gx = p * 6 + x;\n"
    "          if (x == 0 && y == 0) { addGap(gx, y, 0); } else { addLight(gx, y, 0); }\n"
    "        }\n"
    "      }\n"
    "      nextPanel();\n"
    "      nextPanel();\n"
    "    }\n"
    "  }\n"
    "}\n";

std::string readFactoryLayout(const char* relPath) {
    const std::filesystem::path root = std::filesystem::path(__FILE__).parent_path().parent_path().parent_path().parent_path();
    const std::string full = (root / relPath).string();
    FILE* f = std::fopen(full.c_str(), "rb");
    REQUIRE(f != nullptr);
    std::string text;
    char buf[1024];
    while (size_t n = std::fread(buf, 1, sizeof(buf), f)) text.append(buf, n);
    std::fclose(f);
    return text;
}

void checkTwoPanels(Layouts& group, uint16_t rowLen, uint16_t rows) {
    const nrOfLightsType perPanel = static_cast<nrOfLightsType>(rowLen) * rows;
    CHECK(group.hasPanelMarkers());
    REQUIRE(group.panelCount() == 2);
    for (size_t i = 0; i < 2; i++) {
        CHECK(group.panel(i).start == i * perPanel);
        CHECK(group.panel(i).count == perPanel);
        CHECK(group.panel(i).rowLen == rowLen);
        CHECK(group.panel(i).rows == rows);
        CHECK(group.panel(i).plainRows);
    }
}

}  // namespace

TEST_CASE("MoonLive nextPanel() records panel boundaries, ignores empty runs, and keeps masked pixel 0 grid geometry") {
    MoonLiveLayout layout;
    layout.defineControls();
    layout.setScript(mmWriteScript(kTwoPanelsWithMaskedOrigin));
    layout.prepare();

    Layouts group;
    group.addChild(&layout);
    group.prepare();
    checkTwoPanels(group, 6, 4);   // the script's empty and duplicate markers leave exactly two panels
    group.removeChild(&layout);
}

TEST_CASE("the factory layouts stacked128.mll and stacked128_round.mll declare two 128x64 plain-row panels") {
    for (const char* path : {"moonlive/layouts/stacked128.mll", "moonlive/layouts/stacked128_round.mll"}) {
        CAPTURE(path);
        const std::string src = readFactoryLayout(path);
        MoonLiveLayout layout;
        layout.defineControls();
        layout.setScript(mmWriteScript(src.c_str()));
        layout.prepare();
        REQUIRE(layout.lightCount() == 16384);
        CHECK(layout.hasGaps() == (std::strstr(path, "round") != nullptr));

        Layouts group;
        group.addChild(&layout);
        group.prepare();
        checkTwoPanels(group, 128, 64);
        group.removeChild(&layout);
    }
}

TEST_CASE("the factory layout cube3x64.mll declares three 64x64 panels, and its viewing-angle correction keeps every light") {
    const std::string src = readFactoryLayout("moonlive/layouts/cube3x64.mll");
    MoonLiveLayout layout;
    layout.defineControls();
    layout.setScript(mmWriteScript(src.c_str()));
    layout.prepare();   // binds the script's controls
    for (const uint8_t correction : {uint8_t(0), uint8_t(15), uint8_t(31)}) {
        CAPTURE(int(correction));
        const auto& cs = layout.controls();
        uint8_t found = 0;
        for (uint8_t i = 0; i < cs.count(); i++)
            if (cs[i].name && (std::strcmp(cs[i].name, "correctX") == 0 || std::strcmp(cs[i].name, "correctY") == 0)) {
                *static_cast<uint8_t*>(cs[i].ptr) = correction;
                found++;
            }
        REQUIRE(found == 2);
        layout.prepare();
        REQUIRE(layout.lightCount() == 12288);
        Layouts group;
        group.addChild(&layout);
        group.prepare();
        REQUIRE(group.panelCount() == 3);
        for (size_t k = 0; k < 3; k++) {
            CAPTURE(k);
            CHECK(group.panel(k).rowLen == 64);
            CHECK(group.panel(k).rows == 64);
            CHECK(group.panel(k).plainRows);
        }
        group.removeChild(&layout);
    }
}

TEST_CASE("MoonLiveLayout takes the same placement controls as every layout and places its rotated slots beside a Grid") {
    const char* src =
        "class Strip3x2 {\n"
        "  byte calls = 0;\n"
        "  void defineControls() { addControl(\"calls\", calls, 0, 255); }\n"
        "  void placeLights() { calls = calls + 1;\n"
        "    for (int y = 0; y < 2; y = y + 1) {\n"
        "      for (int x = 0; x < 3; x = x + 1) { addLight(x, y, 0); }\n"
        "    }\n"
        "    nextPanel();\n"
        "  }\n"
        "}\n";
    MoonLiveLayout layout;
    layout.defineControls();
    layout.setScript(mmWriteScript(src));
    layout.prepare();
    // Placement controls survive MoonLiveLayout's rebuildControls() at prepare() time.
    auto find = [&](const char* name) -> const ControlDescriptor* {
        for (uint8_t i = 0; i < layout.controls().count(); i++)
            if (std::strcmp(layout.controls()[i].name, name) == 0) return &layout.controls()[i];
        return nullptr;
    };
    for (const char* name : LayoutBase::kPlacementControls) {
        const auto* c = find(name);
        REQUIRE(c);
        CHECK(c->minMode == mm::kModeExpert);
    }
    const auto* calls = find("calls");
    REQUIRE(calls);
    CHECK(find("rotate")->ptr == &layout.rotate);
    CHECK(find("positionX")->ptr == &layout.positionX);
    auto& count = *static_cast<uint8_t*>(calls->ptr);
    const CoordSink sink{[](void*, nrOfLightsType, lengthType, lengthType, lengthType) {}, nullptr, nullptr};
    layout.positionX = 10;
    count = 0;
    LightEmitter{&sink}.placePlaced(layout);
    CHECK(count == 2);   // the count that sizes its range, then the emit
    layout.rotate = kRot90;
    count = 0;
    LightEmitter{&sink}.placePlaced(layout);
    CHECK(count == 3);   // a rotated layout measures its box first

    layout.positionY = 5;
    Layouts group;
    GridLayout grid;
    grid.width = 2;
    grid.height = 2;
    group.addChild(&layout);
    group.addChild(&grid);
    group.prepare();
    REQUIRE(group.panelCount() == 2);
    CHECK(group.panel(0).rowLen == 3);
    CHECK(group.panel(0).rows == 2);
    CHECK(group.panel(0).plainRows);
    CHECK(group.panel(1).start == 6);
    struct Pt { mm::lengthType x, y; };
    std::vector<Pt> pts;
    group.placeLights(mm::CoordSink{
        [](void* c, mm::nrOfLightsType, mm::lengthType x, mm::lengthType y, mm::lengthType) {
            static_cast<std::vector<Pt>*>(c)->push_back({x, y});
        }, nullptr, &pts});
    REQUIRE(pts.size() == 10);
    CHECK(pts[6].x == 0); CHECK(pts[6].y == 0);
    CHECK(pts[0].x == 11); CHECK(pts[0].y == 5);   // (0,0) rotated 90 CW in 3x2 -> (1,0) + (10,5)
    CHECK(pts[2].x == 11); CHECK(pts[2].y == 7);   // (2,0) -> (1,2) + (10,5)
    CHECK(pts[3].x == 10); CHECK(pts[3].y == 5);   // (0,1) -> (0,0) + (10,5)
    group.removeChild(&grid);
    group.removeChild(&layout);
}

// A placement control's name means one thing on every layout, so a script that declares one is refused rather than given a second name.
TEST_CASE("A MoonLive layout that declares a placement control's name is refused and places no lights") {
    MoonLiveLayout layout;
    layout.defineControls();
    layout.setScript(mmWriteScript(
        "class Clash { byte rotate = 2; byte cols = 4; "
        "void defineControls() { addControl(\"rotate\", rotate, 0, 3); addControl(\"cols\", cols, 1, 8); } "
        "void placeLights() { addLight(0, 0, 0); } }"));
    layout.prepare();
    REQUIRE(layout.status() != nullptr);
    CHECK(layout.severity() == MoonModule::Severity::Error);
    CHECK(std::strstr(layout.status(), "placement control's name") != nullptr);
    CHECK(layout.lightCount() == 0);
    unsigned placed = 0;
    layout.placeLights(CoordSink{[](void* c, nrOfLightsType, lengthType, lengthType, lengthType) { ++*static_cast<unsigned*>(c); },
                                 nullptr, &placed});
    CHECK(placed == 0);
    unsigned rotates = 0, cols = 0;
    for (uint8_t i = 0; i < layout.controls().count(); i++) {
        if (std::strcmp(layout.controls()[i].name, "rotate") == 0) rotates++;
        if (std::strcmp(layout.controls()[i].name, "cols") == 0) cols++;
    }
    CHECK(rotates == 1);   // only the placement control
    CHECK(cols == 0);      // none of the refused script's controls
}

// A marker closes the lights since the previous one, so a script that starts with nextPanel() closes the Grid before it as its own panel.
TEST_CASE("A leading MoonLive panel marker closes the previous layout's lights as their own panel") {
    GridLayout grid;
    grid.width = grid.height = 8;
    MoonLiveLayout script;
    script.positionY = 8;
    script.defineControls();
    script.setScript(mmWriteScript(
        "class BottomHalf { void placeLights() { nextPanel(); "
        "for (int y = 0; y < 8; y = y + 1) { "
        "for (int x = 0; x < 8; x = x + 1) { addLight(x, y, 0); } } "
        "nextPanel(); nextPanel(); } }"));
    script.prepare();

    Layouts group;
    group.addChild(&grid);
    group.addChild(&script);
    group.prepare();
    REQUIRE(group.panelCount() == 2);   // the empty run after the last marker records nothing
    CHECK(group.panel(0).count == 64);
    CHECK(group.panel(0).rowLen == 8);
    CHECK(group.panel(1).start == 64);
    CHECK(group.panel(1).count == 64);
    CHECK(group.panel(1).rows == 8);
}

TEST_CASE("A MoonLive layout's last declared panel ends with the layout, so the next card's lights form their own panel") {
    MoonLiveLayout script;
    script.defineControls();
    script.setScript(mmWriteScript(
        "class Face { void placeLights() { beginPanel(8, 8); "
        "for (int y = 0; y < 8; y = y + 1) { "
        "for (int x = 0; x < 8; x = x + 1) { addLight(x, y, 0); } } } }"));
    script.prepare();
    GridLayout grid;
    grid.width = grid.height = 8;
    grid.positionY = 8;

    Layouts group;
    group.addChild(&script);
    group.addChild(&grid);
    group.prepare();
    REQUIRE(group.panelCount() == 2);
    CHECK(group.panel(0).count == 64);
    CHECK(group.panel(0).rows == 8);
    CHECK(group.panel(1).start == 64);
    CHECK(group.panel(1).count == 64);
}

TEST_CASE("MoonLive beginPanel with no slots before the next declaration records the empty panel, so a driver names it") {
    MoonLiveLayout script;
    script.defineControls();
    script.setScript(mmWriteScript(
        "class TwoDeclared { void placeLights() { beginPanel(2, 2); beginPanel(2, 2); "
        "addLight(0, 0, 0); addLight(1, 0, 0); addLight(0, 1, 0); addLight(1, 1, 0); } }"));
    script.prepare();
    Layouts group;
    group.addChild(&script);
    group.prepare();
    REQUIRE(group.panelCount() == 2);
    CHECK(group.panel(0).count == 0);
    CHECK(group.panel(0).rows == 0);
    CHECK(group.panel(0).declaredCols == 2);
    CHECK(group.panel(1).count == 4);
    CHECK(group.panel(1).rows == 2);
}

TEST_CASE("MoonLive beginPanel keeps physical rows independent of projected positions") {
    MoonLiveLayout script;
    script.defineControls();
    script.setScript(mmWriteScript(
        "class Projected { void placeLights() { "
        "beginPanel(2, 2); addLight(0, 1, 0); addLight(1, 0, 0); "
        "addLight(1, 2, 0); addGap(2, 1, 0); "
        "beginPanel(2, 2); addLight(3, 0, 0); addLight(4, 0, 0); "
        "nextPanel(); addLight(5, 0, 0); addLight(6, 0, 0); } }"));
    script.prepare();
    Layouts group;
    group.addChild(&script);
    group.prepare();
    REQUIRE(group.panelCount() == 3);
    CHECK(group.panel(0).rowLen == 2);
    CHECK(group.panel(0).rows == 2);
    CHECK(group.panel(0).plainRows);
    CHECK(group.panel(1).start == 4);
    CHECK(group.panel(1).rows == 0);  // incomplete declaration
    CHECK(group.panel(1).declaredCols == 2);
    CHECK(group.panel(1).declaredRows == 2);
    CHECK(group.panel(2).declaredCols == 0);  // inferred
    CHECK(group.panel(2).rowLen == 2);
    CHECK(group.panel(2).rows == 1);  // inference resumes
}

#endif  // MM_MOONLIVE_HAS_HOST_JIT
