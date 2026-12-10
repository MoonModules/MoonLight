/// @module ParlioPeripheral
/// @also ParallelLedDriver, Drivers, Correction

/// The host half of the Parlio backend: lane slicing, the frame-byte arithmetic and the parse-error shape; 1 to 8 lanes all valid, since Parlio takes the data GPIOs directly.

#include "doctest.h"
#include "host_bus.h"
#include "driver_rig.h"
#include "light/drivers/Correction.h"
#include "correction_presets.h"
#include "light/drivers/ParlioPeripheral.h"
#include "light/layers/Buffer.h"
#include "unit/core/conditional_controls.h"  // shared conditional-control helpers

#include <cstring>

namespace {

void wire(mm::ParallelLedDriver& d, mm::ParlioPeripheral& peripheral, mm::Buffer& src, mm::Correction& corr,
          mm::nrOfLightsType lights) {
    mm::wireParallel(d, peripheral, src, corr, lights, "20,21,22,23,24,25,26,27");
}

} // namespace

// Three lanes (Parlio accepts any 1..8 count) slice the buffer consecutively; the frame is sized by the LONGEST lane.
TEST_CASE("ParlioPeripheral slices lanes and sizes the frame by the longest") {
    mm::ParlioPeripheral peripheral;
    mm::ParallelLedDriver d;
    mm::Buffer src;
    mm::Correction corr;
    std::strcpy(d.pins, "36,37,38");
    std::strcpy(d.ledsPerPin, "50,20,20");
    wire(d, peripheral, src, corr, 90);

    REQUIRE(d.laneCount() == 3);
    CHECK(d.laneLightCount(0) == 50);
    CHECK(d.laneLightCount(1) == 20);
    CHECK(d.laneLightCount(2) == 20);
    CHECK(d.laneStart(0) == 0);
    CHECK(d.laneStart(1) == 50);
    CHECK(d.laneStart(2) == 70);
    CHECK(d.maxLaneLights() == 50);
    CHECK(d.frameBytes() == mm::expectParallelFrame(50, 3));
}

// Empty ledsPerPin (the default) splits evenly over the 8 lanes, shared PinList semantics, same as the RMT/LCD drivers.
TEST_CASE("ParlioPeripheral even split over 8 lanes") {
    mm::ParlioPeripheral peripheral;
    mm::ParallelLedDriver d;
    mm::Buffer src;
    mm::Correction corr;
    wire(d, peripheral, src, corr, 256);         // ledsPerPin empty (default) = even split

    REQUIRE(d.laneCount() == 8);
    CHECK(d.laneLightCount(0) == 32);
    CHECK(d.laneLightCount(7) == 32);
    CHECK(d.maxLaneLights() == 32);
    CHECK(d.frameBytes() == mm::expectParallelFrame(32, 3));
}

// The Parlio-vs-LCD difference: 1..8 pins are ALL valid (no exactly-8 rule).
TEST_CASE("ParlioPeripheral accepts any lane count from 1 to 8") {
    mm::Correction corr;
    mm::rebuildFromPreset(corr, 255, mm::PresetOrder::GRB);
    for (const char* pinList : {"36", "36,37", "36,37,38,39,40", "36,37,38,39,40,41,42,43"}) {
        mm::ParlioPeripheral peripheral;
        mm::ParallelLedDriver d;
        mm::Buffer src;
        std::strcpy(d.pins, pinList);
        wire(d, peripheral, src, corr, 64);
        // count the commas+1 to know the expected lane count
        uint8_t expected = 1;
        for (const char* p = pinList; *p; p++) if (*p == ',') expected++;
        CHECK(d.laneCount() == expected);
        // Success now carries a neutral info readout ("driving N of M lights"), not a null status, assert it's info (not an error) and names the consumption.
        CHECK(d.severity() != mm::MoonModule::Severity::Error);
        CHECK(d.status() != nullptr);
        CHECK(std::strstr(d.status(), "driving") != nullptr);
    }
}

// 9..16 pins are accepted (Parlio drives 1..16, the 16-bit bus); more than 16 is rejected.
TEST_CASE("ParlioPeripheral accepts 9..16 pins, rejects more than 16") {
    mm::ParlioPeripheral peripheral;
    mm::ParallelLedDriver d;
    mm::Buffer src;
    mm::Correction corr;
    {   // 12 pins → 12 lanes, valid (the 16-bit bus)
        std::strcpy(d.pins, "1,2,3,4,5,6,7,8,9,10,11,12");
        wire(d, peripheral, src, corr, 64);
        CHECK(d.laneCount() == 12);
        CHECK(d.severity() != mm::MoonModule::Severity::Error);   // valid → info, not error
    }
    {   // 17 pins → rejected (over the 16-lane cap)
        mm::ParlioPeripheral peripheral2;
        mm::ParallelLedDriver d2;
        std::strcpy(d2.pins, "1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17");
        wire(d2, peripheral2, src, corr, 64);
        CHECK(d2.laneCount() == 0);
        CHECK(d2.status() != nullptr);
    }
}

// A 16-lane (>8) config uses the 16-bit bus, so each slot is 2 bytes: the frame is DOUBLE the byte size of the same per-lane lights at ≤8 lanes. Pins the slotBytes threading through frameBytesFor (including the doubled latch pad).
TEST_CASE("ParlioPeripheral 16-lane frame doubles the byte size (16-bit bus)") {
    mm::Buffer src;
    mm::Correction corr;
    {   // 8 lanes × 50 lights → 8-bit bus (slotBytes = 1)
        mm::ParlioPeripheral peripheral;
        mm::ParallelLedDriver d;
        std::strcpy(d.pins, "1,2,3,4,5,6,7,8");
        std::strcpy(d.ledsPerPin, "50,50,50,50,50,50,50,50");
        wire(d, peripheral, src, corr, 400);
        REQUIRE(d.laneCount() == 8);
        CHECK(d.maxLaneLights() == 50);
        CHECK(d.frameBytes() == mm::expectParallelFrame(50, 3, 1));
    }
    {   // 16 lanes × 50 lights → 16-bit bus (slotBytes = 2), same per-lane lights, DOUBLE bytes
        mm::ParlioPeripheral peripheral;
        mm::ParallelLedDriver d;
        std::strcpy(d.pins, "1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16");
        std::strcpy(d.ledsPerPin, "50,50,50,50,50,50,50,50,50,50,50,50,50,50,50,50");
        wire(d, peripheral, src, corr, 800);
        REQUIRE(d.laneCount() == 16);
        CHECK(d.maxLaneLights() == 50);
        CHECK(d.frameBytes() == mm::expectParallelFrame(50, 3, 2));   // 16-bit slots → 2 bytes/slot
        // Sanity: the 16-bit frame is ~double the 8-bit one (modulo the 64-byte rounding).
        CHECK(d.frameBytes() > mm::expectParallelFrame(50, 3, 1));
    }
}

// An RGB→RGBW preset toggle grows the frame (32 vs 24 slot bytes per light).
TEST_CASE("ParlioPeripheral frame grows on RGBW preset") {
    mm::ParlioPeripheral peripheral;
    mm::ParallelLedDriver d;
    mm::Buffer src;
    mm::Correction corr;
    std::strcpy(d.ledsPerPin, "50,50");
    wire(d, peripheral, src, corr, 100);
    CHECK(d.frameBytes() == mm::expectParallelFrame(50, 3));

    // The driver owns its Correction, so mutate that copy (not the external one).
    mm::rebuildFromPreset(d.correctionForTest(), 255, mm::PresetOrder::GRBW);
    d.onCorrectionChanged();
    CHECK(d.frameBytes() == mm::expectParallelFrame(50, 4));
}

// One Parlio transfer carries at most 65535 bytes a lane, so the most lights a lane takes is (65535 - 864) / (channels x 24): 897 RGB, 673 RGBW.
TEST_CASE("ParlioPeripheral frame at the Parlio single-transfer ceiling (byte limit, channel-relative)") {
    constexpr size_t kParlioMaxTransferBytes = 0x7FFFF / 8;   // 65535, matches platform_esp32_parlio.cpp
    mm::ParlioPeripheral peripheral;
    mm::ParallelLedDriver d;
    mm::Buffer src;
    mm::Correction corr;
    // 896 RGB lights/lane, the HW-tested config, FITS one transfer.
    std::strcpy(d.pins, "20,21,22,23,24,25,26,27");
    std::strcpy(d.ledsPerPin, "896,896,896,896,896,896,896,896");
    wire(d, peripheral, src, corr, 896 * 8);
    CHECK(d.maxLaneLights() == 896);
    CHECK(d.frameBytes() == mm::expectParallelFrame(896, 3));
    CHECK(d.frameBytes() <= kParlioMaxTransferBytes);          // fits one Parlio transfer
    // The exact RGB (3ch) boundary: 897 fits, 898 overflows.
    CHECK(mm::expectParallelFrame(897, 3) <= kParlioMaxTransferBytes);
    CHECK(mm::expectParallelFrame(898, 3) > kParlioMaxTransferBytes);
    // RGBW (4ch) fits FEWER lights per one-shot transfer, the ceiling is bytes, not lights: ~673.
    CHECK(mm::expectParallelFrame(673, 4) <= kParlioMaxTransferBytes);
    CHECK(mm::expectParallelFrame(674, 4) > kParlioMaxTransferBytes);
}

// A bad pin list idles the driver with the parse literal in the status; fixing it recovers.
TEST_CASE("ParlioPeripheral bad pins → status error → recovery") {
    mm::ParlioPeripheral peripheral;
    mm::ParallelLedDriver d;
    mm::Buffer src;
    mm::Correction corr;
    std::strcpy(d.pins, "36,nope");
    wire(d, peripheral, src, corr, 64);

    CHECK(d.laneCount() == 0);
    CHECK(d.frameBytes() == 0);
    CHECK(d.status() != nullptr);

    std::strcpy(d.pins, "36,37");
    d.applyState();
    CHECK(d.laneCount() == 2);
    // Recovered: the parse error is cleared, replaced by the neutral consumption info.
    CHECK(d.severity() != mm::MoonModule::Severity::Error);
    CHECK(std::strstr(d.status() ? d.status() : "", "driving") != nullptr);
}

// The pins default empty, since the strand is user-soldered, so a fresh driver idles and claims no GPIO.
TEST_CASE("ParlioPeripheral with the empty default pins idles cleanly") {
    mm::ParlioPeripheral peripheral;
    mm::ParallelLedDriver d;
    mm::Buffer src;
    mm::Correction corr;
    mm::test::wireParallel(d, &peripheral, src, corr);
    REQUIRE(d.pins[0] == '\0');           // the empty default, not a bench guess
    d.applyState();

    CHECK(d.laneCount() == 0);            // no lanes claimed
    CHECK(d.frameBytes() == 0);
    CHECK(d.status() != nullptr);         // "set pins" surfaced, not silent
    d.tick();                             // must be a no-op, not a crash
}

// A 0×0×0 grid is a clean idle: zero counts, zero frame, no crash.
TEST_CASE("ParlioPeripheral tolerates a zero-light buffer") {
    mm::ParlioPeripheral peripheral;
    mm::ParallelLedDriver d;
    mm::Buffer src;
    mm::Correction corr;
    wire(d, peripheral, src, corr, 0);

    CHECK(d.laneCount() == 8);       // the default 8 pins parse fine
    CHECK(d.maxLaneLights() == 0);
    CHECK(d.frameBytes() == 0);
    d.tick();                        // must be a no-op, not a crash
    CHECK(true);
}

// tick() is crash-safe across single-pin / multi-pin / pre-init configs (the transmit path is gated out on the host; this pins the reachable contract).
TEST_CASE("ParlioPeripheral tick is crash-safe for every pin configuration") {
    mm::Correction corr;
    mm::rebuildFromPreset(corr, 255, mm::PresetOrder::GRB);

    SUBCASE("single pin, populated grid") {
        mm::ParlioPeripheral peripheral;
        mm::ParallelLedDriver d; mm::Buffer src;
        std::strcpy(d.pins, "36");
        wire(d, peripheral, src, corr, 64);
        d.tick();
    }
    SUBCASE("multi-pin even split") {
        mm::ParlioPeripheral peripheral;
        mm::ParallelLedDriver d; mm::Buffer src;
        std::strcpy(d.pins, "36,37,38");
        wire(d, peripheral, src, corr, 90);
        REQUIRE(d.laneCount() == 3);
        d.tick();
    }
    SUBCASE("tick before any buffer is wired") {
        mm::ParlioPeripheral peripheral;
        mm::ParallelLedDriver d;
        d.setPeripheralForTest(&peripheral);
        d.defineControls();
        d.tick();
    }
    CHECK(true);
}

// setup/release cycles leave no residue (status clean, ASAN-checked heap).
TEST_CASE("ParlioPeripheral setup/release is repeatable") {
    mm::checkSetupReleaseRepeatable<mm::ParlioPeripheral>("20,21,22,23,24,25,26,27", 8);
}

// loopbackRxPin is bound always, visible only while loopbackTest is on.
TEST_CASE("ParlioPeripheral loopbackRxPin tracks the loopbackTest toggle") {
    mm::ParlioPeripheral peripheral;
    mm::ParallelLedDriver d;
    d.setPeripheralForTest(&peripheral);
    d.defineControls();
    bool found = false;
    for (uint8_t i = 0; i < d.controls().count(); i++) {
        if (std::strcmp(d.controls()[i].name, "loopbackRxPin") == 0) {
            found = true;
            CHECK(d.controls()[i].hidden == true);   // test mode off by default
        }
    }
    CHECK(found);
}

// loopbackTxPin stays bound and shows only while the loopback test is on, the contract loopbackRxPin follows.
TEST_CASE("ParlioPeripheral loopbackTxPin tracks the loopbackTest toggle") {
    mm::checkLoopbackTxPinTracksTest<mm::ParlioPeripheral>();
}

// The host bus is real memory, so the encode path runs off-device; the contract is shared by all three peripherals.
TEST_CASE("ParlioPeripheral allocates a real host bus the driver can encode into") {
    mm::checkHostBusAllocates<mm::ParlioPeripheral>();
}

TEST_CASE("ParlioPeripheral gives the host bus two distinct buffers when asked") {
    mm::checkHostBusDoubleBuffer<mm::ParlioPeripheral>();
}

TEST_CASE("ParlioPeripheral counts the DMA buffers in its memory readout") {
    mm::checkHostBusCountedInHeapReadout<mm::ParlioPeripheral>();
}
