/// @module Hub75PiOutput
/// @also Hub75Driver, Correction

/// What the Raspberry Pi outputs share, pinned on each, the Pi PIO output and the Pi GPIO output, on a desktop, no panels attached; a case only one output has lives in its own file.

#include "doctest.h"
#include "light/drivers/Correction.h"
#include "light/drivers/Drivers.h"
#include "unit/core/conditional_controls.h"
#include "light/layers/Buffer.h"
#include "light/layouts/Layouts.h"
#include "light/layouts/GridLayout.h"
#include "light/layouts/PanelsLayout.h"

#include <memory>
#include <string>
#include "hub75_pi_bench.h"
#include "platform/platform_leds.h"   // hub75BackendLabel

// The status of a 16x32 panel opened at the default 6 bits and healthy.
template <class S>
void checkPlainPanelStatus(const mm::MoonModule& driver) {
    CHECK(driver.severity() == mm::MoonModule::Severity::Status);
    CHECK(std::string(driver.status()) == std::string("16x32, 6-bit, ") + S::label);
}

TEST_CASE_TEMPLATE("Hub75Driver on a Pi output starts its one bitDepth at 6 and hands it over as the engine's depth", S, mm::PioSeam, mm::GpioSeam) {
    using Rig = mm::PiRig<S>;
    typename S::RecordGuard guard;
    auto r = Rig::raster(16, 32);
    CHECK(r->driver.bitDepth == 6);
    r->driver.bitDepth = 4;
    r->open();
    CHECK(S::options().bitDepth == 4);
    CHECK(std::string(r->driver.status()) == std::string("16x32, 4-bit, ") + S::label);
}

TEST_CASE_TEMPLATE("Hub75PiOutput offers 2 to 8 bits, and a depth outside them is the engine's refusal, in the status", S, mm::PioSeam, mm::GpioSeam) {
    using Rig = mm::PiRig<S>;
    typename S::RecordGuard guard;
    auto r = Rig::raster(16, 32);
    const int i = mm::controlIndex(r->driver, "bitDepth");
    REQUIRE(i >= 0);
    CHECK(r->driver.controls()[static_cast<uint8_t>(i)].min == 2);
    CHECK(r->driver.controls()[static_cast<uint8_t>(i)].max == 8);

    r->driver.bitDepth = 11;   // a config loaded from storage sets values and skips the control change; the driver clamps when the output changes
    r->open();
    CHECK(r->driver.severity() == mm::MoonModule::Severity::Error);
    CHECK(std::string(r->driver.status()).find("bitDepth must be 2..8") != std::string::npos);
    CHECK(S::width() == 0);

    r->driver.bitDepth = 8;
    r->open();
    CHECK(r->driver.severity() == mm::MoonModule::Severity::Status);
    CHECK(S::options().bitDepth == 8);
}

TEST_CASE_TEMPLATE("Hub75PiOutput hands light i to canvas pixel i, row by row", S, mm::PioSeam, mm::GpioSeam) {
    using Rig = mm::PiRig<S>;
    typename S::RecordGuard guard;
    auto r = Rig::raster(16, 32);
    r->open();
    CHECK(std::string(r->driver.status()) == std::string("16x32, 6-bit, ") + S::label);

    r->paint(0, 10, 20, 30);
    r->paint(3 * 16 + 5, 40, 50, 60);   // (5, 3)
    r->driver.tick();

    REQUIRE(S::frameCount() == 1);
    CHECK(S::pixel(0, 0)[0] == 10); CHECK(S::pixel(0, 0)[1] == 20); CHECK(S::pixel(0, 0)[2] == 30);
    CHECK(S::pixel(5, 3)[0] == 40); CHECK(S::pixel(5, 3)[1] == 50); CHECK(S::pixel(5, 3)[2] == 60);
}

// Open `r` and verify it refuses with the `nextPanel()` hint and leaves the seam closed.
template <class S>
void checkNextPanelHint(mm::PiRig<S>& r) {
    r.open();
    CHECK(r.driver.severity() == mm::MoonModule::Severity::Error);
    CHECK(std::string(r.driver.status()).find("call nextPanel() between chained panels") != std::string::npos);
    CHECK(S::width() == 0);
}

TEST_CASE_TEMPLATE("Hub75PiOutput refuses a layout with too few rows to form a valid HUB75 scan, and opens nothing", S, mm::PioSeam, mm::GpioSeam) {
    using Rig = mm::PiRig<S>;
    typename S::RecordGuard guard;
    auto r = Rig::raster(4, 2);   // 2 rows -> 1/1 scan (unsupported)
    checkNextPanelHint<S>(*r);
}

TEST_CASE_TEMPLATE("Hub75PiOutput takes a layout of the canvas turned on its side as a match, since the layout owns rotation", S, mm::PioSeam, mm::GpioSeam) {
    using Rig = mm::PiRig<S>;
    typename S::RecordGuard guard;
    auto r = std::make_unique<Rig>(1, 1, 32, 16, uint8_t{1}, false);   // one panel 32 across and 16 down, walked down the columns -> 16x32
    r->open();
    checkPlainPanelStatus<S>(r->driver);
}

TEST_CASE_TEMPLATE("Hub75PiOutput follows two marked panels across two lanes: two 16x32 panels on 2 lanes make a 16x64 canvas", S, mm::PioSeam, mm::GpioSeam) {
    using Rig = mm::PiRig<S>;
    typename S::RecordGuard guard;
    auto r = Rig::cabled(1, 2, 16, 32);
    r->driver.lanes = 2;
    r->open();
    CHECK(r->driver.severity() == mm::MoonModule::Severity::Status);
    CHECK(std::string(r->driver.status()) == std::string("16x64, 6-bit, ") + S::label);
    CHECK(S::options().parallel == 2);
    CHECK(S::options().panelsPerLane == 1);
}

TEST_CASE_TEMPLATE("Hub75PiOutput refuses unequal panels on a lane and names both sizes", S, mm::PioSeam, mm::GpioSeam) {
    using Rig = mm::PiRig<S>;
    typename S::RecordGuard guard;
    mm::PanelLayout second;
    second.panelWidth = 32;
    second.panelHeight = 32;
    second.snake = false;
    auto r = Rig::cabled(1, 1, 16, 32);
    r->layouts.addChild(&second);
    r->layouts.applyState();
    r->layer.applyState();
    r->open();
    CHECK(r->driver.severity() == mm::MoonModule::Severity::Error);
    CHECK(std::string(r->driver.status()).find("every panel on a lane must have the same size") != std::string::npos);
    CHECK(S::width() == 0);
    r->layouts.removeChild(&second);
}

TEST_CASE_TEMPLATE("Hub75PiOutput shows a wide profile's red, green and blue, wherever the profile puts them", S, mm::PioSeam, mm::GpioSeam) {
    typename S::RecordGuard guard;
    const mm::WideProfile wide;
    mm::showsColorsThrough<S>(wide.roles, 32);
}

TEST_CASE_TEMPLATE("Hub75PiOutput shows a white-first profile's colors, not its white", S, mm::PioSeam, mm::GpioSeam) {
    typename S::RecordGuard guard;
    const mm::ChannelRole wrgb[4] = {mm::ChannelRole::White, mm::ChannelRole::Red, mm::ChannelRole::Green, mm::ChannelRole::Blue};
    mm::showsColorsThrough<S>(wrgb, 4);
}

TEST_CASE_TEMPLATE("Hub75PiOutput hands over a layout with fewer lights than its box, the rest dark", S, mm::PioSeam, mm::GpioSeam) {
    using Rig = mm::PiRig<S>;
    typename S::RecordGuard guard;
    auto r = Rig::raster(16, 32, 20);   // a ring or any shape short of its box
    r->open();
    r->paint(19, 7, 8, 9);     // (3, 1), the last light
    r->driver.tick();
    REQUIRE(S::frameCount() == 1);
    CHECK(S::pixel(3, 1)[0] == 7);
    CHECK(S::pixel(4, 1)[0] == 0);
}

TEST_CASE_TEMPLATE("Hub75PiOutput refuses panels another driver drives, and leaves them to it", S, mm::PioSeam, mm::GpioSeam) {
    using Rig = mm::PiRig<S>;
    typename S::RecordGuard guard;
    auto first = Rig::raster(16, 32);
    auto second = Rig::raster(16, 32);
    auto drivers = std::make_unique<mm::Drivers>();   // after the rigs, so it goes first
    drivers->addChild(&first->driver);
    drivers->addChild(&second->driver);
    first->open();
    second->open();
    CHECK(second->driver.severity() == mm::MoonModule::Severity::Error);
    second->driver.tick();
    CHECK(S::frameCount() == 0);
    second->driver.release();
    CHECK(S::width() == 16);   // still the first driver's
}

TEST_CASE_TEMPLATE("Hub75PiOutput's lane canvas counts in the driver's memory while the panels run, and goes with them", S, mm::PioSeam, mm::GpioSeam) {
    using Rig = mm::PiRig<S>;
    typename S::RecordGuard guard;
    auto r = Rig::cabled(2, 1, 16, 32);   // two 16x32 panels in cabling order, one lane: a 1024-light canvas
    r->driver.lanes = 1;
    r->open();
    REQUIRE(r->driver.severity() == mm::MoonModule::Severity::Status);
    CHECK(r->driver.dynamicBytes() == 2 * 1024 * 3);   // the corrected frame and the canvas

    r->driver.release();
    CHECK(r->driver.dynamicBytes() == 0);

    r->open();
    REQUIRE(r->driver.dynamicBytes() == 2 * 1024 * 3);
    REQUIRE(std::string(mm::platform::hub75BackendLabel(r->driver.selectedBackend())) == S::backendLabel);
    mm::PortGuard port;   // a host with a bus port
    becomeMachine(r->driver, mm::platform::Machine::Other);   // the bus output takes over and the Pi output closes, canvas and all
    CHECK(r->driver.dynamicBytes() < 1024 * 3 * 2);
}

TEST_CASE_TEMPLATE("Hub75PiOutput's memory readout is the frame, the canvas and the light scratch while the panels run, and 0 after a release, for a wiring of 32 channels", S, mm::PioSeam, mm::GpioSeam) {
    using Rig = mm::PiRig<S>;
    typename S::RecordGuard guard;
    auto r = Rig::cabled(2, 1, 16, 32);   // two 16x32 panels in one lane: a 1024-light canvas
    r->driver.lanes = 1;
    r->open();
    REQUIRE(r->driver.severity() == mm::MoonModule::Severity::Status);
    const mm::WideProfile wide;
    r->driver.correctionForTest().rebuild(255, wide.roles, 32);
    r->driver.onCorrectionChanged();
    CHECK(r->driver.dynamicBytes() == 2 * 1024 * 3 + 32);   // the frame, the canvas and one 32-channel light
    r->driver.prepare();   // a prepare keeps the scratch, the canvas and the readout
    CHECK(r->driver.dynamicBytes() == 2 * 1024 * 3 + 32);
    r->driver.release();
    CHECK(r->driver.dynamicBytes() == 0);
}

TEST_CASE_TEMPLATE("Hub75PiOutput closes the panels on release", S, mm::PioSeam, mm::GpioSeam) {
    using Rig = mm::PiRig<S>;
    typename S::RecordGuard guard;
    auto r = Rig::raster(16, 32);
    r->open();
    REQUIRE(S::width() == 16);
    r->driver.release();
    CHECK(S::width() == 0);
}

// A 16x32 raster on a Pi output, opened.
template <class S>
std::unique_ptr<mm::PiRig<S>> openedRaster() {
    auto r = mm::PiRig<S>::raster(16, 32);
    r->open();
    return r;
}

TEST_CASE_TEMPLATE("Hub75PiOutput shows a stall that is already there at the first second after a reopen", S, mm::PioSeam, mm::GpioSeam) {
    typename S::RecordGuard guard;
    auto r = openedRaster<S>();
    S::setStalled(true);
    r->driver.tick1s();
    REQUIRE(std::string(r->driver.status()).find(std::string("the ") + S::label + " is stalled") != std::string::npos);

    r->driver.prepare();   // the seam is still stalled
    r->driver.tick1s();
    CHECK(std::string(r->driver.status()).find(std::string("the ") + S::label + " is stalled") != std::string::npos);
}

TEST_CASE_TEMPLATE("Hub75PiOutput counts a reopened panel's failed submits from that open", S, mm::PioSeam, mm::GpioSeam) {
    typename S::RecordGuard guard;
    auto r = openedRaster<S>();
    S::setSubmitErrors(3);
    r->driver.tick1s();
    REQUIRE(r->driver.severity() == mm::MoonModule::Severity::Warning);

    S::setSubmitErrors(0);   // the next open's seam counts from 0
    r->driver.prepare();
    r->driver.tick1s();
    checkPlainPanelStatus<S>(r->driver);
}

TEST_CASE_TEMPLATE("Hub75PiOutput places lights by the panels as opened, whatever a control reads before the reopen", S, mm::PioSeam, mm::GpioSeam) {
    using Rig = mm::PiRig<S>;
    typename S::RecordGuard guard;
    auto r = Rig::cabled(2, 1, 16, 32);   // two 16 by 32 panels in one lane
    r->driver.lanes = 1;
    r->open();
    REQUIRE(S::width() == 32);
    r->driver.lanes = 2;   // a control moved before any prepare
    r->paint(512, 200, 0, 0);      // panel 1, first light
    r->paint(528, 0, 200, 0);      // panel 1, first light of its second row
    r->driver.tick();
    CHECK(S::pixel(16, 0)[0] == 200);   // still the second place of the lane
    CHECK(S::pixel(16, 1)[1] == 200);
}

// Lights run panel by panel in cabling order, so a Pi output puts each where its panel sits on the lane canvas; the expected cells are the placement rule by hand.

TEST_CASE_TEMPLATE("Hub75Driver on a Pi output puts the second panel of a lane to the right of the first", S, mm::PioSeam, mm::GpioSeam) {
    using Rig = mm::PiRig<S>;
    typename S::RecordGuard guard;
    auto r = Rig::cabled(2, 1, 16, 32);   // 1024 lights: two 16 by 32 panels
    r->driver.lanes = 1;
    r->paint(0, 200, 0, 0);       // panel 0, first light
    r->paint(15, 0, 200, 0);      // panel 0, last light of its first row
    r->paint(16, 0, 0, 200);      // panel 0, first light of its second row
    r->paint(512, 100, 100, 100); // panel 1, first light
    r->paint(1023, 200, 200, 0);  // panel 1, last light
    r->open();
    r->driver.tick();
    REQUIRE(S::width() == 32);
    CHECK(S::pixel(0, 0)[0] == 200);
    CHECK(S::pixel(15, 0)[1] == 200);
    CHECK(S::pixel(0, 1)[2] == 200);
    CHECK(S::pixel(16, 0)[0] == 100);
    CHECK(S::pixel(31, 31)[0] == 200);
    CHECK(S::pixel(31, 31)[1] == 200);
}

TEST_CASE_TEMPLATE("Hub75Driver on a Pi output stacks the lanes: six panels, two to a lane on three lanes, make a 32 by 96 canvas", S, mm::PioSeam, mm::GpioSeam) {
    using Rig = mm::PiRig<S>;
    typename S::RecordGuard guard;
    auto r = Rig::cabled(2, 3, 16, 32);   // 3072 lights: six 16 by 32 panels
    r->driver.lanes = 3;
    r->paint(1024, 200, 0, 0);     // panel 2: place 0 of lane 1
    r->paint(2560, 0, 200, 0);     // panel 5: place 1 of lane 2
    r->paint(3071, 0, 0, 200);     // the last light of the last panel
    r->open();
    r->driver.tick();
    REQUIRE(S::width() == 32);
    REQUIRE(S::height() == 96);
    CHECK(S::pixel(0, 32)[0] == 200);
    CHECK(S::pixel(16, 64)[1] == 200);
    CHECK(S::pixel(31, 95)[2] == 200);
}

TEST_CASE_TEMPLATE("Hub75Driver on a Pi output leaves a lane of one panel as it was: light i is canvas pixel i", S, mm::PioSeam, mm::GpioSeam) {
    using Rig = mm::PiRig<S>;
    typename S::RecordGuard guard;
    auto r = Rig::cabled(1, 3, 16, 32);   // three 16 by 32 panels, one to a lane
    r->driver.lanes = 3;
    r->paint(514, 200, 0, 0);
    r->open();
    r->driver.tick();
    CHECK(S::pixel(2, 32)[0] == 200);   // light 514 is panel 1 (row 32 of the canvas), column 2
}

TEST_CASE_TEMPLATE("Hub75PiOutput divides the layout's panels by lanes and refuses indivisible counts or unsupported lane counts", S, mm::PioSeam, mm::GpioSeam) {
    using Rig = mm::PiRig<S>;
    typename S::RecordGuard guard;
    {
        auto r = Rig::cabled(5, 1, 16, 32);   // 5 panels cannot divide across 2 lanes
        r->driver.lanes = 2;
        r->open();
        CHECK(r->driver.severity() == mm::MoonModule::Severity::Error);
        CHECK(std::string(r->driver.status()) == "5 panels cannot be divided across 2 lanes.");
        CHECK(S::width() == 0);
    }
    {
        // Unmarked layout cannot divide across 2 lanes -> includes nextPanel() hint.
        auto r = Rig::raster(16, 32);
        r->driver.lanes = 2;
        checkNextPanelHint<S>(*r);
    }
    {
        auto r = Rig::cabled(4, 1, 16, 32);
        r->driver.lanes = 4;   // past kParallelMax (3)
        r->open();
        CHECK(r->driver.severity() == mm::MoonModule::Severity::Error);
        CHECK(std::string(r->driver.status()).find("lanes must be 1..3") != std::string::npos);
        CHECK(S::width() == 0);
    }
}

TEST_CASE_TEMPLATE("Hub75PiOutput warns when a Panels layout snakes inside its panels, the Panels layout's default", S, mm::PioSeam, mm::GpioSeam) {
    using Rig = mm::PiRig<S>;
    typename S::RecordGuard guard;
    auto r = Rig::cabled(2, 1, 16, 32, true);
    r->driver.lanes = 1;
    r->open();
    CHECK(r->driver.severity() == mm::MoonModule::Severity::Warning);
    CHECK(std::string(r->driver.status()).rfind("the layout's panel 1 does not run in plain rows of 16", 0) == 0);
}

TEST_CASE_TEMPLATE("Hub75PiOutput applies brightness in the engine and leaves the curve to the correction, the values kept whole", S, mm::PioSeam, mm::GpioSeam) {
    using Rig = mm::PiRig<S>;
    typename S::RecordGuard guard;
    auto r = Rig::raster(16, 32);
    mm::showGrayAt(*r, 128, 200);
    CHECK(S::brightness() == 128);
    CHECK(S::pixel(0, 0)[0] == 200);   // the engine dims it by time or scales the code, not the correction's value
}

TEST_CASE_TEMPLATE("Hub75PiOutput refuses row counts whose auto scan is unsupported (40, 17, 33, 128)", S, mm::PioSeam, mm::GpioSeam) {
    using Rig = mm::PiRig<S>;
    typename S::RecordGuard guard;
    for (const uint16_t rows : {uint16_t{40}, uint16_t{17}, uint16_t{33}, uint16_t{128}}) {
        CAPTURE(static_cast<int>(rows));
        auto r = Rig::raster(24, rows);
        checkNextPanelHint<S>(*r);
    }
}
