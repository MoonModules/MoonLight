/// @module RmtLedDriver
/// @also Drivers, ParallelLedDriver, PwmLightDriver

/// RMT drivers side by side and beside other drivers: the chip's transmit memory splits over every strand on the device, so any mix of RMT drivers on different pins drives, up to the channels the chip has, and a parallel or PWM driver beside them drives too.

#include "doctest.h"
#include "unit_RmtLedDriver_rig.h"
#include "light/drivers/ParlioPeripheral.h"

#include <cstring>   // std::strcpy
#include <memory>

namespace {

using Rmt = mm::test::RmtRig;
using mm::test::rebuild;
using mm::test::rebuildWith;
using mm::test::statusOf;

}  // namespace

TEST_CASE("two RMT drivers of one strand each both drive, each on half the transmit memory") {
    mm::MoonModule parent;
    Rmt a("16", "64"), b("17", "64");
    rebuildWith(parent, {&a.d, &b.d});
    CHECK_MESSAGE(a.drives(), a.status());
    CHECK_MESSAGE(b.drives(), b.status());
}

TEST_CASE("an RMT driver turned on before a running one in the list: the rebuild splits the memory again and both drive") {
    mm::MoonModule parent;
    Rmt late("17", "64"), running("16", "64");
    parent.addChild(&late.d);
    parent.addChild(&running.d);
    late.d.setEnabled(false);
    rebuild(parent);                 // the running driver alone, on every block
    REQUIRE(running.drives());
    late.d.setEnabled(true);
    rebuild(parent);                 // the late one claims first, while the running one still holds every block
    CHECK_MESSAGE(late.drives(), late.status());
    CHECK_MESSAGE(running.drives(), running.status());
}

TEST_CASE("an RMT driver beside one that drops strands takes its even share again in the same rebuild") {
    mm::MoonModule parent;
    Rmt one("16", "64"), three("17,18,19", "32");
    rebuildWith(parent, {&one.d, &three.d});
    REQUIRE(one.d.blocksForTest(0) == 1);
    std::strcpy(three.d.pins, "17");
    rebuild(parent);   // the first claims while the other still counts three strands
    CHECK(one.d.blocksForTest(0) == 2);
    CHECK(three.d.blocksForTest(0) == 2);
    CHECK_MESSAGE(one.drives(), one.status());
    CHECK_MESSAGE(three.drives(), three.status());
}

TEST_CASE("the RMT driver left on takes the whole transmit memory when the one beside it turns off") {
    mm::MoonModule parent;
    Rmt a("16", "64"), b("17", "64");
    rebuildWith(parent, {&a.d, &b.d});
    REQUIRE(a.d.blocksForTest(0) == 2);
    b.d.setEnabled(false);
    rebuild(parent);   // the first claims while the other still holds its two blocks
    CHECK(a.d.blocksForTest(0) == 4);
    CHECK_MESSAGE(a.drives(), a.status());
}

TEST_CASE("an RMT driver that found no channel waits for the next rebuild that prepares an RMT driver, rather than retrying on every sweep") {
    mm::MoonModule parent;
    Rmt a("16", "64");
    struct Other {   // another RMT user, holding every block until released, on every exit
        mm::platform::RmtWs2812Handle h;
        ~Other() { mm::platform::rmtWs2812Deinit(h); }
    } other;
    REQUIRE(mm::platform::rmtWs2812Init(other.h, 4, mm::RmtLedDriver::kResolutionHz, false, mm::platform::rmtTxBlocks));
    rebuildWith(parent, {&a.d});
    REQUIRE(a.status() == "RMT init failed on pin 16");
    mm::platform::rmtWs2812Deinit(other.h);
    a.d.onTreePrepared();   // a sweep elsewhere in the tree
    CHECK(a.status() == "RMT init failed on pin 16");
    rebuild(parent);
    CHECK_MESSAGE(a.drives(), a.status());
}

TEST_CASE("a three-strand and a one-strand RMT driver share the four blocks and both drive") {
    mm::MoonModule parent;
    Rmt three("16,17,18", "32"), one("19", "64");
    rebuildWith(parent, {&three.d, &one.d});
    CHECK_MESSAGE(three.drives(), three.status());
    CHECK_MESSAGE(one.drives(), one.status());
}

TEST_CASE("RMT strands past the chip's channels: the driver that finds none names its pin, the others drive") {
    mm::MoonModule parent;
    Rmt four("16,17,18,19", "32"), fifth("21", "64");
    rebuildWith(parent, {&four.d, &fifth.d});
    CHECK_MESSAGE(four.drives(), four.status());
    CHECK(fifth.status() == "RMT init failed on pin 21");
    CHECK(fifth.d.severity() == mm::MoonModule::Severity::Error);
}

TEST_CASE("turning one RMT driver off leaves the other driving, and turning it back on drives both") {
    mm::MoonModule parent;
    Rmt a("16", "64"), b("17", "64");
    rebuildWith(parent, {&a.d, &b.d});
    b.d.setEnabled(false);
    rebuild(parent);
    CHECK(a.drives());
    b.d.setEnabled(true);
    rebuild(parent);
    CHECK_MESSAGE(a.drives(), a.status());
    CHECK_MESSAGE(b.drives(), b.status());
}

TEST_CASE("a removed RMT driver gives its channels back, so a new one beside the first drives") {
    mm::MoonModule parent;
    Rmt a("16", "64");
    parent.addChild(&a.d);
    {
        Rmt gone("17", "64");
        parent.addChild(&gone.d);
        rebuild(parent);
        parent.removeChild(&gone.d);
    }
    Rmt b("18", "64");
    parent.addChild(&b.d);
    rebuild(parent);
    CHECK_MESSAGE(a.drives(), a.status());
    CHECK_MESSAGE(b.drives(), b.status());
}

TEST_CASE("an RMT driver and a parallel driver on different pins both drive") {
    mm::MoonModule parent;
    Rmt rmt("16", "64");
    mm::test::ParRig par(std::make_unique<mm::ParlioPeripheral>(), "1,2");
    rebuildWith(parent, {&rmt.d, &par.d});
    CHECK_MESSAGE(rmt.drives(), statusOf(rmt.d));
    CHECK_MESSAGE(par.runs(), statusOf(par.d));
}

TEST_CASE("an RMT driver and a PWM light driver both drive") {
    mm::MoonModule parent;
    Rmt rmt("16", "64");
    mm::test::PwmRig pwm("10,11,12", 1);
    rebuildWith(parent, {&rmt.d, &pwm.d});
    CHECK_MESSAGE(rmt.drives(), statusOf(rmt.d));
    CHECK_MESSAGE(pwm.drives(), statusOf(pwm.d));
}
