#pragma once

/// A control surface is a view of the state ControlModule owns, kept in step in both directions.
///
/// @technical
///
/// ## Why a surface mirrors rather than syncs
///
/// ControlModule owns the state: `switch1..8`, `encoder1..8`, `fader1..8`, and what each drives; a surface holds no copy, so two attach at once and stay in step, a phone running Open Stage Control and a desk on the rack.
///
/// Inbound is no method here: a desk writes through ControlModule's `setValue`, the control path the HTTP API and the UI use, so it gains no privilege and there is no second copy to reconcile.
///
/// ## Feedback is not an echo
///
/// On a motorized desk the motors move because the host sends positions back, and on an Akai APC the pads have no meaning until the host lights them: the surface is often the output device, and this interface drives it.
///
/// ## Why a value, not a color
///
/// The surface sends what a control holds, and the transport turns it into what its hardware shows: a fader's value a motor position, an encoder's a ring, a switch's a button light, a pad's state a color the APC40 picks from its palette.
///
/// So one verb covers every desk, and no hardware detail such as a color or a ring style crosses into ControlModule; `sendDisplay` is the Control card's display line, and `presetApplied` hands on a look applied here.

#include <cstdint>

namespace mm {

struct LookTransition;   // core/system/LookTransition.h: how a look comes in

/// A look as it was applied here, for a transport that passes it on: its document, the way it came in, and whether it was a live step, left unsaved.
struct AppliedLook {
    const char* doc;                    ///< the state document, the caller's for the call
    const LookTransition& transition;   ///< the way it came in, a random style already drawn
    bool live;                          ///< a live step, such as a playlist's, which no member saves
};

/// Which bank a surface control belongs to, so a kind plus an index names exactly one control.
enum class SurfaceControl : uint8_t { Switch, Encoder, Fader, Pad };

/// The preset pads' grid: a pad has a position in it.
inline constexpr uint8_t kSurfaceGridCols = 8, kSurfaceGridRows = 8;
/// How many controls each bank holds, indexed by SurfaceControl: the surface's size, read by the Control card and by an input row alike.
inline constexpr uint8_t kSurfaceBankSize[] = {8, 8, 8, kSurfaceGridCols * kSurfaceGridRows};
/// One bank's size.
constexpr uint8_t surfaceBankSize(SurfaceControl bank) { return kSurfaceBankSize[static_cast<uint8_t>(bank)]; }

/// One attached surface, implemented by a transport and called when the state it mirrors changes (@xref{why-a-surface-mirrors-rather-than-syncs}), which is how a desk's motors and lights are driven (@xref{feedback-is-not-an-echo}).
class ControlSurface {
public:
    /// Destroyed through this interface, since ControlModule holds surfaces by base pointer.
    virtual ~ControlSurface() = default;

    /// A control's value changed, `value` being 0..255, or a ControlModule::PadState for a preset pad: @xref{why-a-value-not-a-color}.
    virtual void sendValue(SurfaceControl kind, uint8_t index, uint8_t value) = 0;

    /// The Control card's display changed to `text`, for a transport whose desk has a display. Does nothing by default.
    virtual void sendDisplay(const char* text) { (void)text; }

    /// A preset was applied here by name; `look` is set for one of effects alone, which a transport passes on. Ignored by default.
    virtual void presetApplied(const char* name, const AppliedLook* look) { (void)name; (void)look; }
};

}  // namespace mm
