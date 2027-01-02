/// @module Effects
/// @also Drivers, Layer, Demand

/// A crossfade as an A/B mix: the layers playing step aside into a holder Effects hosts and keep rendering, the incoming look composites as usual, and Drivers mixes the two by Effects' level.

#include "doctest.h"

#include "core/module/Demand.h"
#include "core/util/ModuleFactory.h"
#include "core/module/Scheduler.h"   // deleteTree: the heap-built layers a test leaves in Effects
#include "core/module/StateDocument.h"
#include "core/system/ControlModule.h"   // applyLook: the one apply a pad, a playlist and a group share
#include "light/drivers/Drivers.h"
#include "light/effects/BouncingBallsEffect.h"
#include "light/effects/SolidEffect.h"
#include "light/layers/Effects.h"
#include "light/layouts/GridLayout.h"
#include "light/layouts/Layouts.h"
#include "light/modifiers/ModifierBase.h"
#include "platform/platform_clock.h"   // setTestNowMs
#include "platform/platform_heap.h"    // setTestAllocRefusedFrom

#include <cstdlib>
#include <string>

namespace {

// Records the buffer Drivers hands its drivers, which is the frame that goes out.
class CaptureDriver : public mm::DriverBase {
public:
    void setSourceBuffer(mm::Buffer* buf) override { src_ = buf; }
    mm::Buffer* src_ = nullptr;
};

// A W×1 grid, an Effects container of heap-built layers that a fade may delete, and Drivers handing the output to a capture. The clock is pinned, so a frame's time in the fade is the test's to set.
struct Fade {
    mm::Layouts layouts;
    mm::GridLayout grid;
    mm::Effects effects;
    CaptureDriver cap;
    mm::Drivers drivers;
    uint32_t now = 1000;

    explicit Fade(uint16_t width = 4, uint16_t height = 1) {
        grid.width = width; grid.height = height; grid.depth = 1;
        layouts.addChild(&grid);
        effects.setLayouts(&layouts);
        drivers.addChild(&cap);
        drivers.setEffects(&effects);
        drivers.multicore = false;   // inline, so one identity layer goes out through its own buffer
        mm::platform::setTestNowMs(now);
    }
    ~Fade() {
        effects.endFade();
        while (effects.childCount()) {
            mm::MoonModule* c = effects.child(0);
            effects.removeChild(c);
            mm::Scheduler::deleteTree(c);
        }
        mm::platform::setTestNowMs(0);
        mm::platform::setTestAllocRefusedFrom(0);
        mm::platform::setTestMaxAllocBlock(0);
    }

    /// A layer filling every light with one color.
    void look(uint8_t r, uint8_t g, uint8_t b) {
        auto* layer = new mm::Layer();
        layer->setChannelsPerLight(3);
        auto* fx = new mm::SolidEffect();
        fx->color = (r << 16) | (g << 8) | b;
        fx->minRGB = 0;
        layer->addChild(fx);
        effects.addChild(layer);
    }

    void prepare() { effects.applyState(); drivers.applyState(); }
    void frame() { effects.tick(); drivers.tick(); }
    void at(uint32_t ms) { mm::platform::setTestNowMs(now + ms); }
    /// Every channel of the frame as it goes out, summed.
    long total() const {
        long t = 0;
        if (cap.src_ && cap.src_->data()) for (size_t i = 0; i < cap.src_->bytes(); i++) t += cap.src_->data()[i];
        return t;
    }
    /// The first light's three channels as they go out.
    int px(uint8_t c) const { return cap.src_ && cap.src_->data() ? cap.src_->data()[c] : -1; }
};

/// Cut from look A to look B with a fade of `ms`: A held aside, B built in its place, as a preset's apply builds it.
void fadeTo(Fade& f, uint32_t ms, mm::Transition style = mm::Transition::Crossfade) {
    REQUIRE(f.effects.holdOutgoing({style, ms}));
    CHECK(f.effects.childCount() == 0);   // the outgoing layers left Effects' children, so the incoming ones take their names
    f.look(0, 200, 0);
    f.prepare();
}

}  // namespace

TEST_CASE("A crossfade shows the outgoing look at its start, half of each halfway, and the incoming look at its end") {
    Fade f;
    f.look(200, 0, 0);
    f.prepare();
    f.frame();
    REQUIRE(f.px(0) > 150);

    fadeTo(f, 1000);
    CHECK(f.drivers.fading());
    f.frame();   // the fade starts at the first frame the incoming look renders
    CHECK(f.px(0) > 190);
    CHECK(f.px(1) < 10);

    f.at(500);
    f.frame();
    CHECK(f.px(0) == doctest::Approx(100).epsilon(0.05));
    CHECK(f.px(1) == doctest::Approx(100).epsilon(0.05));

    f.at(1000);
    f.frame();
    CHECK(f.px(0) < 10);
    CHECK(f.px(1) > 190);
    CHECK(f.drivers.fading());   // ended at the frame boundary, which deletes the outgoing layers

    f.effects.endFade();
    CHECK_FALSE(f.drivers.fading());
    f.frame();
    CHECK(f.px(1) > 190);
}

TEST_CASE("A crossfade on one unmapped layer still mixes, through an output it keeps for the fade alone") {
    Fade f;
    f.look(200, 0, 0);
    f.prepare();
    const auto alone = f.drivers.dynamicBytes();   // one identity layer: the drivers read its buffer, no output of its own
    fadeTo(f, 1000);
    CHECK(f.drivers.dynamicBytes() > alone);
    f.frame();
    f.at(500);
    f.frame();
    CHECK(f.px(0) == doctest::Approx(100).epsilon(0.05));
    f.effects.endFade();
    f.drivers.applyState();   // the prepare the end asks for
    CHECK(f.drivers.dynamicBytes() == alone);
}

TEST_CASE("A crossfade to a look with no layer fades the outgoing look down to black rather than cutting") {
    Fade f;
    f.look(200, 0, 0);
    f.prepare();
    f.frame();
    REQUIRE(f.effects.holdOutgoing({mm::Transition::Crossfade, 1000}));
    f.prepare();   // the incoming look has no layer
    CHECK(f.drivers.fading());
    f.frame();
    CHECK(f.px(0) > 190);
    f.at(500);
    f.frame();
    CHECK(f.px(0) == doctest::Approx(100).epsilon(0.05));
    f.at(1000);
    f.frame();
    CHECK(f.px(0) < 10);
}

TEST_CASE("A crossfade that does not fit in memory is a cut, said on the Effects card, and the look stays in place") {
    Fade f(64);
    f.look(200, 0, 0);
    f.prepare();
    mm::platform::setTestMaxAllocBlock(64 * 3 - 1);   // the outgoing frame, one output's size, finds no block
    CHECK_FALSE(f.effects.holdOutgoing({mm::Transition::Crossfade, 1000}));
    CHECK(f.effects.childCount() == 1);
    CHECK_FALSE(f.effects.fading());
    REQUIRE(f.effects.status() != nullptr);
    CHECK(std::string(f.effects.status()) == "crossfade does not fit in memory: a cut");
}

TEST_CASE("A crossfade with no memory for its mix at the prepare is a cut, said on the Drivers card, and the outgoing look goes") {
    Fade f(64);
    f.look(200, 0, 0);
    f.prepare();
    REQUIRE(f.effects.holdOutgoing({mm::Transition::Crossfade, 1000}));
    f.look(0, 200, 0);
    f.effects.applyState();
    mm::platform::setTestAllocRefusedFrom(64 * 3);   // the output and the frame Drivers sizes for the mix are refused
    f.drivers.applyState();
    CHECK_FALSE(f.effects.fading());
    CHECK(f.drivers.status() != nullptr);
    mm::platform::setTestAllocRefusedFrom(0);
    f.drivers.applyState();
    f.frame();
    CHECK(f.px(1) > 190);   // the incoming look alone
}

TEST_CASE("Effects restores the look held aside, and drops what the look that was to replace it built, when that look does not apply") {
    Fade f;
    f.look(200, 0, 0);
    f.prepare();
    REQUIRE(f.effects.holdOutgoing({mm::Transition::Crossfade, 1000}));
    f.look(0, 0, 200);   // the part of the failed look built before it stopped
    f.effects.restoreOutgoing();
    CHECK_FALSE(f.drivers.fading());
    REQUIRE(f.effects.childCount() == 1);
    f.prepare();
    f.frame();
    CHECK(f.px(0) > 150);
}

TEST_CASE("Effects restores its own switch with the look held aside, when the look that switched it off does not apply, and leaves itself unsaved") {
    mm::Scheduler scheduler;   // the restore switches Effects back through it
    scheduler.setup();
    Fade f;
    f.look(200, 0, 0);
    f.prepare();
    REQUIRE(f.effects.holdOutgoing({mm::Transition::Crossfade, 1000}));
    f.effects.setEnabled(false);   // the failed document switched Effects off before it stopped
    f.effects.clearDirty();
    f.effects.restoreOutgoing();
    CHECK(f.effects.enabledSetting());
    CHECK_FALSE(f.effects.dirty());   // put back as it was saved: a live step that failed writes nothing
}

TEST_CASE("Effects ends a fade under way when the next one starts: the look it was fading out goes") {
    Fade f;
    f.look(200, 0, 0);
    f.prepare();
    fadeTo(f, 1000);
    f.frame();
    REQUIRE(f.effects.holdOutgoing({mm::Transition::Crossfade, 1000}));   // the green look steps aside, the red one is deleted
    f.look(0, 0, 200);
    f.prepare();
    f.frame();
    f.at(500);
    f.frame();
    CHECK(f.px(0) < 10);   // no red left: only green fading to blue
    CHECK(f.px(1) == doctest::Approx(100).epsilon(0.05));
    CHECK(f.px(2) == doctest::Approx(100).epsilon(0.05));
}

namespace {
/// Asks for a rebuild every frame and counts the folds each rebuild makes.
struct Rebuilds : mm::ModifierBase {
    mutable int folds = 0;
    bool modifyLogical(mm::Coord3D&) const override { folds++; return true; }
    bool consumeNeedsRebuild() override { return true; }
};
}  // namespace

TEST_CASE("A look fading out keeps its structural work running: a rebuild its modifier asks for is applied") {
    Fade f;
    auto* layer = new mm::Layer();
    layer->setChannelsPerLight(3);
    auto* rebuilds = new Rebuilds();
    layer->addChild(rebuilds);
    f.effects.addChild(layer);
    f.prepare();
    REQUIRE(f.effects.holdOutgoing({mm::Transition::Crossfade, 1000}));
    f.look(0, 200, 0);
    f.prepare();
    const int before = rebuilds->folds;
    f.frame();   // the modifier asks
    f.frame();   // the rebuild is applied before this frame renders
    CHECK(rebuilds->folds > before);
}

TEST_CASE("A crossfade keeps a moving look held aside rendering: bouncing balls fade out over a black look") {
    Fade f(8, 8);
    auto* layer = new mm::Layer();
    layer->setChannelsPerLight(3);
    layer->addChild(new mm::BouncingBallsEffect());
    f.effects.addChild(layer);
    f.prepare();
    for (int i = 0; i < 5; i++) { f.at(i * 20); f.frame(); }
    const long before = f.total();
    REQUIRE(before > 0);
    REQUIRE(f.effects.holdOutgoing({mm::Transition::Crossfade, 1000}));
    f.look(0, 0, 0);
    f.prepare();
    f.at(120);
    f.frame();
    CHECK(f.total() > before / 2);   // at the fade's start the balls are all there is
    f.at(620);
    f.frame();
    CHECK(f.total() > 0);   // halfway, the balls still show at half
}


namespace {
/// Records what the tree demands of it each time a demand on it changes.
struct Provider : mm::MoonModule {
    uint8_t heard = 0;
    Provider() { setTypeName("TestProvider"); setName("Provider"); }
    void onDemandChanged() override { heard = mm::Scheduler::instance()->demandsOf("TestProvider"); }
};
/// An effect reading feature bit 2 of the provider, as Audio Spectrum reads the audio analysis.
struct Reading : mm::EffectBase {
    mm::Demand need{*this, "TestProvider", 2};
    void prepare() override { EffectBase::prepare(); need.set(true); }
    void tick() MM_NONBLOCKING override {}
};
}  // namespace

// Bench (2026-12-22): Audio Spectrum fading out went black at once, since its layer left the tree and the audio analysis it read stopped.
TEST_CASE("A look fading out keeps the features it reads: the tree reaches its layers through Effects while they fade") {
    mm::Scheduler scheduler;
    auto* provider = new Provider();
    auto* effects = new mm::Effects();
    auto* layer = new mm::Layer();
    layer->addChild(new Reading());
    effects->addChild(layer);
    scheduler.addModule(provider);
    scheduler.addModule(effects);
    scheduler.setup();
    effects->applyState();
    scheduler.preparePending();
    REQUIRE(provider->heard == 2);

    REQUIRE(effects->holdOutgoing({mm::Transition::Crossfade, 1000}));
    effects->addChild(new mm::Layer());   // the incoming look, an empty layer
    effects->applyState();
    scheduler.demandChanged("TestProvider");   // a count afresh, as any reader's change asks
    scheduler.preparePending();
    CHECK(provider->heard == 2);   // the outgoing look still reads it

    effects->endFade();
    scheduler.preparePending();
    CHECK(provider->heard == 0);   // gone with the look
    scheduler.release();
}

namespace {
/// An Effects of one layer in a scheduler, fading over a minute to a second layer.
struct MinuteFade {
    mm::Scheduler scheduler;
    mm::Effects* effects = new mm::Effects();
    MinuteFade() {
        effects->addChild(new mm::Layer());
        scheduler.addModule(effects);
        scheduler.setup();
        effects->applyState();
        scheduler.preparePending();
        REQUIRE(effects->holdOutgoing({mm::Transition::Crossfade, 60000}));
        effects->addChild(new mm::Layer());
        effects->applyState();
    }
    ~MinuteFade() { scheduler.release(); }
};
}  // namespace

// A fade holds two looks at once: short of memory, the outgoing one goes at the next frame boundary.
TEST_CASE("Effects short of memory turns a fade under way into a cut at the next frame boundary") {
    MinuteFade m;
    REQUIRE(m.effects->fading());
    m.effects->onLowMemory();
    CHECK(m.effects->fading());   // asked in the tick, ended at the boundary
    m.scheduler.runCallsAtBoundary();
    CHECK_FALSE(m.effects->fading());
    CHECK(m.effects->childCount() == 1);   // the incoming look plays on
}

// A playlist step asked for before a fade's end, at the same boundary, starts the next fade first.
TEST_CASE("Effects keeps a fade that starts at the boundary where the fade before it was to end") {
    MinuteFade m;
    REQUIRE(m.scheduler.callAtFrameBoundary(*m.effects, [](mm::MoonModule& mod) {   // the step: the next look comes in by a fade of its own
        auto& e = static_cast<mm::Effects&>(mod);
        REQUIRE(e.holdOutgoing({mm::Transition::Crossfade, 60000}));
        e.addChild(new mm::Layer());
    }));
    m.effects->onLowMemory();   // the first fade asks for its end after the step
    m.scheduler.runCallsAtBoundary();
    CHECK(m.effects->fading());   // the end asked for the fade that went is spent
}

namespace {
/// Counts its prepares, standing for the rest of the tree, or for a driver's own setup.
struct Counted : mm::MoonModule {
    int prepares = 0;
    explicit Counted(const char* n) { setName(n); }
    void prepare() override { prepares++; }
};
struct CountedDriver : CaptureDriver {
    int prepares = 0;
    void prepare() override { prepares++; }
};

/// A device's tree in a scheduler, as a look's document finds it: Layouts on a 4x1 grid, Effects, and Drivers handing the output to `driver`; `other`, when given, stands for the rest of the tree.
struct Tree {
    mm::Scheduler scheduler;
    mm::Layouts* layouts = new mm::Layouts();
    mm::Effects* effects = new mm::Effects();
    mm::Drivers* drivers = new mm::Drivers();

    explicit Tree(mm::DriverBase* driver, mm::MoonModule* other = nullptr) {
        mm::ModuleFactory::registerType<mm::Layer>("Layer");
        mm::ModuleFactory::registerType<mm::SolidEffect>("SolidEffect");
        layouts->setName("Layouts");
        auto* grid = new mm::GridLayout();
        grid->width = 4; grid->height = 1; grid->depth = 1;
        layouts->addChild(grid);
        effects->setName("Effects");
        effects->setLayouts(layouts);
        drivers->setName("Drivers");
        drivers->multicore = false;
        drivers->addChild(driver);
        drivers->setEffects(effects);
        if (other) scheduler.addModule(other);
        for (mm::MoonModule* m : {static_cast<mm::MoonModule*>(layouts), static_cast<mm::MoonModule*>(effects), static_cast<mm::MoonModule*>(drivers)}) scheduler.addModule(m);
        scheduler.setup();
    }
    ~Tree() { scheduler.release(); }

    /// One frame: the prepare a look asked for, then Effects and Drivers.
    void frame() { scheduler.prepareRequested(); effects->tick(); drivers->tick(); }
};

/// A look's document: one layer of Solid in `color`, 0xRRGGBB.
std::string solidLook(uint32_t color) {
    return R"({"Effects":{"$patch":"replace","enabled":true,"Layer":{"type":"Layer","$patch":"replace","enabled":true,"Solid":{"type":"SolidEffect","color":)" + std::to_string(color) + R"(,"enabled":true}}}})";
}
}  // namespace

// Bench (2026-12-22): each step of a playlist rebuilt the whole tree, the HUB75 driver and the palette scan among it, which froze a 64x64 panel for about 200 ms.
TEST_CASE("A new look rebuilds Effects and re-binds Drivers alone: the rest of the tree and the drivers' own setup stay as they are") {
    auto* other = new Counted("Other");
    auto* driver = new CountedDriver();
    Tree t(driver, other);
    REQUIRE(mm::applyStateDocument(t.scheduler, solidLook(0xC80000).c_str()).ok);
    t.scheduler.prepareTree();
    other->prepares = 0;
    driver->prepares = 0;

    REQUIRE(mm::applyStateDocument(t.scheduler, solidLook(0x00C800).c_str()).ok);
    t.scheduler.prepareRequested();
    CHECK(other->prepares == 0);    // the rest of the tree stays as it is
    CHECK(driver->prepares == 0);   // the driver keeps its setup
    REQUIRE(driver->src_ != nullptr);
    t.effects->tick();
    t.drivers->tick();
    CHECK(driver->src_->data()[1] > 150);   // and reads the new look
}

// Discord (2027-01-01): a long transition needs a way out. A cut is that way: it ends the fade under way, so the look it brings shows alone at once.
TEST_CASE("A look applied as a cut ends a fade under way: the look fading out goes and the new look shows alone") {
    mm::platform::setTestNowMs(1000);
    auto* cap = new CaptureDriver();
    Tree t(cap);
    REQUIRE(mm::applyStateDocument(t.scheduler, solidLook(0xC80000).c_str()).ok);
    t.scheduler.prepareTree();
    t.frame();

    REQUIRE(mm::ControlModule::applyLook(t.scheduler, solidLook(0x00C800).c_str(), mm::StateSource::Request, {mm::Transition::Crossfade, 60000}).ok);
    t.frame();
    REQUIRE(t.effects->fading());   // red fades out under green for a minute

    REQUIRE(mm::ControlModule::applyLook(t.scheduler, solidLook(0x0000C8).c_str(), mm::StateSource::Request, {}).ok);   // a cut
    t.frame();
    CHECK_FALSE(t.effects->fading());   // the fade ended with the cut
    REQUIRE(cap->src_ != nullptr);
    CHECK(cap->src_->data()[0] == 0);     // no red left fading out
    CHECK(cap->src_->data()[1] == 0);
    CHECK(cap->src_->data()[2] == 200);   // blue alone
    mm::platform::setTestNowMs(0);
}

/// A red look on `f`'s lights going to green by `style` over a second, at its first frame.
static void startStyle(Fade& f, mm::Transition style) {
    f.look(200, 0, 0);
    f.prepare();
    f.frame();
    fadeTo(f, 1000, style);
    f.frame();
}

TEST_CASE("A wipe brings the incoming look in from low x: halfway the first lights are the new look and the last ones the old") {
    Fade f(8);
    startStyle(f, mm::Transition::Wipe);
    f.at(500);
    f.frame();
    REQUIRE(f.cap.src_);
    const uint8_t* px = f.cap.src_->data();
    CHECK(px[1] > 190);           // light 0: green, the incoming look
    CHECK(px[0] < 10);
    CHECK(px[7 * 3] > 190);       // light 7: red, the outgoing look
    CHECK(px[7 * 3 + 1] < 10);
    f.at(1000);
    f.frame();
    CHECK(px[7 * 3 + 1] > 190);   // the end: every light the incoming look
}

TEST_CASE("An iris, a barn door and a dissolve show the outgoing look at the start and the incoming one at the end, on every light") {
    for (const mm::Transition style : {mm::Transition::Iris, mm::Transition::BarnDoor, mm::Transition::Dissolve}) {
        CAPTURE(static_cast<int>(style));
        Fade f(8, 8);
        startStyle(f, style);
        REQUIRE(f.cap.src_);
        const uint8_t* px = f.cap.src_->data();
        for (int i = 0; i < 64; i++) CHECK(px[i * 3] > 190);
        f.at(1000);
        f.frame();
        for (int i = 0; i < 64; i++) CHECK(px[i * 3 + 1] > 190);
    }
}

TEST_CASE("A dip to black fades the outgoing look down, passes black halfway, and brings the incoming look up") {
    Fade f;
    startStyle(f, mm::Transition::DipToBlack);
    f.at(250);
    f.frame();
    CHECK(f.px(0) == doctest::Approx(100).epsilon(0.1));
    CHECK(f.px(1) < 5);
    f.at(500);
    f.frame();
    CHECK(f.total() < 20);
    f.at(1000);
    f.frame();
    CHECK(f.px(1) > 190);
}

TEST_CASE("The Effects card names the transition under way, its angle and side, and clears it when the fade ends") {
    Fade f;
    f.look(200, 0, 0);
    f.prepare();
    REQUIRE(f.effects.holdOutgoing({mm::Transition::Wipe, 1000, 135, true}));
    REQUIRE(f.effects.status() != nullptr);
    CHECK(std::string(f.effects.status()) == "wipe 135° in");
    f.effects.endFade();
    CHECK(f.effects.status() == nullptr);
}
