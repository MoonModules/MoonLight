/// @module Hub75Driver
/// @also Drivers, ParallelLedDriver

/// A HUB75 driver beside other drivers: on its own peripheral it runs with them, and on the peripheral a parallel driver holds it idles with a status until that driver lets go.

#include "doctest.h"
#include "unit_RmtLedDriver_rig.h"
#include "light/drivers/Hub75Driver.h"
#include "light/drivers/ParlioPeripheral.h"
#include "hub75_port.h"   // PortGuard
#include "wall_fixture.h"

#include <memory>

namespace {

using mm::test::kInUse;
using mm::test::rebuild;
using mm::test::rebuildWith;
using mm::test::statusOf;

std::unique_ptr<mm::LedPeripheral> parlio() { return std::make_unique<mm::ParlioPeripheral>(); }

// A HUB75 driver on a 16 x 32 wall, wired as production wires it.
struct Hub {
    mm::Wall wall{16, 32};
    mm::Buffer source;
    mm::Hub75Driver driver;
    Hub() {
        driver.setMaxCurrentForTest(0);
        REQUIRE(source.allocate(16 * 32, 3));
        driver.setLayer(&wall.layer);
        driver.setSourceBuffer(&source);
        driver.defineControls();
    }
    ~Hub() { driver.release(); }
    bool runs() const { return driver.hwBlock() != mm::LedHwBlock::None && driver.severity() == mm::MoonModule::Severity::Status; }
    bool refused() const { return statusOf(driver) == kInUse; }
};

}  // namespace

TEST_CASE("an RMT driver and a HUB75 driver both run") {
    mm::PortGuard port;
    mm::MoonModule parent;
    mm::test::RmtRig rmt("16", "64");
    Hub hub;
    rebuildWith(parent, {&rmt.d, &hub.driver});
    CHECK_MESSAGE(rmt.drives(), statusOf(rmt.d));
    CHECK_MESSAGE(hub.runs(), statusOf(hub.driver));
}

TEST_CASE("a parallel driver and a HUB75 driver on the same peripheral: the second is refused, then starts once the first is off") {
    mm::PortGuard port(true);   // the host offers LCD_CAM and Parlio
    mm::MoonModule parent;
    mm::test::ParRig par(parlio(), "1,2");
    Hub hub;
    hub.driver.peripheralSel_ = 1;   // Parlio, the block the parallel driver holds
    rebuildWith(parent, {&par.d, &hub.driver});
    CHECK_MESSAGE(par.runs(), statusOf(par.d));
    CHECK_MESSAGE(hub.refused(), statusOf(hub.driver));
    par.d.setEnabled(false);
    rebuild(parent);
    CHECK_MESSAGE(hub.runs(), statusOf(hub.driver));
}

TEST_CASE("a HUB75 driver turned on in the rebuild that turns off the parallel driver after it on its peripheral starts in that rebuild") {
    mm::PortGuard port(true);
    mm::MoonModule parent;
    Hub hub;
    mm::test::ParRig par(parlio(), "1,2");
    hub.driver.peripheralSel_ = 1;   // Parlio, the block the parallel driver holds
    parent.addChild(&hub.driver);
    parent.addChild(&par.d);
    hub.driver.setEnabled(false);
    rebuild(parent);
    REQUIRE(par.runs());
    hub.driver.setEnabled(true);
    par.d.setEnabled(false);
    rebuild(parent);   // the HUB75 driver asks first, while the parallel driver still holds the block
    CHECK_MESSAGE(hub.runs(), statusOf(hub.driver));
}

TEST_CASE("a parallel driver and a HUB75 driver on different peripherals both run") {
    mm::PortGuard port(true);
    mm::MoonModule parent;
    mm::test::ParRig par(parlio(), "1,2");
    Hub hub;   // LCD_CAM, the first on offer
    rebuildWith(parent, {&par.d, &hub.driver});
    CHECK_MESSAGE(par.runs(), statusOf(par.d));
    CHECK_MESSAGE(hub.runs(), statusOf(hub.driver));
    CHECK(par.d.hwBlock() != hub.driver.hwBlock());
}
