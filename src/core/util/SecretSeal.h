#pragma once
/// A password sealed for storage: ChaCha20-Poly1305 under a 32-byte device key, as the value `enc1:<kcv>:<base64>`.
///
/// @technical
///
/// The cipher is AEAD_CHACHA20_POLY1305 of RFC 8439 (ChaCha20 §2.3 and §2.4, Poly1305 §2.5, the construction §2.8), written here so one portable implementation serves every platform and MoonBase, pinned by the RFC's test vectors as [sha256.h](sha256.h) is by FIPS 180-4.
///
/// The base64 carries nonce(12), ciphertext(80) and tag(16), 108 bytes in 144 characters; the plaintext is the secret padded with zero bytes to 80, room for a 64-character WPA2 key in hex, so every value has the same length.
///
/// The associated data is `enc1|<slot>`, the place the value belongs (a control's name, `WiFi.password` for a known network), so a value copied into another slot fails to open there.
///
/// The kcv is the key check value: the first 4 bytes of the key's keystream for an all-zero nonce at block counter 0, in hex, which tells a restore whether a value belongs to this device's key without trying it.
///
/// Callers draw the nonce with `platform::randomBytes` and the key from `platform::deviceSecretKey`.

#include "core/system/Base64.h"

#include <cctype>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace mm::seal {

constexpr size_t kMaxSecretBytes = 79;   ///< past WPA2's 64-character hex key, one byte short of the padded plaintext so a zero byte always ends it
constexpr size_t kSealedChars = 158;     ///< "enc1:" + 8 hex + ":" + 144 base64
constexpr size_t kMaxSlotChars = 64;     ///< the longest slot name the associated data carries: room for `WiFi.password|` and a 32-byte network name

namespace detail {

constexpr size_t kPlainBytes = 80;
constexpr size_t kNonceBytes = 12;
constexpr size_t kTagAt = kNonceBytes + kPlainBytes;       // nonce, then ciphertext, then the tag
constexpr size_t kSealedBytes = kTagAt + 16;
constexpr char kPrefix[] = "enc1:";
/// The associated data for `slot`: "enc1|" and the slot's name, its length in `len`.
inline void slotAad(const char* slot, uint8_t aad[5 + kMaxSlotChars], size_t& len) {
    std::memcpy(aad, "enc1|", 5);
    len = 5;
    for (const char* c = slot; c && *c && len < 5 + kMaxSlotChars; c++) aad[len++] = static_cast<uint8_t>(*c);
}

inline uint32_t load32(const uint8_t* p) {
    return uint32_t{p[0]} | uint32_t{p[1]} << 8 | uint32_t{p[2]} << 16 | uint32_t{p[3]} << 24;
}
inline void store32(uint8_t* p, uint32_t v) {
    p[0] = static_cast<uint8_t>(v); p[1] = static_cast<uint8_t>(v >> 8);
    p[2] = static_cast<uint8_t>(v >> 16); p[3] = static_cast<uint8_t>(v >> 24);
}
inline uint32_t rotl(uint32_t v, int n) { return (v << n) | (v >> (32 - n)); }

/// Zero a buffer the compiler may not drop as dead.
inline void wipe(void* p, size_t n) {
    volatile uint8_t* b = static_cast<volatile uint8_t*>(p);
    while (n--) *b++ = 0;
}

inline void quarter(uint32_t* s, int a, int b, int c, int d) {
    s[a] += s[b]; s[d] = rotl(s[d] ^ s[a], 16);
    s[c] += s[d]; s[b] = rotl(s[b] ^ s[c], 12);
    s[a] += s[b]; s[d] = rotl(s[d] ^ s[a], 8);
    s[c] += s[d]; s[b] = rotl(s[b] ^ s[c], 7);
}

/// The ChaCha20 block function (RFC 8439 §2.3): 64 bytes of keystream for a key, a block counter and a 96-bit nonce.
inline void chachaBlock(const uint8_t key[32], uint32_t counter, const uint8_t nonce[12], uint8_t out[64]) {
    uint32_t init[16] = {0x61707865, 0x3320646e, 0x79622d32, 0x6b206574};
    for (int i = 0; i < 8; i++) init[4 + i] = load32(key + 4 * i);
    init[12] = counter;
    for (int i = 0; i < 3; i++) init[13 + i] = load32(nonce + 4 * i);
    uint32_t s[16];
    std::memcpy(s, init, sizeof(s));
    for (int i = 0; i < 10; i++) {
        quarter(s, 0, 4, 8, 12); quarter(s, 1, 5, 9, 13); quarter(s, 2, 6, 10, 14); quarter(s, 3, 7, 11, 15);
        quarter(s, 0, 5, 10, 15); quarter(s, 1, 6, 11, 12); quarter(s, 2, 7, 8, 13); quarter(s, 3, 4, 9, 14);
    }
    for (int i = 0; i < 16; i++) store32(out + 4 * i, s[i] + init[i]);
    wipe(s, sizeof(s));
}

/// ChaCha20 encryption (RFC 8439 §2.4): `in` xor the keystream from block `counter`; the same call decrypts. `in` and `out` may be one buffer.
inline void chachaXor(const uint8_t key[32], uint32_t counter, const uint8_t nonce[12], const uint8_t* in, uint8_t* out, size_t len) {
    uint8_t block[64];
    for (size_t off = 0; off < len; off += 64, counter++) {
        chachaBlock(key, counter, nonce, block);
        const size_t n = len - off < 64 ? len - off : 64;
        for (size_t i = 0; i < n; i++) out[off + i] = in[off + i] ^ block[i];
    }
    wipe(block, sizeof(block));
}

/// Poly1305 (RFC 8439 §2.5) in 26-bit limbs, whose products fit 64 bits with no data-dependent branch.
struct Poly1305 {
    uint32_t r[5], h[5] = {}, pad[4];   ///< the clamped r, the accumulator, and s, all as the RFC names them
    uint8_t buf[16];                     ///< a message block still filling
    size_t fill = 0;                     ///< the bytes `buf` holds

    /// The one-time key: r from its first 16 bytes, clamped, and s from the last 16.
    explicit Poly1305(const uint8_t key[32]) {
        r[0] = load32(key) & 0x3ffffff;
        r[1] = (load32(key + 3) >> 2) & 0x3ffff03;
        r[2] = (load32(key + 6) >> 4) & 0x3ffc0ff;
        r[3] = (load32(key + 9) >> 6) & 0x3f03fff;
        r[4] = (load32(key + 12) >> 8) & 0x00fffff;
        for (int i = 0; i < 4; i++) pad[i] = load32(key + 16 + 4 * i);
    }

    /// Add 16-byte block `m` with its high bit and multiply by r, reduced mod 2^130 - 5.
    void block(const uint8_t* m, uint32_t hibit) {
        const uint32_t s1 = r[1] * 5, s2 = r[2] * 5, s3 = r[3] * 5, s4 = r[4] * 5;
        uint32_t h0 = h[0] + (load32(m) & 0x3ffffff);
        uint32_t h1 = h[1] + ((load32(m + 3) >> 2) & 0x3ffffff);
        uint32_t h2 = h[2] + ((load32(m + 6) >> 4) & 0x3ffffff);
        uint32_t h3 = h[3] + ((load32(m + 9) >> 6) & 0x3ffffff);
        uint32_t h4 = h[4] + ((load32(m + 12) >> 8) | hibit);
        uint64_t d0 = uint64_t{h0} * r[0] + uint64_t{h1} * s4 + uint64_t{h2} * s3 + uint64_t{h3} * s2 + uint64_t{h4} * s1;
        uint64_t d1 = uint64_t{h0} * r[1] + uint64_t{h1} * r[0] + uint64_t{h2} * s4 + uint64_t{h3} * s3 + uint64_t{h4} * s2;
        uint64_t d2 = uint64_t{h0} * r[2] + uint64_t{h1} * r[1] + uint64_t{h2} * r[0] + uint64_t{h3} * s4 + uint64_t{h4} * s3;
        uint64_t d3 = uint64_t{h0} * r[3] + uint64_t{h1} * r[2] + uint64_t{h2} * r[1] + uint64_t{h3} * r[0] + uint64_t{h4} * s4;
        uint64_t d4 = uint64_t{h0} * r[4] + uint64_t{h1} * r[3] + uint64_t{h2} * r[2] + uint64_t{h3} * r[1] + uint64_t{h4} * r[0];
        uint32_t c = static_cast<uint32_t>(d0 >> 26); h0 = static_cast<uint32_t>(d0) & 0x3ffffff;
        d1 += c; c = static_cast<uint32_t>(d1 >> 26); h1 = static_cast<uint32_t>(d1) & 0x3ffffff;
        d2 += c; c = static_cast<uint32_t>(d2 >> 26); h2 = static_cast<uint32_t>(d2) & 0x3ffffff;
        d3 += c; c = static_cast<uint32_t>(d3 >> 26); h3 = static_cast<uint32_t>(d3) & 0x3ffffff;
        d4 += c; c = static_cast<uint32_t>(d4 >> 26); h4 = static_cast<uint32_t>(d4) & 0x3ffffff;
        h0 += c * 5; c = h0 >> 26; h0 &= 0x3ffffff;
        h1 += c;
        h[0] = h0; h[1] = h1; h[2] = h2; h[3] = h3; h[4] = h4;
    }

    /// Feed `len` bytes of message, blocks as they complete.
    void update(const uint8_t* m, size_t len) {
        while (len) {
            const size_t n = 16 - fill < len ? 16 - fill : len;
            std::memcpy(buf + fill, m, n);
            fill += n; m += n; len -= n;
            if (fill == 16) { block(buf, 1u << 24); fill = 0; }
        }
    }

    /// Zero-pad the data so far to a 16-byte boundary, as the AEAD construction does between its parts.
    void padTo16() {
        if (!fill) return;
        const uint8_t zeros[16] = {};
        update(zeros, 16 - fill);
    }

    /// The tag: the last short block, the full reduction, and s added.
    void finish(uint8_t tag[16]) {
        if (fill) {   // the last short block carries its own 1 byte and no high bit
            buf[fill] = 1;
            std::memset(buf + fill + 1, 0, 15 - fill);
            block(buf, 0);
        }
        uint32_t h0 = h[0], h1 = h[1], h2 = h[2], h3 = h[3], h4 = h[4], c;
        c = h1 >> 26; h1 &= 0x3ffffff; h2 += c;
        c = h2 >> 26; h2 &= 0x3ffffff; h3 += c;
        c = h3 >> 26; h3 &= 0x3ffffff; h4 += c;
        c = h4 >> 26; h4 &= 0x3ffffff; h0 += c * 5;
        c = h0 >> 26; h0 &= 0x3ffffff; h1 += c;
        // h - (2^130 - 5), kept when it does not go negative: a mask, not a branch
        uint32_t g0 = h0 + 5; c = g0 >> 26; g0 &= 0x3ffffff;
        uint32_t g1 = h1 + c; c = g1 >> 26; g1 &= 0x3ffffff;
        uint32_t g2 = h2 + c; c = g2 >> 26; g2 &= 0x3ffffff;
        uint32_t g3 = h3 + c; c = g3 >> 26; g3 &= 0x3ffffff;
        uint32_t g4 = h4 + c - (1u << 26);
        uint32_t mask = (g4 >> 31) - 1;
        g0 &= mask; g1 &= mask; g2 &= mask; g3 &= mask; g4 &= mask;
        mask = ~mask;
        h0 = (h0 & mask) | g0; h1 = (h1 & mask) | g1; h2 = (h2 & mask) | g2; h3 = (h3 & mask) | g3; h4 = (h4 & mask) | g4;
        // h mod 2^128 plus the pad key s
        uint64_t f = uint64_t{h0 | (h1 << 26)} + pad[0];
        store32(tag, static_cast<uint32_t>(f));
        f = uint64_t{(h1 >> 6) | (h2 << 20)} + pad[1] + (f >> 32);
        store32(tag + 4, static_cast<uint32_t>(f));
        f = uint64_t{(h2 >> 12) | (h3 << 14)} + pad[2] + (f >> 32);
        store32(tag + 8, static_cast<uint32_t>(f));
        f = uint64_t{(h3 >> 18) | (h4 << 8)} + pad[3] + (f >> 32);
        store32(tag + 12, static_cast<uint32_t>(f));
        wipe(this, sizeof(*this));
    }
};

/// Poly1305 over `msg` under a one-time key (RFC 8439 §2.5).
inline void poly1305(const uint8_t key[32], const uint8_t* msg, size_t len, uint8_t tag[16]) {
    Poly1305 p(key);
    p.update(msg, len);
    p.finish(tag);
}

/// Compare two byte strings in time that depends on the length alone.
inline bool constantTimeEqual(const uint8_t* a, const uint8_t* b, size_t n) {
    uint8_t diff = 0;
    for (size_t i = 0; i < n; i++) diff |= static_cast<uint8_t>(a[i] ^ b[i]);
    return diff == 0;
}

inline void putLe64(uint8_t* p, uint64_t v) {
    for (int i = 0; i < 8; i++) p[i] = static_cast<uint8_t>(v >> (8 * i));
}

/// The AEAD tag (RFC 8439 §2.8): Poly1305 under the key from block counter 0, over aad, ciphertext, each zero-padded, and the two lengths.
inline void aeadTag(const uint8_t key[32], const uint8_t nonce[12], const uint8_t* aad, size_t aadLen, const uint8_t* ct, size_t ctLen, uint8_t tag[16]) {
    uint8_t block[64];
    chachaBlock(key, 0, nonce, block);
    Poly1305 p(block);
    wipe(block, sizeof(block));
    p.update(aad, aadLen); p.padTo16();
    p.update(ct, ctLen); p.padTo16();
    uint8_t lens[16];
    putLe64(lens, aadLen); putLe64(lens + 8, ctLen);
    p.update(lens, 16);
    p.finish(tag);
}

/// AEAD_CHACHA20_POLY1305 encryption (RFC 8439 §2.8): the payload is encrypted from block counter 1, the tag covers aad and ciphertext.
inline void aeadEncrypt(const uint8_t key[32], const uint8_t nonce[12], const uint8_t* aad, size_t aadLen, const uint8_t* in, size_t len, uint8_t* out, uint8_t tag[16]) {
    chachaXor(key, 1, nonce, in, out, len);
    aeadTag(key, nonce, aad, aadLen, out, len, tag);
}

/// AEAD decryption: false, and no plaintext, when the tag does not verify.
inline bool aeadDecrypt(const uint8_t key[32], const uint8_t nonce[12], const uint8_t* aad, size_t aadLen, const uint8_t* in, size_t len, const uint8_t tag[16], uint8_t* out) {
    uint8_t expect[16];
    aeadTag(key, nonce, aad, aadLen, in, len, expect);
    if (!constantTimeEqual(expect, tag, 16)) return false;
    chachaXor(key, 1, nonce, in, out, len);
    return true;
}

}  // namespace detail

/// Whether `value` is in the sealed form, by its prefix alone.
inline bool isSealed(const char* value) {
    // The whole shape, so a plain password that happens to start with the prefix stays a plain password.
    if (!value || std::strlen(value) != kSealedChars || std::strncmp(value, detail::kPrefix, sizeof(detail::kPrefix) - 1) != 0 || value[13] != ':') return false;
    for (size_t i = 5; i < 13; i++)
        if (!std::isxdigit(static_cast<unsigned char>(value[i]))) return false;
    for (size_t i = 14; i < kSealedChars; i++)
        if (base64Value(value[i]) < 0 && value[i] != '=') return false;
    return true;
}

/// The key check value of `key` as 8 lowercase hex characters and a terminator.
inline void keyCheck(const uint8_t key[32], char out[9]) {
    // Its own labeled nonce, apart from any sealing nonce, so the published bytes are no Poly1305 key a seal uses (domain separation).
    static constexpr uint8_t kLabel[12] = {'k', 'e', 'y', ' ', 'c', 'h', 'e', 'c', 'k', ' ', 'v', '1'};
    uint8_t block[64];
    detail::chachaBlock(key, 0, kLabel, block);
    static constexpr char hex[] = "0123456789abcdef";
    for (int i = 0; i < 4; i++) { out[2 * i] = hex[block[i] >> 4]; out[2 * i + 1] = hex[block[i] & 15]; }
    out[8] = 0;
    detail::wipe(block, sizeof(block));
}

/// Whether the key check value inside `value` is `key`'s.
inline bool sealedFor(const uint8_t key[32], const char* value) {
    if (!isSealed(value)) return false;
    char kcv[9];
    keyCheck(key, kcv);
    return std::strncmp(value + 5, kcv, 8) == 0 && value[13] == ':';
}

/// Seal `secret` for `slot` under `key` with `nonce` into `out` as `enc1:<kcv>:<base64>`; false for a secret over kMaxSecretBytes or a `cap` short of kSealedChars + 1.
inline bool seal(const uint8_t key[32], const uint8_t nonce[12], const char* slot, const char* secret, char* out, size_t cap) {
    const size_t len = secret ? std::strlen(secret) : 0;
    if (len > kMaxSecretBytes || cap < kSealedChars + 1) return false;
    uint8_t plain[detail::kPlainBytes] = {};
    std::memcpy(plain, secret, len);
    uint8_t raw[detail::kSealedBytes];
    std::memcpy(raw, nonce, detail::kNonceBytes);
    uint8_t aad[5 + kMaxSlotChars];
    size_t aadLen = 0;
    detail::slotAad(slot, aad, aadLen);
    detail::aeadEncrypt(key, nonce, aad, aadLen, plain, detail::kPlainBytes, raw + detail::kNonceBytes, raw + detail::kTagAt);
    detail::wipe(plain, sizeof(plain));
    std::memcpy(out, detail::kPrefix, 5);
    keyCheck(key, out + 5);
    out[13] = ':';
    base64Encode({raw, sizeof(raw)}, {out + 14, kSealedChars - 14 + 1});
    return true;
}

/// Open a sealed `value` for `slot` into `out` as the secret up to its first zero byte; false for a wrong key or slot, a changed byte, a cut or malformed value, or a `cap` too small.
inline bool open(const uint8_t key[32], const char* slot, const char* value, char* out, size_t cap) {
    if (!sealedFor(key, value) || std::strlen(value) != kSealedChars) return false;
    uint8_t raw[detail::kSealedBytes];
    size_t n = 0;
    if (!base64Decode({value + 14, kSealedChars - 14}, {raw, sizeof(raw)}, n) || n != sizeof(raw)) return false;
    uint8_t plain[detail::kPlainBytes];
    uint8_t aad[5 + kMaxSlotChars];
    size_t aadLen = 0;
    detail::slotAad(slot, aad, aadLen);
    if (!detail::aeadDecrypt(key, raw, aad, aadLen, raw + detail::kNonceBytes, detail::kPlainBytes, raw + detail::kTagAt, plain)) return false;
    size_t len = 0;
    while (len < sizeof(plain) && plain[len]) len++;
    const bool fits = len < cap;
    if (fits) { std::memcpy(out, plain, len); out[len] = 0; }
    detail::wipe(plain, sizeof(plain));
    return fits;
}

}  // namespace mm::seal
