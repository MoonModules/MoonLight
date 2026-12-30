#pragma once

#include "light/effects/EffectBase.h"

namespace mm {

/// The base of an effect that colors each light from its place: `frame()` once a frame, `light()` once a light.
///
/// @technical
///
/// ## A fragment shader on the lights
///
/// `light(p, f)` answers one light's color from its position `p` in the whole picture, as a fragment shader answers a pixel's. The base runs it over this device's lights through `draw::eachLight`.
///
/// So a wall of devices draws one picture, each device its own part, and the effect is blind to which part (sort-first parallel rendering).
///
/// The derived class is the template argument (CRTP), so `light()` inlines into the loop: no virtual call per light, the code a hand-written loop compiles to.
///
/// ## Uniforms, once a frame
///
/// `frame()` returns what a frame computes once, the derived class's `Frame`, as a shader's uniforms; `whole()` is the whole picture's size, a device's own box when it stands alone.
///
/// `light()` is static and reads only its position and that `Frame`, a local of the loop, so the frame's values stay in registers. A member read per light would reload from memory on every light, since a byte written to the lights may alias any byte member: on a P4 at 128x128 that cost Plasma a fifth of its frame.

template <class Derived>
class LightEffectBase : public EffectBase {
public:
    /// Each device of a wall draws its part of one picture: a light's color is a function of its place, which the base hands over in whole-picture coordinates.
    Footprint footprint() const MM_NONBLOCKING override { return Footprint::Region; }

    /// Run `frame()`, then `light()` for each of this device's lights: @xref{a-fragment-shader-on-the-lights}, its values @xref{uniforms-once-a-frame|uniforms}.
    void tick() MM_NONBLOCKING override {
        const draw::Canvas cv = canvas();
        whole_ = cv.extent();
        followsNone();
        const typename Derived::Frame f = static_cast<Derived&>(*this).frame();
        showFollows();   // the tempo and the density `frame()` read, on the card
        draw::eachLight(cv, [&f](Coord3D p) { return Derived::light(p, f); });
    }

protected:
    /// The whole picture's size: the wall's on a device of a wall, this device's own box alone.
    const Coord3D& whole() const MM_NONBLOCKING { return whole_; }

private:
    Coord3D whole_{};   ///< this frame's whole-picture size, read before `frame()`
};

} // namespace mm
