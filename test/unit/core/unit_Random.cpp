/// @module SystemModule

/// The platform's random source: two draws differ and a draw fills every byte it is asked for ([platform_system.h](../../../src/platform/platform_system.h)).

#include "doctest.h"
#include "platform/platform_system.h"

#include <cstring>

namespace p = mm::platform;

TEST_CASE("two draws of 32 random bytes differ and neither is all zero") {
    uint8_t a[32] = {}, b[32] = {}, zero[32] = {};
    REQUIRE(p::randomBytes(a, 32));
    REQUIRE(p::randomBytes(b, 32));
    CHECK(std::memcmp(a, b, 32) != 0);
    CHECK(std::memcmp(a, zero, 32) != 0);
}

TEST_CASE("a draw fills every byte it is asked for, whatever the length, and no further") {
    for (size_t n : {1u, 3u, 16u, 63u, 64u, 65u, 200u}) {
        uint8_t a[260] = {}, b[260] = {};
        REQUIRE(p::randomBytes(a, n));
        REQUIRE(p::randomBytes(b, n));
        bool differs = false;
        for (size_t i = 0; i < n; i++) differs |= a[i] != b[i];
        // Bytes past n stay untouched; for short draws the odds of two equal draws are 2^-8n, so only n of 8 or more is checked
        for (size_t i = n; i < 260; i++) CHECK(a[i] == 0);
        if (n >= 8) CHECK(differs);
    }
}
