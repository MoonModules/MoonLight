/// @module HdmiDriver
/// @also Drivers, Correction

/// The HDMI driver's frames and status, pinned without a bridge: the host platform records what the driver handed over (platform.h § HDMI). The bench then only has to confirm a monitor shows it.

#include "doctest.h"
#include "core/module/Control.h"   // ControlDescriptor, applyControlValue
#include "core/module/Scheduler.h"
#include "core/module/StateDocument.h"   // applyStateDocument: a saved screen arrives as the boot load brings it
#include "light/drivers/HdmiDriver.h"
#include "light/drivers/Correction.h"
#include "correction_presets.h"
#include "wall_fixture.h"
#include "light/layers/Buffer.h"
#include "light/layouts/PanelsLayout.h"
#include "platform/platform_clock.h"   // setTestNowMs
#include "platform/platform_video.h"   // hdmiTestClear, hdmiTestOpenMode, HdmiMode
#include <cstring>
#include <memory>
#include <optional>
#include <string>

namespace {

// The stand-in and virtual time are process-global, so a guard restores both however a case leaves.
struct HdmiSeamGuard {
    HdmiSeamGuard() { mm::platform::hdmiTestClear(); }
    ~HdmiSeamGuard() { mm::platform::hdmiTestClear(); mm::platform::setTestNowMs(0); }
};

// A 4x2 wall with its source buffer and driver, the correction on RGB, on 1280x720 as a board starts, as every case starts.
struct Bench {
    HdmiSeamGuard seam;
    mm::Buffer source;
    mm::HdmiDriver driver;
    mm::Wall wall{4, 2};
    Bench() { driver.mode = 2; mm::wire(driver, source, wall, 8); }
};

// A driver's control by name, once its controls are defined; null where it has none by that name.
const mm::ControlDescriptor* control(mm::HdmiDriver& driver, const char* name) {
    for (uint8_t i = 0; i < driver.controls().count(); i++)
        if (std::strcmp(driver.controls()[i].name, name) == 0) return &driver.controls()[i];
    return nullptr;
}

// The driver named HDMI in `s`, on a computer with one display, DISPLAY1, its controls defined: a file loaded next names a screen that may be away.
void onOneScreen(Bench& b, mm::Scheduler& s) {
    b.driver.setName("HDMI");
    s.addModule(&b.driver);
    const char* one[] = {"DISPLAY1"};
    mm::platform::setTestHdmiScreens(one, 1);
    b.driver.defineControls();
}

}  // namespace

TEST_CASE("HdmiDriver opens the mode chosen, 1280x720 at 60 Hz being the platform's third") {
    Bench b;
    b.driver.prepare();
    CHECK(mm::platform::hdmiTestOpenMode() == 2);
    const mm::platform::HdmiMode* modes = nullptr;
    REQUIRE(mm::platform::hdmiModes(&modes) > 2);
    CHECK(modes[2].width == 1280);
    CHECK(modes[2].height == 720);
}

TEST_CASE("HdmiDriver stays closed while the DSI panel holds the one PHY, names the holder, and opens once it is free") {
    Bench b;
    b.driver.release();   // wiring opened the output; closing it frees the PHY for the panel
    REQUIRE(mm::platform::dsiBusClaim(mm::platform::kDsiOwner));
    b.driver.prepare();
    CHECK(mm::platform::hdmiTestOpenMode() == -1);
    CHECK(std::string(b.driver.status()) == "DSI bus held by DSI");
    mm::platform::dsiBusRelease(mm::platform::kDsiOwner);
    b.driver.prepare();
    CHECK(mm::platform::hdmiTestOpenMode() == 2);
    REQUIRE(mm::platform::dsiBusHolder() != nullptr);
    CHECK(std::string(mm::platform::dsiBusHolder()) == mm::platform::kHdmiOwner);
}

TEST_CASE("HdmiDriver hands over one pixel per light at the layer's size, keeping its aspect by default") {
    Bench b;
    uint8_t* p = b.source.data() + 5 * 3;
    p[0] = 10; p[1] = 20; p[2] = 30;
    b.driver.prepare();
    mm::platform::setTestNowMs(1000);
    b.driver.tick();
    REQUIRE(mm::platform::hdmiTestFrameCount() == 1);
    CHECK(mm::platform::hdmiTestFrameWidth() == 4);
    CHECK(mm::platform::hdmiTestFrameHeight() == 2);
    CHECK(mm::platform::hdmiTestFrameFit());
    const uint8_t* f = mm::platform::hdmiTestFrameData();
    REQUIRE(f != nullptr);
    CHECK(f[5 * 3 + 0] == 10);
    CHECK(f[5 * 3 + 1] == 20);
    CHECK(f[5 * 3 + 2] == 30);
}

namespace {

// A driver on any layout's face, wired as production wires it; build() applies the layout, so a case can shape it, or refuse memory, first.
template <class LayoutT>
struct LayoutWall {
    HdmiSeamGuard seam;
    mm::Buffer source;
    mm::HdmiDriver driver;
    mm::LayoutFace<LayoutT> face;
    uint32_t nowMs = 1000;   ///< each frame a second after the last, past the fps ceiling
    void build() {
        face.build();
        wireDriver();
    }
    // The driver onto the built layer: its first prepare, so a case can refuse memory between the layer and the driver.
    void wireDriver() { mm::wire(driver, source, face.layer, face.layout.lightCount()); }
    // Light `i` painted (10, 20, 30), one frame shown: the screen pixel index it lands on, or -1 when nowhere.
    int pixelOf(mm::nrOfLightsType i) {
        uint8_t* p = source.data() + static_cast<size_t>(i) * 3;
        p[0] = 10; p[1] = 20; p[2] = 30;
        driver.prepare();
        mm::platform::setTestNowMs(nowMs += 1000);
        driver.tick();
        const uint8_t* f = mm::platform::hdmiTestFrameData();
        if (!f) return -1;
        const int pixels = mm::platform::hdmiTestFrameWidth() * mm::platform::hdmiTestFrameHeight();
        for (int c = 0; c < pixels; c++)
            if (f[c * 3] == 10 && f[c * 3 + 1] == 20 && f[c * 3 + 2] == 30) return c;
        return -1;
    }
};

// `across` panels of `w` by `h` in a row, snaked inside each when `snake`.
std::unique_ptr<LayoutWall<mm::PanelsLayout>> panelWall(uint16_t across, uint16_t w, uint16_t h, bool snake) {
    auto wall = std::make_unique<LayoutWall<mm::PanelsLayout>>();
    mm::shapePanels(wall->face.layout, across, w, h, snake);
    wall->build();
    return wall;
}

// One 64x32 panel, its layer built with room, then its driver wired while every allocation above a frame of the face is refused: only the picture's table, four bytes a pixel against three, meets the refusal.
struct NoRoomWall {
    std::unique_ptr<LayoutWall<mm::PanelsLayout>> w = std::make_unique<LayoutWall<mm::PanelsLayout>>();
    std::optional<mm::RefuseAbove> refuse;
    explicit NoRoomWall(bool snake) {
        mm::shapePanels(w->face.layout, 1, 64, 32, snake);
        w->face.build();
        refuse.emplace(64 * 32 * 3);
        w->wireDriver();
        mm::platform::setTestHdmiLink(mm::platform::HdmiLink::Monitor);
        w->driver.prepare();
    }
};

}  // namespace

// A chained panel wall's lights run panel by panel; the screen shows them where the layout puts them, as one picture.
TEST_CASE("HdmiDriver shows only its window of the lights, framed to where they sit, so two screens each show their half of one canvas") {
    Bench b;
    CHECK(b.driver.hasWindowControls());
    uint8_t* p = b.source.data() + 5 * 3;   // light 5: the second of the wall's lower row
    p[0] = 10; p[1] = 20; p[2] = 30;
    b.driver.setWindow(4, 4);   // the lower row
    b.driver.prepare();
    mm::platform::setTestNowMs(1000);
    b.driver.tick();
    REQUIRE(mm::platform::hdmiTestFrameCount() == 1);
    CHECK(mm::platform::hdmiTestFrameWidth() == 4);
    CHECK(mm::platform::hdmiTestFrameHeight() == 1);
    const uint8_t* f = mm::platform::hdmiTestFrameData();
    REQUIRE(f != nullptr);
    CHECK(f[1 * 3 + 0] == 10);
    CHECK(f[1 * 3 + 2] == 30);
}

TEST_CASE("HdmiDriver places each light where the layout puts it, so a wall of chained panels shows as one picture") {
    auto w = panelWall(2, 2, 2, false);   // two 2x2 panels side by side: a 4x2 picture
    CHECK(w->pixelOf(4) == 2);   // panel 1's first light: x 2 of the top row, not the screen's fifth pixel
}

TEST_CASE("HdmiDriver places a snaked layout's lights where the layout puts them") {
    auto w = panelWall(1, 4, 2, true);   // one 4x2 panel, its second row running back
    CHECK(w->pixelOf(4) == 7);   // the second row's first light sits at its right end
}

TEST_CASE("HdmiDriver leaves a light placed outside the box off the screen, without touching another pixel") {
    auto w = std::make_unique<LayoutWall<mm::LeftOfBox>>();
    w->build();
    CHECK(w->pixelOf(0) == -1);   // at (-1, 1): no pixel
    std::memset(w->source.data(), 0, 3);   // light 0 dark again, so the next frame shows only light 4
    CHECK(w->pixelOf(4) == 3);    // (3, 0) shows its own light, which a wrapped index would have given to light 0
}

TEST_CASE("HdmiDriver takes no placement table, not even for a moment, when the layout's order is the raster") {
    if (sizeof(mm::nrOfLightsType) <= 3) {   // a table no heavier than a frame: the refusal cannot tell them apart
        MESSAGE("skipped: a light index of " << sizeof(mm::nrOfLightsType) << " bytes");
        return;
    }
    NoRoomWall raster(false);   // one panel walked in plain rows: light i is pixel i
    CHECK(raster.w->driver.severity() == mm::MoonModule::Severity::Status);
    CHECK(raster.w->pixelOf(70) == 70);
}

TEST_CASE("HdmiDriver holds a placement table only for a layout that needs one") {
    auto raster = panelWall(1, 64, 32, false);
    auto snaked = panelWall(1, 64, 32, true);
    raster->driver.prepare();
    snaked->driver.prepare();
    CHECK(snaked->driver.dynamicBytes() - raster->driver.dynamicBytes() == 64 * 32 * sizeof(mm::nrOfLightsType));
}

TEST_CASE("HdmiDriver without room for a needed table keeps a picture in the lights' own order, and warns why") {
    NoRoomWall snaked(true);
    CHECK(snaked.w->driver.severity() == mm::MoonModule::Severity::Warning);
    CHECK(std::string(snaked.w->driver.status()).find("no memory to place the lights by the layout") != std::string::npos);
    CHECK(snaked.w->pixelOf(70) == 70);   // the straight copy: light 70 on pixel 70, where the layout would put it elsewhere
}

// The frame one light of (10, 20, 30) hands over, corrected through a profile of these roles, uncurved.
static std::string frameThrough(const mm::ChannelRole* roles, uint8_t n) {
    auto b = std::make_unique<Bench>();   // on the heap: a driver and its wall outgrow a test's stack frame
    mm::Correction c;
    c.curve = mm::Correction::Curve::Linear;
    c.rebuild(255, roles, n);
    b->driver.correctionForTest() = c;
    b->driver.prepare();
    uint8_t* p = b->source.data();
    p[0] = 10; p[1] = 20; p[2] = 30;
    mm::platform::setTestNowMs(1000);
    b->driver.tick();
    const uint8_t* f = mm::platform::hdmiTestFrameData();
    if (mm::platform::hdmiTestFrameCount() != 1 || !f) return "";
    return std::to_string(f[0]) + "," + std::to_string(f[1]) + "," + std::to_string(f[2]);
}

// The profile goes to the screen as set, so picking the screen's own order, RGB, is the user's: a white-first one shows its white, red and green.
TEST_CASE("HdmiDriver shows a white-first profile's first three channels") {
    const mm::ChannelRole roles[4] = {mm::ChannelRole::White, mm::ChannelRole::Red, mm::ChannelRole::Green, mm::ChannelRole::Blue};
    mm::Correction c;
    c.curve = mm::Correction::Curve::Linear;
    c.rebuild(255, roles, 4);
    const auto want = mm::firstThree(c, 10, 20, 30);
    CHECK(frameThrough(roles, 4) == std::to_string(want[0]) + "," + std::to_string(want[1]) + "," + std::to_string(want[2]));
}

TEST_CASE("HdmiDriver shows a GRB profile in its own order") {
    const mm::ChannelRole roles[3] = {mm::ChannelRole::Green, mm::ChannelRole::Red, mm::ChannelRole::Blue};
    CHECK(frameThrough(roles, 3) == "20,10,30");
}

TEST_CASE("HdmiDriver stretches when scaling is set to stretch") {
    Bench b;
    b.driver.scaling = mm::HdmiDriver::kScalingStretch;
    b.driver.prepare();
    mm::platform::setTestNowMs(1000);
    b.driver.tick();
    REQUIRE(mm::platform::hdmiTestFrameCount() == 1);
    CHECK_FALSE(mm::platform::hdmiTestFrameFit());
}

TEST_CASE("HdmiDriver holds its frame rate to the fps ceiling") {
    Bench b;
    b.driver.fps = 10;
    b.driver.prepare();
    mm::platform::setTestNowMs(1000);
    b.driver.tick();
    mm::platform::setTestNowMs(1050);   // inside the 100 ms window
    b.driver.tick();
    CHECK(mm::platform::hdmiTestFrameCount() == 1);
    mm::platform::setTestNowMs(1100);
    b.driver.tick();
    CHECK(mm::platform::hdmiTestFrameCount() == 2);
}

TEST_CASE("HdmiDriver says when no monitor is connected, and shows the picture once one is") {
    Bench b;
    b.driver.prepare();
    CHECK(std::string(b.driver.status()).find("no monitor") != std::string::npos);
    mm::platform::setTestHdmiLink(mm::platform::HdmiLink::Monitor);
    b.driver.tick1s();
    CHECK(std::string(b.driver.status()).find("4x2 on 1280x720 60 Hz") != std::string::npos);
    CHECK(b.driver.severity() == mm::MoonModule::Severity::Status);
}

TEST_CASE("HdmiDriver says when the output did not come up, as an error, since no monitor can help that") {
    Bench b;
    b.driver.prepare();
    mm::platform::setTestHdmiLink(mm::platform::HdmiLink::Down);
    b.driver.tick1s();
    CHECK(std::string(b.driver.status()).find("output did not come up") != std::string::npos);
    CHECK(b.driver.severity() == mm::MoonModule::Severity::Error);
}

TEST_CASE("HdmiDriver names the monitor and its preferred size from the EDID, and warns when it does not list the mode") {
    Bench b;
    b.driver.defineControls();   // the readout is a control, which the wiring alone does not declare
    b.driver.prepare();
    mm::platform::setTestHdmiLink(mm::platform::HdmiLink::Monitor);
    mm::edid::Monitor m;
    std::strcpy(m.name, "DELL U2412M");
    m.preferredW = 1920;
    m.preferredH = 1200;
    m.lists = 0b01011;   // 800x600, 1024x768, 1280x800: no 720p
    mm::platform::setTestHdmiMonitor(m);
    b.driver.tick1s();
    REQUIRE(control(b.driver, "monitor"));
    const char* readout = static_cast<const char*>(control(b.driver, "monitor")->ptr);
    CHECK(std::string(readout) == "DELL U2412M, prefers 1920x1200, does not list 1280x720");
    CHECK(std::string(b.driver.status()).find("4x2 on 1280x720 60 Hz") != std::string::npos);
    CHECK(b.driver.severity() == mm::MoonModule::Severity::Warning);

    m.lists |= 1u << 2;   // the monitor lists 720p after all
    mm::platform::setTestHdmiMonitor(m);
    b.driver.tick1s();
    CHECK(std::string(readout) == "DELL U2412M, prefers 1920x1200");
    CHECK(b.driver.severity() == mm::MoonModule::Severity::Status);
}

TEST_CASE("HdmiDriver keeps the output through a re-prepare in the same mode, and restarts it on a mode change") {
    Bench b;
    b.driver.prepare();
    mm::platform::setTestNowMs(1000);
    b.driver.tick();
    REQUIRE(mm::platform::hdmiTestFrameCount() == 1);
    b.driver.prepare();   // the tree sweep a network change or an upload runs
    CHECK(mm::platform::hdmiTestFrameCount() == 1);   // a closed output keeps no frames, so the output stayed open
    CHECK(mm::platform::hdmiTestOpenMode() == 2);
    b.driver.mode = 1;
    b.driver.prepare();
    CHECK(mm::platform::hdmiTestFrameCount() == 0);
    CHECK(mm::platform::hdmiTestOpenMode() == 1);
}

TEST_CASE("On a computer HdmiDriver starts in the display's own mode, and its status names the mode the display runs, plainly") {
    HdmiSeamGuard seam;
    mm::Buffer source;
    mm::HdmiDriver driver;   // as added, before any choice
    mm::Wall wall{4, 2};
    mm::wire(driver, source, wall, 8);
    REQUIRE(driver.mode == mm::platform::hdmiDefaultMode);
    const mm::platform::HdmiMode* modes = nullptr;
    REQUIRE(mm::platform::hdmiModes(&modes) > driver.mode);
    REQUIRE(modes[driver.mode].width == 0);   // the host's default is the display's own mode
    driver.defineControls();
    REQUIRE(control(driver, "mode"));
    CHECK(std::string(reinterpret_cast<const char* const*>(control(driver, "mode")->aux)[driver.mode]) == "display's own");
    driver.prepare();
    mm::platform::setTestHdmiLink(mm::platform::HdmiLink::Monitor);
    mm::platform::setTestHdmiActiveMode({2940, 1912, 60});   // a MacBook panel, in none of the fixed sizes
    mm::edid::Monitor m;
    m.lists = 0;   // and it lists none of them either
    mm::platform::setTestHdmiMonitor(m);
    driver.tick1s();
    CHECK(std::string(driver.status()) == "4x2 on 2940x1912 60 Hz");
    CHECK(driver.severity() == mm::MoonModule::Severity::Status);   // the display runs its own mode, which is the one chosen
}

TEST_CASE("HdmiDriver saves its mode by name, so a size this platform lacks keeps the mode it has") {
    Bench b;   // on 1280x720
    b.driver.defineControls();
    const mm::ControlDescriptor* mode = control(b.driver, "mode");
    REQUIRE(mode);
    CHECK(mode->persistLabel);
    CHECK(mm::applyControlValue(*mode, "{\"mode\":\"1920x1080 60 Hz\"}", "mode", mm::ApplyPolicy::Clamp) == mm::ApplyResult::Ok);
    CHECK(b.driver.mode == 4);
    CHECK(mm::applyControlValue(*mode, "{\"mode\":\"1920x1080 30 Hz\"}", "mode", mm::ApplyPolicy::Clamp) == mm::ApplyResult::Unlisted);   // an ESP32's name for its 1080p
    CHECK(b.driver.mode == 4);   // kept, rather than clamped onto another size
    CHECK(mm::applyControlValue(*mode, "{\"mode\":\"display's own\"}", "mode", mm::ApplyPolicy::Clamp) == mm::ApplyResult::Ok);
    CHECK(b.driver.mode == mm::platform::hdmiDefaultMode);
    CHECK(mm::applyControlValue(*mode, "{\"mode\":2}", "mode", mm::ApplyPolicy::Clamp) == mm::ApplyResult::Ok);   // a number, as a file saved before names
    CHECK(b.driver.mode == 2);
}

TEST_CASE("HdmiDriver leaves the computer's own screen alone until ownScreen is set, and restarts the output when it changes") {
    Bench b;
    b.driver.prepare();
    CHECK_FALSE(mm::platform::hdmiTestOwnScreen());
    mm::platform::setTestNowMs(1000);
    b.driver.tick();
    REQUIRE(mm::platform::hdmiTestFrameCount() == 1);
    b.driver.ownScreen = true;
    b.driver.prepare();
    CHECK(mm::platform::hdmiTestFrameCount() == 0);   // a closed output keeps no frames, so the output was opened again
    CHECK(mm::platform::hdmiTestOwnScreen());
    CHECK(mm::platform::hdmiTestOpenMode() == 2);
}

TEST_CASE("HdmiDriver switches itself off when Esc is pressed on a screen it covers, so the screen comes back") {
    Bench b;
    mm::Scheduler s;   // the switch goes through the scheduler, as a click on the card's switch does; destroyed first, it leaves the driver to the bench
    b.driver.setName("HDMI");   // the scheduler finds a module by name
    s.addModule(&b.driver);
    s.setup();
    b.driver.ownScreen = true;
    b.driver.prepare();
    REQUIRE(mm::platform::hdmiTestOwnScreen());
    b.driver.tick1s();
    CHECK(b.driver.enabledSetting());   // no key, no change
    mm::platform::setTestHdmiDismiss();
    b.driver.tick1s();
    CHECK(b.driver.enabledSetting());   // the switch rebuilds the card, which waits for the frame boundary
    s.preparePending();
    CHECK_FALSE(b.driver.enabledSetting());
    CHECK(b.driver.dirty());     // saved off, so a restart leaves the screen alone
    CHECK(b.driver.ownScreen);   // switching the driver on again covers the same screen
}

// The platform hands the key over once, so a switch-off the boundary queue refuses waits for a free slot.
TEST_CASE("HdmiDriver keeps an Esc whose switch-off finds the frame boundary full, and switches off a second later") {
    Bench b;
    mm::Scheduler s;   // destroyed first, it leaves the driver to the bench
    b.driver.setName("HDMI");
    s.addModule(&b.driver);
    s.setup();
    b.driver.ownScreen = true;
    b.driver.prepare();
    REQUIRE(mm::platform::hdmiTestOwnScreen());
    while (s.callAtFrameBoundary(b.driver, [](mm::MoonModule&) {})) {}   // every slot taken
    mm::platform::setTestHdmiDismiss();
    b.driver.tick1s();
    s.preparePending();
    CHECK(b.driver.enabledSetting());   // refused for want of a slot
    b.driver.tick1s();
    s.preparePending();
    CHECK_FALSE(b.driver.enabledSetting());
}

TEST_CASE("HdmiDriver shows on the screen picked by name, and keeps that pick while the screen is unplugged") {
    Bench b;
    mm::Scheduler s;   // the list is rebuilt at the frame boundary; destroyed first, it leaves the driver to the bench
    b.driver.setName("HDMI");
    s.addModule(&b.driver);
    const char* both[] = {"DISPLAY1", "DISPLAY2"};
    mm::platform::setTestHdmiScreens(both, 2);
    s.setup();   // the live scheduler, which the tick asks for the relist
    const mm::ControlDescriptor* sel = control(b.driver, "screen");
    REQUIRE(sel);
    CHECK_FALSE(sel->hidden);
    REQUIRE(sel->max == 3);
    const auto options = reinterpret_cast<const char* const*>(sel->aux);
    CHECK(std::string(options[0]) == "auto");
    CHECK(std::string(options[2]) == "DISPLAY2");
    b.driver.screen = 2;
    b.driver.prepare();
    CHECK(std::string(mm::platform::hdmiTestScreen()) == "DISPLAY2");

    const char* one[] = {"DISPLAY1"};
    mm::platform::setTestHdmiScreens(one, 1);   // DISPLAY2 unplugged
    b.driver.tick1s();                          // the list moved, so the card lists the screens again
    s.preparePending();
    sel = control(b.driver, "screen");
    REQUIRE(sel);
    CHECK(std::string(reinterpret_cast<const char* const*>(sel->aux)[b.driver.screen]) == "DISPLAY2");   // the pick stays

    b.driver.screen = 1;                        // DISPLAY1 picked while the output still runs on DISPLAY2
    mm::platform::setTestHdmiScreens(both, 2);  // DISPLAY2 back
    b.driver.tick1s();
    s.preparePending();
    sel = control(b.driver, "screen");
    REQUIRE(sel);
    CHECK(std::string(reinterpret_cast<const char* const*>(sel->aux)[b.driver.screen]) == "DISPLAY1");   // the newer pick survives the relist

    const char* second[] = {"DISPLAY2"};
    mm::platform::setTestHdmiScreens(second, 1);   // DISPLAY1 unplugged
    b.driver.tick1s();
    s.preparePending();
    sel = control(b.driver, "screen");
    REQUIRE(sel);
    CHECK(b.driver.screen == 2);   // listed after the screens there are: auto, DISPLAY2, DISPLAY1
    CHECK(std::string(reinterpret_cast<const char* const*>(sel->aux)[b.driver.screen]) == "DISPLAY1");
}

// A display off at boot is a display plugged in later: the saved name stays the pick, so the output finds it and the next save writes it again.
TEST_CASE("HdmiDriver keeps a screen saved by name that is away when the file loads") {
    Bench b;
    mm::Scheduler s;   // destroyed first, it leaves the driver to the bench
    onOneScreen(b, s);
    REQUIRE(mm::applyStateDocument(s, R"({"HDMI":{"screen":"DISPLAY2"}})", mm::StateSource::Boot).ok);
    b.driver.rebuildControls();   // as the boot's phase 2b does, the loaded values in place
    b.driver.prepare();
    const mm::ControlDescriptor* sel = control(b.driver, "screen");
    REQUIRE(sel);
    CHECK(std::string(reinterpret_cast<const char* const*>(sel->aux)[b.driver.screen]) == "DISPLAY2");
    CHECK(std::string(mm::platform::hdmiTestScreen()) == "DISPLAY2");
}

// Each driver lists the screens into its own names, so a second HDMI card listing them again leaves the first card's pick as it was.
TEST_CASE("HdmiDriver keeps its screen pick when another HDMI driver lists the screens again") {
    Bench x;
    mm::HdmiDriver y;
    const char* both[] = {"DISPLAY1", "DISPLAY2"};
    mm::platform::setTestHdmiScreens(both, 2);
    x.driver.defineControls();
    x.driver.screen = 2;
    x.driver.prepare();
    const char* other[] = {"DISPLAY1", "DISPLAY3"};
    mm::platform::setTestHdmiScreens(other, 2);
    y.defineControls();
    x.driver.rebuildControls();
    const mm::ControlDescriptor* sel = control(x.driver, "screen");
    REQUIRE(sel);
    CHECK(std::string(reinterpret_cast<const char* const*>(sel->aux)[x.driver.screen]) == "DISPLAY2");
}

TEST_CASE("HdmiDriver hides the screen pick where there is no display to choose") {
    Bench b;
    mm::platform::setTestHdmiScreens(nullptr, 0);
    b.driver.defineControls();
    REQUIRE(control(b.driver, "screen"));
    CHECK(control(b.driver, "screen")->hidden);
}

TEST_CASE("HdmiDriver offers ownScreen only where a desktop can be covered") {
    Bench b;
    b.driver.defineControls();
    REQUIRE(control(b.driver, "ownScreen"));
    CHECK(control(b.driver, "ownScreen")->hidden == !mm::platform::hasHdmiOwnScreen);
}

TEST_CASE("HdmiDriver shows the bridge's synthesizer word against the programmed one, and the sync it measures") {
    Bench b;
    b.driver.defineControls();
    b.driver.prepare();
    mm::platform::setTestHdmiLink(mm::platform::HdmiLink::Monitor);
    mm::platform::setTestHdmiBridge({0x571e, 0x5555, 18001, 741});
    b.driver.tick1s();
    REQUIRE(control(b.driver, "bridge"));
    const char* readout = static_cast<const char*>(control(b.driver, "bridge")->ptr);
    CHECK(std::string(readout) == "DDS 571e, wants 5555, sync 18001/741");
    mm::platform::setTestHdmiLink(mm::platform::HdmiLink::Down);
    b.driver.tick1s();
    CHECK(std::string(readout).empty());   // nothing read from a bridge that is not set up
}

TEST_CASE("HdmiDriver hides the bridge readout on a platform without a bridge to read back") {
    Bench b;
    b.driver.defineControls();
    REQUIRE(control(b.driver, "bridge"));
    CHECK(control(b.driver, "bridge")->hidden == !mm::platform::hasHdmiBridge);
}

TEST_CASE("HdmiDriver closes the output on release, so the screen goes dark") {
    Bench b;
    b.driver.prepare();
    REQUIRE(mm::platform::hdmiTestOpenMode() >= 0);
    b.driver.release();
    CHECK(mm::platform::hdmiTestOpenMode() == -1);
    CHECK(b.driver.status() == nullptr);   // the base release clears it along with the staging
}

TEST_CASE("HdmiDriver names the mode a display without the chosen size runs instead, as a warning") {
    Bench b;
    b.driver.prepare();
    mm::platform::setTestHdmiLink(mm::platform::HdmiLink::Monitor);
    mm::platform::setTestHdmiActiveMode({1470, 956, 60});   // a MacBook panel, which has no 1280x720
    b.driver.tick1s();
    CHECK(std::string(b.driver.status()) == "4x2 on 1470x956 60 Hz (no 1280x720)");
    CHECK(b.driver.severity() == mm::MoonModule::Severity::Warning);

    mm::platform::setTestHdmiActiveMode({1280, 720, 0});   // the size after all, from a panel that names no rate
    b.driver.tick1s();
    CHECK(std::string(b.driver.status()) == "4x2 on 1280x720");
    CHECK(b.driver.severity() == mm::MoonModule::Severity::Status);
}

// The driver lists a stored screen that is away in place of the one listed before, so the option count can stay while a name changes: the interface is told to read the options again.
TEST_CASE("HdmiDriver keeps a stored screen that is away and tells the interface its screen options changed") {
    Bench b;
    mm::Scheduler s;   // destroyed first, it leaves the driver to the bench
    onOneScreen(b, s);
    REQUIRE(mm::applyStateDocument(s, R"({"HDMI":{"screen":"AWAY1"}})", mm::StateSource::Stored).ok);
    static int resyncs = 0;
    resyncs = 0;
    struct Hook {
        Hook() { mm::MoonModule::setSchemaChangedHook([] { resyncs++; }); }
        ~Hook() { mm::MoonModule::setSchemaChangedHook(nullptr); }
    } hook;
    REQUIRE(mm::applyStateDocument(s, R"({"HDMI":{"screen":"AWAY2"}})", mm::StateSource::Stored).ok);
    CHECK(resyncs >= 1);
    const mm::ControlDescriptor* sel = control(b.driver, "screen");
    REQUIRE(sel);
    CHECK(std::string(reinterpret_cast<const char* const*>(sel->aux)[b.driver.screen]) == "AWAY2");
}
