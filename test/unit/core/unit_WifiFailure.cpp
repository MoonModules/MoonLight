/// @module WiFiModule

/// Why a WiFi join failed, from the radio's disconnect reason: the mapping the app's WiFi card and MoonBase's recovery page share ([WifiFailure.h](../../../src/platform/WifiFailure.h)).

#include "doctest.h"
#include "platform/WifiFailure.h"

#include <cstring>

using mm::WifiFailure;
using mm::wifiFailureFor;
namespace r = mm::wifireason;

// An authentication request that goes unanswered is a board the access point cannot hear: out of range, or one that needs a TX power cap.
TEST_CASE("an unanswered authentication reads as no answer, pointing at the signal and the TX power") {
    CHECK(wifiFailureFor(r::kAuthExpire) == WifiFailure::NoAnswer);
    CHECK(wifiFailureFor(r::kBeaconTimeout) == WifiFailure::NoAnswer);
    CHECK(wifiFailureFor(r::kConnectionFail) == WifiFailure::NoAnswer);
    CHECK(std::strstr(mm::wifiFailureText(WifiFailure::NoAnswer), "TX power") != nullptr);
}

// A key exchange that stops, a refused authentication or a security mismatch are what a wrong password looks like from the station.
TEST_CASE("a refused or stalled key exchange names the password, the security and the signal as causes") {
    for (uint8_t reason : {r::kAuthFail, r::kHandshakeTimeout, r::kFourWayTimeout, r::kNoApCompatibleSecurity, r::kNoApAuthmodeThreshold})
        CHECK(wifiFailureFor(reason) == WifiFailure::WrongPassword);
    CHECK(std::strcmp(mm::wifiFailureText(WifiFailure::WrongPassword), "check the password, security and signal") == 0);
}

TEST_CASE("no access point with the name reads as network not found, naming the 2.4 GHz band") {
    CHECK(wifiFailureFor(r::kNoApFound) == WifiFailure::NotFound);
    CHECK(std::strstr(mm::wifiFailureText(WifiFailure::NotFound), "2.4 GHz") != nullptr);
}

TEST_CASE("any other reason reads as could not join") {
    CHECK(wifiFailureFor(1) == WifiFailure::Other);
    CHECK(std::strcmp(mm::wifiFailureText(WifiFailure::Other), "could not join") == 0);
    CHECK(std::strcmp(mm::wifiFailureText(WifiFailure::None), "could not join") == 0);
}

// MoonBase writes "WiFi <name>: <why>" into a 96-byte status, and a network name holds up to 32 bytes.
TEST_CASE("every failure's words fit beside the longest network name in MoonBase's status") {
    for (WifiFailure f : {WifiFailure::None, WifiFailure::WrongPassword, WifiFailure::NotFound, WifiFailure::NoAnswer, WifiFailure::Other})
        CHECK(std::strlen("WiFi : ") + 32 + std::strlen(mm::wifiFailureText(f)) < 96);
}

// The station's own stop ends with a leave, which would replace the network's verdict on MoonBase's page.
TEST_CASE("a deliberate leave reads as no failure, so a handler keeps the verdict it had") {
    CHECK(wifiFailureFor(r::kAssocLeave) == WifiFailure::None);
}
