/// @module DsiDriver
/// @also Drivers, Correction

/// The panel driver's frames and status on the host seam: it records what the driver handed over, and the bench confirms the panel shows it.

#include "doctest.h"
#include "light/drivers/DsiDriver.h"
#include "platform/platform_clock.h"   // setTestNowMs
#include "platform/platform_video.h"   // dsiTestClear, kDsiPanels
#include "unit/core/conditional_controls.h"   // controlIndex
#include "wall_fixture.h"

#include <string>

namespace {

struct SeamGuard {
    SeamGuard() { mm::platform::dsiTestClear(); mm::platform::dsiBusRelease(mm::platform::kHdmiOwner); }
    ~SeamGuard() { mm::platform::dsiTestClear(); mm::platform::dsiBusRelease(mm::platform::kHdmiOwner); mm::platform::setTestNowMs(0); }
};

struct Bench {
    SeamGuard seam;
    mm::Buffer source;
    mm::DsiDriver driver;
    mm::Wall wall;
    // `withPins` false leaves the panel closed, so a test can claim the PHY before prepare.
    explicit Bench(uint16_t width, uint16_t height, bool withPins = true) : wall(width, height) {
        if (withPins) {
            driver.resetPin = 27;
            driver.backlightPin = 23;
        }
        mm::wire(driver, source, wall, wall.grid.lightCount());
    }
};

}  // namespace

TEST_CASE("the DSI panel table names JD9365 v1, and the driver hands the grid at its own size") {
    REQUIRE(mm::platform::kDsiPanelCount >= 1);
    const mm::platform::DsiPanel& panel = mm::platform::kDsiPanels[0];
    CHECK(std::string(panel.name) == "JD9365 v1");
    CHECK(panel.width == 800);
    CHECK(panel.height == 1280);
    CHECK(panel.lanes == 2);
    CHECK(panel.laneMegabits == 1000);
    CHECK(panel.clock565Mhz == 60);
    CHECK(panel.clock888Mhz == 40);
    CHECK(panel.init == mm::platform::DsiInit::Jd9365V1);
    const mm::platform::DsiPlacement full = mm::platform::dsiPlace(panel, 160, 100, true);
    CHECK(full.scaleX == 8.0f);
    CHECK(full.scaleY == 8.0f);
    CHECK(full.blockW == panel.width);
    CHECK(full.blockH == panel.height);
    const mm::platform::DsiPlacement portrait = mm::platform::dsiPlace(panel, 800, 1280, true);
    CHECK(static_cast<uint32_t>(portrait.offsetX) + portrait.blockW <= panel.width);
    CHECK(static_cast<uint32_t>(portrait.offsetY) + portrait.blockH <= panel.height);
    CHECK(portrait.blockW > 0);
    CHECK(portrait.blockH > 0);
    const mm::platform::DsiPlacement wide = mm::platform::dsiPlace(panel, 160, 50, false);
    CHECK(wide.blockW == panel.width);
    CHECK(wide.blockH == panel.height);
    Bench b(4, 2);
    CHECK(b.driver.panel == 0);
    CHECK(b.driver.format == mm::DsiDriver::kFormat565);
    CHECK(b.driver.turn == mm::DsiDriver::kTurn90);
    b.driver.prepare();
    CHECK(mm::platform::dsiTestFormat() == static_cast<int>(mm::platform::DsiFormat::Rgb565));
    CHECK(std::string(b.driver.status()) == "4x2 RGB565 at 90");
}

TEST_CASE("DsiDriver hands each light at its own pixel") {
    Bench b(4, 2);
    mm::paintLight(b.source, 1, 10, 20, 30);
    b.driver.prepare();
    mm::platform::setTestNowMs(1000);
    b.driver.tick();
    REQUIRE(mm::platform::dsiTestFrameCount() == 1);
    CHECK(mm::platform::dsiTestFrameWidth() == 4);
    CHECK(mm::platform::dsiTestFrameHeight() == 2);
    CHECK(mm::platform::dsiTestTurn() == 1);
    CHECK(mm::platform::dsiTestFrameFit());
    const uint8_t* frame = mm::platform::dsiTestFrameData();
    REQUIRE(frame != nullptr);
    CHECK(frame[3] == 10);
    CHECK(frame[4] == 20);
    CHECK(frame[5] == 30);
}

TEST_CASE("DsiDriver leaves the panel closed until both pins are set") {
    Bench b(4, 2);
    b.driver.resetPin = -1;
    b.driver.backlightPin = -1;
    b.driver.prepare();
    CHECK(mm::platform::dsiTestFormat() == -1);
    CHECK(std::string(b.driver.status()) == "set the reset and backlight pins");

    b.driver.resetPin = 27;
    b.driver.prepare();
    CHECK(mm::platform::dsiTestFormat() == -1);

    b.driver.backlightPin = 23;
    b.driver.prepare();
    CHECK(mm::platform::dsiTestFormat() == static_cast<int>(mm::platform::DsiFormat::Rgb565));
}

TEST_CASE("DsiDriver stays closed while HDMI holds the DSI bus, and names the holder") {
    Bench b(4, 2, false);
    CHECK(mm::platform::dsiBusClaim(mm::platform::kHdmiOwner));
    b.driver.resetPin = 27;
    b.driver.backlightPin = 23;
    b.driver.prepare();
    CHECK(mm::platform::dsiTestFormat() == -1);
    CHECK(std::string(b.driver.status()) == "DSI bus held by HDMI");
    mm::platform::dsiBusRelease(mm::platform::kHdmiOwner);
    b.driver.prepare();
    CHECK(mm::platform::dsiTestFormat() == static_cast<int>(mm::platform::DsiFormat::Rgb565));
}

TEST_CASE("DsiDriver rebuilds the panel for RGB888, and turns the glass on the next frame") {
    Bench b(4, 2);
    b.driver.format = mm::DsiDriver::kFormat888;
    b.driver.prepare();
    CHECK(mm::platform::dsiTestFormat() == static_cast<int>(mm::platform::DsiFormat::Rgb888));
    CHECK(std::string(b.driver.status()).find("RGB888") != std::string::npos);

    b.driver.turn = mm::DsiDriver::kTurn270;
    b.driver.prepare();
    CHECK(mm::platform::dsiTestFormat() == static_cast<int>(mm::platform::DsiFormat::Rgb888));
    CHECK(std::string(b.driver.status()).find("at 270") != std::string::npos);
    mm::platform::setTestNowMs(1000);
    b.driver.tick();
    CHECK(mm::platform::dsiTestTurn() == 3);
}

TEST_CASE("DsiDriver shows and reports how many frames the panel took, under the fps ceiling") {
    Bench b(4, 2);
    b.driver.fps = 10;
    b.driver.defineControls();
    b.driver.prepare();
    CHECK(mm::controlIndex(b.driver, "fps") >= 0);
    for (int i = 0; i < 10; i++) {
        mm::platform::setTestNowMs(1000 + i * 100);
        b.driver.tick();
    }
    mm::platform::setTestNowMs(1950);   // inside the last period: the ceiling holds this one back
    b.driver.tick();
    b.driver.tick1s();
    const int shown = mm::controlIndex(b.driver, "shown");
    REQUIRE(shown >= 0);
    CHECK(std::string(static_cast<const char*>(b.driver.controls()[static_cast<uint8_t>(shown)].ptr)) == "10 fps");
    CHECK(mm::platform::dsiTestFrameCount() == 10);
    CHECK(b.driver.paceFps() == 10);   // its own count, not the render rate

    b.driver.tick1s();
    CHECK(std::string(static_cast<const char*>(b.driver.controls()[static_cast<uint8_t>(shown)].ptr)) == "0 fps");
    CHECK(b.driver.paceFps() == 0);
}

TEST_CASE("DsiDriver retries a frame the panel has not taken, inside the fps interval") {
    Bench b(4, 2);
    b.driver.fps = 10;
    b.driver.prepare();
    mm::platform::dsiTestRefuse(1);
    mm::platform::setTestNowMs(1000);
    b.driver.tick();
    CHECK(mm::platform::dsiTestFrameCount() == 0);
    mm::platform::setTestNowMs(1010);   // still inside the 100 ms period the refused frame did not spend
    b.driver.tick();
    CHECK(mm::platform::dsiTestFrameCount() == 1);
}

TEST_CASE("DsiDriver releases the panel, and a fresh prepare opens it again") {
    Bench b(4, 2);
    b.driver.prepare();
    b.driver.release();
    CHECK(mm::platform::dsiTestFormat() == -1);
    CHECK(b.driver.status() == nullptr);
    b.driver.prepare();
    CHECK(mm::platform::dsiTestFormat() == static_cast<int>(mm::platform::DsiFormat::Rgb565));
    CHECK(mm::platform::dsiBusHolder() != nullptr);
    CHECK(std::string(mm::platform::dsiBusHolder()) == mm::platform::kDsiOwner);
}

TEST_CASE("DsiDriver says the panel is still closing when the previous close has not finished") {
    Bench b(4, 2);
    b.driver.prepare();
    mm::platform::dsiTestHoldClose(true);
    b.driver.format = mm::DsiDriver::kFormat888;
    b.driver.prepare();
    CHECK(std::string(b.driver.status()) == "panel is still closing");
    mm::platform::dsiTestHoldClose(false);
    b.driver.prepare();
    CHECK(mm::platform::dsiTestFormat() == static_cast<int>(mm::platform::DsiFormat::Rgb888));
}
