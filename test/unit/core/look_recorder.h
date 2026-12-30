#pragma once

/// @module ControlModule
/// @also PlaylistModule

/// A look player a test seats in place of the light domain's, to see the transition each apply asks for.

#include "doctest.h"
#include "core/system/LookTransition.h"   // LookPlayer: the seat it takes

#include <vector>

namespace look_test {

/// Records the transition each apply asks for and declines, so every look comes in by a cut. Declared before the device, so it takes the seat before the device's Effects can.
struct LookRecorder : mm::LookPlayer {
    std::vector<mm::LookTransition> asked;   ///< each transition an apply asked for, in order
    mm::ActiveInstance<mm::LookPlayer> seat{*this};   ///< the look player's seat, given back as the test ends
    /// Take the look player's seat, which the test requires empty.
    LookRecorder() {
        seat.claim();
        REQUIRE(mm::LookPlayer::active() == this);
    }
    /// Virtual, as a class with virtual members has.
    virtual ~LookRecorder() = default;
    /// Record `t` and decline: the look stays, so the apply is a cut.
    bool holdOutgoing(const mm::LookTransition& t) override { asked.push_back(t); return false; }
    /// The look stays in place, so the restore is a no-op.
    void restoreOutgoing() override {}
    /// A recorder knows no effects, so it writes no look of one.
    bool writeEffectLook(char*, size_t, const char*, const char*) const override { return false; }
    /// A recorder plays no look, so its ends stay 0.
    uint32_t lookEnds() const MM_NONBLOCKING override { return 0; }
};

}  // namespace look_test
