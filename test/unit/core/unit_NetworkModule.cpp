/// @module NetworkModule
/// @also WiFiModule
/// Unit tests for NetworkModule: credentials, the mode and radio controls, static addressing and the link-local rule.

#include "doctest.h"
#include "platform_config.h"       // pulls in platform::hasWiFi before NetworkModule.h
#include "core/system/NetworkModule.h"
#include "core/system/WiFiModule.h"
#include "core/util/JsonSink.h"
#include "conditional_controls.h"  // shared conditional-control invariant helpers
#include "platform/platform_clock.h"   // setTestNowMs, setTestClockStep
#include "platform/platform_net.h"   // setTestDeviceNetwork, setTestWifiStaAvailable, testLastStaSsid
#include "platform/host/host_mdns.h"   // setHostMdns: a computer's responder, which keeps the machine's host name

#include <cstdio>
#include <cstring>
#include <string>

namespace {
// A network module with its station child, as main wires them.
struct WiFiNetwork {
    mm::NetworkModule net;
    mm::WiFiModule wifi;
    WiFiNetwork() {
        mm::platform::setTestDeviceNetwork(false);   // the cascade runs on the fakes alone: the test machine's own network stays out
        net.addChild(&wifi);
        net.setWiFi(&wifi);
    }
    ~WiFiNetwork() { net.removeChild(&wifi); mm::platform::setTestDeviceNetwork(true); }   // the child is a member, not the tree's to free
};
}  // namespace

// Provisioning remembers its network at the top of the known list and saves it, so the next boot joins it.
TEST_CASE("NetworkModule::setWifiCredentials remembers the network at the top and saves it") {
    WiFiNetwork w;
    CHECK_FALSE(w.wifi.dirty());
    w.net.setWifiCredentials("homeAP", "secret123");
    CHECK(w.wifi.dirty());
    REQUIRE(w.wifi.knownCount() == 1);
    CHECK(std::strcmp(w.wifi.ssidAt(0), "homeAP") == 0);
    CHECK(std::strcmp(w.wifi.passwordAt(0), "secret123") == 0);

    // A second network goes on top; the same name again updates its row rather than adding one.
    w.net.setWifiCredentials("venue", "pw2");
    w.net.setWifiCredentials("homeAP", "changed");
    REQUIRE(w.wifi.knownCount() == 2);
    CHECK(std::strcmp(w.wifi.ssidAt(0), "homeAP") == 0);
    CHECK(std::strcmp(w.wifi.passwordAt(0), "changed") == 0);
    CHECK(std::strcmp(w.wifi.ssidAt(1), "venue") == 0);
}

// A nullptr SSID is silently ignored (no row, no save), guards against a bogus caller.
TEST_CASE("NetworkModule::setWifiCredentials with null SSID is a no-op") {
    WiFiNetwork w;
    w.net.setWifiCredentials(nullptr, "irrelevant");
    CHECK_FALSE(w.wifi.dirty());
    CHECK(w.wifi.knownCount() == 0);
}

// A nullptr password is treated as empty (open networks), still remembering the network.
TEST_CASE("NetworkModule::setWifiCredentials with null password treats it as empty") {
    // Improv allows open networks (auth flag = "NO"); the credential pusher may pass a nullptr or empty password for those. Both must be tolerated.
    WiFiNetwork w;
    w.net.setWifiCredentials("openSSID", nullptr);
    REQUIRE(w.wifi.knownCount() == 1);
    CHECK(w.wifi.passwordAt(0)[0] == 0);
}

// An over-length SSID (100 chars) is truncated cleanly into the 33-byte row; ASAN catches any overflow.
TEST_CASE("NetworkModule::setWifiCredentials accepts long SSID without crash") {
    WiFiNetwork w;
    // `volatile` stops constant folding, else GCC sees 99 bytes going into 33 and warns about the truncation this test expects.
    volatile size_t len = 99;
    char longSsid[100];
    std::memset(longSsid, 'A', len);
    longSsid[len] = 0;
    w.net.setWifiCredentials(longSsid, "pw");
    REQUIRE(w.wifi.knownCount() == 1);
    CHECK(std::strlen(w.wifi.ssidAt(0)) == 32);
}

// The mode control names the cascade state; with the host's network out, every init stub fails, so it reads Idle.
TEST_CASE("NetworkModule mode control reflects current state") {
    mm::platform::setTestDeviceNetwork(false);
    mm::NetworkModule net;
    net.setup();
    // Clears before building, so the controls setup() already built are not duplicated.
    net.rebuildControls();

    bool foundMode = false;
    for (uint8_t i = 0; i < net.controls().count(); i++) {
        if (std::strcmp(net.controls()[i].name, "mode") == 0) {
            CHECK(net.controls()[i].type == mm::ControlType::ReadOnly);
            const char* val = static_cast<const char*>(net.controls()[i].ptr);
            CHECK(val != nullptr);
            CHECK(std::strcmp(val, "Idle") == 0);
            foundMode = true;
        }
    }
    CHECK(foundMode);
    mm::platform::setTestDeviceNetwork(true);
}

// parseDottedQuad (in Control.h) is the validator on every IPv4 write, over both the HTTP API and persistence. Pin the contract.
TEST_CASE("parseDottedQuad accepts valid dotted-quads and rejects junk") {
    // Zero-initialized, so a failed parse compares against a known 0.
    uint8_t out[4] = {};

    CHECK(mm::parseDottedQuad("0.0.0.0", out));
    CHECK((out[0] == 0 && out[1] == 0 && out[2] == 0 && out[3] == 0));

    CHECK(mm::parseDottedQuad("192.168.1.42", out));
    CHECK((out[0] == 192 && out[1] == 168 && out[2] == 1 && out[3] == 42));

    CHECK(mm::parseDottedQuad("255.255.255.255", out));
    CHECK((out[0] == 255 && out[1] == 255 && out[2] == 255 && out[3] == 255));

    // Out-of-range octet, rejected (would clamp to 255 if we allowed it, hiding a malformed write rather than surfacing the bug).
    CHECK_FALSE(mm::parseDottedQuad("1.2.3.256", out));
    // Negative, rejected.
    CHECK_FALSE(mm::parseDottedQuad("-1.0.0.0", out));
    // Wrong shape, rejected.
    CHECK_FALSE(mm::parseDottedQuad("1.2.3", out));
    CHECK_FALSE(mm::parseDottedQuad("1.2.3.4.5", out));
    CHECK_FALSE(mm::parseDottedQuad("", out));
    CHECK_FALSE(mm::parseDottedQuad("abc.def.ghi.jkl", out));
    // Trailing junk after a valid quad, rejected. Lets the API surface "192.168.1.1x" as a 400 instead of silently writing 192.168.1.1.
    CHECK_FALSE(mm::parseDottedQuad("192.168.1.1x", out));
    // A refused value leaves the address as it was, so a half-typed "10.0.0" never becomes 10.0.0.x.
    CHECK((out[0] == 255 && out[1] == 255 && out[2] == 255 && out[3] == 255));
    CHECK_FALSE(mm::parseDottedQuad("10.0.0", out));
    CHECK((out[0] == 255 && out[1] == 255 && out[2] == 255 && out[3] == 255));
}

namespace {
// Frozen time, so the cascade's timeouts fire only when the test moves the clock.
struct FrozenClock {
    FrozenClock() { mm::platform::setTestNowMs(1000); }
    ~FrozenClock() { mm::platform::setTestNowMs(0); }
};

// A station joined over WiFi with an mDNS responder, on frozen time; every test double it touches is reset on the way out.
struct MdnsOverWifi {
    FrozenClock clock;
    MdnsOverWifi() {
        mm::platform::setTestWifiStaAvailable(true);
        mm::platform::setTestMdnsAvailable(true);
    }
    ~MdnsOverWifi() {
        mm::platform::setHostMdns({});
        mm::platform::setTestMdnsFailure(nullptr);
        mm::platform::setTestMdnsAvailable(false);
        mm::platform::setTestEthIPv4(nullptr);
        mm::platform::setTestWifiStaIPv4(nullptr);
        mm::platform::setTestWifiStaAvailable(false);
    }
};
}  // namespace

// A known network that does not join in time gives way to the next in priority order, and only after the last does the device open its access point.
TEST_CASE("the station tries each known network in priority order before the access point") {
    FrozenClock clock;
    mm::platform::setTestWifiStaAvailable(true);
    {
        WiFiNetwork w;
        w.wifi.remember("third", "pw3");
        w.wifi.remember("second", "pw2");
        w.wifi.remember("first", "pw1");
        w.net.setup();   // no Ethernet on the host, so it starts on WiFi
        CHECK(std::strcmp(mm::platform::testLastStaSsid(), "first") == 0);
        mm::platform::setTestNowMs(1000 + 11000);   // past the per-network grace
        w.net.tick1s();
        CHECK(std::strcmp(mm::platform::testLastStaSsid(), "second") == 0);
        mm::platform::setTestNowMs(1000 + 22000);
        w.net.tick1s();
        CHECK(std::strcmp(mm::platform::testLastStaSsid(), "third") == 0);
    }
    mm::platform::setTestWifiStaAvailable(false);   // reset, so cases stay independent
}

// A router can take seconds to lease an address, so a joined station waits for the lease on top of the join's grace before the next network.
TEST_CASE("a station that joined waits for its lease before the next network is tried") {
    FrozenClock clock;
    mm::platform::setTestWifiStaAvailable(true);
    {
        WiFiNetwork w;
        w.wifi.remember("second", "pw2");
        w.wifi.remember("first", "pw1");
        w.net.setup();
        mm::platform::setTestWifiStaAssociated(true);   // joined, no address yet
        mm::platform::setTestNowMs(1000 + 11000);   // past the join's grace
        w.net.tick1s();
        CHECK(std::strcmp(mm::platform::testLastStaSsid(), "first") == 0);
        mm::platform::setTestNowMs(1000 + 26000);   // past the lease's wait as well
        w.net.tick1s();
        CHECK(std::strcmp(mm::platform::testLastStaSsid(), "second") == 0);
    }
    mm::platform::setTestWifiStaAssociated(false);
    mm::platform::setTestWifiStaAvailable(false);
}

namespace {
mm::ListSource* availableOf(mm::WiFiModule& w) {
    for (uint8_t i = 0; i < w.controls().count(); i++)
        if (std::strcmp(w.controls()[i].name, "available") == 0) return static_cast<mm::ListSource*>(w.controls()[i].ptr);
    return nullptr;
}
// A device that sees one secured network, "venue", and knows "home".
struct ScannedNetwork : WiFiNetwork {
    ScannedNetwork() {
        mm::platform::WifiNetwork venue{};
        std::snprintf(venue.ssid, sizeof(venue.ssid), "venue");
        venue.rssi = -60;
        venue.secured = true;
        mm::platform::setTestWifiScan(&venue, 1);
        mm::platform::setTestWifiStaAvailable(true);
        wifi.rebuildControls();   // the scheduler builds them in the running system
        wifi.remember("home", "pw");
        net.setup();
        wifi.onControlChanged("scan");
        wifi.tick1s();
        wifi.tick1s();
    }
    ~ScannedNetwork() {
        mm::platform::setTestWifiScan(nullptr, 0);
        mm::platform::setTestWifiStaAvailable(false);
        mm::platform::setTestWifiStaIPv4(nullptr);
        mm::platform::setTestWifiFailure(mm::platform::WifiFailure::None);
    }
};
}  // namespace

// Connect-first, as a phone joins: tap a scanned network, type its password, and the device joins at once, saving the network only once it joined.
TEST_CASE("connecting to a scanned network joins it now and remembers it once joined") {
    FrozenClock clock;
    ScannedNetwork s;
    mm::ListSource* avail = availableOf(s.wifi);
    REQUIRE(avail != nullptr);
    REQUIRE(avail->setListRowField(1, "password", "{\"value\":\"secret\"}"));
    REQUIRE(avail->setListRowField(1, "connect", ""));
    CHECK(s.wifi.knownCount() == 1);   // not saved yet
    s.net.tick1s();
    CHECK(std::strcmp(mm::platform::testLastStaSsid(), "venue") == 0);
    const uint8_t ip[4] = {192, 168, 4, 20};
    mm::platform::setTestWifiStaIPv4(ip);
    s.net.tick1s();
    REQUIRE(s.wifi.knownCount() == 2);
    CHECK(std::strcmp(s.wifi.ssidAt(0), "venue") == 0);   // joined, so it is known, at the top
    CHECK(std::strcmp(s.wifi.passwordAt(0), "secret") == 0);
}

// A wrong password is said in words and nothing is saved; the known networks take over again.
TEST_CASE("a scanned network that does not join says why and is not remembered") {
    FrozenClock clock;
    ScannedNetwork s;
    mm::ListSource* avail = availableOf(s.wifi);
    REQUIRE(avail != nullptr);
    REQUIRE(avail->setListRowField(1, "password", "{\"value\":\"wrong\"}"));
    REQUIRE(avail->setListRowField(1, "connect", ""));
    s.net.tick1s();
    mm::platform::setTestWifiFailure(mm::platform::WifiFailure::WrongPassword);
    mm::platform::setTestNowMs(1000 + 11000);   // past the grace
    s.net.tick1s();
    REQUIRE(s.wifi.status() != nullptr);
    CHECK(std::string(s.wifi.status()) == "check the password, security and signal");
    CHECK(s.wifi.knownCount() == 1);
    CHECK(std::strcmp(mm::platform::testLastStaSsid(), "home") == 0);
}

// A join asked for long after the cascade last moved is tried for its full time, not read as timed out in the tick that starts it.
TEST_CASE("a join asked for after a long wait is tried, not failed at once") {
    FrozenClock clock;
    ScannedNetwork s;
    mm::platform::setTestNowMs(1000 + 30000);   // the cascade has sat in one state for 30 seconds
    mm::ListSource* avail = availableOf(s.wifi);
    REQUIRE(avail != nullptr);
    REQUIRE(avail->setListRowField(1, "password", "{\"value\":\"secret\"}"));
    REQUIRE(avail->setListRowField(1, "connect", ""));
    s.net.tick1s();
    CHECK(std::strcmp(mm::platform::testLastStaSsid(), "venue") == 0);
    CHECK(s.wifi.joinRequest() != nullptr);   // still joining
}

// A join that failed keeps what was typed, so Connect again retries with it, as the field still shows it.
TEST_CASE("a failed join keeps the typed password for a retry") {
    FrozenClock clock;
    ScannedNetwork s;
    mm::ListSource* avail = availableOf(s.wifi);
    REQUIRE(avail != nullptr);
    REQUIRE(avail->setListRowField(1, "password", "{\"value\":\"typo\"}"));
    REQUIRE(avail->setListRowField(1, "connect", ""));
    s.net.tick1s();
    mm::platform::setTestWifiFailure(mm::platform::WifiFailure::WrongPassword);
    mm::platform::setTestNowMs(1000 + 11000);
    s.net.tick1s();
    mm::JsonSink sink;
    avail->writeListRowDetail(sink, 0);
    const std::string shown(sink.data(), sink.size());
    CHECK(shown.find("\"value\":\"********\"") != std::string::npos);   // "typo" is pending, shown as the mask like every password on the page
    CHECK(shown.find("typo") == std::string::npos);
}

// A known network the card asked for that fails counts as tried, so the round goes on to the others and does not try it again at once.
TEST_CASE("a known network asked for from the card that fails is not tried again in the same round") {
    FrozenClock clock;
    mm::platform::setTestWifiStaAvailable(true);
    {
        WiFiNetwork w;
        w.wifi.rebuildControls();
        w.wifi.remember("second", "pw2");
        w.wifi.remember("home", "pw1");
        w.net.setup();
        REQUIRE(std::strcmp(mm::platform::testLastStaSsid(), "home") == 0);
        REQUIRE(w.wifi.setListRowField(w.wifi.idAt(1), "connect", ""));
        w.net.tick1s();
        REQUIRE(std::strcmp(mm::platform::testLastStaSsid(), "second") == 0);
        mm::platform::setTestNowMs(1000 + 11000);
        w.net.tick1s();
        CHECK(std::strcmp(mm::platform::testLastStaSsid(), "home") == 0);
        mm::platform::setTestNowMs(1000 + 22000);
        w.net.tick1s();
        CHECK(std::strcmp(mm::platform::testLastStaSsid(), "second") != 0);
    }
    mm::platform::setTestWifiStaAvailable(false);
    mm::platform::setTestWifiFailure(mm::platform::WifiFailure::None);
}

namespace {
const char* modeOf(mm::NetworkModule& net) {
    for (uint8_t i = 0; i < net.controls().count(); i++)
        if (std::strcmp(net.controls()[i].name, "mode") == 0) return static_cast<const char*>(net.controls()[i].ptr);
    return "";
}

// The device on "home" over WiFi, the starting point of each interface switch below.
void joinHomeOverWifi(WiFiNetwork& w) {
    w.wifi.remember("home", "pw");
    w.net.setup();
    const uint8_t staIp[4] = {192, 168, 1, 30};
    mm::platform::setTestWifiStaIPv4(staIp);
    w.net.tick1s();
    REQUIRE(std::string(modeOf(w.net)) == "WiFi STA");
}
// The card's scan, then its connect on the first network it found, as a user presses them, and the tick that carries the request out.
void askToJoinScanned(WiFiNetwork& w) {
    w.wifi.onControlChanged("scan");
    w.wifi.tick1s();
    w.wifi.tick1s();
    mm::ListSource* avail = availableOf(w.wifi);
    REQUIRE(avail != nullptr);
    REQUIRE(avail->setListRowField(1, "connect", ""));
    w.net.tick1s();
}
}  // namespace


// Ethernet outranks WiFi, so a join asked for from the card while the cable carries the device is refused, and the card says why rather than dropping the wired link.
TEST_CASE("a join asked for while Ethernet carries the device is refused with the reason") {
    FrozenClock clock;
    const uint8_t leased[4] = {192, 168, 1, 20};
    mm::platform::setTestEthIPv4(leased);
    {
        WiFiNetwork w;
        mm::platform::WifiNetwork venue{};
        std::snprintf(venue.ssid, sizeof(venue.ssid), "venue");
        mm::platform::setTestWifiScan(&venue, 1);
        mm::platform::setTestWifiStaAvailable(true);
        w.wifi.rebuildControls();
        w.net.setup();
        w.net.tick1s();
        REQUIRE(std::string(modeOf(w.net)) == "Ethernet");
        askToJoinScanned(w);
        CHECK(std::string(modeOf(w.net)) == "Ethernet");
        REQUIRE(w.wifi.status() != nullptr);
        CHECK(std::string(w.wifi.status()).find("Ethernet is in use") != std::string::npos);
        CHECK(w.wifi.joinRequest() == nullptr);
    }
    mm::platform::setTestEthIPv4(nullptr);
    mm::platform::setTestWifiScan(nullptr, 0);
    mm::platform::setTestWifiStaAvailable(false);
}

// Ethernet is preferred, as every operating system prefers the wired route: a cable that gets an address takes over from WiFi.
TEST_CASE("Ethernet takes over from WiFi once it has an address") {
    FrozenClock clock;
    mm::platform::setTestWifiStaAvailable(true);
    {
        WiFiNetwork w;
        joinHomeOverWifi(w);
        const uint8_t leased[4] = {192, 168, 1, 20};
        mm::platform::setTestEthIPv4(leased);
        w.net.tick1s();
        CHECK(std::string(modeOf(w.net)) == "Ethernet");
    }
    mm::platform::setTestEthIPv4(nullptr);
    mm::platform::setTestWifiStaIPv4(nullptr);
    mm::platform::setTestWifiStaAvailable(false);
}

// A Static network that does not join leaves its address pinned on the station; the next network, on DHCP, must lease its own rather than come up on that one.
TEST_CASE("a DHCP network joined after a Static one leases its own address") {
    FrozenClock clock;
    mm::platform::setTestWifiStaAvailable(true);
    {
        WiFiNetwork w;
        w.wifi.rebuildControls();
        w.wifi.remember("home", "pw1");
        w.wifi.remember("travel", "pw2");   // at the top, so tried first
        const uint32_t travel = w.wifi.idAt(0);
        REQUIRE(w.wifi.setListRowField(travel, "ipSettings", R"({"value":1})"));
        REQUIRE(w.wifi.setListRowField(travel, "ip", R"({"value":"192.168.8.158"})"));
        REQUIRE(w.wifi.setListRowField(travel, "gateway", R"({"value":"192.168.8.1"})"));
        const uint32_t dhcpBefore = mm::platform::testNetDhcpCount(mm::platform::NetIface::Sta);
        w.net.setup();
        REQUIRE(std::strcmp(mm::platform::testLastStaSsid(), "travel") == 0);
        mm::platform::setTestNowMs(1000 + 11000);   // travel is not in range
        w.net.tick1s();
        REQUIRE(std::strcmp(mm::platform::testLastStaSsid(), "home") == 0);
        CHECK(mm::platform::testNetDhcpCount(mm::platform::NetIface::Sta) > dhcpBefore);
    }
    mm::platform::setTestWifiStaAvailable(false);
}

// Every change of interface stops the advertisement, and the device must advertise its .local name again once connected, or it is reachable by address only.
TEST_CASE("the local name is advertised again after switching from WiFi to Ethernet") {
    MdnsOverWifi mdns;
    {
        WiFiNetwork w;
        joinHomeOverWifi(w);
        CHECK(mm::platform::testMdnsInitCount() == 1);
        const uint8_t leased[4] = {192, 168, 1, 20};
        mm::platform::setTestEthIPv4(leased);
        w.net.tick1s();
        REQUIRE(std::string(modeOf(w.net)) == "Ethernet");
        w.net.tick1s();
        CHECK(mm::platform::testMdnsInitCount() == 2);   // advertised again, now on Ethernet
    }
}

// An edit to the IP settings of the network the device is on applies at once, the way every setting applies live.
TEST_CASE("editing the joined network's IP settings applies them live") {
    FrozenClock clock;
    mm::platform::setTestWifiStaAvailable(true);
    {
        WiFiNetwork w;
        joinHomeOverWifi(w);
        const uint32_t before = mm::platform::testNetStaticApplyCount(mm::platform::NetIface::Sta);
        constexpr uint32_t kFirstRowId = 1;
        REQUIRE(w.wifi.setListRowField(kFirstRowId, "ipSettings", "{\"value\":1}"));
        REQUIRE(w.wifi.setListRowField(kFirstRowId, "ip", "{\"value\":\"192.168.1.240\"}"));
        w.net.tick1s();
        CHECK(mm::platform::testNetStaticApplyCount(mm::platform::NetIface::Sta) > before);
    }
    mm::platform::setTestWifiStaIPv4(nullptr);
    mm::platform::setTestWifiStaAvailable(false);
}

// Back to DHCP the address is gone until the router leases one, which takes seconds; that gap is a lease the device asked for, not a dropout.
TEST_CASE("a switch back to DHCP waits for the lease rather than falling back to the access point") {
    FrozenClock clock;
    mm::platform::setTestWifiStaAvailable(true);
    const auto run = [&](uint32_t gapMs, bool stillOnStation) {
        WiFiNetwork w;
        joinHomeOverWifi(w);
        constexpr uint32_t kFirstRowId = 1;
        REQUIRE(w.wifi.setListRowField(kFirstRowId, "ipSettings", "{\"value\":1}"));
        REQUIRE(w.wifi.setListRowField(kFirstRowId, "ip", "{\"value\":\"192.168.1.240\"}"));
        w.net.tick1s();
        REQUIRE(w.wifi.setListRowField(kFirstRowId, "ipSettings", "{\"value\":0}"));
        mm::platform::setTestWifiStaIPv4(nullptr);   // the lease has not landed yet
        mm::platform::setTestClockStep(1);   // a running device's clock moves within the tick, which a frozen one hides
        w.net.tick1s();
        w.net.tick1s();
        mm::platform::setTestClockStep(0);
        CHECK(std::string(modeOf(w.net)) == "WiFi STA");   // a moment after the switch, still waiting for the lease
        mm::platform::setTestNowMs(1000 + gapMs);
        w.net.tick1s();
        CHECK((std::string(modeOf(w.net)) == "WiFi STA") == stillOnStation);
        mm::platform::setTestNowMs(1000);
    };
    run(12000, true);    // past the dropout grace, inside the lease's window
    run(16000, false);   // a lease that never comes still ends in the fallback (Idle here, with no access point wired)
    mm::platform::setTestWifiStaIPv4(nullptr);
    mm::platform::setTestWifiStaAvailable(false);
}

// A dropout the radio rejoins from still needs a lease, which gets the same wait rather than the access point opening on a station that is back.
TEST_CASE("a station that rejoins after a dropout waits for its lease") {
    FrozenClock clock;
    mm::platform::setTestWifiStaAvailable(true);
    const uint8_t staIp[4] = {192, 168, 1, 30};
    {
        WiFiNetwork w;
        joinHomeOverWifi(w);
        mm::platform::setTestWifiStaIPv4(nullptr);   // dropped
        w.net.tick1s();
        mm::platform::setTestWifiStaAssociated(true);   // rejoined, the lease pending
        mm::platform::setTestNowMs(1000 + 12000);   // past the join's grace
        w.net.tick1s();
        CHECK(std::string(modeOf(w.net)) == "WiFi STA");
        mm::platform::setTestWifiStaIPv4(staIp);
        w.net.tick1s();
        CHECK(std::string(modeOf(w.net)) == "WiFi STA");
    }
    mm::platform::setTestWifiStaIPv4(nullptr);
    mm::platform::setTestWifiStaAssociated(false);
    mm::platform::setTestWifiStaAvailable(false);
}

// A known network the scan saw is tried before one higher in the list that it did not, and the unseen one still gets its turn.
TEST_CASE("the cascade tries the networks in range first, then the rest") {
    FrozenClock clock;
    mm::platform::setTestWifiStaAvailable(true);   // every join starts, and none gets an address
    {
        WiFiNetwork w;
        w.wifi.remember("Away", "pw");
        w.wifi.remember("Home", "pw");   // the top of the list, but out of range
        const mm::platform::WifiNetwork seen[] = {{"Away", -60, true}};
        mm::platform::setTestWifiScan(seen, 1);
        w.wifi.onControlChanged("scan");
        w.wifi.tick1s();
        w.net.setup();
        CHECK(std::string(mm::platform::testLastStaSsid()) == "Away");
        mm::platform::setTestNowMs(1000 + 11000);   // past the grace for that network
        w.net.tick1s();
        CHECK(std::string(mm::platform::testLastStaSsid()) == "Home");
    }
    mm::platform::setTestWifiScan(nullptr, 0);
    mm::platform::setTestWifiStaAvailable(false);
}

// A scan finishing between two attempts reorders what is left, and the untried network is still reached.
TEST_CASE("a scan between two attempts still leaves every known network its try") {
    FrozenClock clock;
    mm::platform::setTestWifiStaAvailable(true);
    {
        WiFiNetwork w;
        w.wifi.remember("Away", "pw");
        w.wifi.remember("Home", "pw");
        w.net.setup();   // no scan yet: the list order, Home first
        REQUIRE(std::string(mm::platform::testLastStaSsid()) == "Home");
        const mm::platform::WifiNetwork seen[] = {{"Away", -60, true}};   // now Away comes first, Home after it
        mm::platform::setTestWifiScan(seen, 1);
        w.wifi.onControlChanged("scan");
        w.wifi.tick1s();
        mm::platform::setTestNowMs(1000 + 11000);
        w.net.tick1s();
        CHECK(std::string(mm::platform::testLastStaSsid()) == "Away");
    }
    mm::platform::setTestWifiScan(nullptr, 0);
    mm::platform::setTestWifiStaAvailable(false);
}

// The joined network is a row, not a position: adding a network above it keeps the check mark, and its IP settings, on the network the device is on.
TEST_CASE("a network added above the joined one leaves the joined one marked") {
    FrozenClock clock;
    mm::platform::setTestWifiStaAvailable(true);
    {
        WiFiNetwork w;
        joinHomeOverWifi(w);
        uint32_t id = 0;
        REQUIRE(w.wifi.addListRow(id));
        REQUIRE(w.wifi.setListRowField(id, "ssid", "{\"value\":\"other\"}"));
        REQUIRE(w.wifi.moveListRow(id, 0));
        w.net.tick1s();
        auto rowText = [&](uint8_t i) { mm::JsonSink sink; w.wifi.writeListRow(sink, i); return std::string(sink.data(), sink.size()); };
        CHECK(rowText(0).find("\"joined\"") == std::string::npos);   // "other", above it
        CHECK(rowText(1).find("\"joined\"") != std::string::npos);   // "home", still the one it is on
    }
    mm::platform::setTestWifiStaIPv4(nullptr);
    mm::platform::setTestWifiStaAvailable(false);
}

// Forget on the network the device is on leaves it, as a phone does, and the next known network takes over.
TEST_CASE("forgetting the network the device is on leaves it for the next known one") {
    FrozenClock clock;
    mm::platform::setTestWifiStaAvailable(true);
    {
        WiFiNetwork w;
        w.wifi.remember("second", "pw2");
        w.wifi.remember("home", "pw");
        w.net.setup();
        const uint8_t staIp[4] = {192, 168, 1, 30};
        mm::platform::setTestWifiStaIPv4(staIp);
        w.net.tick1s();
        REQUIRE(std::string(modeOf(w.net)) == "WiFi STA");
        REQUIRE(w.wifi.deleteListRow(w.wifi.idAt(0)));
        mm::platform::setTestWifiStaIPv4(nullptr);
        w.net.tick1s();
        CHECK(std::string(modeOf(w.net)) == "WiFi STA (waiting)");
        CHECK(std::strcmp(mm::platform::testLastStaSsid(), "second") == 0);
    }
    mm::platform::setTestWifiStaIPv4(nullptr);
    mm::platform::setTestWifiStaAvailable(false);
}

// Credentials pushed over Improv while Ethernet carries the device are remembered, and WiFi joins when the cable goes, as a join from the card does.
TEST_CASE("credentials arriving while Ethernet carries the device are only remembered") {
    FrozenClock clock;
    const uint8_t leased[4] = {192, 168, 1, 20};
    mm::platform::setTestEthIPv4(leased);
    mm::platform::setTestWifiStaAvailable(true);
    {
        WiFiNetwork w;
        w.net.setup();
        w.net.tick1s();
        REQUIRE(std::string(modeOf(w.net)) == "Ethernet");
        w.net.setWifiCredentials("pushed-over-improv", "pw");
        CHECK(w.wifi.knownCount() == 1);
        CHECK(std::strcmp(mm::platform::testLastStaSsid(), "pushed-over-improv") != 0);
        w.net.tick1s();
        CHECK(std::string(modeOf(w.net)) == "Ethernet");
    }
    mm::platform::setTestEthIPv4(nullptr);
    mm::platform::setTestWifiStaAvailable(false);
}

// Connect pressed on another network while a join is in flight replaces that join, rather than letting the first one finish and claim the second's name.
TEST_CASE("a second Connect during a join replaces the join") {
    FrozenClock clock;
    ScannedNetwork s;
    mm::ListSource* avail = availableOf(s.wifi);
    REQUIRE(avail != nullptr);
    REQUIRE(avail->setListRowField(1, "password", "{\"value\":\"secret\"}"));
    REQUIRE(avail->setListRowField(1, "connect", ""));
    s.net.tick1s();
    REQUIRE(std::strcmp(mm::platform::testLastStaSsid(), "venue") == 0);
    REQUIRE(s.wifi.setListRowField(s.wifi.idAt(0), "connect", ""));   // the known network, "home"
    s.net.tick1s();
    CHECK(std::strcmp(mm::platform::testLastStaSsid(), "home") == 0);
}

// The station's card shows rssi and txPower as read-only controls that start hidden, until the radio is up.
TEST_CASE("WiFi rssi/txPower controls hidden until the radio is up") {
    mm::WiFiModule wifi;
    wifi.rebuildControls();
    auto hidden = [&](const char* name) {
        for (uint8_t i = 0; i < wifi.controls().count(); i++)
            if (std::strcmp(wifi.controls()[i].name, name) == 0) return wifi.controls()[i].hidden;
        FAIL("no such control");
        return false;
    };
    CHECK(hidden("rssi"));
    CHECK(hidden("txPower"));
    wifi.showRadio(-60, 19, /*radioOn=*/true, /*connected=*/true);
    CHECK_FALSE(hidden("rssi"));
    CHECK_FALSE(hidden("txPower"));
}

// RFC 3927's block is 169.254.0.0/16, and only that: a neighbor such as 169.253 or 170.254 is an ordinary address.
TEST_CASE("a link-local address is recognized by its 169.254 prefix alone") {
    const uint8_t linkLocal[4] = {169, 254, 12, 34};
    const uint8_t leased[4]    = {192, 168, 1, 50};
    const uint8_t nearMiss1[4] = {169, 253, 12, 34};
    const uint8_t nearMiss2[4] = {170, 254, 12, 34};
    CHECK(mm::isLinkLocalIPv4(linkLocal));
    CHECK_FALSE(mm::isLinkLocalIPv4(leased));
    CHECK_FALSE(mm::isLinkLocalIPv4(nearMiss1));
    CHECK_FALSE(mm::isLinkLocalIPv4(nearMiss2));
}

// The rule that keeps the fallback from disturbing a working setup: a self-assigned address is the way in only where WiFi does not exist.
TEST_CASE("a link-local address counts only on a build without WiFi, and a lease counts everywhere") {
    const uint8_t linkLocal[4] = {169, 254, 12, 34};
    const uint8_t leased[4]    = {10, 0, 0, 7};
    CHECK(mm::addressCounts(linkLocal, /*buildHasWiFi=*/false, /*configured=*/nullptr));         // Ethernet-only: the one way to reach it
    CHECK_FALSE(mm::addressCounts(linkLocal, /*buildHasWiFi=*/true, /*configured=*/nullptr));    // WiFi build: the cascade carries on to WiFi or the access point
    CHECK(mm::addressCounts(leased, /*buildHasWiFi=*/true, /*configured=*/nullptr));
    CHECK(mm::addressCounts(leased, /*buildHasWiFi=*/false, /*configured=*/nullptr));
}

// A 169.254 address the user typed in is a choice, while a self-assigned one beside a static setting is still a fallback.
TEST_CASE("a link-local address counts on a WiFi build only when it is the static one the user set") {
    const uint8_t linkLocal[4]  = {169, 254, 12, 34};
    const uint8_t configured[4] = {169, 254, 12, 34};
    const uint8_t elsewhere[4]  = {192, 168, 1, 250};
    CHECK(mm::addressCounts(linkLocal, /*buildHasWiFi=*/true, configured));
    CHECK_FALSE(mm::addressCounts(linkLocal, /*buildHasWiFi=*/true, elsewhere));
}

// A local name that fails to advertise leaves a device reachable by address alone; the card says whether the name answers, and why not.
TEST_CASE("the Network card says whether the local name answers, and why when it does not") {
    MdnsOverWifi mdns;
    mm::platform::setTestMdnsFailure("init ESP_ERR_NO_MEM");
    {
        WiFiNetwork w;
        joinHomeOverWifi(w);
        REQUIRE(w.net.status() != nullptr);
        CHECK(std::string(w.net.status()).find("mDNS failed (init ESP_ERR_NO_MEM)") != std::string::npos);
        mm::platform::setTestMdnsFailure(nullptr);
        w.net.tick1s();
        CHECK(std::string(w.net.status()).find(".local") != std::string::npos);
        CHECK(std::string(w.net.status()).find("failed") == std::string::npos);
    }
}

// A board short on memory refused its HTTP service after the name answered, and only a rename asked again: a refusal restarts mDNS each tick until it clears.
TEST_CASE("a service the responder refuses after the name answers restarts mDNS on the next tick until it is announced") {
    MdnsOverWifi mdns;
    {
        WiFiNetwork w;
        joinHomeOverWifi(w);
        REQUIRE(std::string(w.net.status()).find(".local") != std::string::npos);
        const uint32_t inits = mm::platform::testMdnsInitCount();
        mm::platform::setTestMdnsFailure("_http ESP_ERR_NO_MEM");   // refused while running, as a port move on a full heap
        w.net.tick1s();
        CHECK(std::string(w.net.status()).find("mDNS failed (_http ESP_ERR_NO_MEM)") != std::string::npos);
        mm::platform::setTestMdnsFailure(nullptr);
        w.net.tick1s();
        CHECK(mm::platform::testMdnsInitCount() == inits + 1);   // asked again, and announced
        CHECK(std::string(w.net.status()).find("failed") == std::string::npos);
    }
}

// A computer's responder keeps the machine's host name, so the card names that name, the one the machine answers to.
TEST_CASE("the Network card names the local name the device answers to: the device name on a board, the machine's on a computer") {
    MdnsOverWifi mdns;
    CHECK(std::string(mm::platform::mdnsHostName("MM-Board")) == "MM-Board");   // a board answers to its device name
    mm::platform::HostMdns machine;
    machine.begin = [](const char*) { return true; };
    machine.hostName = [] { return "Studio-Mac"; };
    mm::platform::setHostMdns(machine);
    CHECK(std::string(mm::platform::mdnsHostName("MM-Board")) == "Studio-Mac");
    {
        WiFiNetwork w;
        joinHomeOverWifi(w);
        CHECK(std::string(w.net.status()).find("Studio-Mac.local") != std::string::npos);
    }
}

// A computer's responder that cannot answer, a Linux box whose avahi-daemon is down, says why on the card; the services it holds reach it with an empty TXT for none.
TEST_CASE("the Network card shows why a computer's responder is silent, and the services reach the responder it lends") {
    FrozenClock clock;
    mm::platform::setTestWifiStaAvailable(true);
    static bool answering = false;
    static std::string advertised;
    answering = false;
    advertised.clear();
    mm::platform::HostMdns daemon;
    daemon.begin = [](const char*) { return answering; };
    daemon.error = [] { return answering ? "" : "avahi-daemon not running"; };
    daemon.advertise = [](const char* type, const char* proto, uint16_t port, const char* txt) {
        advertised = std::string(type) + "." + proto + ":" + std::to_string(port) + " [" + txt + "]";
    };
    daemon.withdraw = [](const char*, const char*) { advertised = "withdrawn"; };
    mm::platform::setHostMdns(daemon);
    {
        WiFiNetwork w;
        joinHomeOverWifi(w);
        CHECK(std::string(w.net.status()).find("mDNS failed (avahi-daemon not running)") != std::string::npos);
        answering = true;   // the daemon came up: the next tick announces the name
        w.net.tick1s();
        CHECK(std::string(w.net.status()).find(".local") != std::string::npos);
    }
    mm::platform::mdnsAdvertise("_apple-midi", "_udp", 5004);
    CHECK(advertised == "_apple-midi._udp:5004 []");
    mm::platform::mdnsWithdraw("_apple-midi", "_udp");
    CHECK(advertised == "withdrawn");
    mm::platform::setHostMdns({});
    mm::platform::setTestWifiStaIPv4(nullptr);
    mm::platform::setTestWifiStaAvailable(false);
}

// A WiFi coproc whose link is not up refuses the radio, which waits on the chip; the cascade says so and starts over as soon as the chip answers, rather than a retry interval later.
TEST_CASE("the cascade waits for a WiFi coproc whose link is not up, and joins as soon as it answers") {
    FrozenClock clock;
    mm::platform::setTestWifiStaAvailable(true);
    mm::platform::setTestWifiRadioReady(false);
    {
        WiFiNetwork w;
        w.wifi.remember("coproc-home", "pw");
        w.net.setup();   // no Ethernet on the host, so it starts on WiFi, which refuses
        CHECK(std::strstr(w.net.status(), "waiting for the WiFi radio") != nullptr);
        CHECK(std::strcmp(mm::platform::testLastStaSsid(), "coproc-home") != 0);
        mm::platform::setTestNowMs(1000 + 5000);
        w.net.tick1s();   // still waiting: the radio refuses every join
        CHECK(std::strcmp(mm::platform::testLastStaSsid(), "coproc-home") != 0);
        mm::platform::setTestWifiRadioReady(true);
        mm::platform::setTestNowMs(1000 + 6000);   // well inside the 60 s retry interval
        w.net.tick1s();
        CHECK(std::strcmp(mm::platform::testLastStaSsid(), "coproc-home") == 0);
    }
    mm::platform::setTestWifiRadioReady(true);
    mm::platform::setTestWifiStaAvailable(false);
}

// A host's own network, whatever the OS routes through, is its wired link: the cascade connects on it at boot, names it with its address, and tries no known WiFi network beside it, so a restored board backup brings no retry a minute (issue 247).
TEST_CASE("a host's own network is its wired link") {
    uint8_t ip[4];
    mm::platform::ethGetIPv4(ip);
    if (!(ip[0] | ip[1] | ip[2] | ip[3])) return;   // the case needs the test machine's own address
    FrozenClock clock;
    WiFiNetwork w;
    mm::platform::setTestDeviceNetwork(true);   // the fixture keeps it out; this case is about it
    w.wifi.remember("host-only", "pw");   // a name no other case joins, so the seam's last SSID tells in any order
    w.net.setup();
    w.net.rebuildControls();
    w.net.tick1s();
    CHECK(std::string(modeOf(w.net)) == "Host");
    CHECK(std::strncmp(w.net.status(), "Host: ", 6) == 0);
    CHECK(std::strcmp(mm::platform::testLastStaSsid(), "host-only") != 0);
    mm::platform::setTestNowMs(1000 + 61000);   // past the retry interval: still carried by the host
    w.net.tick1s();
    CHECK(std::strcmp(mm::platform::testLastStaSsid(), "host-only") != 0);
}

// With no network known, the access point is how a user reaches the device, so it opens the tick the WiFi coproc's radio is ready.
TEST_CASE("with no network known, the access point opens the tick a waiting WiFi coproc answers") {
    FrozenClock clock;
    mm::platform::setTestWifiApAvailable(true);
    mm::platform::setTestWifiRadioReady(false);
    {
        WiFiNetwork w;
        w.net.setup();
        CHECK(std::strstr(w.net.status(), "waiting for the WiFi radio") != nullptr);
        mm::platform::setTestWifiRadioReady(true);
        mm::platform::setTestNowMs(1000 + 3000);
        w.net.tick1s();
        CHECK(std::strncmp(w.net.status(), "AP:", 3) == 0);
    }
    mm::platform::setTestWifiRadioReady(true);
    mm::platform::setTestWifiApAvailable(false);
}

namespace {
// The radio switch as the card's checkbox writes it.
void setRadio(WiFiNetwork& w, bool on) {
    if (w.wifi.controls().count() == 0) w.wifi.rebuildControls();
    for (uint8_t i = 0; i < w.wifi.controls().count(); i++)
        if (std::strcmp(w.wifi.controls()[i].name, "radio") == 0) { *static_cast<bool*>(w.wifi.controls()[i].ptr) = on; return; }
    FAIL("no radio control");
}
}  // namespace

// With the radio off the cascade stays down: the status says why, and no access point opens, past the retry period too.
void checkRadioOffHolds(WiFiNetwork& w) {
    CHECK(std::string(w.net.status()) == "No network: radio off and no cable");
    CHECK_FALSE(mm::platform::wifiApConnected());
    mm::platform::setTestNowMs(1000 + 120000);
    w.net.tick1s();
    w.net.tick1s();
    CHECK_FALSE(mm::platform::wifiApConnected());
    CHECK(std::string(w.net.status()) == "No network: radio off and no cable");
}

// The radio defaults on, so a device with the switch untouched behaves as before.
TEST_CASE("the radio is on by default, and a network without a WiFi card counts it on") {
    mm::WiFiModule wifi;
    CHECK(wifi.radio());
    mm::NetworkModule net;
    CHECK(net.radioWanted());
}

// A device on its cable alone starts neither the station nor the access point, whatever it knows or is allowed to open.
TEST_CASE("with the radio off and no cable the device stays idle and opens no access point") {
    FrozenClock clock;
    mm::platform::setTestWifiStaAvailable(true);
    mm::platform::setTestWifiApAvailable(true);
    {
        WiFiNetwork w;
        w.wifi.remember("home", "pw");
        setRadio(w, false);
        w.net.setup();
        checkRadioOffHolds(w);
    }
    mm::platform::setTestWifiApAvailable(false);
    mm::platform::setTestWifiStaAvailable(false);
}

// Every setting applies live: the switch is noticed on the next tick and tears the radio down at once.
TEST_CASE("switching the radio off stops a running station and access point") {
    FrozenClock clock;
    mm::platform::setTestWifiStaAvailable(true);
    mm::platform::setTestWifiApAvailable(true);
    {
        WiFiNetwork w;
        joinHomeOverWifi(w);
        REQUIRE(mm::platform::wifiStaConnected());
        setRadio(w, false);
        mm::platform::setTestWifiStaIPv4(nullptr);   // the host's fake station keeps its address after a stop, as a real one loses it
        w.net.tick1s();
        checkRadioOffHolds(w);
    }
    mm::platform::setTestWifiStaIPv4(nullptr);
    mm::platform::setTestWifiApAvailable(false);
    mm::platform::setTestWifiStaAvailable(false);
}

// The cascade resumes where it would have been, on the next tick after the switch.
TEST_CASE("switching the radio on resumes the station") {
    FrozenClock clock;
    mm::platform::setTestWifiStaAvailable(true);
    {
        WiFiNetwork w;
        w.wifi.remember("home", "pw");
        setRadio(w, false);
        w.net.setup();
        REQUIRE(std::string(w.net.status()) == "No network: radio off and no cable");
        setRadio(w, true);
        w.net.tick1s();
        CHECK(std::strcmp(mm::platform::testLastStaSsid(), "home") == 0);
        CHECK(std::string(w.net.status()) == "WiFi STA: home");
    }
    mm::platform::setTestWifiStaAvailable(false);
}

// A join asked for from the card ends with the radio, so a station the radio starts later joins its own network and keeps its own addressing.
TEST_CASE("switching the radio off ends a join the card asked for") {
    FrozenClock clock;
    mm::platform::setTestWifiStaAvailable(true);
    {
        WiFiNetwork w;
        mm::platform::WifiNetwork cafe{};
        std::snprintf(cafe.ssid, sizeof(cafe.ssid), "cafe");
        mm::platform::setTestWifiScan(&cafe, 1);
        w.wifi.remember("home", "pw");
        w.wifi.rebuildControls();
        w.net.setup();
        askToJoinScanned(w);
        REQUIRE(w.wifi.joinRequest() != nullptr);
        setRadio(w, false);
        w.net.tick1s();
        CHECK(w.wifi.joinRequest() == nullptr);
    }
    mm::platform::setTestWifiScan(nullptr, 0);
    mm::platform::setTestWifiStaAvailable(false);
}

// A device with no access point card opens the default one when no network joins; the radio switched off closes that one too.
TEST_CASE("switching the radio off closes the default access point") {
    FrozenClock clock;
    mm::platform::setTestWifiApAvailable(true);
    {
        WiFiNetwork w;
        w.net.setup();
        w.net.tick1s();
        REQUIRE(mm::platform::wifiApConnected());
        setRadio(w, false);
        w.net.tick1s();
        CHECK_FALSE(mm::platform::wifiApConnected());
        CHECK(std::string(w.net.status()) == "No network: radio off and no cable");
    }
    mm::platform::setTestWifiApAvailable(false);
}
