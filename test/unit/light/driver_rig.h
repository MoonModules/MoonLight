#pragma once

/// Parallel and PWM drivers wired as the card wires them, and the rebuild the scheduler runs over drivers, shared by the tests that run drivers side by side.

#include "doctest.h"
#include "light/drivers/ParallelLedDriver.h"
#include "light/drivers/PwmLightDriver.h"
#include "light/drivers/Correction.h"
#include "correction_presets.h"
#include "light/layers/Buffer.h"

#include <cstring>   // std::strcpy
#include <initializer_list>
#include <memory>
#include <string>

namespace mm::test {

/// DriverBase::kBlockInUse, the refusal a second driver on a held peripheral shows.
constexpr const char* kInUse = "peripheral already in use by another driver: pick a different one";

/// A driver's status, empty when there is none.
inline std::string statusOf(const DriverBase& d) { return d.status() ? d.status() : ""; }

/// The rebuild the scheduler runs: every module prepared, then every module told the tree is ready.
inline void rebuild(MoonModule& parent) {
    parent.applyState();
    for (uint8_t i = 0; i < parent.childCount(); i++) parent.child(i)->onTreePrepared();
}

/// Add `drivers` to `parent` in order and rebuild, as a card adds them.
inline void rebuildWith(MoonModule& parent, std::initializer_list<MoonModule*> drivers) {
    for (MoonModule* d : drivers) parent.addChild(d);
    rebuild(parent);
}

/// Wires a parallel driver to `peripheral`, with a 64-light source and a GRB correction; the pins stay as they are.
inline void wireParallel(ParallelLedDriver& d, LedPeripheral* peripheral, Buffer& src, Correction& corr) {
    d.setPeripheralForTest(peripheral);
    REQUIRE(src.allocate(64, 3));
    rebuildFromPreset(corr, 255, PresetOrder::GRB);
    d.defineControls();
    d.setSourceBuffer(&src);
    d.correctionForTest() = corr;
}

/// A parallel driver on its own backend, which the rig owns, on `pins`, with the current limit lifted.
struct ParRig {
    std::unique_ptr<LedPeripheral> peripheral;   ///< the backend, owned here
    ParallelLedDriver d;                         ///< the driver under test
    Buffer src;                                  ///< its source, 64 RGB lights
    Correction corr;                             ///< its GRB correction
    /// Wire the driver to `p` on `pins`.
    ParRig(std::unique_ptr<LedPeripheral> p, const char* pins) : peripheral(std::move(p)) {
        wireParallel(d, peripheral.get(), src, corr);
        std::strcpy(d.pins, pins);
        d.setMaxCurrentForTest(0);
    }
    /// Release the bus, so the next case finds it free.
    ~ParRig() { d.release(); }
    /// Running: a live bus holding its block, with no refusal on the card.
    bool runs() const { return d.hwBlock() != LedHwBlock::None && d.severity() != MoonModule::Severity::Error; }
    /// Whether the card shows the in-use refusal.
    bool refused() const { return statusOf(d) == kInUse; }
};

/// A PWM light driver of RGB lights on `pins`.
struct PwmRig {
    PwmLightDriver d;   ///< the driver under test
    Buffer src;         ///< its source
    /// Wire `lights` RGB lights onto `pins`.
    PwmRig(const char* pins, nrOfLightsType lights) {
        static const ChannelRole kRGB[] = {ChannelRole::Red, ChannelRole::Green, ChannelRole::Blue};
        REQUIRE(src.allocate(lights, 3));
        std::strcpy(d.pins, pins);
        d.defineControls();
        d.setSourceBuffer(&src);
        d.correctionForTest().rebuild(255, kRGB, 3);
        d.rebuildCorrection(255);
    }
    /// Release the PWM channels, so the next case finds them free.
    ~PwmRig() { d.release(); }
    /// Whether it drives lights with no error on the card.
    bool drives() const { return d.lightsForTest() > 0 && d.severity() != MoonModule::Severity::Error; }
};

}  // namespace mm::test
