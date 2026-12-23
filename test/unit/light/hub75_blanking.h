#pragma once

#include <cstdint>

#include "light/drivers/Hub75Driver.h"

namespace mm {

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
