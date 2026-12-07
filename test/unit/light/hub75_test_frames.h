#pragma once

/// The encoded-frame readers the HUB75 encode and drive tests share: the layout, a frame filled with one value, and a bus word.

#include "doctest.h"
#include "platform/Hub75Encode.h"

#include <cstdint>
#include <vector>

namespace hub75test {

/// The layout the encoder writes: each test reads a line's bit from it, so a test pins where a line sits in the word.
constexpr mm::Hub75Layout kLayout{};

/// Every channel of every light at `value`, encoded, its encode checked to fill the geometry's bytes: black for a test that reads only the control bits, white for the lit-window vectors.
inline std::vector<uint8_t> encodeFilled(const mm::Hub75Geometry& geo, uint8_t value) {
    std::vector<uint8_t> rgb(static_cast<size_t>(geo.width) * geo.height * 3, value);
    std::vector<uint8_t> out(geo.frameBytes(), 0);
    REQUIRE(mm::hub75Encode(rgb.data(), out.data(), geo) == geo.frameBytes());
    return out;
}

/// Slot `n` as the 16-bit little-endian bus word, so no check tests one byte and misses the lines above bit 7.
inline uint16_t slot(const std::vector<uint8_t>& out, size_t n) {
    return static_cast<uint16_t>(out[n * 2] | (out[n * 2 + 1] << 8));
}

}  // namespace hub75test
