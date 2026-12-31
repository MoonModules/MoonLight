#pragma once

#include "core/util/ActiveInstance.h"
#include "light/util/FixtureChannels.h"   // OutputCommon

namespace mm {

/// The Drivers card's record for a test with no Drivers container: the level, the motion hold and the fixture slots a driver or a layer reads while this is in scope.
struct ScopedOutput {
    OutputCommon values;                         ///< what drivers and layers read
    ActiveInstance<OutputCommon> seat{values};   ///< vacated when the scope ends
    /// Seat the record, at `level` and with the fixture slots `fixture`.
    explicit ScopedOutput(uint8_t level = 255, const FixtureChannels& fixture = {}) {
        values.level = level;
        values.fixture = fixture;
        seat.claim();
    }
};

}  // namespace mm
