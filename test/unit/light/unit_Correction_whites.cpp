/// @module Correction

/// The white LEDs of a fixture: how much of a color each one carries by its color temperature, and the color the fixture emits with them, read through apply()'s output.

#include "doctest.h"
#include "core/util/color.h"   // kelvinToRgb: the colors a die of a temperature shows
#include "light/drivers/Correction.h"

#include <cstdint>
#include <vector>

using mm::Correction;

// What a white fixture emits for one color, as the red, green and blue its dies add up to: what the eye gets, whichever dies carry it.
namespace {
struct Emitted { int r, g, b, cold, warm; };
Emitted emittedBy(Correction& c, uint8_t r, uint8_t g, uint8_t b) {
    const uint8_t src[3] = {r, g, b};
    uint8_t out[8] = {};
    c.apply(src, out, 3);
    const int cold = c.offWhite != Correction::kAbsent ? out[c.offWhite] : 0;
    const int warm = c.offWarmWhite != Correction::kAbsent ? out[c.offWarmWhite] : 0;
    const int rgb[3] = {out[c.offRed], out[c.offGreen], out[c.offBlue]};
    Emitted e{0, 0, 0, cold, warm};
    int* sum[3] = {&e.r, &e.g, &e.b};
    for (int k = 0; k < 3; k++) *sum[k] = rgb[k] + ((cold * c.coldDie.share[k] + warm * c.warmDie.share[k]) >> 8);
    return e;
}
void rebuildWhites(Correction& c, bool cold, bool warm, uint16_t coldK, uint16_t warmK, mm::WhiteMode mode) {
    using Role = mm::ChannelRole;
    c.curve = Correction::Curve::Linear;
    c.whiteMode = mode;
    c.whiteKelvin = coldK;
    c.warmWhiteKelvin = warmK;
    Role roles[5] = {Role::Red, Role::Green, Role::Blue, Role::None, Role::None};
    uint8_t n = 3;
    if (cold) roles[n++] = Role::White;
    if (warm) roles[n++] = Role::WarmWhite;
    c.rebuild(255, roles, n);
}
}   // namespace

// A white die at 6,500 K counts as red, green and blue in equal parts, so an RGBW strip left at its default gives the white it always gave.
TEST_CASE("A white LED at 6,500 K carries the smallest of red, green and blue") {
    Correction c;
    rebuildWhites(c, true, false, 6500, 2700, mm::WhiteMode::Accurate);
    CHECK(c.plainWhite);
    const Emitted e = emittedBy(c, 40, 100, 200);
    CHECK(e.cold == 40);
    CHECK(e.r == 40); CHECK(e.g == 100); CHECK(e.b == 200);
}

// A warm white strip told its temperature shows a warm white from the white LED alone, and a neutral white as that LED plus the green and blue it lacks.
TEST_CASE("A warm white LED carries a warm color whole and leaves a cold one its blue") {
    Correction c;
    rebuildWhites(c, true, false, 2700, 2700, mm::WhiteMode::Accurate);
    CHECK_FALSE(c.plainWhite);
    const uint8_t src[3] = {255, 255, 255};
    uint8_t out[4] = {};
    c.apply(src, out, 3);
    CHECK(out[3] == 255);          // the warm LED full
    CHECK(out[0] == 0);            // its red covers the color's
    CHECK(out[1] > 60);            // green and blue make up what a warm LED lacks
    CHECK(out[2] > out[1]);
    // The die's own color goes to the die: red, green and blue stay nearly dark.
    const uint8_t warmColor[3] = {255, static_cast<uint8_t>(c.coldDie.share[1] - 1), static_cast<uint8_t>(c.coldDie.share[2] - 1)};
    c.apply(warmColor, out, 3);
    CHECK(out[3] >= 250);
    CHECK(out[0] + out[1] + out[2] <= 9);
}

// A die under 1,900 K has no blue of its own, so blue is no limit on what it carries: an amber color lights an amber LED.
TEST_CASE("A white LED with no blue of its own carries a color with no blue") {
    const mm::RGB amber = mm::kelvinToRgb(1000);
    REQUIRE(amber.b == 0);
    CHECK(mm::WhiteDie::of(1000).fit(amber.r, amber.g, amber.b) >= 240);
    CHECK(mm::WhiteDie::of(1000).fit<uint8_t>(0, 0, 255) == 0);   // and a color with none of its red is none of it
}

namespace {
/// Check `c` emits one color as a plain strip under the same curve and brightness does: no channel brighter, and none more than a die's rounding darker.
void checkColorKept(Correction& c, uint8_t r, uint8_t g, uint8_t b) {
    const Emitted e = emittedBy(c, r, g, b);
    const int want[3] = {c.briLut[r], c.briLut[g], c.briLut[b]};
    CAPTURE(+r);
    CAPTURE(+g);
    CAPTURE(+b);
    CAPTURE(e.r);
    CAPTURE(e.g);
    CAPTURE(e.b);
    CHECK((e.r <= want[0] && e.g <= want[1] && e.b <= want[2] && want[0] - e.r <= 3 && want[1] - e.g <= 3 && want[2] - e.b <= 3));
}
constexpr uint8_t kLevels[] = {0, 1, 40, 128, 200, 255};
void checkEveryColorKept(Correction& c) {
    for (uint8_t r : kLevels) for (uint8_t g : kLevels) for (uint8_t b : kLevels) checkColorKept(c, r, g, b);
}
struct Light { Correction::Curve curve; uint8_t brightness; };
/// Check every color under one curve and brightness, for the cold die (1), the warm die (2) or both (3) at every pair of temperatures.
void checkEveryTemperature(const Light& light, int dies) {
    const uint16_t kelvins[] = {1000, 1500, 2000, 2700, 4000, 6500, 10000};   // 1,000 and 1,500 K both lack blue, so their split is told by the green
    for (uint16_t coldK : kelvins) for (uint16_t warmK : kelvins) {
        CAPTURE(static_cast<int>(light.curve));
        CAPTURE(+light.brightness);
        CAPTURE(dies);
        CAPTURE(coldK);
        CAPTURE(warmK);
        Correction c;
        rebuildWhites(c, dies & 1, dies & 2, coldK, warmK, mm::WhiteMode::Accurate);
        c.curve = light.curve;
        c.rebuildBrightness(light.brightness);
        checkEveryColorKept(c);
    }
}
/// The same through the 16-bit table, where a die's share rounds to 257 times what it does in 8 bits.
void checkWideColorKept(const Correction& c, uint8_t r, uint8_t g, uint8_t b) {
    const uint8_t src[3] = {r, g, b};
    const uint8_t level[3] = {r, g, b};
    uint16_t out[5] = {};
    c.applyWide(src, out, 3);
    CAPTURE(+r);
    CAPTURE(+g);
    CAPTURE(+b);
    for (int k = 0; k < 3; k++) {
        const int want = c.lut16[level[k]];
        const int sum = out[k] + ((out[3] * c.coldDie.share[k] + out[4] * c.warmDie.share[k]) >> 8);
        CAPTURE(k);
        CHECK((sum <= want && want - sum <= 3 * 257));
    }
}
}   // namespace

// Accurate moves light between LEDs and adds none: whatever the dies, their temperatures, the curve and the brightness, the fixture emits the light a plain strip emits for that color, to within the rounding of each die.
TEST_CASE("Accurate keeps every color the same, for one or two white LEDs at any temperature, curve and brightness") {
    using Curve = Correction::Curve;
    const Light lights[] = {{Curve::Linear, 255}, {Curve::Cie, 255}, {Curve::Gamma22, 255}, {Curve::Gamma28, 255}, {Curve::Cie, 90}, {Curve::Gamma22, 90}};
    for (const Light& light : lights) for (int dies = 1; dies <= 3; dies++) checkEveryTemperature(light, dies);
}

// A wide output runs the same split at 16 bits, so a PWM light or a 16-bit fixture keeps the color as closely as its dies' shares allow.
TEST_CASE("Accurate keeps every color the same on a 16-bit output") {
    const uint16_t kelvins[] = {1000, 2700, 4000, 6500, 10000};
    for (uint16_t coldK : kelvins) for (uint16_t warmK : kelvins) {
        CAPTURE(coldK);
        CAPTURE(warmK);
        Correction c;
        std::vector<uint16_t> table(256);
        c.lut16 = table.data();
        c.wide = true;
        rebuildWhites(c, true, true, coldK, warmK, mm::WhiteMode::Accurate);
        c.curve = Correction::Curve::Cie;
        c.rebuildBrightness(255);
        for (uint8_t r : kLevels) for (uint8_t g : kLevels) for (uint8_t b : kLevels) checkWideColorKept(c, r, g, b);
    }
}

// A fixture with a cold and a warm white LED shares a color between them by its warmth: a cold white on the cold LED, a warm white on the warm one, between them both, and a saturated color leaves both dark.
TEST_CASE("Two white LEDs share a color by its warmth") {
    Correction c;
    rebuildWhites(c, true, true, 6500, 2700, mm::WhiteMode::Accurate);
    const Emitted cold = emittedBy(c, 255, 255, 255);
    CHECK(cold.cold == 255); CHECK(cold.warm == 0);
    const mm::RGB w = mm::kelvinToRgb(2700);
    const Emitted warm = emittedBy(c, w.r, w.g, w.b);
    CHECK(warm.warm >= 250); CHECK(warm.cold <= 3);
    const mm::RGB m = mm::kelvinToRgb(4000);
    const Emitted mid = emittedBy(c, m.r, m.g, m.b);
    CHECK(mid.warm > 60); CHECK(mid.cold > 60);
    const Emitted red = emittedBy(c, 255, 0, 0);
    CHECK(red.warm == 0); CHECK(red.cold == 0);
    // Colder than the cold LED is the cold LED's alone, warmer than the warm one the warm LED's alone.
    const mm::RGB ice = mm::kelvinToRgb(10000);
    CHECK(emittedBy(c, ice.r, ice.g, ice.b).warm == 0);
    const mm::RGB candle = mm::kelvinToRgb(2000);
    CHECK(emittedBy(c, candle.r, candle.g, candle.b).cold == 0);
}

// Two white LEDs set to one temperature are one color, which they share evenly.
TEST_CASE("Two white LEDs of one temperature share the light evenly") {
    Correction c;
    rebuildWhites(c, true, true, 4000, 4000, mm::WhiteMode::Accurate);
    const Emitted e = emittedBy(c, 200, 200, 200);
    CHECK(e.cold == e.warm);
    CHECK(e.cold > 0);
}

// Min adds the white LEDs on top of the color and None keeps them dark, at any temperature.
TEST_CASE("Min leaves red, green and blue as drawn and None keeps both white LEDs dark") {
    Correction c;
    rebuildWhites(c, true, true, 6500, 2700, mm::WhiteMode::Min);
    const uint8_t src[3] = {200, 180, 120};
    uint8_t out[5] = {};
    c.apply(src, out, 3);
    CHECK(out[0] == 200); CHECK(out[1] == 180); CHECK(out[2] == 120);
    CHECK(out[3] + out[4] > 0);
    rebuildWhites(c, true, true, 6500, 2700, mm::WhiteMode::None);
    uint8_t stale[5] = {0, 0, 0, 77, 88};
    c.apply(src, stale, 3);
    CHECK(stale[3] == 0); CHECK(stale[4] == 0);
}

