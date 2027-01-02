#pragma once

#include "platform/noinline.h"   // MM_ALWAYS_INLINE: the refill interrupt keeps this body in internal memory

#include <cstdint>

namespace mm::platform::detail {

/// The byte expansion the high-priority RMT refill runs, in a header so the host tests the code the chip runs.
///
/// @technical
///
/// ## The end of a frame
///
/// Each wire byte becomes eight symbols, most significant bit first. A frame that ends inside a half-block is closed by a zero symbol, which the peripheral reads as the end of the transmission.
///
/// A frame that ends exactly on the boundary gets that symbol at the start of the next half, so the refill after the last byte writes the end alone.

/// Write one half-block of symbols from the frame's remaining wire bytes and return the next byte to expand; `half` is a multiple of 8. @xref{the-end-of-a-frame}
MM_ALWAYS_INLINE const uint8_t* rmtFillHalf(const uint8_t* cur, const uint8_t* end, volatile uint32_t* dst, uint32_t half, uint32_t sym0, uint32_t sym1) {
    uint32_t n = half;
    while (n >= 8 && cur != end) {
        uint8_t data = *cur++;
        for (uint8_t bit = 0; bit < 8; bit++) { *dst++ = (data & 0x80u) ? sym1 : sym0; data = static_cast<uint8_t>(data << 1); }
        n -= 8;
    }
    if (n) *dst = 0;
    return cur;
}

}  // namespace mm::platform::detail
