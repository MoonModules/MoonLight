/// @module Hub75PioOutput
/// @also Hub75Driver, Correction

/// Hub75Driver on a Raspberry Pi 5's header, through the RP1's PIO, pinned on a desktop, no panels attached. The PIO seam records what the output opened and handed over (the `hub75Pio*` seam in platform/Hub75Pio.h); the bench Pi then only has to show it.

#include "doctest.h"
#include "light/drivers/Hub75PioOutput.h"
#include "light/drivers/Correction.h"
#include "light/drivers/Drivers.h"
#include "correction_presets.h"
#include "unit/core/conditional_controls.h"
#include "light/layers/Buffer.h"
#include "light/layouts/Layouts.h"
#include "light/layouts/GridLayout.h"
#include "light/layouts/PanelsLayout.h"

#include <cstring>
#include <memory>
#include <string>
#include "hub75_pi_bench.h"
#include "platform/platform_leds.h"   // Hub75Backend, hub75BackendLabel

namespace {

using Rig = mm::PiRig<mm::PioSeam>;

}  // namespace

TEST_CASE("Hub75Driver on a Pi 5 offers Pi PIO and drives it through the PIO output") {
    mm::PioPortGuard guard;
    auto r = Rig::raster(16, 32);
    mm::checkPiBackendOpens(*r, mm::platform::Hub75Backend::Pio, "Pi PIO");
}

TEST_CASE("Hub75PioOutput starts from the seam's own defaults") {
    mm::PioPortGuard guard;
    const mm::platform::Hub75PioOptions defaults{};
    const auto o = mm::defaultPioOptions();
    mm::checkWallOptions(o, defaults.rows, defaults.cols, defaults.panelsPerLane, 1, 32, defaults.bitDepth);
    CHECK(o.pixelClockHz == defaults.pixelClockHz);
    CHECK(o.blankBefore == defaults.blankBefore);
    CHECK(o.clockFallingEdge == defaults.clockFallingEdge);
}

TEST_CASE("Hub75PioOutput derives auto scan from the layout's panel rows and honors explicit folded-scan overrides") {
    mm::PioPortGuard guard;
    for (const uint16_t rows : {uint16_t{64}, uint16_t{32}, uint16_t{16}, uint16_t{8}}) {
        CAPTURE(rows);
        auto r = Rig::raster(16, rows);
        r->open();
        CHECK(r->driver.severity() == mm::MoonModule::Severity::Status);
        CHECK(mm::platform::hub75PioTestPort().options.scanRate == rows / 2);
    }
    // Folded scan: 64-row panel at explicit 1/16 scan, and 16-row panel at explicit 1/4 scan.
    {
        auto r = Rig::raster(64, 64);
        r->driver.scanSel = mm::Hub75Settings::kScan16;
        r->open();
        CHECK(r->driver.severity() == mm::MoonModule::Severity::Status);
        CHECK(mm::platform::hub75PioTestPort().options.scanRate == 16);
    }
    {
        auto r = Rig::raster(32, 16);
        r->driver.scanSel = mm::Hub75Settings::kScan4;
        r->open();
        CHECK(r->driver.severity() == mm::MoonModule::Severity::Status);
        CHECK(mm::platform::hub75PioTestPort().options.scanRate == 4);
    }
}

TEST_CASE("Hub75Driver on Pi PIO opens at 8-bit when set, and the status names it") {
    mm::PioPortGuard guard;
    auto r = Rig::raster(16, 32);
    r->driver.bitDepth = 8;
    r->open();
    CHECK(mm::platform::hub75PioTestPort().options.bitDepth == 8);
    CHECK(std::string(r->driver.status()) == "16x32, 8-bit, PIO");
}

TEST_CASE("Hub75PioOutput opens the wall with its controls: three lanes of two 128x64 panels at 1/32 scan") {
    mm::PioPortGuard guard;
    auto r = mm::sixPanelWall<mm::PioSeam>();
    r->driver.pixelClockKhz = 20000;
    r->driver.blankBefore = 2;
    r->open();

    const auto& o = mm::platform::hub75PioTestPort().options;
    mm::checkWallOptions(o, 64, 128, 2, 3, 32, 4);
    CHECK(o.pixelClockHz == 20000000);
    CHECK(o.blankBefore == 2);
    CHECK(o.clockFallingEdge);
    CHECK(std::string(r->driver.status()) == "256x192, 4-bit, PIO");
}

TEST_CASE("Hub75PioOutput reopens the panels on every PIO option but blanking, which applies live, and on nothing else") {
    mm::PioPortGuard guard;
    auto r = Rig::raster(16, 32);
    r->open();   // a running panel applies blanking live
    for (const char* n : {"lanes", "scan", "bitDepth", "clockEdge", "pixelClock", "peripheral"}) {
        CAPTURE(n);
        CHECK(r->driver.affectsPrepare(n));
    }
    for (const char* n : {"rows", "cols", "panelsPerLane", "curve", "localBrightness", "shown", "blankBefore", "blankAfter"}) {
        CAPTURE(n);
        CHECK_FALSE(r->driver.affectsPrepare(n));
    }
}

TEST_CASE("Hub75PioOutput names why the panels would not open, and stays inert") {
    mm::PioPortGuard guard;
    auto r = Rig::raster(16, 32);
    mm::platform::setTestHub75PioOpenFails(true);   // a fit geometry on a PIO that will not open: the seam's reason is the status
    r->driver.prepare();
    CHECK(r->driver.severity() == mm::MoonModule::Severity::Error);
    CHECK(std::string(r->driver.status()) == "the test seam refuses the open");
    r->driver.tick();   // must not crash, and has no frame to hand over
    CHECK(mm::platform::hub75PioWidth() == 0);
}

TEST_CASE("Hub75PioOutput keeps the gray warning through transient submit failures") {
    mm::PioPortGuard guard;
    auto r = Rig::raster(32, 32);
    r->driver.bitDepth = 5;
    r->driver.blankBefore = r->driver.blankAfter = 15;
    r->open();
    CHECK(r->driver.severity() == mm::MoonModule::Severity::Warning);
    CHECK(std::string(r->driver.status()).find("merges gray") != std::string::npos);
    CHECK(mm::textOf(r->driver, "duty") == "1%");   // the encoded waveform: 2 lit clocks of 160, 1.25%
    CHECK(r->driver.outputForTest()->budgetPulse(255) == r->driver.outputForTest()->budgetPeriod());   // the budget reserves a full row
    mm::PioSeam::setStalled(true);
    r->driver.tick1s();
    CHECK(std::string(r->driver.status()).find("stalled") != std::string::npos);
    mm::PioSeam::setStalled(false);
    r->driver.tick1s();
    CHECK(std::string(r->driver.status()).find("merges gray") != std::string::npos);
    r->driver.blankAfter = 8;
    r->driver.prepare();
    CHECK(r->driver.severity() == mm::MoonModule::Severity::Status);
    r->output.values.level = 1;
    r->driver.rampBrightness();
    r->driver.tick();
    r->driver.tick1s();
    CHECK(r->driver.severity() == mm::MoonModule::Severity::Status);
}

TEST_CASE("Hub75PioOutput reserves full row duty for stalls on a three-panel chain") {
    mm::PioPortGuard guard;
    auto r = std::make_unique<Rig>(3, 1, 64, 64, 0, false);
    auto& d = r->driver;
    d.bitDepth = 6;
    d.blankBefore = 8;
    d.blankAfter = 2;
    d.setMaxCurrentForTest(2000);
    r->open();
    REQUIRE(d.outputForTest()->lights() == 12288);
    CHECK(d.outputForTest()->budgetPulse(255) == d.outputForTest()->budgetPeriod());   // a full row, at 1/32 scan
    CHECK(mm::textOf(d, "duty") == "31%");
    CHECK_FALSE(d.affectsPrepare("duty"));
    CHECK(d.brightnessCeiling() == 55);
    CHECK(d.currentLimit() == doctest::Approx(77.0 / 357));
    d.blankBefore = d.blankAfter = 0;
    d.prepare();
    CHECK(mm::textOf(d, "duty") == "33%");
    d.release();
    CHECK(mm::textOf(d, "duty").empty());
}

TEST_CASE("Hub75PioOutput applies blanking on the next frame with no reopen, and its duty readout and warning follow") {
    mm::PioPortGuard guard;
    auto r = Rig::raster(16, 32);
    r->open();
    auto& d = r->driver;
    const auto opens = mm::platform::hub75PioTestPort().opens;
    const std::string plain = mm::textOf(d, "duty");

    d.blankBefore = 8;
    d.blankAfter = 2;
    d.onControlChanged("blankBefore");
    CHECK(mm::textOf(d, "duty") != plain);   // the encoded waveform loses the dark clocks at once
    CHECK(mm::platform::hub75PioTestPort().blankBefore == 0);   // the seam takes the pair with the next frame
    d.tick();
    CHECK(mm::platform::hub75PioTestPort().blankBefore == 8);
    CHECK(mm::platform::hub75PioTestPort().blankAfter == 2);
    CHECK(mm::platform::hub75PioTestPort().opens == opens);

    d.blankBefore = d.blankAfter = 16;
    d.onControlChanged("blankAfter");
    CHECK(d.severity() == mm::MoonModule::Severity::Warning);
    CHECK(std::string(d.status()).find("No lit clocks left") != std::string::npos);
    d.blankBefore = d.blankAfter = 0;
    d.onControlChanged("blankBefore");
    CHECK(d.severity() == mm::MoonModule::Severity::Status);
    CHECK(mm::textOf(d, "duty") == plain);
}
