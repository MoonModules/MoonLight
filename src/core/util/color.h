#pragma once

#include <algorithm>
#include <cstdint>

namespace mm {

/// One light's color, the three channels every effect writes.
struct RGB {
    uint8_t r;   ///< red
    uint8_t g;   ///< green
    uint8_t b;   ///< blue
};

/// Integer HSV to RGB, the hue circle mapped onto six sectors.
constexpr RGB hsvToRgb(uint8_t h, uint8_t s, uint8_t v) {
    if (s == 0) return {v, v, v};

    // Scale hue to 0-1535 (6 sectors * 256)
    uint16_t hue = static_cast<uint16_t>(h) * 6;
    uint8_t sector = static_cast<uint8_t>(hue >> 8);    // 0-5
    uint8_t frac = static_cast<uint8_t>(hue & 0xFF);    // 0-255 within sector

    // The three partial values a sector interpolates between.
    uint8_t p = static_cast<uint8_t>((static_cast<uint16_t>(v) * (255 - s)) >> 8);
    uint8_t q = static_cast<uint8_t>((static_cast<uint16_t>(v) * (255 - ((static_cast<uint16_t>(s) * frac) >> 8))) >> 8);
    uint8_t t = static_cast<uint8_t>((static_cast<uint16_t>(v) * (255 - ((static_cast<uint16_t>(s) * (255 - frac)) >> 8))) >> 8);

    switch (sector) {
        case 0:  return {v, t, p};
        case 1:  return {q, v, p};
        case 2:  return {p, v, t};
        case 3:  return {p, q, v};
        case 4:  return {t, p, v};
        default: return {v, p, q};
    }
}

/// Integer RGB → (hue 0..359, saturation 0..255).
constexpr void rgbToHueSat(uint8_t r, uint8_t g, uint8_t b, uint16_t& hue, uint16_t& sat) {
    const uint8_t mx = std::max(r, std::max(g, b));
    const uint8_t mn = std::min(r, std::min(g, b));
    const uint8_t delta = static_cast<uint8_t>(mx - mn);
    if (delta == 0 || mx == 0) { hue = 0; sat = 0; return; }
    sat = static_cast<uint16_t>((static_cast<uint32_t>(delta) * 255) / mx);
    int32_t h;
    if (mx == r)      h = 60 * (static_cast<int32_t>(g) - b) / delta;
    else if (mx == g) h = 120 + 60 * (static_cast<int32_t>(b) - r) / delta;
    else              h = 240 + 60 * (static_cast<int32_t>(r) - g) / delta;
    if (h < 0) h += 360;
    hue = static_cast<uint16_t>(h % 360);
}

/// Scale a channel by a fraction, corrected so a full scale returns the value unchanged.
constexpr uint8_t scale8(uint8_t val, uint8_t scale) {
    return static_cast<uint8_t>(((static_cast<uint16_t>(val) * static_cast<uint16_t>(scale)) + 1 + ((static_cast<uint16_t>(val) * static_cast<uint16_t>(scale)) >> 8)) >> 8);
}

/// Scale a color's three channels by one fraction: a level applied to a hue.
constexpr RGB scale8(RGB c, uint8_t scale) { return RGB{scale8(c.r, scale), scale8(c.g, scale), scale8(c.b, scale)}; }

/// The blackbody locus in sRGB from 1,000 K at every 500 K up to 10,000 K, after Mitchell Charity, "What color is a blackbody?" (2001, the 10° observer).
inline constexpr uint8_t kBlackbody[][3] = {
    {255, 56, 0},    {255, 109, 0},   {255, 137, 18},  {255, 161, 72},  {255, 180, 107}, {255, 196, 137}, {255, 209, 163},
    {255, 219, 186}, {255, 228, 206}, {255, 236, 224}, {255, 243, 239}, {255, 249, 253}, {245, 243, 255}, {235, 238, 255},
    {227, 233, 255}, {220, 229, 255}, {214, 225, 255}, {208, 222, 255}, {204, 219, 255}};
inline constexpr uint16_t kKelvinMin = 1000, kKelvinStep = 500;
inline constexpr uint16_t kKelvinMax = kKelvinMin + kKelvinStep * (sizeof(kBlackbody) / sizeof(kBlackbody[0]) - 1);

/// A color temperature as the color of a blackbody that hot, blended between the two table entries around it; a temperature outside the table takes its nearest end.
constexpr RGB kelvinToRgb(uint16_t kelvin) {
    const uint16_t k = kelvin < kKelvinMin ? kKelvinMin : kelvin > kKelvinMax ? kKelvinMax : kelvin;
    const uint16_t i = static_cast<uint16_t>((k - kKelvinMin) / kKelvinStep);
    if (k == kKelvinMax) return RGB{kBlackbody[i][0], kBlackbody[i][1], kBlackbody[i][2]};
    const int32_t frac = (k - kKelvinMin) % kKelvinStep;
    const uint8_t* a = kBlackbody[i];
    const uint8_t* b = kBlackbody[i + 1];
    return RGB{static_cast<uint8_t>(a[0] + (b[0] - a[0]) * frac / kKelvinStep),
               static_cast<uint8_t>(a[1] + (b[1] - a[1]) * frac / kKelvinStep),
               static_cast<uint8_t>(a[2] + (b[2] - a[2]) * frac / kKelvinStep)};
}

} // namespace mm
