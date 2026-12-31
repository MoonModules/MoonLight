/// @module Color

#include "doctest.h"
#include "core/util/color.h"

// Hue 0 is pure red.
TEST_CASE("hsvToRgb red at h=0") {
    auto c = mm::hsvToRgb(0, 255, 255);
    CHECK(c.r == 255);
    CHECK(c.g == 0);
    CHECK(c.b == 0);
}

// Hue 85 (one third round the wheel) is pure green; a sliver of red is tolerated since 85 is approximate, not exact.
TEST_CASE("hsvToRgb near-green at h=85") {
    auto c = mm::hsvToRgb(85, 255, 255);
    CHECK(c.r < 5);
    CHECK(c.g == 255);
    CHECK(c.b == 0);
}

// Hue 170 (two thirds round) is pure blue.
TEST_CASE("hsvToRgb near-blue at h=170") {
    auto c = mm::hsvToRgb(170, 255, 255);
    CHECK(c.r == 0);
    CHECK(c.g < 10);
    CHECK(c.b == 255);
}

// Zero saturation produces a grey of the given value, regardless of hue.
TEST_CASE("hsvToRgb white when saturation is zero") {
    auto white = mm::hsvToRgb(0, 0, 255);
    CHECK(white.r == 255);
    CHECK(white.g == 255);
    CHECK(white.b == 255);

    auto gray = mm::hsvToRgb(128, 0, 128);
    CHECK(gray.r == 128);
    CHECK(gray.g == 128);
    CHECK(gray.b == 128);
}

// Zero value is black, regardless of hue or saturation.
TEST_CASE("hsvToRgb black when value is zero") {
    auto black = mm::hsvToRgb(0, 255, 0);
    CHECK(black.r == 0);
    CHECK(black.g == 0);
    CHECK(black.b == 0);
}

// A hue between the cardinal points blends two channels (here: orange = red + green).
TEST_CASE("hsvToRgb produces color at intermediate hue") {
    auto c = mm::hsvToRgb(42, 255, 255);
    CHECK(c.r > 0);
    CHECK(c.g > 0);
    CHECK(c.b == 0);
}

// `hsvToRgb` is `constexpr` — evaluable at compile time.
TEST_CASE("hsvToRgb is constexpr") {
    constexpr auto c = mm::hsvToRgb(0, 255, 255);
    static_assert(c.r == 255);
    static_assert(c.g == 0);
    static_assert(c.b == 0);
}

// `scale8(v, f)` multiplies two 8-bit values and returns 8 bits. Factor 255 is identity, factor 0 zeroes, factor 128 halves (within integer rounding).
TEST_CASE("scale8") {
    CHECK(mm::scale8(255, 255) == 255);
    CHECK(mm::scale8(255, 0) == 0);
    CHECK(mm::scale8(0, 255) == 0);
    CHECK(mm::scale8(255, 128) == 128);
    CHECK(mm::scale8(128, 128) == 64);
}

// `scale8` is also `constexpr`.
TEST_CASE("scale8 is constexpr") {
    constexpr auto v = mm::scale8(255, 128);
    static_assert(v == 128);
}

// A color temperature reads as the blackbody's color: a table entry exactly, a blend between two entries, and the nearest end outside the table.
TEST_CASE("kelvinToRgb gives a blackbody's color, warm low and cold high") {
    const auto same = [](mm::RGB c, uint8_t r, uint8_t g, uint8_t b) { return c.r == r && c.g == g && c.b == b; };
    CHECK(same(mm::kelvinToRgb(3000), 255, 180, 107));
    CHECK(same(mm::kelvinToRgb(6500), 255, 249, 253));
    CHECK(same(mm::kelvinToRgb(2750), 255, 170, 89));     // halfway between 2,500 K (255, 161, 72) and 3,000 K
    CHECK(same(mm::kelvinToRgb(0), 255, 56, 0));          // below the table: its warm end
    CHECK(same(mm::kelvinToRgb(65535), 204, 219, 255));   // above the table: its cold end
    // Blue only rises with the temperature and red only falls, across the whole table.
    mm::RGB last = mm::kelvinToRgb(mm::kKelvinMin);
    for (uint32_t k = mm::kKelvinMin; k <= mm::kKelvinMax; k += 10) {
        const mm::RGB c = mm::kelvinToRgb(static_cast<uint16_t>(k));
        CHECK(c.b >= last.b);
        CHECK(c.r <= last.r);
        last = c;
    }
}
