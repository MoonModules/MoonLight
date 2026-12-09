#pragma once

#include "light/util/light_types.h"   // lengthType

#include <cstdint>
#include <limits>

namespace mm {

/// Quarter-turn clockwise rotation steps a layout or the Layouts container offers, in option order.
enum LayoutRotate : uint8_t { kRot0, kRot90, kRot180, kRot270, kRotateCount };
/// Display labels for quarter-turn clockwise rotation, then their unit.
inline constexpr const char* kRotateOptions[kRotateCount + 1] = {"0", "90", "180", "270", "°"};

/// Mirror modes a layout or the Layouts container offers, in option order (bit 0 = X, bit 1 = Y).
enum LayoutMirror : uint8_t { kMirrorNone, kMirrorX, kMirrorY, kMirrorXY, kMirrorCount };
/// Display labels for mirror modes.
inline constexpr const char* kMirrorOptions[kMirrorCount] = {"none", "X", "Y", "XY"};

/// Shapes inscribed in the wall's bounding box; lights outside are emitted as gaps at their real positions.
enum WallShape : uint8_t { kShapeRectangle, kShapeCircle, kShapeEllipse, kShapeCount };
/// Display labels for whole-wall shapes.
inline constexpr const char* kShapeOptions[kShapeCount] = {"rectangle", "circle", "ellipse"};

/// Axis-aligned 2D bounding box measured during a layout's first pass.
struct LayoutBox {
    int32_t minX = 0;   ///< smallest x seen
    int32_t minY = 0;   ///< smallest y seen
    int32_t maxX = 0;   ///< largest x seen
    int32_t maxY = 0;   ///< largest y seen
    bool any = false;      ///< whether at least one slot was measured

    /// Expand this box to cover `(x, y)`.
    void include(lengthType x, lengthType y) {
        if (!any) { minX = maxX = x; minY = maxY = y; any = true; return; }
        if (x < minX) minX = x;
        if (x > maxX) maxX = x;
        if (y < minY) minY = y;
        if (y > maxY) maxY = y;
    }

    /// Box width in lights, 0 when empty.
    int32_t width() const { return any ? maxX - minX + 1 : 0; }
    /// Box height in lights, 0 when empty.
    int32_t height() const { return any ? maxY - minY + 1 : 0; }
    /// Whether `(x, y)` lies within this box's inclusive bounds.
    bool contains(lengthType x, lengthType y) const { return x >= minX && x <= maxX && y >= minY && y <= maxY; }

    /// Return the box after rotating by `rot` quarter-turns clockwise while keeping `(minX, minY)` anchored.
    LayoutBox rotated(uint8_t rot) const {
        if (!any || (rot & 1) == 0) return *this;
        LayoutBox out = *this;
        out.maxX = minX + height() - 1;
        out.maxY = minY + width() - 1;
        return out;
    }
};

/// Placement transform applied inside a measured bounding box: quarter-turn rotation, mirror, and 2D shift.
struct BoxTransform {
    uint8_t rotate = kRot0;        ///< clockwise 90-degree steps
    uint8_t mirror = kMirrorNone;  ///< axis reflection applied after rotation
    lengthType ox = 0;             ///< horizontal offset after rotation and mirror
    lengthType oy = 0;             ///< vertical offset after rotation and mirror
};

/// Rotate local coordinates `(lx, ly)` in a `w × h` box by `rot` quarter-turns clockwise, updating `(rw, rh)`.
inline void rotateInBox(uint8_t rot, int32_t w, int32_t h, int32_t& x, int32_t& y, int32_t& rw, int32_t& rh) {
    const int32_t lx = x, ly = y;
    rw = w; rh = h;
    if (rot == kRot90)       { x = h - 1 - ly; y = lx;         rw = h; rh = w; }
    else if (rot == kRot180) { x = w - 1 - lx; y = h - 1 - ly; }
    else if (rot == kRot270) { x = ly;         y = w - 1 - lx; rw = h; rh = w; }
}

/// A placement outside the coordinate range occupies a dark wire slot with no grid position.
inline constexpr lengthType kInvalidLayoutCoord = std::numeric_limits<lengthType>::min();

/// Convert a transformed axis, leaving room for the extent (coordinate + 1).
inline lengthType placedLayoutCoord(int32_t v) {
    return v <= kInvalidLayoutCoord || v >= std::numeric_limits<lengthType>::max()
        ? kInvalidLayoutCoord : static_cast<lengthType>(v);
}

/// Whether all three coordinates of a slot are within the representable grid range.
inline bool validLayoutSlot(lengthType x, lengthType y, lengthType z) {
    return x != kInvalidLayoutCoord && y != kInvalidLayoutCoord && z != kInvalidLayoutCoord;
}

/// Apply `t` (rotation, mirror, shift) to `(x, y)` inside `box`, keeping `(box.minX, box.minY)` anchored before the shift.
inline void applyBoxTransform(const LayoutBox& box, const BoxTransform& t, lengthType& x, lengthType& y) {
    int32_t rx = static_cast<int32_t>(x) - static_cast<int32_t>(box.minX);
    int32_t ry = static_cast<int32_t>(y) - static_cast<int32_t>(box.minY);
    int32_t rw = 0, rh = 0;
    rotateInBox(t.rotate, box.width(), box.height(), rx, ry, rw, rh);
    if (t.mirror & 1) rx = rw - 1 - rx;
    if (t.mirror & 2) ry = rh - 1 - ry;
    x = placedLayoutCoord(box.minX + t.ox + rx);
    y = placedLayoutCoord(box.minY + t.oy + ry);
}

/// Apply either full box transform (`rotated == true`) or plain 2D offset `(t.ox, t.oy)` to `(x, y)`.
inline void mapPartCoord(const LayoutBox& box, const BoxTransform& t, bool rotated, lengthType& x, lengthType& y) {
    if (rotated) applyBoxTransform(box, t, x, y);
    else { x = placedLayoutCoord(x + t.ox); y = placedLayoutCoord(y + t.oy); }
}

/// Whether doubled offset `(dx, dy)` lies inside an unequal `w × h` ellipse, keeping the 64-bit arithmetic overflow-safe.
inline bool ellipseContains(int64_t w, int64_t h, int64_t dx, int64_t dy) {
    // Unequal axes of up to 65,536 coordinates fit in uint64_t. Subtraction avoids overflow when checking the sum.
    const uint64_t w2 = static_cast<uint64_t>(w * w);
    const uint64_t h2 = static_cast<uint64_t>(h * h);
    const uint64_t limit = w2 * h2;
    const uint64_t xTerm = static_cast<uint64_t>(dx * dx) * h2;
    return xTerm <= limit && static_cast<uint64_t>(dy * dy) * w2 <= limit - xTerm;
}

/// Whether pixel `(x, y)` lies inside `shape` inscribed in `box`, using exact integer pixel-center arithmetic.
inline bool wallShapeContains(uint8_t shape, const LayoutBox& box, lengthType x, lengthType y) {
    if (!box.any || (shape != kShapeCircle && shape != kShapeEllipse)) return true;
    if (!box.contains(x, y)) return false;
    const int64_t w = box.width();
    const int64_t h = box.height();
    const int64_t dx = 2 * (x - box.minX) + 1 - w;
    const int64_t dy = 2 * (y - box.minY) + 1 - h;
    if (shape == kShapeCircle || w == h) {
        const int64_t d = w < h ? w : h;
        return dx * dx + dy * dy <= d * d;
    }
    return ellipseContains(w, h, dx, dy);
}

} // namespace mm
