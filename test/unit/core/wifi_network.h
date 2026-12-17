#pragma once

/// The station-side test fixtures the NetworkModule unit tests share: a network module with its WiFi card, frozen time, an mDNS responder over WiFi, and the device joined to "home".

#include "core/system/NetworkModule.h"
#include "core/system/WiFiModule.h"
#include "platform/platform_clock.h"   // setTestNowMs
#include "platform/platform_net.h"   // setTestDeviceNetwork, setTestWifiStaAvailable, setTestMdnsAvailable
#include "platform/host/host_mdns.h"   // setHostMdns
#include "doctest.h"

#include <cstring>
#include <string>

/// A network module with its station child, as main wires them.
struct WiFiNetwork {
    mm::NetworkModule net;   ///< the module under test
    mm::WiFiModule wifi;     ///< its station card

    /// Wire the card under the module, on the fakes alone: the test machine's own network stays out.
    WiFiNetwork() {
        mm::platform::setTestDeviceNetwork(false);
        net.addChild(&wifi);
        net.setWiFi(&wifi);
    }
    /// Unwire the card, which is a member and not the tree's to free.
    ~WiFiNetwork() { net.removeChild(&wifi); mm::platform::setTestDeviceNetwork(true); }
};

/// Frozen time, so the cascade's timeouts fire only when the test moves the clock.
struct FrozenClock {
    /// Stop the clock at 1 s.
    FrozenClock() { mm::platform::setTestNowMs(1000); }
    /// Let the clock run again.
    ~FrozenClock() { mm::platform::setTestNowMs(0); }
};

/// A station joined over WiFi with an mDNS responder, on frozen time; every test double it touches is reset on the way out.
struct MdnsOverWifi {
    FrozenClock clock;   ///< the time the backoff waits on

    /// Offer the station and the responder.
    MdnsOverWifi() {
        mm::platform::setTestWifiStaAvailable(true);
        mm::platform::setTestMdnsAvailable(true);
    }
    /// Reset every test double the tests touch.
    ~MdnsOverWifi() {
        mm::platform::setHostMdns({});
        mm::platform::setTestMdnsFailure(nullptr);
        mm::platform::setTestMdnsAvailable(false);
        mm::platform::setTestEthIPv4(nullptr);
        mm::platform::setTestWifiStaIPv4(nullptr);
        mm::platform::setTestWifiStaAvailable(false);
    }
};

/// The Network card's mode line.
inline const char* modeOf(mm::NetworkModule& net) {
    for (uint8_t i = 0; i < net.controls().count(); i++)
        if (std::strcmp(net.controls()[i].name, "mode") == 0) return static_cast<const char*>(net.controls()[i].ptr);
    return "";
}

/// The device on "home" over WiFi, the starting point of each interface switch.
inline void joinHomeOverWifi(WiFiNetwork& w) {
    w.wifi.remember("home", "pw");
    w.net.setup();
    const uint8_t staIp[4] = {192, 168, 1, 30};
    mm::platform::setTestWifiStaIPv4(staIp);
    w.net.tick1s();
    REQUIRE(std::string(modeOf(w.net)) == "WiFi STA");
}

/// A cable plugged in with a lease, which Ethernet takes over from WiFi.
inline void switchToEthernet(WiFiNetwork& w) {
    const uint8_t leased[4] = {192, 168, 1, 20};
    mm::platform::setTestEthIPv4(leased);
    w.net.tick1s();
    REQUIRE(std::string(modeOf(w.net)) == "Ethernet");
}
