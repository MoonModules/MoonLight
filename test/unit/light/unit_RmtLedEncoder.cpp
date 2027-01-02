/// @module RmtLedDriver
/// @also Correction

#include "doctest.h"
#include "light/drivers/RmtSymbol.h"
#include "platform/RmtRefill.h"
#include "light/drivers/Correction.h"
#include "correction_presets.h"

#include <cstdint>

// The host pins the LED wire format: makeRmtSymbol's word layout, Correction's channel order, and the byte expansion the high-priority refill runs on the chip, called here as it is there.

namespace {

// One light's wire bytes through the refill's own expansion, into a half-block that holds exactly them.
void expand(const uint8_t* wire, uint8_t channels, uint16_t t0h, uint16_t t1h,
            uint16_t period, uint32_t* out) {
    const uint32_t sym0 = mm::makeRmtSymbol(t0h, 1, static_cast<uint16_t>(period - t0h), 0);
    const uint32_t sym1 = mm::makeRmtSymbol(t1h, 1, static_cast<uint16_t>(period - t1h), 0);
    mm::platform::detail::rmtFillHalf(wire, wire + channels, out, channels * 8u, sym0, sym1);
}

// Default WS2812B timing at a 40 MHz / 25 ns-per-tick RMT resolution: t0h 350 ns -> 14 ticks,  t1h 700 ns -> 28 ticks,  period 1250 ns -> 50 ticks.
constexpr uint16_t T0H = 14;
constexpr uint16_t T1H = 28;
constexpr uint16_t PERIOD = 50;

// Decode a symbol word back to its two (level, duration) halves for assertions.
struct Half { uint8_t level; uint16_t duration; };
Half low16(uint32_t s)  { return { static_cast<uint8_t>((s >> 15) & 1), static_cast<uint16_t>(s & 0x7FFF) }; }
Half high16(uint32_t s) { return { static_cast<uint8_t>((s >> 31) & 1), static_cast<uint16_t>((s >> 16) & 0x7FFF) }; }

// Assert one symbol is a correct WS2812 bit: HIGH for `highTicks`, then LOW for (PERIOD - highTicks).
void checkBit(uint32_t sym, uint16_t highTicks) {
    Half h0 = low16(sym);
    Half h1 = high16(sym);
    CHECK(h0.level == 1);
    CHECK(h0.duration == highTicks);
    CHECK(h1.level == 0);
    CHECK(h1.duration == static_cast<uint16_t>(PERIOD - highTicks));
}

} // namespace

TEST_CASE("wire bytes expand MSB-first, 0 and 1 bits get the right pulse widths") {
    // 0xA5 = 1010 0101, MSB first.
    const uint8_t wire[1] = {0xA5};
    uint32_t out[8] = {};
    expand(wire, 1, T0H, T1H, PERIOD, out);

    const uint8_t bits[8] = {1, 0, 1, 0, 0, 1, 0, 1};  // MSB..LSB of 0xA5
    for (int i = 0; i < 8; i++) {
        checkBit(out[i], bits[i] ? T1H : T0H);
    }
}

TEST_CASE("a light's channels go out in wire-byte order, 8 bits each") {
    // One light of `channels` wire bytes: byte 0, then byte 1, then byte 2, eight bits each.
    const uint8_t wire[3] = {0xFF, 0x00, 0x80};  // byte0 all-ones, byte1 zero, byte2 MSB set
    uint32_t out[24] = {};
    expand(wire, 3, T0H, T1H, PERIOD, out);

    checkBit(out[0], T1H);   // byte0 MSB = 1
    checkBit(out[7], T1H);   // byte0 LSB = 1 (0xFF)
    checkBit(out[8], T0H);   // byte1 MSB = 0 (0x00)
    checkBit(out[15], T0H);  // byte1 LSB = 0
    checkBit(out[16], T1H);  // byte2 MSB = 1 (0x80)
    checkBit(out[17], T0H);  // byte2 bit 1 = 0
}

TEST_CASE("GRB ordering comes from Correction: the driver ships whatever bytes it produced") {
    // Correction's GRB preset turns logical red (255,0,0) into wire bytes (0,255,0), green first, so the first 8 symbols are all 0s and the second 8 all 1s.
    mm::Correction c;
    mm::rebuildFromPreset(c, 255, mm::PresetOrder::GRB);   // full brightness, GRB
    const uint8_t logicalRed[3] = {255, 0, 0};
    uint8_t wire[4] = {};
    c.apply(logicalRed, wire, 3);              // -> GRB: {0, 255, 0}

    uint32_t out[24] = {};
    expand(wire, c.outChannels, T0H, T1H, PERIOD, out);

    for (int i = 0; i < 8; i++)  checkBit(out[i], T0H);       // G byte = 0x00
    for (int i = 8; i < 16; i++) checkBit(out[i], T1H);       // R byte = 0xFF
    for (int i = 16; i < 24; i++) checkBit(out[i], T0H);      // B byte = 0x00
}

TEST_CASE("an RGBW preset puts four bytes per light on the wire") {
    mm::Correction c;
    mm::rebuildFromPreset(c, 255, mm::PresetOrder::GRBW);  // 4 output channels
    CHECK(c.outChannels == 4);
    const uint8_t logical[3] = {10, 20, 30};
    uint8_t wire[4] = {};
    c.apply(logical, wire, 3);

    uint32_t out[32] = {};
    expand(wire, c.outChannels, T0H, T1H, PERIOD, out);
    // 4 channels * 8 bits = 32 symbols; spot-check the last symbol is a valid bit.
    Half h0 = low16(out[31]);
    CHECK(h0.level == 1);
    CHECK((h0.duration == T0H || h0.duration == T1H));
}

TEST_CASE("a frame that ends inside a half-block is closed by the end marker") {
    const uint8_t wire[2] = {0xFF, 0x00};
    uint32_t half[32];
    for (uint32_t& w : half) w = 0xDEADBEEF;
    const uint8_t* next = mm::platform::detail::rmtFillHalf(wire, wire + 2, half, 32, 0x11111111, 0x22222222);

    CHECK(next == wire + 2);                 // the whole frame is taken
    CHECK(half[15] == 0x11111111);           // the last data symbol
    CHECK(half[16] == 0);                    // the end of the transmission
    CHECK(half[17] == 0xDEADBEEF);           // and the rest of the half stays as it was
}

TEST_CASE("a frame longer than a half-block continues in the next half where it stopped") {
    const uint8_t wire[6] = {0x80, 0x00, 0x00, 0x00, 0x01, 0xFF};
    uint32_t half[32] = {};
    const uint8_t* next = mm::platform::detail::rmtFillHalf(wire, wire + 6, half, 32, 1, 2);
    CHECK(next == wire + 4);                 // four bytes fill 32 symbols
    CHECK(half[0] == 2);                     // 0x80's first bit
    CHECK(half[31] == 1);                    // a full half carries data to its last symbol

    next = mm::platform::detail::rmtFillHalf(next, wire + 6, half, 32, 1, 2);
    CHECK(next == wire + 6);
    CHECK(half[7] == 2);                     // 0x01's last bit
    CHECK(half[15] == 2);                    // 0xFF's last bit
    CHECK(half[16] == 0);                    // then the end marker
}

TEST_CASE("a frame that ends on a half-block boundary gets its end marker at the start of the next half") {
    const uint8_t wire[4] = {0xFF, 0xFF, 0xFF, 0xFF};
    uint32_t half[32] = {};
    const uint8_t* next = mm::platform::detail::rmtFillHalf(wire, wire + 4, half, 32, 1, 2);
    CHECK(next == wire + 4);
    CHECK(half[31] == 2);                    // the half is all data

    uint32_t second[32];
    for (uint32_t& w : second) w = 0xDEADBEEF;
    next = mm::platform::detail::rmtFillHalf(next, wire + 4, second, 32, 1, 2);
    CHECK(next == wire + 4);
    CHECK(second[0] == 0);                   // the refill after the last byte writes the end alone
    CHECK(second[1] == 0xDEADBEEF);
}
