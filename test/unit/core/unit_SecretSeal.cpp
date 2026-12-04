/// @module SecretSeal

/// The seal that keeps a stored password readable only by its own device: ChaCha20, Poly1305 and the AEAD construction pinned by the RFC 8439 test vectors, then the `enc1:` value built on them ([SecretSeal.h](../../../src/core/util/SecretSeal.h)).

#include "doctest.h"
#include "core/util/SecretSeal.h"

#include <cstring>
#include <string>

namespace {
using namespace mm::seal;

const uint8_t kBlockExpect[64] = {
    0x10, 0xf1, 0xe7, 0xe4, 0xd1, 0x3b, 0x59, 0x15, 0x50, 0x0f, 0xdd, 0x1f,
    0xa3, 0x20, 0x71, 0xc4, 0xc7, 0xd1, 0xf4, 0xc7, 0x33, 0xc0, 0x68, 0x03,
    0x04, 0x22, 0xaa, 0x9a, 0xc3, 0xd4, 0x6c, 0x4e, 0xd2, 0x82, 0x64, 0x46,
    0x07, 0x9f, 0xaa, 0x09, 0x14, 0xc2, 0xd7, 0x05, 0xd9, 0x8b, 0x02, 0xa2,
    0xb5, 0x12, 0x9c, 0xd1, 0xde, 0x16, 0x4e, 0xb9, 0xcb, 0xd0, 0x83, 0xe8,
    0xa2, 0x50, 0x3c, 0x4e,
};
const uint8_t kEncryptExpect[114] = {
    0x6e, 0x2e, 0x35, 0x9a, 0x25, 0x68, 0xf9, 0x80, 0x41, 0xba, 0x07, 0x28,
    0xdd, 0x0d, 0x69, 0x81, 0xe9, 0x7e, 0x7a, 0xec, 0x1d, 0x43, 0x60, 0xc2,
    0x0a, 0x27, 0xaf, 0xcc, 0xfd, 0x9f, 0xae, 0x0b, 0xf9, 0x1b, 0x65, 0xc5,
    0x52, 0x47, 0x33, 0xab, 0x8f, 0x59, 0x3d, 0xab, 0xcd, 0x62, 0xb3, 0x57,
    0x16, 0x39, 0xd6, 0x24, 0xe6, 0x51, 0x52, 0xab, 0x8f, 0x53, 0x0c, 0x35,
    0x9f, 0x08, 0x61, 0xd8, 0x07, 0xca, 0x0d, 0xbf, 0x50, 0x0d, 0x6a, 0x61,
    0x56, 0xa3, 0x8e, 0x08, 0x8a, 0x22, 0xb6, 0x5e, 0x52, 0xbc, 0x51, 0x4d,
    0x16, 0xcc, 0xf8, 0x06, 0x81, 0x8c, 0xe9, 0x1a, 0xb7, 0x79, 0x37, 0x36,
    0x5a, 0xf9, 0x0b, 0xbf, 0x74, 0xa3, 0x5b, 0xe6, 0xb4, 0x0b, 0x8e, 0xed,
    0xf2, 0x78, 0x5e, 0x42, 0x87, 0x4d,
};
const uint8_t kAeadCipher[114] = {
    0xd3, 0x1a, 0x8d, 0x34, 0x64, 0x8e, 0x60, 0xdb, 0x7b, 0x86, 0xaf, 0xbc,
    0x53, 0xef, 0x7e, 0xc2, 0xa4, 0xad, 0xed, 0x51, 0x29, 0x6e, 0x08, 0xfe,
    0xa9, 0xe2, 0xb5, 0xa7, 0x36, 0xee, 0x62, 0xd6, 0x3d, 0xbe, 0xa4, 0x5e,
    0x8c, 0xa9, 0x67, 0x12, 0x82, 0xfa, 0xfb, 0x69, 0xda, 0x92, 0x72, 0x8b,
    0x1a, 0x71, 0xde, 0x0a, 0x9e, 0x06, 0x0b, 0x29, 0x05, 0xd6, 0xa5, 0xb6,
    0x7e, 0xcd, 0x3b, 0x36, 0x92, 0xdd, 0xbd, 0x7f, 0x2d, 0x77, 0x8b, 0x8c,
    0x98, 0x03, 0xae, 0xe3, 0x28, 0x09, 0x1b, 0x58, 0xfa, 0xb3, 0x24, 0xe4,
    0xfa, 0xd6, 0x75, 0x94, 0x55, 0x85, 0x80, 0x8b, 0x48, 0x31, 0xd7, 0xbc,
    0x3f, 0xf4, 0xde, 0xf0, 0x8e, 0x4b, 0x7a, 0x9d, 0xe5, 0x76, 0xd2, 0x65,
    0x86, 0xce, 0xc6, 0x4b, 0x61, 0x16,
};
const uint8_t kAeadTag[16] = {0x1a, 0xe1, 0x0b, 0x59, 0x4f, 0x09, 0xe2, 0x6a, 0x7e, 0x90, 0x2e, 0xcb, 0xd0, 0x60, 0x06, 0x91};
const char kSunscreen[] = "Ladies and Gentlemen of the class of '99: If I could offer you only one tip for the future, sunscreen would be it.";

void ascending(uint8_t* key, uint8_t first) { for (int i = 0; i < 32; i++) key[i] = static_cast<uint8_t>(first + i); }

struct Keys {
    uint8_t a[32], b[32], nonce[12];
    Keys() { ascending(a, 0); ascending(b, 100); for (int i = 0; i < 12; i++) nonce[i] = static_cast<uint8_t>(0xA0 + i); }
};
}  // namespace

// RFC 8439 section 2.3.2.
TEST_CASE("the ChaCha20 block function gives the RFC 8439 keystream block for its key, counter and nonce") {
    uint8_t key[32], out[64];
    ascending(key, 0);
    const uint8_t nonce[12] = {0, 0, 0, 9, 0, 0, 0, 0x4a, 0, 0, 0, 0};
    detail::chachaBlock(key, 1, nonce, out);
    CHECK(std::memcmp(out, kBlockExpect, 64) == 0);
}

// RFC 8439 section 2.4.2.
TEST_CASE("ChaCha20 encrypts the RFC 8439 sunscreen text to the published ciphertext and decrypts it back") {
    uint8_t key[32], out[114], back[114];
    ascending(key, 0);
    const uint8_t nonce[12] = {0, 0, 0, 0, 0, 0, 0, 0x4a, 0, 0, 0, 0};
    detail::chachaXor(key, 1, nonce, reinterpret_cast<const uint8_t*>(kSunscreen), out, 114);
    CHECK(std::memcmp(out, kEncryptExpect, 114) == 0);
    detail::chachaXor(key, 1, nonce, out, back, 114);
    CHECK(std::memcmp(back, kSunscreen, 114) == 0);
}

// RFC 8439 section 2.5.2.
TEST_CASE("Poly1305 gives the RFC 8439 tag for the Cryptographic Forum Research Group message") {
    const uint8_t key[32] = {0x85, 0xd6, 0xbe, 0x78, 0x57, 0x55, 0x6d, 0x33, 0x7f, 0x44, 0x52, 0xfe, 0x42, 0xd5, 0x06, 0xa8,
                             0x01, 0x03, 0x80, 0x8a, 0xfb, 0x0d, 0xb2, 0xfd, 0x4a, 0xbf, 0xf6, 0xaf, 0x41, 0x49, 0xf5, 0x1b};
    const uint8_t expect[16] = {0xa8, 0x06, 0x1d, 0xc1, 0x30, 0x51, 0x36, 0xc6, 0xc2, 0x2b, 0x8b, 0xaf, 0x0c, 0x01, 0x27, 0xa9};
    const char* msg = "Cryptographic Forum Research Group";
    uint8_t tag[16];
    detail::poly1305(key, reinterpret_cast<const uint8_t*>(msg), std::strlen(msg), tag);
    CHECK(std::memcmp(tag, expect, 16) == 0);
}

// RFC 8439 section 2.8.2.
TEST_CASE("AEAD_CHACHA20_POLY1305 gives the RFC 8439 ciphertext and tag, and rejects a changed tag") {
    uint8_t key[32], out[114], tag[16], back[114];
    ascending(key, 0x80);
    const uint8_t nonce[12] = {0x07, 0, 0, 0, 0x40, 0x41, 0x42, 0x43, 0x44, 0x45, 0x46, 0x47};
    const uint8_t aad[12] = {0x50, 0x51, 0x52, 0x53, 0xc0, 0xc1, 0xc2, 0xc3, 0xc4, 0xc5, 0xc6, 0xc7};
    detail::aeadEncrypt(key, nonce, aad, 12, reinterpret_cast<const uint8_t*>(kSunscreen), 114, out, tag);
    CHECK(std::memcmp(out, kAeadCipher, 114) == 0);
    CHECK(std::memcmp(tag, kAeadTag, 16) == 0);
    CHECK(detail::aeadDecrypt(key, nonce, aad, 12, out, 114, tag, back));
    CHECK(std::memcmp(back, kSunscreen, 114) == 0);
    tag[15] ^= 1;
    CHECK_FALSE(detail::aeadDecrypt(key, nonce, aad, 12, out, 114, tag, back));
}

TEST_CASE("a sealed secret opens to the same text under the same key") {
    Keys k;
    char sealed[kSealedChars + 1], back[kMaxSecretBytes + 1];
    REQUIRE(seal(k.a, k.nonce, "slot", "hunter2 with spaces", sealed, sizeof(sealed)));
    CHECK(isSealed(sealed));
    REQUIRE(open(k.a, "slot", sealed, back, sizeof(back)));
    CHECK(std::string(back) == "hunter2 with spaces");
}

TEST_CASE("a sealed value reads enc1, the key check value, then 144 base64 characters") {
    Keys k;
    char sealed[kSealedChars + 1], kcv[9];
    REQUIRE(seal(k.a, k.nonce, "slot", "pw", sealed, sizeof(sealed)));
    keyCheck(k.a, kcv);
    CHECK(std::strlen(sealed) == kSealedChars);
    CHECK(std::strncmp(sealed, "enc1:", 5) == 0);
    CHECK(std::strncmp(sealed + 5, kcv, 8) == 0);
    CHECK(sealed[13] == ':');
}

TEST_CASE("a sealed value does not open under another key") {
    Keys k;
    char sealed[kSealedChars + 1], back[kMaxSecretBytes + 1];
    REQUIRE(seal(k.a, k.nonce, "slot", "pw", sealed, sizeof(sealed)));
    CHECK_FALSE(open(k.b, "slot", sealed, back, sizeof(back)));
}

TEST_CASE("changing any one character of a sealed value stops it opening") {
    Keys k;
    char sealed[kSealedChars + 1], back[kMaxSecretBytes + 1];
    REQUIRE(seal(k.a, k.nonce, "slot", "correct horse", sealed, sizeof(sealed)));
    for (size_t i = 5; i < kSealedChars; i++) {
        std::string bad = sealed;
        bad[i] = bad[i] == 'A' ? 'B' : 'A';
        INFO("character ", i);
        CHECK_FALSE(open(k.a, "slot", bad.c_str(), back, sizeof(back)));
    }
}

TEST_CASE("a cut or malformed sealed value does not open") {
    Keys k;
    char sealed[kSealedChars + 1], back[kMaxSecretBytes + 1];
    REQUIRE(seal(k.a, k.nonce, "slot", "pw", sealed, sizeof(sealed)));
    CHECK_FALSE(open(k.a, "slot", std::string(sealed, kSealedChars - 4).c_str(), back, sizeof(back)));
    CHECK_FALSE(open(k.a, "slot", "", back, sizeof(back)));
    CHECK_FALSE(open(k.a, "slot", "enc1:", back, sizeof(back)));
    CHECK_FALSE(open(k.a, "slot", "plain text", back, sizeof(back)));
    CHECK_FALSE(open(k.a, "slot", (std::string("enc2") + (sealed + 4)).c_str(), back, sizeof(back)));
    CHECK_FALSE(open(k.a, "slot", (std::string(sealed) + "A").c_str(), back, sizeof(back)));
    CHECK_FALSE(open(k.a, "slot", nullptr, back, sizeof(back)));
}

TEST_CASE("every secret length from 0 to 63 bytes seals to the same length and opens back") {
    Keys k;
    for (size_t len = 0; len <= kMaxSecretBytes; len++) {
        const std::string secret(len, 'x');
        char sealed[kSealedChars + 1], back[kMaxSecretBytes + 1];
        INFO("length ", len);
        REQUIRE(seal(k.a, k.nonce, "slot", secret.c_str(), sealed, sizeof(sealed)));
        CHECK(std::strlen(sealed) == kSealedChars);
        REQUIRE(open(k.a, "slot", sealed, back, sizeof(back)));
        CHECK(secret == back);
    }
}

TEST_CASE("a secret of 64 bytes or a buffer that is too small is refused") {
    Keys k;
    char sealed[kSealedChars + 1];
    CHECK_FALSE(seal(k.a, k.nonce, "slot", std::string(kMaxSecretBytes + 1, 'x').c_str(), sealed, sizeof(sealed)));
    CHECK_FALSE(seal(k.a, k.nonce, "slot", "pw", sealed, kSealedChars));
}

TEST_CASE("an output buffer too small for the secret fails to open rather than truncating") {
    Keys k;
    char sealed[kSealedChars + 1], back[4];
    REQUIRE(seal(k.a, k.nonce, "slot", "longer than four", sealed, sizeof(sealed)));
    CHECK_FALSE(open(k.a, "slot", sealed, back, sizeof(back)));
}

TEST_CASE("two seals of one secret under different nonces differ and both open") {
    Keys k;
    uint8_t other[12];
    std::memcpy(other, k.nonce, 12);
    other[0] ^= 1;
    char one[kSealedChars + 1], two[kSealedChars + 1], back[kMaxSecretBytes + 1];
    REQUIRE(seal(k.a, k.nonce, "slot", "pw", one, sizeof(one)));
    REQUIRE(seal(k.a, other, "slot", "pw", two, sizeof(two)));
    CHECK(std::strcmp(one, two) != 0);
    REQUIRE(open(k.a, "slot", two, back, sizeof(back)));
    CHECK(std::string(back) == "pw");
}

TEST_CASE("a sealed value is for the key that sealed it and for no other") {
    Keys k;
    char sealed[kSealedChars + 1];
    REQUIRE(seal(k.a, k.nonce, "slot", "pw", sealed, sizeof(sealed)));
    CHECK(sealedFor(k.a, sealed));
    CHECK_FALSE(sealedFor(k.b, sealed));
    CHECK_FALSE(sealedFor(k.a, "plain text"));
}

TEST_CASE("only the whole sealed shape counts as sealed: enc1, eight hex, a colon and 144 base64 characters") {
    const std::string body(142, 'A');
    CHECK(isSealed(("enc1:abcdef01:" + body + "==").c_str()));
    CHECK_FALSE(isSealed(("enc2:abcdef01:" + body + "==").c_str()));
    CHECK_FALSE(isSealed(("enc1:abcdefzz:" + body + "==").c_str()));
    CHECK_FALSE(isSealed("enc1:abcdef01:AAAA"));
    CHECK_FALSE(isSealed("hunter2"));
    CHECK_FALSE(isSealed(""));
    CHECK_FALSE(isSealed(nullptr));
}

// The associated data names the slot, so a value read from one place and written into another, a known network's password into MQTT's, opens nowhere but where it was sealed.
TEST_CASE("a sealed value opens only for the slot it was sealed for") {
    Keys k;
    char sealed[kSealedChars + 1], back[kMaxSecretBytes + 1];
    REQUIRE(seal(k.a, k.nonce, "WiFi.password", "home-secret", sealed, sizeof(sealed)));
    CHECK(open(k.a, "WiFi.password", sealed, back, sizeof(back)));
    CHECK_FALSE(open(k.a, "password", sealed, back, sizeof(back)));
}

TEST_CASE("a 64-character WPA2 key in hex seals and opens whole") {
    Keys k;
    const std::string psk(64, 'a');
    char sealed[kSealedChars + 1], back[kMaxSecretBytes + 1];
    REQUIRE(seal(k.a, k.nonce, "WiFi.password", psk.c_str(), sealed, sizeof(sealed)));
    REQUIRE(open(k.a, "WiFi.password", sealed, back, sizeof(back)));
    CHECK(std::string(back) == psk);
}

// A WiFi password that happened to start with the prefix before sealing existed stays a plain password: only the whole sealed shape counts.
TEST_CASE("a plain value that only starts like a sealed one is plain") {
    CHECK_FALSE(isSealed("enc1:office-wifi"));
    CHECK_FALSE(isSealed("enc1:0a1b2c3d:short"));
    Keys k;
    char sealed[kSealedChars + 1];
    REQUIRE(seal(k.a, k.nonce, "slot", "pw", sealed, sizeof(sealed)));
    CHECK(isSealed(sealed));
}
