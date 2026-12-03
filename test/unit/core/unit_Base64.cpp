/// @module HttpServerModule

/// Base64 in both directions: the RFC 4648 section 10 vectors encode and decode as published, and malformed input is refused ([Base64.h](../../../src/core/system/Base64.h)).

#include "doctest.h"
#include "core/system/Base64.h"

#include <cstring>
#include <string>

namespace {
struct Vector { const char* plain; const char* coded; };
const Vector kRfc4648[] = {{"", ""}, {"f", "Zg=="}, {"fo", "Zm8="}, {"foo", "Zm9v"}, {"foob", "Zm9vYg=="}, {"fooba", "Zm9vYmE="}, {"foobar", "Zm9vYmFy"}};

bool decodes(const char* coded) {
    uint8_t out[32];
    size_t n = 0;
    return mm::base64Decode(coded, out, n);
}
}  // namespace

TEST_CASE("base64 encodes the RFC 4648 vectors to their published text") {
    for (const auto& v : kRfc4648) {
        char out[16];
        mm::base64Encode({reinterpret_cast<const uint8_t*>(v.plain), std::strlen(v.plain)}, out);
        CHECK(std::string(out) == v.coded);
    }
}

TEST_CASE("base64 decodes the RFC 4648 vectors back to their plain text") {
    for (const auto& v : kRfc4648) {
        uint8_t out[16];
        size_t n = 99;
        REQUIRE(mm::base64Decode(v.coded, out, n));
        CHECK(std::string(reinterpret_cast<char*>(out), n) == v.plain);
    }
}

TEST_CASE("base64 decodes every byte value back through an encode") {
    uint8_t in[256], back[256], n8 = 0;
    for (int i = 0; i < 256; i++) in[i] = static_cast<uint8_t>(i);
    for (size_t len = 0; len <= 256; len += 37) {
        char coded[400];
        mm::base64Encode({in, len}, coded);
        size_t n = 0;
        REQUIRE(mm::base64Decode(coded, back, n));
        CHECK(n == len);
        CHECK(std::memcmp(in, back, len) == 0);
    }
    (void)n8;
}

TEST_CASE("base64 refuses a bad length, an unknown character, misplaced padding and a buffer too small") {
    CHECK_FALSE(decodes("Zm9"));
    CHECK_FALSE(decodes("Zm9v!A=="));
    CHECK_FALSE(decodes("Zm=v"));
    CHECK_FALSE(decodes("Z==="));
    CHECK_FALSE(decodes("Zg==Zm9v"));
    CHECK_FALSE(decodes("Zm9 "));
    uint8_t small[2];
    size_t n = 0;
    CHECK_FALSE(mm::base64Decode("Zm9vYmFy", small, n));
}

// A padded group discards its spare bits, which RFC 4648 §3.5 has an encoder write as zero, so two spellings of one value are refused rather than both decoded.
TEST_CASE("a padded group with nonzero spare bits is refused") {
    uint8_t out[8];
    size_t n = 0;
    CHECK(mm::base64Decode("Zg==", out, n));
    CHECK_FALSE(mm::base64Decode("Zh==", out, n));   // "f" with a spare bit set
    CHECK(mm::base64Decode("Zm8=", out, n));
    CHECK_FALSE(mm::base64Decode("Zm9=", out, n));   // "fo" with a spare bit set
}
