/// The Teensy's random source and device key: the i.MX RT1062 TRNG through QNEthernet's driver, and 32 bytes of the core's EEPROM emulation.

#include "platform/platform_system.h"

#include <Arduino.h>
#include <avr/eeprom.h>   // the core's EEPROM emulation: the device key
#include <qnethernet/entropy/entropy.h>   // trng_data: the TRNG driver QNEthernet already runs

#include <cstring>

namespace mm::platform {

bool randomBytes(uint8_t* out, size_t n) {
    // The i.MX RT1062 TRNG through QNEthernet's driver, the one that already owns it on this board: one register setup, and a short count on a generation error.
    if (!qindesign::entropy::trng_is_started()) qindesign::entropy::trng_init();
    return qindesign::entropy::trng_data(out, n) == n;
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
    // Read back before the marker, since the emulation's writes return no status: the marker only ever marks the key that was used.
    uint8_t back[32];
    eeprom_read_block(back, at + 1, 32);
    if (std::memcmp(back, out, 32) != 0) return false;
    eeprom_write_byte(at, kKeyMagic);   // last, so a cut write reads as absent
    return true;
}

}  // namespace mm::platform
