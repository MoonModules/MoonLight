#pragma once

/// An RMT driver wired as the card wires it, for the tests that run it beside other drivers.

#include "doctest.h"
#include "driver_rig.h"
#include "light/drivers/RmtLedDriver.h"

#include <cstring>   // std::strcpy
#include <string>

namespace mm::test {

/// An RMT driver on its own source, its pins and lights set as the card sets them.
struct RmtRig {
    RmtLedDriver d;   ///< the driver under test
    Buffer src;       ///< its source, 256 RGB lights
    /// Set `pins` and `ledsPerPin`, wire the source and a GRB correction, and lift the current limit.
    RmtRig(const char* pins, const char* ledsPerPin) {
        std::strcpy(d.pins, pins);
        std::strcpy(d.ledsPerPin, ledsPerPin);
        REQUIRE(src.allocate(256, 3));
        d.defineControls();
        d.setSourceBuffer(&src);
        rebuildFromPreset(d.correctionForTest(), 255, PresetOrder::GRB);
        d.setMaxCurrentForTest(0);   // these tests read the channels, not the current limit
    }
    /// Whether the card reads "driving".
    bool drives() const { return statusOf(d).find("driving") != std::string::npos; }
    /// The card's status, empty when there is none.
    std::string status() const { return statusOf(d); }
};

}  // namespace mm::test
