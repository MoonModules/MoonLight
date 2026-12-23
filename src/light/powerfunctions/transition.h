#pragma once

#include "core/system/LookTransition.h"   // Transition, LookTransition
#include "light/layers/Buffer.h"
#include "light/util/light_types.h"        // lengthType, nrOfLightsType

#include <cmath>
#include <cstdint>
#include <cstring>
#include <numbers>

namespace mm::transition {

/// The positional transitions: each light switches from the outgoing look to the incoming one at its own point of the fade, its key.
///
/// A key is one byte per light, 0 switching first and 255 last, built once when the fade starts from the light's position in the layout's box. The style is the function from position to key: a wipe's line, a plane in 3D; an iris's circle, a sphere in 3D; a barn door's two lines from the middle; a dissolve's hash of the light's index, which needs no stored order.
///
/// @technical
///
/// ## The edge
///
/// A light fades over a soft edge of kEdge steps of the fade, so a sweep moves as a gradient rather than a hard line, and a light switches in a part of the fade rather than at one frame.

/// The soft edge, in steps of the 255 a fade runs: @xref{the-edge}.
inline constexpr int kEdge = 32;

/// Whether `style` mixes each light by its own key.
constexpr bool keyed(Transition style) {
    return style == Transition::Wipe || style == Transition::Iris || style == Transition::BarnDoor || style == Transition::Dissolve;
}

/// The box the lights span, which a key is relative to.
struct Box {
    float lo[3] = {0, 0, 0};
    float hi[3] = {0, 0, 0};
};

/// What a fade's keys are measured against, worked out once a fade: the box's middle and half size, and the direction a wipe or barn door moves in.
struct Sweep {
    LookTransition t;          ///< the style and side the keys follow
    float c[3] = {0, 0, 0};    ///< the box's middle
    float h[3] = {0, 0, 0};    ///< the box's half size per axis
    float d[3] = {0, 0, 0};    ///< the unit direction along the angle
    float reach = 0;           ///< the farthest a light of the box lies along the direction
};

/// The sweep of `t` over `box`. A box with no extent along the angle, a strip laid out as a column at 0 degrees, sweeps along its longest axis, forward for an angle that points forward.
inline Sweep sweepOf(const LookTransition& t, const Box& box) {
    Sweep s{t};
    for (int a = 0; a < 3; a++) { s.c[a] = (box.lo[a] + box.hi[a]) * 0.5f; s.h[a] = (box.hi[a] - box.lo[a]) * 0.5f; }
    const float rad = static_cast<float>(t.angle) * std::numbers::pi_v<float> / 180.0f;
    auto snap = [](float v) { return std::fabs(v) < 1e-4f ? 0.0f : v; };   // a right angle is exact, so 180 is -x and not -x with a whisker of y
    s.d[0] = snap(std::cos(rad));
    s.d[1] = snap(std::sin(rad));
    s.reach = std::fabs(s.h[0] * s.d[0]) + std::fabs(s.h[1] * s.d[1]);
    if (s.reach <= 0) {
        int axis = 0;
        for (int a = 1; a < 3; a++) if (s.h[a] > s.h[axis]) axis = a;
        const float forward = s.d[0] + s.d[1] < 0 ? -1.0f : 1.0f;
        s.d[0] = s.d[1] = 0;
        s.d[axis] = forward;
        s.reach = s.h[axis];
    }
    return s;
}

/// The light at (x,y,z) of index `idx` keyed for its fade's sweep, 0 switching first and 255 last.
inline uint8_t keyOf(const Sweep& s, nrOfLightsType idx, lengthType x, lengthType y, lengthType z) {
    if (s.t.style == Transition::Dissolve) return static_cast<uint8_t>((static_cast<uint32_t>(idx) * 2654435761u) >> 24);   // Knuth's multiplicative hash
    const float p[3] = {static_cast<float>(x) - s.c[0], static_cast<float>(y) - s.c[1], static_cast<float>(z) - s.c[2]};
    float u = 0;
    if (s.t.style == Transition::Iris) {
        const float r2 = s.h[0] * s.h[0] + s.h[1] * s.h[1] + s.h[2] * s.h[2];
        u = r2 > 0 ? std::sqrt((p[0] * p[0] + p[1] * p[1] + p[2] * p[2]) / r2) : 0;
    } else if (s.reach > 0) {
        // The light's distance along the direction from the middle, against the farthest a light of the box can be.
        const float along = p[0] * s.d[0] + p[1] * s.d[1] + p[2] * s.d[2];
        u = s.t.style == Transition::Wipe ? (along + s.reach) / (2 * s.reach) : std::fabs(along) / s.reach;
    }
    u = u < 0 ? 0 : u > 1 ? 1 : u;   // a light outside the box keys at its edge
    if (s.t.in) u = 1 - u;
    return static_cast<uint8_t>(std::lround(u * 255.0f));
}

/// How far the light of `key` has come in at `progress` of the fade, 0 the outgoing look and 255 the incoming one.
inline uint8_t levelOf(uint8_t key, uint8_t progress) {
    const int front = progress * (255 + kEdge) / 255;   // the edge's leading step, past every key at the end
    const int level = (front - key) * 255 / kEdge;
    return static_cast<uint8_t>(level < 0 ? 0 : level > 255 ? 255 : level);
}

/// Each light's color channels mixed: the first `colors` of its `channelsPerLight`, at the level `levelOfLight(i)` gives it, `incoming` alone at 255. The channels past them are motion, which keeps the incoming look's aim, since a fade mixes color.
template <typename LevelFn>
inline void mixColors(const Buffer& outgoing, Buffer& incoming, uint8_t channelsPerLight, uint8_t colors, LevelFn levelOfLight) {
    const uint8_t* o = outgoing.data();
    uint8_t* n = incoming.data();
    const size_t lights = incoming.bytes() / channelsPerLight;
    for (size_t i = 0; i < lights; i++) {
        const unsigned t = levelOfLight(i);
        if (t == 255) continue;
        for (size_t b = i * channelsPerLight, e = b + colors; b < e; b++)
            n[b] = static_cast<uint8_t>((o[b] * (255 - t) + n[b] * t + 127) / 255);
    }
}

/// Mix light by light, each at its key's level at `progress`.
inline void mixKeyed(const Buffer& outgoing, Buffer& incoming, const uint8_t* keys, size_t keyCount, uint8_t channelsPerLight, uint8_t colors, uint8_t progress) {
    mixColors(outgoing, incoming, channelsPerLight, colors, [&](size_t i) { return i < keyCount ? levelOf(keys[i], progress) : 255u; });
}

/// Each light's color channels set to black, its motion channels kept.
inline void clearColors(Buffer& buf, uint8_t channelsPerLight, uint8_t colors) {
    const size_t lights = buf.bytes() / channelsPerLight;
    for (size_t i = 0; i < lights; i++) std::memset(buf.data() + i * channelsPerLight, 0, colors);
}

/// Dip to black: the outgoing look fades down over the first half, then the incoming one fades up from black.
inline void dipToBlack(const Buffer& outgoing, Buffer& incoming, uint8_t channelsPerLight, uint8_t colors, uint8_t progress) {
    const bool down = progress < 128;
    const unsigned level = down ? 255u - progress * 2u : (progress - 128u) * 255u / 127u;
    const uint8_t* src = down ? outgoing.data() : incoming.data();
    uint8_t* dst = incoming.data();
    const size_t lights = incoming.bytes() / channelsPerLight;
    for (size_t i = 0; i < lights; i++)
        for (size_t b = i * channelsPerLight, e = b + colors; b < e; b++) dst[b] = static_cast<uint8_t>((src[b] * level + 127) / 255);
}

}  // namespace mm::transition
