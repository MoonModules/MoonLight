/// @module PictureEffect
/// @also PictureService

/// The picture effect: each cell reads its part of the active picture, point or area, fitted or stretched, on a plane or a cube.

#include "doctest.h"
#include "core/module/Scheduler.h"
#include "core/services/PictureService.h"
#include "light/effects/PictureEffect.h"
#include "light/layouts/GridLayout.h"
#include "light/layouts/Layouts.h"

#include <cstring>
#include <string>

namespace {
// Eight bars across the top two thirds (white, yellow, cyan, green, magenta, red, blue, black) over a black-to-white ramp, written as a source writes.
void writeBars(mm::PictureService& pic) {
    static constexpr uint8_t kBars[8][3] = {{255, 255, 255}, {255, 255, 0}, {0, 255, 255}, {0, 255, 0},
                                             {255, 0, 255}, {255, 0, 0}, {0, 0, 255}, {0, 0, 0}};
    const uint32_t w = pic.width, h = pic.height, barsBottom = (h * 2 + 2) / 3;
    uint8_t* rgb = pic.beginWrite();
    REQUIRE(rgb != nullptr);
    for (uint32_t y = 0; y < h; y++)
        for (uint32_t x = 0; x < w; x++) {
            uint8_t* p = rgb + (y * w + x) * 3;
            if (y < barsBottom) std::memcpy(p, kBars[x * 8 / w], 3);
            else p[0] = p[1] = p[2] = static_cast<uint8_t>(w > 1 ? x * 255 / (w - 1) : 255);
        }
    pic.endWrite();
}

// A plain grid with the effect alone on its layer, and `pw` x `ph` bars as the active picture.
struct PictureRig {
    mm::PictureService pic;
    mm::Layouts layouts;
    mm::GridLayout grid;
    mm::Layer layer;
    mm::PictureEffect fx;

    PictureRig(uint16_t pw, uint16_t ph, mm::lengthType w, mm::lengthType h, mm::lengthType d = 1,
               uint8_t fit = mm::PictureEffect::kStretch, uint8_t sampling = mm::PictureEffect::kPoint) {
        pic.defineControls();
        pic.setShownForTest(true);   // shown, the rig holding no tree for the effect's demand to count in
        pic.width = pw;
        pic.height = ph;
        pic.prepare();
        writeBars(pic);
        grid.width = w;
        grid.height = h;
        grid.depth = d;
        grid.serpentine = false;
        layouts.addChild(&grid);
        layer.setLayouts(&layouts);
        layer.setChannelsPerLight(3);
        fx.fit = fit;
        fx.sampling = sampling;
        layer.addChild(&fx);
        fx.defineControls();
        layer.applyState();
    }
    // The cell at (x, y, z) as red, green, blue.
    const uint8_t* cell(size_t x, size_t y, size_t z = 0) const {
        const size_t w = layer.width(), h = layer.height();
        return layer.buffer().data() + ((z * h + y) * w + x) * 3;
    }
};
}  // namespace

// On a grid the picture's size, each cell is its own pixel: the bars on top, the ramp at the bottom.
TEST_CASE("PictureEffect shows a picture the grid's size pixel for pixel") {
    PictureRig r(8, 3, 8, 3);
    r.layer.tick();
    CHECK(r.cell(0, 0)[2] == 255);   // white bar
    CHECK(r.cell(1, 0)[2] == 0);     // yellow bar: no blue
    CHECK(r.cell(7, 0)[0] == 0);     // black bar
    CHECK(r.cell(0, 2)[0] == 0);     // the ramp starts black
    CHECK(r.cell(7, 2)[0] == 255);   // and ends white
}

// Two picture columns per cell: point takes one, area averages both in linear light, so white and yellow give a blue of 180, not the 127 a plain mean would.
TEST_CASE("PictureEffect area sampling averages in linear light where point sampling picks one pixel") {
    PictureRig point(8, 3, 4, 3, 1, mm::PictureEffect::kStretch, mm::PictureEffect::kPoint);
    point.layer.tick();
    CHECK(point.cell(0, 0)[2] == 255);   // the white pixel alone
    PictureRig area(8, 3, 4, 3, 1, mm::PictureEffect::kStretch, mm::PictureEffect::kArea);
    area.layer.tick();
    CHECK(area.cell(0, 0)[0] == 255);
    CHECK(area.cell(0, 0)[2] == 180);    // sqrt((255² + 0²) / 2)
}

// A wide picture on a square grid: fit keeps its aspect with black rows above and below, fill keeps it by cropping the sides, stretch fills every row.
TEST_CASE("PictureEffect fits a wide picture with black bands, fills it cropped, and stretches it") {
    PictureRig fit(8, 3, 4, 4, 1, mm::PictureEffect::kFit);
    fit.layer.tick();
    CHECK(fit.cell(0, 0)[0] == 0);       // above the picture
    CHECK(fit.cell(0, 3)[0] == 0);       // below it
    CHECK(fit.cell(0, 1)[0] == 255);     // the white bar, inside
    PictureRig stretch(8, 3, 4, 4, 1, mm::PictureEffect::kStretch);
    stretch.layer.tick();
    CHECK(stretch.cell(0, 0)[0] == 255); // the top row is the picture's
    CHECK(stretch.cell(0, 0)[2] == 255); // the white bar at the left edge
    PictureRig fill(8, 3, 4, 4, 1, mm::PictureEffect::kFill);
    fill.layer.tick();
    // 8 x 3 at the grid's height spans 11 columns, 3 cropped each side: the top-left cell is the cyan bar, picture column 2.
    CHECK(fill.cell(0, 0)[1] == 255);    // no band: the top row shows the picture
    CHECK(fill.cell(0, 0)[0] == 0);      // cropped past the white and yellow bars
}

// A cube shows the picture on every slice, the layer extruding the plane through the depth.
TEST_CASE("PictureEffect on a 3D layout shows the picture on every slice") {
    PictureRig r(8, 3, 8, 3, 2);
    r.layer.tick();
    for (size_t x = 0; x < 8; x++) CHECK(r.cell(x, 0, 1)[0] == r.cell(x, 0, 0)[0]);
}

// A picture already on the layer costs nothing again: a later writer's bytes survive until the picture changes.
TEST_CASE("PictureEffect does not sample again without a new picture") {
    PictureRig r(8, 3, 8, 3);
    r.layer.tick();
    uint8_t* buf = r.layer.buffer().data();
    buf[0] = 7;                          // stand in for a later writer
    r.layer.tick();
    CHECK(buf[0] == 7);
    writeBars(r.pic);                    // the same picture written again: a new generation
    r.layer.tick();
    CHECK(buf[0] == 255);
}

// Without a Picture service the effect says what to add and shows black rather than its last picture.
TEST_CASE("PictureEffect without a Picture service says so and shows black") {
    PictureRig r(8, 3, 8, 3);
    r.layer.tick();
    REQUIRE(r.cell(0, 0)[0] == 255);   // the white bar, while the service publishes
    r.fx.selectPicture("Gone");   // a service by a name no service has
    r.layer.tick();
    REQUIRE(r.fx.status() != nullptr);
    CHECK(std::string(r.fx.status()) == "no picture: add a Picture service under Services");
    CHECK(r.cell(0, 0)[0] == 0);
}

// Bench (2026-12-22): a Picture service stopped for memory left the effect asking for a service that was there. One that holds no picture is named as the place to look.
TEST_CASE("PictureEffect with a Picture service that holds no picture points to that service's card") {
    PictureRig r(8, 3, 8, 3);
    r.layer.tick();
    REQUIRE(r.cell(0, 0)[0] == 255);
    r.pic.release();   // the service drops its pictures, as one short of memory does
    r.layer.tick();
    REQUIRE(r.fx.status() != nullptr);
    CHECK(std::string(r.fx.status()) == "no picture: the Picture service holds none, its card says why");
    CHECK(r.cell(0, 0)[0] == 0);
}

// --- Border sampling ---------------------------------------------------------------------------
// A border strip's outermost lights own a sliver at the edge, where a letterbox and the overscan junk live, so edgeDepth reaches further in. Smoothing eases a light toward its new color.

// The control sets the depth rather than raising a floor under it, so on a coarse grid an edge cell takes less than its own share.
TEST_CASE("PictureEffect edgeDepth gives the outermost lights the depth they ask for") {
    // Four columns over 100 picture columns: each owns 25, so 10% is deliberately shallower.
    PictureRig deep(100, 100, 4, 4, 1, mm::PictureEffect::kStretch, mm::PictureEffect::kArea);
    deep.fx.edgeDepth = 10;
    deep.fx.prepare();
    deep.layer.tick();

    PictureRig share(100, 100, 4, 4, 1, mm::PictureEffect::kStretch, mm::PictureEffect::kArea);
    share.layer.tick();

    // The ramp rises left to right, so a shallower first column reads darker: the leftmost tenth, not quarter.
    CHECK(deep.cell(0, 3)[0] < share.cell(0, 3)[0]);
    // And the last column reads brighter, averaging the rightmost tenth rather than its quarter.
    CHECK(deep.cell(3, 3)[0] > share.cell(3, 3)[0]);
    // Interior columns are on no edge, so they are untouched.
    CHECK(deep.cell(1, 3)[0] == share.cell(1, 3)[0]);
    CHECK(deep.cell(2, 3)[0] == share.cell(2, 3)[0]);
}

// 0 is the whole point of the default: it must leave the ranges exactly as they were.
TEST_CASE("PictureEffect edgeDepth of 0 samples precisely what it did before") {
    PictureRig off(64, 64, 8, 8, 1, mm::PictureEffect::kStretch, mm::PictureEffect::kArea);
    off.fx.edgeDepth = 0;
    off.fx.prepare();
    off.layer.tick();
    PictureRig plain(64, 64, 8, 8, 1, mm::PictureEffect::kStretch, mm::PictureEffect::kArea);
    plain.layer.tick();
    for (size_t y = 0; y < 8; y++)
        for (size_t x = 0; x < 8; x++)
            for (int ch = 0; ch < 3; ch++) CHECK(off.cell(x, y)[ch] == plain.cell(x, y)[ch]);
}

// Smoothing is a half-life in time, so after one half-life half the gap is closed, whatever the frame rate.
TEST_CASE("PictureEffect smoothing closes half the gap in one half-life") {
    const int32_t from = 0, to = 255 << 8;
    const int32_t half = mm::PictureEffect::easeToward(from, to, mm::halfLifeKeep(500, 500));
    CHECK(half >= (to / 2) - 256);
    CHECK(half <= (to / 2) + 256);
}

// Frame-rate independence: ten short steps land where one long step does, within the 8.8 rounding.
TEST_CASE("PictureEffect smoothing settles at the same speed at any frame rate") {
    int32_t fast = 0;
    for (int i = 0; i < 10; i++) fast = mm::PictureEffect::easeToward(fast, 255 << 8, mm::halfLifeKeep(20, 500));
    const int32_t slow = mm::PictureEffect::easeToward(0, 255 << 8, mm::halfLifeKeep(200, 500));
    CHECK(fast >= slow - 512);
    CHECK(fast <= slow + 512);
}

// The one 8-bit state would fail: a step is a fraction of a byte, so a light arrives only if the fractions are kept.
TEST_CASE("PictureEffect smoothing arrives exactly, and no time passed moves nothing") {
    int32_t v = 255 << 8;
    for (int i = 0; i < 2000; i++) v = mm::PictureEffect::easeToward(v, 0, mm::halfLifeKeep(20, 4000));
    CHECK(v == 0);
    CHECK(mm::PictureEffect::easeToward(100, 5000, mm::halfLifeKeep(0, 500)) == 100);
}

namespace {

void checkTickToBlack(PictureRig& rig) {
    rig.layer.tick();
    REQUIRE(rig.cell(0, 0)[0] == 255);
    uint8_t* rgb = rig.pic.beginWrite();
    std::memset(rgb, 0, static_cast<size_t>(rig.pic.width) * rig.pic.height * 3);
    rig.pic.endWrite();
    rig.layer.tick();
    CHECK(rig.cell(0, 0)[0] == 0);
}

}  // namespace

// A cut is a real jump, and easing through it reads as the lights lagging the picture.
TEST_CASE("PictureEffect snapAbove lands a cut whole instead of easing into it") {
    PictureRig rig(8, 8, 8, 8, 1, mm::PictureEffect::kStretch, mm::PictureEffect::kPoint);
    rig.fx.smoothing = 200;
    rig.fx.snapAbove = 40;    // 255 to 0 is far beyond this
    rig.fx.prepare();
    checkTickToBlack(rig);    // one tick, not four hundred
}

// Smoothing off is the default, so it must cost nothing and follow the picture exactly.
TEST_CASE("PictureEffect without smoothing follows the picture tick for tick") {
    PictureRig rig(8, 8, 8, 8, 1, mm::PictureEffect::kStretch, mm::PictureEffect::kPoint);
    checkTickToBlack(rig);
}

// Multiple named PictureService instances feed independent PictureEffects via the `picture` select, hidden while only one exists.
TEST_CASE("PictureEffect selects among named PictureService instances and hides the select when only one exists") {
    auto isPictureHidden = [](const mm::PictureEffect& fx) {
        for (uint8_t i = 0; i < fx.controls().count(); i++) {
            if (std::strcmp(fx.controls()[i].name, "picture") == 0) return fx.controls()[i].hidden;
        }
        return false;
    };

    mm::Layouts layouts;
    mm::GridLayout grid;
    grid.width = 4;
    grid.height = 4;
    grid.depth = 1;
    grid.serpentine = false;
    layouts.addChild(&grid);

    mm::PictureService pic1;
    pic1.setName("Left");
    pic1.defineControls();
    pic1.setShownForTest(true);
    pic1.width = pic1.height = 4;
    pic1.prepare();

    uint8_t* p1 = pic1.beginWrite();
    for (size_t i = 0; i < 16; i++) { p1[i * 3] = 200; p1[i * 3 + 1] = 0; p1[i * 3 + 2] = 0; }
    pic1.endWrite();

    mm::Layer layer1;
    mm::PictureEffect fx1;
    layer1.setLayouts(&layouts);
    layer1.setChannelsPerLight(3);
    fx1.fit = mm::PictureEffect::kStretch;
    layer1.addChild(&fx1);
    fx1.defineControls();
    mm::Scheduler tree;   // the walk a service added or removed triggers reaches the effect nested in its layer
    tree.addModule(&layer1);
    // Only one PictureService exists: the `picture` select is hidden.
    CHECK(isPictureHidden(fx1));

    // Adding a second PictureService unhides the `picture` select and lets two layers sample independently by name.
    {
        mm::PictureService pic2;
        pic2.setName("Right");
        pic2.defineControls();
        pic2.setShownForTest(true);
        pic2.width = pic2.height = 4;
        pic2.prepare();

        uint8_t* p2 = pic2.beginWrite();
        for (size_t i = 0; i < 16; i++) { p2[i * 3] = 0; p2[i * 3 + 1] = 0; p2[i * 3 + 2] = 220; }
        pic2.endWrite();

        tree.prepareTree();
        CHECK_FALSE(isPictureHidden(fx1));
        CHECK(fx1.selectPicture("Left"));

        mm::Layer layer2;
        mm::PictureEffect fx2;
        layer2.setLayouts(&layouts);
        layer2.setChannelsPerLight(3);
        fx2.fit = mm::PictureEffect::kStretch;
        layer2.addChild(&fx2);
        fx2.defineControls();
        CHECK_FALSE(isPictureHidden(fx2));
        CHECK(fx2.selectPicture("Right"));

        layer1.applyState();
        layer2.applyState();
        layer1.tick();
        layer2.tick();
        CHECK(layer1.buffer().data()[0] == 200);
        CHECK(layer1.buffer().data()[2] == 0);
        CHECK(layer2.buffer().data()[0] == 0);
        CHECK(layer2.buffer().data()[2] == 220);

        // Switching fx1 to "Right" picks up pic2's blue frame.
        fx1.picture = 1;
        fx1.prepare();   // the effect's prepare names the service its index picks
        layer1.tick();
        CHECK(layer1.buffer().data()[0] == 0);
        CHECK(layer1.buffer().data()[2] == 220);

        // Renaming "Right" -> "Stage" keeps fx2 tracking it.
        pic2.setName("Stage");
        fx2.onModuleRenamed("Right", "Stage");
        CHECK(std::strcmp(fx2.selectedPictureName(), "Stage") == 0);
        layer2.tick();
        CHECK(layer2.buffer().data()[2] == 220);

        pic2.release();
    }

    // Back to one PictureService: `picture` select hides again.
    tree.prepareTree();
    CHECK(isPictureHidden(fx1));
    pic1.release();
}

// The walk's prepare refreshes the option list before the effect hears the tree changed, so the selector compares the count it was published with: a third service joins the options, and leaves them again.
TEST_CASE("PictureEffect's picture select follows a third Picture service in and out") {
    const auto pictureOptions = [](const mm::PictureEffect& fx) -> int32_t {
        for (uint8_t i = 0; i < fx.controls().count(); i++)
            if (std::strcmp(fx.controls()[i].name, "picture") == 0) return fx.controls()[i].max;
        return -1;
    };

    mm::Layouts layouts;
    mm::GridLayout grid;
    grid.width = 4;
    grid.height = 4;
    grid.depth = 1;
    layouts.addChild(&grid);

    mm::PictureService left, right;
    left.setName("Left");
    right.setName("Right");

    mm::Layer layer;
    mm::PictureEffect fx;
    layer.setLayouts(&layouts);
    layer.setChannelsPerLight(3);
    layer.addChild(&fx);
    fx.defineControls();
    mm::Scheduler tree;
    tree.addModule(&layer);
    CHECK(pictureOptions(fx) == 2);
    {
        mm::PictureService third;
        third.setName("Third");
        tree.prepareTree();
        CHECK(pictureOptions(fx) == 3);
    }
    tree.prepareTree();
    CHECK(pictureOptions(fx) == 2);
}

// The write a card or the REST API makes: the scheduler rebuilds the controls before the effect hears the change, so the rebuild keeps the index the write set rather than the name the effect held.
TEST_CASE("PictureEffect switches to the Picture service picked in its select, by name or by index") {
    mm::Layouts layouts;
    mm::GridLayout grid;
    grid.width = 4;
    grid.height = 4;
    grid.depth = 1;
    layouts.addChild(&grid);

    mm::PictureService left, right, third;
    left.setName("Left");
    right.setName("Right");
    third.setName("Third");

    mm::Layer layer;
    mm::PictureEffect fx;
    fx.setName("Fx");
    layer.setLayouts(&layouts);
    layer.setChannelsPerLight(3);
    layer.addChild(&fx);
    fx.defineControls();
    mm::Scheduler tree;
    tree.addModule(&layer);
    tree.prepareTree();

    REQUIRE(tree.setControl("Fx", "picture", "{\"value\":\"Right\"}") == mm::Scheduler::SetControlResult::Ok);
    CHECK(fx.picture == 1);
    CHECK(std::strcmp(fx.selectedPictureName(), "Right") == 0);

    REQUIRE(tree.setControl("Fx", "picture", "{\"value\":2}") == mm::Scheduler::SetControlResult::Ok);
    CHECK(fx.picture == 2);
    CHECK(std::strcmp(fx.selectedPictureName(), "Third") == 0);
    tree.prepareTree();
    CHECK(std::strcmp(fx.selectedPictureName(), "Third") == 0);
}
