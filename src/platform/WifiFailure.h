#pragma once

/// Why a WiFi join failed, read from the radio's disconnect reason, shared by the app and MoonBase so both name a failure in the same words.

#include <cstdint>

#include "platform/nonblocking.h"   // MM_NONBLOCKING: the radio's event handler calls it

namespace mm {

/// The disconnect reasons the mapping reads: IEEE 802.11 codes below 200, Espressif's own from 200 (esp_wifi_types_generic.h, which the ESP32 platform asserts against).
namespace wifireason {
constexpr uint8_t kAuthExpire = 2;                // no answer to the authentication request
constexpr uint8_t kFourWayTimeout = 15;           // the key exchange stopped: the password
constexpr uint8_t kBeaconTimeout = 200;           // the access point went quiet
constexpr uint8_t kNoApFound = 201;               // no access point with that name
constexpr uint8_t kAuthFail = 202;                // the access point refused the authentication
constexpr uint8_t kHandshakeTimeout = 204;        // the key exchange stopped: the password
constexpr uint8_t kConnectionFail = 205;          // the connection attempt went unanswered
constexpr uint8_t kNoApCompatibleSecurity = 210;  // the network wants a password other than the one given
constexpr uint8_t kNoApAuthmodeThreshold = 211;   // the network's security is below the one the password implies
}  // namespace wifireason

/// Why the station's last join attempt failed.
enum class WifiFailure : uint8_t { None, WrongPassword, NotFound, NoAnswer, Other };

/// The failure a disconnect reason means.
inline WifiFailure wifiFailureFor(uint8_t reason) MM_NONBLOCKING {
    namespace r = wifireason;
    switch (reason) {
        case r::kAuthFail: case r::kHandshakeTimeout: case r::kFourWayTimeout:
        case r::kNoApCompatibleSecurity: case r::kNoApAuthmodeThreshold: return WifiFailure::WrongPassword;
        case r::kNoApFound: return WifiFailure::NotFound;
        // The board's frames went unheard: out of range, or a board that garbles at full power and needs a TX power cap.
        case r::kAuthExpire: case r::kBeaconTimeout: case r::kConnectionFail: return WifiFailure::NoAnswer;
        default: return WifiFailure::Other;
    }
}

/// The failure in a user's words, short enough to follow a network name on one line.
inline const char* wifiFailureText(WifiFailure f) MM_NONBLOCKING {
    switch (f) {
        case WifiFailure::WrongPassword: return "check the password, security and signal";   // a refused or stalled key exchange: a wrong password, a security mismatch or a weak signal
        case WifiFailure::NotFound:      return "network not found (2.4 GHz only)";
        case WifiFailure::NoAnswer:      return "no answer: weak signal, or lower the TX power";
        default:                         return "could not join";
    }
}

}  // namespace mm
