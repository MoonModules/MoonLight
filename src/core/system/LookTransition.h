#pragma once

/// @module core

/// How an applied look replaces the one before it: the video editor's set, a cut, a crossfade, and the positional styles that sweep the incoming look over the lights, or one of them drawn at random each time.

#include "core/util/ActiveInstance.h"   // the seat the domain playing the look claims
#include "core/util/math16.h"   // Random: a random transition's draw
#include "platform/nonblocking.h"   // MM_NONBLOCKING: a playlist's tick counts the look's ends

#include <cstddef>
#include <cstdint>

namespace mm {

/// The styles, index-aligned with kTransitionNames.
enum class Transition : uint8_t { Cut, Crossfade, Wipe, Iris, BarnDoor, Dissolve, DipToBlack, Random, Count };
/// The style names a playlist item and the Control card show.
inline constexpr const char* kTransitionNames[] = {"cut", "crossfade", "wipe", "iris", "barn door", "dissolve", "dip to black", "random"};
static_assert(sizeof(kTransitionNames) / sizeof(kTransitionNames[0]) == static_cast<size_t>(Transition::Count), "kTransitionNames and Transition are index-aligned");

/// A look's way in: its style, how long it takes, and the direction a positional style moves in.
struct LookTransition {
    Transition style = Transition::Cut;   ///< how the incoming look replaces the outgoing one
    uint32_t fadeMs = 0;                  ///< how long it takes, 0 a cut
    uint16_t angle = 0;   ///< degrees a wipe moves toward, 0 along +x and 90 along +y; a barn door's doors open along it
    bool in = false;      ///< an iris or a barn door closes from the edges, and a wipe runs back
    /// Whether the outgoing look fades out beside the incoming one: any style but a cut, over some time.
    constexpr bool fades() const { return style != Transition::Cut && fadeMs > 0; }
};

/// Whether `style` moves along an angle: a wipe, and a barn door's doors.
constexpr bool hasAngle(Transition style) { return style == Transition::Wipe || style == Transition::BarnDoor; }
/// Whether `style` runs in or out: a wipe back, an iris or a barn door closing.
constexpr bool hasSide(Transition style) { return hasAngle(style) || style == Transition::Iris; }

/// `t` with a random style drawn: any but the cut, an angle in steps of 45 degrees, and in or out; any other style as it is.
inline LookTransition drawn(LookTransition t, Random& rng) {
    if (t.style != Transition::Random) return t;
    t.style = static_cast<Transition>(rng.below(static_cast<uint8_t>(Transition::Crossfade), static_cast<uint8_t>(Transition::Random)));
    t.angle = static_cast<uint16_t>(rng.below(8) * 45);
    t.in = rng.next8() & 1;
    return t;
}

/// The domain that plays a look, as core reaches it: core knows presets and time, the light domain knows layers, so the light domain's `Effects` implements this and claims its seat, as `Drivers` does `LightOutput`. With the seat empty, every look comes in by a cut and reaches no end.
class LookPlayer {
public:
    /// Move the look playing aside to go out by `t`; false, the look left in place, for a cut. A fade under way ends either way, so a cut is the way out of one.
    virtual bool holdOutgoing(const LookTransition& t) = 0;
    /// Put the look held aside back, as when the look that was to replace it did not apply.
    virtual void restoreOutgoing() = 0;
    /// Write into `out` the player's own part of a look document that plays effect type `typeName` alone at its defaults, named `name`; false when it does not fit.
    virtual bool writeEffectLook(char* out, size_t cap, const char* name, const char* typeName) const = 0;
    /// How many times the look playing reached its own end, as a recorded show its last frame, a count so a caller sees each end once.
    virtual uint32_t lookEnds() const MM_NONBLOCKING = 0;

    /// The look player, or null on a device with none.
    static LookPlayer* active() MM_NONBLOCKING { return ActiveInstance<LookPlayer>::active(); }
    /// The ends the look playing reached, 0 with no look player.
    static uint32_t activeEnds() MM_NONBLOCKING {
        const LookPlayer* p = active();
        return p ? p->lookEnds() : 0;
    }

protected:
    ~LookPlayer() = default;
};

}  // namespace mm
