/// The Teensy's random source and device key: the i.MX RT1062 TRNG, and 32 bytes of the core's EEPROM emulation.

#include "platform/platform_system.h"

#include <Arduino.h>
#include <avr/eeprom.h>   // the core's EEPROM emulation: the device key

#include <cstring>

namespace mm::platform {

// The i.MX RT1062 TRNG brought up once, as PJRC's Entropy library does it: program mode, the reference manual's statistical limits, then run mode with sample mode 2 and the first batch discarded.
static void trngStart() {
    static bool started = false;
    if (started) return;
    started = true;
    CCM_CCGR6 |= CCM_CCGR6_TRNG(CCM_CCGR_ON);
    TRNG_MCTL = TRNG_MCTL_RST_DEF | TRNG_MCTL_PRGM;
    TRNG_SCMISC = TRNG_SCMISC_RTY_CT(TRNG_DEFAULT_RETRY_COUNT) | TRNG_SCMISC_LRUN_MAX(TRNG_DEFAULT_RUN_MAX_LIMIT);
    TRNG_SCML = TRNG_SCML_MONO_MAX(TRNG_DEFAULT_MONOBIT_MAXIMUM) | TRNG_SCML_MONO_RNG(TRNG_DEFAULT_MONOBIT_MAXIMUM - TRNG_DEFAULT_MONOBIT_MINIMUM);
    TRNG_SCR1L = TRNG_SCR1L_RUN1_MAX(TRNG_DEFAULT_RUNBIT1_MAXIMUM) | TRNG_SCR1L_RUN1_RNG(TRNG_DEFAULT_RUNBIT1_MAXIMUM - TRNG_DEFAULT_RUNBIT1_MINIMUM);
    TRNG_SCR2L = TRNG_SCR2L_RUN2_MAX(TRNG_DEFAULT_RUNBIT2_MAXIMUM) | TRNG_SCR2L_RUN2_RNG(TRNG_DEFAULT_RUNBIT2_MAXIMUM - TRNG_DEFAULT_RUNBIT2_MINIMUM);
    TRNG_SCR3L = TRNG_SCR3L_RUN3_MAX(TRNG_DEFAULT_RUNBIT3_MAXIMUM) | TRNG_SCR3L_RUN3_RNG(TRNG_DEFAULT_RUNBIT3_MAXIMUM - TRNG_DEFAULT_RUNBIT3_MINIMUM);
    TRNG_SCR4L = TRNG_SCR4L_RUN4_MAX(TRNG_DEFAULT_RUNBIT4_MAXIMUM) | TRNG_SCR4L_RUN4_RNG(TRNG_DEFAULT_RUNBIT4_MAXIMUM - TRNG_DEFAULT_RUNBIT4_MINIMUM);
    TRNG_SCR5L = TRNG_SCR5L_RUN5_MAX(TRNG_DEFAULT_RUNBIT5_MAXIMUM) | TRNG_SCR5L_RUN5_RNG(TRNG_DEFAULT_RUNBIT5_MAXIMUM - TRNG_DEFAULT_RUNBIT5_MINIMUM);
    TRNG_SCR6PL = TRNG_SCR6PL_RUN6P_MAX(TRNG_DEFAULT_RUNBIT6PLUS_MAXIMUM) | TRNG_SCR6PL_RUN6P_RNG(TRNG_DEFAULT_RUNBIT6PLUS_MAXIMUM - TRNG_DEFAULT_RUNBIT6PLUS_MINIMUM);
    TRNG_PKRMAX = TRNG_DEFAULT_POKER_MAXIMUM;
    TRNG_PKRRNG = TRNG_DEFAULT_POKER_MAXIMUM - TRNG_DEFAULT_POKER_MINIMUM;
    TRNG_FRQMAX = TRNG_DEFAULT_FREQUENCY_MAXIMUM;
    TRNG_FRQMIN = TRNG_DEFAULT_FREQUENCY_MINIMUM;
    TRNG_SDCTL = TRNG_SDCTL_ENT_DLY(TRNG_DEFAULT_ENTROPY_DELAY) | TRNG_SDCTL_SAMP_SIZE(TRNG_DEFAULT_SAMPLE_SIZE);
    TRNG_SBLIM = TRNG_DEFAULT_SPARSE_BIT_LIMIT;
    TRNG_MCTL = TRNG_MCTL_SAMP_MODE(2);
    (void)TRNG_ENT15;   // discard any stale batch
}

// Wait for the next batch of entropy words, clearing an error, which restarts the run; false after 500 ms, about ten runs.
static bool trngReady() {
    const uint32_t start = millis();
    while (!(TRNG_MCTL & TRNG_MCTL_ENT_VAL)) {
        if (millis() - start > 500) return false;
        if (TRNG_MCTL & TRNG_MCTL_ERR) TRNG_MCTL |= TRNG_MCTL_ERR;   // write one to clear
    }
    return true;
}

bool randomBytes(uint8_t* out, size_t n) {
    trngStart();
    while (n) {
        if (!trngReady()) return false;
        uint32_t batch[16];
        volatile uint32_t* words = &TRNG_ENT0;
        for (int i = 0; i < 16; i++) batch[i] = words[i];   // each word read once; ENT15, read last, releases the next batch
        const size_t take = n < sizeof(batch) ? n : sizeof(batch);
        std::memcpy(out, batch, take);
        out += take;
        n -= take;
    }
    return true;
}

// EEPROM bytes 1040 to 1072 hold the device key: a magic byte, then 32 key bytes; the 4.1's emulation has 4,284 bytes (E2END) and an erased one reads 0xFF.
constexpr uintptr_t kKeyAddr = 1040;
constexpr uint8_t kKeyMagic = 0x4B;

bool deviceSecretKey(uint8_t out[32]) {
    auto* const at = reinterpret_cast<uint8_t*>(kKeyAddr);
    if (eeprom_read_byte(at) == kKeyMagic) {
        eeprom_read_block(out, at + 1, 32);
        return true;
    }
    if (!randomBytes(out, 32)) return false;
    eeprom_write_block(out, at + 1, 32);
    eeprom_write_byte(at, kKeyMagic);   // last, so a cut write reads as absent
    return true;
}

}  // namespace mm::platform
