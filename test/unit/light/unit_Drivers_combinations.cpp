/// @module Drivers
/// @also ParallelLedDriver, PwmLightDriver, DsiDriver, HdmiDriver, SpiPeripheral

/// Which output drivers run together on one board: any mix on different pins, a peripheral the chip has one of serving one driver, and the second asking for it idling with a status until the first lets go.

#include "doctest.h"
#include "driver_rig.h"
#include "light/drivers/ParallelLedDriver.h"
#include "light/drivers/ParlioPeripheral.h"
#include "light/drivers/GpioDmaPeripheral.h"
#include "light/drivers/SpiPeripheral.h"
#include "light/drivers/DsiDriver.h"
#include "light/drivers/HdmiDriver.h"
#include "light/drivers/Correction.h"
#include "correction_presets.h"
#include "light/layers/Buffer.h"
#include "platform/platform_video.h"    // dsiTestClear, dsiBusRelease, kHdmiOwner, hdmiTestClear
#include "platform/platform_leds.h"
#include "wall_fixture.h"

#include <cstring>
#include <memory>
#include <string>
#include <type_traits>

namespace {

using mm::MoonModule;

using mm::test::kInUse;
using mm::test::rebuild;
using mm::test::rebuildWith;
using mm::test::statusOf;

using Par = mm::test::ParRig;

std::unique_ptr<mm::LedPeripheral> parlio() { return std::make_unique<mm::ParlioPeripheral>(); }
std::unique_ptr<mm::LedPeripheral> gpioDma() { return std::make_unique<mm::GpioDmaPeripheral>(); }
std::unique_ptr<mm::LedPeripheral> spi() { return std::make_unique<mm::SpiPeripheral>(); }

using Pwm = mm::test::PwmRig;

}  // namespace

TEST_CASE("two PWM light drivers on different pins both drive") {
    MoonModule parent;
    Pwm a("10,11,12", 1), b("13,14,15", 1);
    rebuildWith(parent, {&a.d, &b.d});
    CHECK_MESSAGE(a.drives(), statusOf(a.d));
    CHECK_MESSAGE(b.drives(), statusOf(b.d));
}

TEST_CASE("PWM pins past the chip's channels: the driver that finds none shows its error, the other drives") {
    MoonModule parent;
    Pwm a("1,2,3,4,5,6,7,8,9", 3), b("21,22,23,24,25,26,27,28,29", 3);   // 18 pins on 16 channels
    rebuildWith(parent, {&a.d, &b.d});
    CHECK_MESSAGE(a.drives(), statusOf(a.d));
    CHECK_FALSE(b.drives());
    CHECK(b.d.severity() == MoonModule::Severity::Error);
    CHECK_FALSE(statusOf(b.d).empty());
}

TEST_CASE("a second parallel driver on a peripheral the first holds shows the in-use status, and starts once the first is off") {
    MoonModule parent;
    Par first(parlio(), "1,2"), second(parlio(), "3,4");
    rebuildWith(parent, {&first.d, &second.d});
    CHECK_MESSAGE(first.runs(), statusOf(first.d));
    CHECK_MESSAGE(second.refused(), statusOf(second.d));
    CHECK(second.d.severity() == MoonModule::Severity::Error);
    first.d.setEnabled(false);
    rebuild(parent);
    CHECK_MESSAGE(second.runs(), statusOf(second.d));
}

TEST_CASE("a parallel driver turned on in the rebuild that turns off the holder later in the list starts in that rebuild") {
    MoonModule parent;
    Par late(parlio(), "1,2"), holder(parlio(), "3,4");
    parent.addChild(&late.d);
    parent.addChild(&holder.d);
    late.d.setEnabled(false);
    rebuild(parent);
    REQUIRE(holder.runs());
    late.d.setEnabled(true);
    holder.d.setEnabled(false);
    rebuild(parent);   // the late driver asks first, while the holder still holds the block
    CHECK_MESSAGE(late.runs(), statusOf(late.d));
    CHECK(holder.d.hwBlock() == mm::LedHwBlock::None);
}

TEST_CASE("two parallel drivers on different peripherals both drive") {
    MoonModule parent;
    Par a(parlio(), "1,2"), b(gpioDma(), "3,4");
    rebuildWith(parent, {&a.d, &b.d});
    CHECK_MESSAGE(a.runs(), statusOf(a.d));
    CHECK_MESSAGE(b.runs(), statusOf(b.d));
    CHECK(a.d.hwBlock() != b.d.hwBlock());
}

TEST_CASE("two parallel drivers on SPI both drive, each on its own host") {
    MoonModule parent;
    Par a(spi(), "1,2"), b(spi(), "3,4");
    rebuildWith(parent, {&a.d, &b.d});
    CHECK_MESSAGE(a.d.severity() != MoonModule::Severity::Error, statusOf(a.d));
    CHECK_MESSAGE(b.d.severity() != MoonModule::Severity::Error, statusOf(b.d));
    CHECK_FALSE(a.refused());
    CHECK_FALSE(b.refused());
    CHECK(a.d.laneCount() == 2);
    CHECK(b.d.laneCount() == 2);
    CHECK(a.d.dmaBytes() > 0);   // each bus is up
    CHECK(b.d.dmaBytes() > 0);
}

namespace {

struct VideoSeam {
    VideoSeam() { reset(); }
    ~VideoSeam() { reset(); }
    static void reset() {
        mm::platform::dsiTestClear();
        mm::platform::dsiBusRelease(mm::platform::kHdmiOwner);
        mm::platform::hdmiTestClear();
    }
};

// A video driver on its own wall, added to `parent` before it is wired so the first to prepare keeps the PHY.
template <class Driver>
struct Video {
    mm::Buffer source;
    mm::Wall wall{4, 2};
    Driver driver;
    explicit Video(MoonModule& parent) {
        parent.addChild(&driver);
        if constexpr (std::is_same_v<Driver, mm::DsiDriver>) { driver.resetPin = 27; driver.backlightPin = 23; }   // the panel opens only with both pins set
        else driver.mode = 2;
        mm::wire(driver, source, wall, 8);
    }
    bool open() const { return driver.hwBlock() == mm::LedHwBlock::Dsi; }
    bool refused() const { return statusOf(driver) == kInUse; }
};

// The first driver let go and the second prepared, as its one-second tick asks the scheduler to do after kRetrySeconds.
template <class A, class B>
void checkSecondOpensAfterFirstLetsGo() {
    VideoSeam seam;
    MoonModule parent;
    Video<A> first(parent);
    Video<B> second(parent);
    CHECK_MESSAGE(first.open(), statusOf(first.driver));
    CHECK_MESSAGE(second.refused(), statusOf(second.driver));
    first.driver.setEnabled(false);
    first.driver.release();
    second.driver.prepare();
    CHECK_MESSAGE(second.open(), statusOf(second.driver));
}

}  // namespace

TEST_CASE("DSI panel after DSI panel: the second shows the in-use status, and opens once the first is off") {
    checkSecondOpensAfterFirstLetsGo<mm::DsiDriver, mm::DsiDriver>();
}

TEST_CASE("HDMI output after HDMI output: the second shows the in-use status, and opens once the first is off") {
    checkSecondOpensAfterFirstLetsGo<mm::HdmiDriver, mm::HdmiDriver>();
}

TEST_CASE("an HDMI output after a DSI panel: the second shows the in-use status, and opens once the panel is off") {
    checkSecondOpensAfterFirstLetsGo<mm::DsiDriver, mm::HdmiDriver>();
}

TEST_CASE("a DSI panel after an HDMI output: the second shows the in-use status, and opens once the output is off") {
    checkSecondOpensAfterFirstLetsGo<mm::HdmiDriver, mm::DsiDriver>();
}

TEST_CASE("a DSI panel turned on in the rebuild that turns off the panel after it opens in that rebuild") {
    VideoSeam seam;
    MoonModule parent;
    Video<mm::DsiDriver> late(parent);
    late.driver.setEnabled(false);
    late.driver.release();
    Video<mm::DsiDriver> holder(parent);
    REQUIRE(holder.open());
    late.driver.setEnabled(true);
    holder.driver.setEnabled(false);
    rebuild(parent);   // the late panel asks first, while the holder still has the PHY
    CHECK_MESSAGE(late.open(), statusOf(late.driver));
}

TEST_CASE("an SPI driver turned on in the rebuild that turns off the SPI driver after it starts in that rebuild, while another user holds the other host") {
    struct HostGuard { ~HostGuard() { mm::platform::setTestSpiHostsHeld(0); } } guard;
    mm::platform::setTestSpiHostsHeld(1);   // an SD card on one of the two hosts
    MoonModule parent;
    Par late(spi(), "1,2"), holder(spi(), "3,4");
    parent.addChild(&late.d);
    parent.addChild(&holder.d);
    late.d.setEnabled(false);
    rebuild(parent);
    REQUIRE(holder.d.dmaBytes() > 0);
    late.d.setEnabled(true);
    holder.d.setEnabled(false);
    rebuild(parent);   // the late driver asks first, while the holder still has the last host
    CHECK_MESSAGE(late.d.dmaBytes() > 0, statusOf(late.d));
    CHECK(late.d.severity() != MoonModule::Severity::Error);
}

TEST_CASE("the parallel loopback self-test refuses while a sibling holds its peripheral, and the sibling keeps running") {
    MoonModule parent;
    Par first(parlio(), "1,2"), second(parlio(), "3,4");
    rebuildWith(parent, {&first.d, &second.d});
    REQUIRE(first.runs());
    second.d.loopbackTest = true;
    second.d.onControlChanged("loopbackTest");
    CHECK(statusOf(second.d) == "loopback: the peripheral is in use by another driver");
    CHECK(second.d.severity() == MoonModule::Severity::Warning);
    CHECK_MESSAGE(first.runs(), statusOf(first.d));
    first.d.tick();   // the holder still transmits its frame
    CHECK(first.d.severity() != MoonModule::Severity::Error);
}
