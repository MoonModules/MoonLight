#pragma once

#include <cstring>

#include "light/modifiers/ModifierBase.h"
#include "core/util/ClockSync.h"   // FleetTime: the clock the spin reads, alike on every device
#include "core/util/math16.h"      // sin16, cos16
#include "platform/platform_clock.h"

namespace mm {

/// Shows a 3D effect on a 2D panel: the effects draw into a cube of their own, and the panel shows that cube as a camera circling it sees it.
/// @card ProjectionModifier.gif
///
/// `size` is the cube's lights per side, at three bytes a light: 16 takes 12 KB, 32 takes 96 KB and wants PSRAM. `pitch` tilts the camera down onto the top, `spin` circles it, and `depth` dims what lies further back, so the faces read as solid.
///
/// @attribution Ray casting, Kay–Kajiya slabs, Amanatides–Woo voxel traversal
///
/// @technical
///
/// ## A ray per light
///
/// An orthographic camera casts one ray per light of the panel. The rays are parallel, so the cube keeps its size as it turns.
///
/// Each ray is clipped to the cube by the slab method of Kay and Kajiya, then walks from light to light by the traversal of Amanatides and Woo, the 3D Bresenham, which visits each light it passes exactly once. The first lit light it meets is what the panel shows: the textbook front-to-back ray cast with an early exit.
///
/// Fixed point throughout, 16.16, with the three reciprocals of the view direction taken once a frame, so the render loop multiplies rather than divides. Only the panel lights within the cube's circle cast a ray.
class ProjectionModifier : public ModifierBase {
public:
    /// The catalog tags: 💫, a MoonLight origin.
    const char* tags() const override { return "💫"; }
    /// It draws onto a panel, so 2D, advisory for the UI chip.
    Dim dimensions() const override { return Dim::D2; }

    /// The cube's lights per side.
    uint8_t size = 16;
    /// How far the camera looks down onto the top.
    uint8_t pitch = 30;
    /// How fast the camera circles the cube; 0 holds it at a corner.
    uint8_t spin = 0;
    /// How much the far side dims: 0 none.
    uint8_t depth = 128;

    /// The controls a user sets on the card.
    void defineControls() override {
        controls_.addControl("size", size, 2, 64);
        controls_.addControl("pitch", pitch, 0, 90);
        controls_.setUnit(controls_.count() - 1, "°");
        controls_.addControl("spin", spin, 0, 255);
        controls_.addControl("depth", depth, 0, 255);
    }

    /// Only the size reallocates the cube; the camera moves live.
    bool affectsPrepare(const char* controlName) const override { return std::strcmp(controlName, "size") == 0; }

    /// It gives the effects a cube and renders it into the frame.
    bool projects() const MM_NONBLOCKING override { return true; }
    /// The cube, whatever the frame.
    Coord3D volumeBox(const Coord3D& /*frame*/) const override { return Coord3D{size, size, size}; }

    /// The camera for this frame: a quarter turn's half off the front plus the spin, so at rest it looks at a corner.
    void tick() MM_NONBLOCKING override {
        const uint32_t nowMs = static_cast<uint32_t>(FleetTime::msAt(platform::millis()));
        aim(static_cast<angle16>(8192 + ((static_cast<uint64_t>(nowMs) * spin) << 2)),
            static_cast<angle16>(static_cast<uint32_t>(pitch) * 65536u / 360u));
    }

    /// Point the camera: `yaw` around the vertical axis, `tilt` down onto the top, both in angle16.
    void aim(angle16 yaw, angle16 tilt) MM_NONBLOCKING {
        const int32_t cy = cos16(yaw) * 2, sy = sin16(yaw) * 2;    // 16.16
        const int32_t cp = cos16(tilt) * 2, sp = sin16(tilt) * 2;
        dir_[0] = mul(sy, cp);  dir_[1] = sp;  dir_[2] = mul(cy, cp);       // the view direction, y running down
        right_[0] = cy;         right_[1] = 0; right_[2] = -sy;             // the panel's x
        down_[0] = -mul(sy, sp); down_[1] = cp; down_[2] = -mul(cy, sp);    // the panel's y: dir × right
        for (int a = 0; a < 3; a++) inv_[a] = (dir_[a] >= kParallel || dir_[a] <= -kParallel) ? static_cast<int32_t>((int64_t{1} << 32) / dir_[a]) : 0;
    }

    /// Render the cube into the frame's front plane: each light the color its ray meets first, dimmed by how far back it lies: @xref{a-ray-per-light}.
    void project(const uint8_t* volume, const Coord3D& box, uint8_t* frame, const Coord3D& frameBox, uint8_t cpl) const MM_NONBLOCKING override {
        if (!volume || !frame || frameBox.x <= 0 || frameBox.y <= 0) return;
        std::memset(frame, 0, static_cast<size_t>(frameBox.x) * frameBox.y * cpl);
        View v;
        v.n[0] = box.x; v.n[1] = box.y; v.n[2] = box.z;
        const int32_t side = v.n[0] > v.n[1] ? (v.n[0] > v.n[2] ? v.n[0] : v.n[2]) : (v.n[1] > v.n[2] ? v.n[1] : v.n[2]);
        const int32_t minSide = frameBox.x < frameBox.y ? frameBox.x : frameBox.y;
        const int32_t halfPitch = static_cast<int32_t>(int64_t{side} * kHalfRoot3 / minSide);   // half a light of the panel, in cube lights: the cube's diagonal spans the panel
        v.radius = side * kHalfRoot3 + kOne;                                                     // the rays start this far before the center
        const int32_t dim = static_cast<int32_t>((int64_t{depth} << 24) / (2 * v.radius));   // the shade lost per unit of depth, 8.24, so a small depth still dims
        // Only the lights within the cube's circle can see it, which also keeps every coordinate below small.
        const Span xs = within(frameBox.x, halfPitch, v.radius), ys = within(frameBox.y, halfPitch, v.radius);
        int32_t across[3], start[3];
        for (int a = 0; a < 3; a++) {
            across[a] = mul(2 * halfPitch, right_[a]);
            start[a] = (v.n[a] - 1) * kHalf + mul((2 * xs.first - (frameBox.x - 1)) * halfPitch, right_[a])
                     + mul((2 * ys.first - (frameBox.y - 1)) * halfPitch, down_[a]) - mul(dir_[a], v.radius);
        }
        for (lengthType py = ys.first; py < ys.last; py++) {
            int32_t row[3];
            for (int a = 0; a < 3; a++) row[a] = start[a] + mul((py - ys.first) * 2 * halfPitch, down_[a]);
            Slabs slabs = slabsAt(v, row, across);
            uint8_t* out = frame + (static_cast<size_t>(py) * frameBox.x + xs.first) * cpl;
            for (lengthType px = xs.first; px < xs.last; px++, out += cpl) {
                int32_t enter = 0, leave = 2 * v.radius, t = 0;
                const uint8_t* hit = clip(v, slabs, row, enter, leave) ? cast(volume, v, cpl, row, enter, leave, t) : nullptr;
                for (int a = 0; a < 3; a++) row[a] += across[a];
                if (!hit) continue;
                const int32_t shade = 256 - static_cast<int32_t>((int64_t{t} * dim) >> 24);
                for (uint8_t c = 0; c < cpl; c++) out[c] = static_cast<uint8_t>((hit[c] * shade) >> 8);
            }
        }
    }

private:
    static constexpr int32_t kOne = 65536;            // 1.0 in 16.16
    static constexpr int32_t kHalf = kOne / 2;        // half a light: a cube light spans its center ± this
    static constexpr int32_t kHalfRoot3 = 56756;      // √3 / 2 in 16.16: half the cube's diagonal per light of side
    static constexpr int32_t kFar = 1 << 30;          // further along a ray than any cube reaches
    static constexpr int32_t kParallel = 16;          // a direction this short runs parallel to its axis, which keeps 1 / dir bounded
    int32_t dir_[3] = {0, 0, kOne};                    // the view direction, unit length
    int32_t right_[3] = {kOne, 0, 0};                  // the panel's x, unit length
    int32_t down_[3] = {0, kOne, 0};                   // the panel's y, unit length
    int32_t inv_[3] = {0, 0, kOne};                    // 1 / dir per axis, 16.16; 0 where the ray runs parallel

    /// The cube a frame renders: its size and how far before its center the rays start.
    struct View { int32_t n[3]; int32_t radius; };
    /// The panel lights along one axis that can see the cube: [first, last).
    struct Span { lengthType first, last; };

    static int32_t mul(int32_t a, int32_t b) MM_NONBLOCKING { return static_cast<int32_t>((int64_t{a} * b) >> 16); }

    /// How far along the ray a distance `d` on one axis lies, held within 32 bits, which a ray almost parallel to the axis exceeds.
    static int32_t along(int32_t d, int32_t inv) MM_NONBLOCKING {
        const int64_t t = (int64_t{d} * inv) >> 16;
        return t > kFar ? kFar : (t < -kFar ? -kFar : static_cast<int32_t>(t));
    }

    /// The lights of a `count`-long axis, `halfPitch` apart in halves, within `radius` of its middle.
    static Span within(lengthType count, int32_t halfPitch, int32_t radius) MM_NONBLOCKING {
        const int32_t reach = halfPitch > 0 ? radius / halfPitch + 2 : count;   // in half lights from the middle
        const int32_t lo = (count - 1 - reach) / 2, hi = (count - 1 + reach) / 2 + 1;
        return Span{static_cast<lengthType>(lo < 0 ? 0 : lo), static_cast<lengthType>(hi > count ? count : hi)};
    }

    /// Where a row's first ray crosses the cube's two faces on each axis, the cube's faces half a light out, and how far those move from one light of the row to the next.
    struct Slabs { int64_t lo[3], hi[3], step[3]; };

    /// The slabs for the row starting at `row`, whose lights lie `across` apart.
    Slabs slabsAt(const View& v, const int32_t row[3], const int32_t across[3]) const MM_NONBLOCKING {
        Slabs s{};
        for (int a = 0; a < 3; a++) {
            if (!inv_[a]) continue;
            s.lo[a] = (int64_t{-kHalf - row[a]} * inv_[a]) >> 16;
            s.hi[a] = (int64_t{v.n[a] * kOne - kHalf - row[a]} * inv_[a]) >> 16;
            s.step[a] = -((int64_t{across[a]} * inv_[a]) >> 16);
        }
        return s;
    }

    /// Clip this light's ray to the cube, the slab method stepped along the row: false when it misses, else the stretch [`enter`, `leave`) inside it.
    bool clip(const View& v, Slabs& s, const int32_t row[3], int32_t& enter, int32_t& leave) const MM_NONBLOCKING {
        int64_t in = enter, out = leave;
        bool inside = true;
        for (int a = 0; a < 3; a++) {
            if (!inv_[a]) {   // parallel to this axis: inside the slab always or not at all
                inside = inside && row[a] >= -kHalf && row[a] < v.n[a] * kOne - kHalf;
                continue;
            }
            const int64_t t1 = s.lo[a] < s.hi[a] ? s.lo[a] : s.hi[a], t2 = s.lo[a] < s.hi[a] ? s.hi[a] : s.lo[a];
            in = t1 > in ? t1 : in;
            out = t2 < out ? t2 : out;
            s.lo[a] += s.step[a];
            s.hi[a] += s.step[a];
        }
        enter = static_cast<int32_t>(in);
        leave = static_cast<int32_t>(out);
        return inside && in < out;
    }

    /// Walk one ray from `start` over its stretch [`enter`, `leave`) inside the cube: the first lit light it meets, and in `t` how far along it lies; null when it meets none.
    const uint8_t* cast(const uint8_t* volume, const View& v, uint8_t cpl, const int32_t start[3], int32_t enter, int32_t leave, int32_t& t) const MM_NONBLOCKING {
        Walk w = walkFrom(v, cpl, start, enter);
        for (t = enter; t < leave;) {
            const uint8_t* light = volume + w.offset;
            if (lit(light, cpl)) return light;
            const int a = w.tNext[0] < w.tNext[1] ? (w.tNext[0] < w.tNext[2] ? 0 : 2) : (w.tNext[1] < w.tNext[2] ? 1 : 2);   // the face the ray crosses first
            w.cell[a] += dir_[a] > 0 ? 1 : -1;
            if (static_cast<uint32_t>(w.cell[a]) >= static_cast<uint32_t>(v.n[a])) break;
            t = w.tNext[a];
            w.tNext[a] += w.tStep[a];
            w.offset += w.stride[a];
        }
        return nullptr;
    }

    /// The walk from light to light (Amanatides and Woo): the light the ray is in, per axis its distance to its next face on that axis and between two such faces, and the byte step to the next light on that axis.
    struct Walk { int32_t cell[3], tNext[3], tStep[3], stride[3]; int32_t offset; };

    /// The walk's start, where the ray enters the cube at `enter`.
    Walk walkFrom(const View& v, uint8_t cpl, const int32_t start[3], int32_t enter) const MM_NONBLOCKING {
        Walk w{{}, {}, {}, {cpl, v.n[0] * cpl, v.n[0] * v.n[1] * cpl}, 0};
        for (int a = 0; a < 3; a++) {
            const int32_t q = start[a] + mul(dir_[a], enter) + kHalf;   // + half, so the floor is the light the ray is in
            const int32_t c = clampTo(q >> 16, v.n[a]);                  // the slab's edge rounds either way
            w.cell[a] = c;
            w.offset += c * w.stride[a];
            w.tNext[a] = inv_[a] ? enter + along((dir_[a] > 0 ? c + 1 : c) * kOne - q, inv_[a]) : kFar;
            w.tStep[a] = inv_[a] > 0 ? inv_[a] : -inv_[a];
            if (dir_[a] < 0) w.stride[a] = -w.stride[a];
        }
        return w;
    }

    static int32_t clampTo(int32_t c, int32_t n) MM_NONBLOCKING { return c < 0 ? 0 : (c >= n ? n - 1 : c); }

    /// Whether a light shows: any of its channels on.
    static bool lit(const uint8_t* light, uint8_t cpl) MM_NONBLOCKING {
        for (uint8_t c = 0; c < cpl; c++)
            if (light[c]) return true;
        return false;
    }
};

} // namespace mm
