/// The HUB75 driver as the driver tests wire it, and the live blanking change the blanking tests make on it.

#pragma once

#include <cstdint>

#include "doctest.h"
#include "light/drivers/Hub75Driver.h"
#include "light/layers/Buffer.h"
#include "wall_fixture.h"

namespace mm {

/// A driver wired as in production. The driver and layer together outgrow a test stack frame.
struct WiredDriver {
    Wall wall;            ///< the layer the driver reads its lights from
    Buffer source;        ///< the frame the driver shows
    Hub75Driver driver;   ///< the driver under test

    /// Wire a height x width panel and build its card, as the module owner does.
    explicit WiredDriver(uint16_t height = 32, uint16_t width = 16) : wall(width, height) {
        driver.setMaxCurrentForTest(0);   // these tests read the driver's status, not the current limit's
        REQUIRE(source.allocate(width * height, 3));
        driver.setLayer(&wall.layer);
        driver.setSourceBuffer(&source);
        driver.defineControls();   // the card first, as the module owner builds it, so the backends on offer are known
        driver.applyState();
    }
    /// The owner releases a driver before destroying it, which frees what prepare() allocated.
    ~WiredDriver() { driver.release(); }
};

/// The status a healthy WiredDriver, 16x32 on the LCD_CAM bus, shows.
inline constexpr const char* kHub75HealthyStatus = "16x32, 1/16 scan, 6-bit, 11,160 Hz, 54% duty (LCD_CAM)";

/// A full-white budget as the output prices it, pulse over period.
struct Hub75Budget {
    uint64_t pulse;    ///< lit clocks, or PWM units on GPIO
    uint64_t period;   ///< the units one address period takes
};

/// Change the blanking pair live, as the card does, and return the budget priced before the change.
inline Hub75Budget hub75SetBlanking(Hub75Driver& d, uint8_t before, uint8_t after) {
    const Hub75Output& out = *d.outputForTest();
    const Hub75Budget plain{out.budgetPulse(255), out.budgetPeriod()};
    d.blankBefore = before;
    d.blankAfter = after;
    d.onControlChanged("blankBefore");
    return plain;
}

}  // namespace mm
