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

TEST_CASE("A leading MoonLive panel marker cannot close a previous layout card") {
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

    unsigned markers = 0;
    script.placeLights(CoordSink{
        [](void*, nrOfLightsType, lengthType, lengthType, lengthType) {},
        nullptr, &markers, [](void* ctx) { ++*static_cast<unsigned*>(ctx); }});
    CHECK(markers == 1);

    Layouts group;
    group.addChild(&grid);
    group.addChild(&script);
    group.prepare();
    REQUIRE(group.panelCount() == 1);
    CHECK(group.panel(0).count == 128);
    CHECK(group.panel(0).rowLen == 8);
    CHECK(group.panel(0).rows == 16);
    CHECK(group.panel(0).plainRows);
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

TEST_CASE("MoonLiveLayout keeps script names and places its rotated slots beside a Grid") {
    const char* src =
        "class Strip3x2 {\n"
        "  byte calls = 0; byte rotate = 2; int positionX = 7;\n"
        "  void defineControls() {\n"
        "    addControl(\"calls\", calls, 0, 255); addControl(\"rotate\", rotate, 0, 3);\n"
        "    addControl(\"positionX\", positionX, 0, 20);\n"
        "  }\n"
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
    for (const char* name : {"layoutPlacementPositionX", "layoutPlacementPositionY", "layoutPlacementPositionZ",
                             "layoutPlacementRotation90", "layoutPlacementMirrorAxes"}) {
        const auto* c = find(name);
        REQUIRE(c);
        CHECK(c->minMode == mm::kModeExpert);
    }
    const auto* scriptRotate = find("rotate");
    const auto* scriptX = find("positionX");
    const auto* calls = find("calls");
    REQUIRE(scriptRotate);
    REQUIRE(scriptX);
    REQUIRE(calls);
    CHECK(*static_cast<uint8_t*>(scriptRotate->ptr) == 2);
    CHECK(*static_cast<int32_t*>(scriptX->ptr) == 7);
    CHECK(find("layoutPlacementRotation90")->ptr == &layout.rotate);
    CHECK(find("layoutPlacementPositionX")->ptr == &layout.positionX);
    auto& count = *static_cast<uint8_t*>(calls->ptr);
    const CoordSink sink{[](void*, nrOfLightsType, lengthType, lengthType, lengthType) {}, nullptr, nullptr};
    layout.positionX = 10;
    count = 0;
    LightEmitter{&sink}.placePlaced(layout);
    CHECK(count == 1);
    layout.rotate = kRot90;
    count = 0;
    LightEmitter{&sink}.placePlaced(layout);
    CHECK(count == 2);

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

#endif  // MM_MOONLIVE_HAS_HOST_JIT
