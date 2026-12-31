#pragma once

#include <cstddef>
#include <cstdint>
#include <type_traits>
#include "platform_config.h"

/// The coordinate, count and dimension types every effect, modifier, layout and driver shares, in one header (@xref{why-they-live-together}) that core never names (@xref{the-boundary-stays-one-directional}).
///
/// @technical
///
/// ## Why they live together
///
/// Roughly twenty files name them and none owns them, so a shared header beats scattering them into an arbitrary one. A symbol that does have a single owner lives with that owner instead.
///
/// ## The boundary stays one-directional
///
/// This header includes the platform layer and never core, and core names none of these types: a module's dimensionality is captured through a probe instead.

namespace mm {

/// A grid coordinate, sixteen bits everywhere, a byte being too narrow for a 128-edge grid.
using lengthType = int16_t;

/// A 3D grid position or size, with per-component operators so a fold reads like the geometry.
///
/// @technical Each modifier is a coordinate transform, and the operators let it read as one line rather than three.
/// Plain data, and the per-pixel inner loop stays on flat indices rather than carrying a struct through it.
struct Coord3D {
    lengthType x = 0, y = 0, z = 0;   ///< the three axes

    Coord3D operator+(const Coord3D& o) const { return {static_cast<lengthType>(x + o.x), static_cast<lengthType>(y + o.y), static_cast<lengthType>(z + o.z)}; }
    Coord3D operator-(const Coord3D& o) const { return {static_cast<lengthType>(x - o.x), static_cast<lengthType>(y - o.y), static_cast<lengthType>(z - o.z)}; }
    Coord3D operator*(const Coord3D& o) const { return {static_cast<lengthType>(x * o.x), static_cast<lengthType>(y * o.y), static_cast<lengthType>(z * o.z)}; }
    /// Per-axis modulo, and division below: both guard a zero extent, so a modifier folds without pre-checking each axis.
    Coord3D operator%(const Coord3D& o) const { return {modAxis(x, o.x), modAxis(y, o.y), modAxis(z, o.z)}; }
    Coord3D operator/(const Coord3D& o) const { return {divAxis(x, o.x), divAxis(y, o.y), divAxis(z, o.z)}; }
    bool operator==(const Coord3D& o) const { return x == o.x && y == o.y && z == o.z; }
    bool operator!=(const Coord3D& o) const { return !(*this == o); }
    /// Whether this position lies in a box of `size` cornered at the origin: each axis from 0 up to below the size, tested axis by axis, the one test before a position is flattened.
    bool isInside(const Coord3D& size) const { return x >= 0 && x < size.x && y >= 0 && y < size.y && z >= 0 && z < size.z; }
    /// This position's row-major index in a box of `size`, for a position inside it; 64 bits on every board, as the largest box, 32767 a side, stays under 2^45.
    uint64_t indexIn(const Coord3D& size) const {
        return (static_cast<uint64_t>(z) * static_cast<uint64_t>(size.y) + static_cast<uint64_t>(y)) * static_cast<uint64_t>(size.x) + static_cast<uint64_t>(x);
    }
    /// Whether this position is row-major index `index` of a box of `size`: inside it, and at that index.
    bool isAtIndex(uint64_t index, const Coord3D& size) const { return isInside(size) && indexIn(size) == index; }

private:
    static lengthType modAxis(lengthType a, lengthType m) { return m > 0 ? static_cast<lengthType>(a % m) : a; }
    static lengthType divAxis(lengthType a, lengthType d) { return d > 0 ? static_cast<lengthType>(a / d) : a; }
};

/// What every effect has in common, at the values a device starts them: the Effects card holds the ones in force and seats them, and an effect reads them there.
struct EffectsCommon {
    uint8_t tempo = 60;     ///< in beats a minute; 0 holds the effects still
    uint8_t density = 50;   ///< the share of its lights an effect lights, in percent
};

/// A count of lights, and the index the mapping stores: wider with PSRAM, half the size without.
using nrOfLightsType = std::conditional_t<platform::hasPsram, uint32_t, uint16_t>;

} // namespace mm
