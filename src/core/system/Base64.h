#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>

namespace mm {

/// RFC 4648 with the standard alphabet and `=` padding.
///
/// @technical
///
/// The WebSocket handshake response encodes a hash of the client key and the protocol's magic string, and a sealed password its nonce, ciphertext and tag; both are short, so the code is straightforward rather than optimized.

/// Encode `in` into `out` as a null-terminated string, truncating rather than overflowing.
inline void base64Encode(std::span<const uint8_t> in, std::span<char> out) {
    if (out.empty()) return;  // no room even for the terminator
    static constexpr char table[] =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    const size_t inLen = in.size();
    const size_t outMax = out.size();
    size_t oi = 0;
    for (size_t i = 0; i < inLen && oi + 4 < outMax; i += 3) {
        uint32_t n = static_cast<uint32_t>(in[i]) << 16;
        if (i + 1 < inLen) n |= static_cast<uint32_t>(in[i + 1]) << 8;
        if (i + 2 < inLen) n |= static_cast<uint32_t>(in[i + 2]);
        out[oi++] = table[(n >> 18) & 0x3F];
        out[oi++] = table[(n >> 12) & 0x3F];
        out[oi++] = (i + 1 < inLen) ? table[(n >> 6) & 0x3F] : '=';
        out[oi++] = (i + 2 < inLen) ? table[n & 0x3F] : '=';
    }
    out[oi] = 0;
}

/// The value of base64 character `c`, or -1 outside the alphabet.
inline int base64Value(char c) {
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return c - 'a' + 26;
    if (c >= '0' && c <= '9') return c - '0' + 52;
    return c == '+' ? 62 : c == '/' ? 63 : -1;
}

/// The `=` characters ending `in`, 0 to 2.
inline size_t base64Padding(std::string_view in) {
    return static_cast<size_t>(!in.empty() && in.back() == '=') + static_cast<size_t>(in.size() >= 2 && in[in.size() - 2] == '=');
}

/// The bytes of a padded last group from its bits `acc`: three characters carry two bytes and two spare bits, two carry one byte and four; false when a spare bit is set.
inline bool base64Tail(uint32_t acc, size_t pad, std::span<uint8_t> out, size_t& n) {
    const uint32_t spare = pad == 1 ? 2 : pad == 2 ? 4 : 0;
    if (acc & ((1u << spare) - 1)) return false;
    for (size_t k = 0; k < (pad ? 3 - pad : 0); k++) out[n++] = static_cast<uint8_t>(acc >> (spare + 8 * (2 - pad - k)));
    return true;
}

/// Decode `in` into `out`, `n` the bytes written; false on a length off a multiple of 4, a character outside the alphabet, padding before the end, nonzero bits a padded group discards (RFC 4648 §3.5), or `out` too small.
inline bool base64Decode(std::string_view in, std::span<uint8_t> out, size_t& n) {
    n = 0;
    const size_t pad = base64Padding(in);
    if (in.size() % 4 != 0 || in.size() / 4 * 3 - pad > out.size()) return false;
    uint32_t acc = 0;
    for (size_t i = 0; i < in.size() - pad; i++) {
        const int d = base64Value(in[i]);
        if (d < 0) return false;
        acc = (acc << 6) | static_cast<uint32_t>(d);
        if (i % 4 != 3) continue;
        for (int shift = 16; shift >= 0; shift -= 8) out[n++] = static_cast<uint8_t>(acc >> shift);
        acc = 0;
    }
    return base64Tail(acc, pad, out, n);
}

} // namespace mm
