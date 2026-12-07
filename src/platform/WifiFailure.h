#pragma once

/// Why a WiFi join failed, read from the radio's disconnect reason, shared by the app and MoonBase so both name a failure in the same words.

#include <cstdint>

#include "platform/nonblocking.h"   // MM_NONBLOCKING: the radio's event handler calls it

namespace mm {

/// The disconnect reasons the mapping reads: IEEE 802.11 codes below 200, Espressif's own from 200 (esp_wifi_types_generic.h, which the ESP32 platform asserts against).
namespace wifireason {
constexpr uint8_t kAuthExpire = 2;                // no answer to the authentication request
constexpr uint8_t kAssocLeave = 8;                // the station left on purpose: a stop or a switch to another network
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

/// Each reason the mapping knows and the failure it means; any other reason is Other.
struct WifiReasonFailure { uint8_t reason; WifiFailure failure; };
inline constexpr WifiReasonFailure kWifiReasonFailures[] = {
    {wifireason::kAuthFail, WifiFailure::WrongPassword},           {wifireason::kHandshakeTimeout, WifiFailure::WrongPassword},
    {wifireason::kFourWayTimeout, WifiFailure::WrongPassword},     {wifireason::kNoApCompatibleSecurity, WifiFailure::WrongPassword},
    {wifireason::kNoApAuthmodeThreshold, WifiFailure::WrongPassword},
    {wifireason::kNoApFound, WifiFailure::NotFound},
    {wifireason::kAuthExpire, WifiFailure::NoAnswer}, {wifireason::kBeaconTimeout, WifiFailure::NoAnswer}, {wifireason::kConnectionFail, WifiFailure::NoAnswer},   // unheard: out of range, or a board needing a TX power cap
    {wifireason::kAssocLeave, WifiFailure::None},   // the device's own doing, which no handler records
};

/// The failure a disconnect reason means.
inline WifiFailure wifiFailureFor(uint8_t reason) MM_NONBLOCKING {
    for (const WifiReasonFailure& m : kWifiReasonFailures)
        if (m.reason == reason) return m.failure;
    return WifiFailure::Other;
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
