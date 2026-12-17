/// @module NetworkModule
/// Unit tests for the local name: the Network card's mDNS line, a responder's refusals and their backoff, and the responder a computer lends.

#include "doctest.h"
#include "platform_config.h"   // pulls in platform::hasWiFi before NetworkModule.h
#include "wifi_network.h"   // WiFiNetwork, FrozenClock, MdnsOverWifi, joinHomeOverWifi, switchToEthernet

#include <cstdint>
#include <cstring>
#include <string>

// Every change of interface stops the advertisement, and the device must advertise its .local name again once connected, or it is reachable by address only.
TEST_CASE("the local name is advertised again after switching from WiFi to Ethernet") {
    MdnsOverWifi mdns;
    {
        WiFiNetwork w;
        joinHomeOverWifi(w);
        CHECK(mm::platform::testMdnsInitCount() == 1);
        switchToEthernet(w);
        w.net.tick1s();
        CHECK(mm::platform::testMdnsInitCount() == 2);   // advertised again, now on Ethernet
    }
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
        mm::platform::setTestNowMs(2000);   // the first wait, 1 s, is over
        w.net.tick1s();
        CHECK(std::string(w.net.status()).find(".local") != std::string::npos);
        CHECK(std::string(w.net.status()).find("failed") == std::string::npos);
    }
}

// A board short on memory refused its HTTP service after the name answered, and only a rename asked again: a refusal restarts mDNS until it clears.
TEST_CASE("a service the responder refuses after the name answers restarts mDNS until it is announced") {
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
        mm::platform::setTestNowMs(2000);   // the first wait, 1 s, is over
        w.net.tick1s();
        CHECK(mm::platform::testMdnsInitCount() == inits + 1);   // asked again, and announced
        CHECK(std::string(w.net.status()).find("failed") == std::string::npos);
    }
}

// A refusal that lasts re-announces the services that work with every retry, so the retries back off: 1 s, then twice as long each time, up to a minute.
TEST_CASE("a responder that keeps refusing is asked again after 1, 2 and 4 s, and at once after it answers") {
    MdnsOverWifi mdns;
    static int starts = 0;
    static bool refusing = true;
    starts = 0;
    refusing = true;
    mm::platform::HostMdns responder;
    responder.begin = [](const char*) { ++starts; return !refusing; };
    responder.error = [] { return refusing ? "a service was refused" : ""; };
    mm::platform::setHostMdns(responder);
    {
        WiFiNetwork w;
        joinHomeOverWifi(w);   // at 1000 ms: the first start, refused
        REQUIRE(starts == 1);
        const auto at = [&](uint32_t ms) { mm::platform::setTestNowMs(ms); w.net.tick1s(); return starts; };
        CHECK(at(1500) == 1);   // waiting out 1 s
        CHECK(at(2000) == 2);   // then 2 s
        CHECK(at(3999) == 2);
        CHECK(at(4000) == 3);   // then 4 s
        CHECK(at(7999) == 3);
        refusing = false;
        CHECK(at(8000) == 4);   // announced
        CHECK(std::string(w.net.status()).find(".local") != std::string::npos);
    }
}

// The waits double to a minute and stay there, so a refusal that lasts costs one re-announcement a minute.
TEST_CASE("a responder that never answers is asked again at most once a minute") {
    MdnsOverWifi mdns;
    static int starts = 0;
    starts = 0;
    mm::platform::HostMdns responder;
    responder.begin = [](const char*) { ++starts; return false; };
    responder.error = [] { return "a service was refused"; };
    mm::platform::setHostMdns(responder);
    {
        WiFiNetwork w;
        joinHomeOverWifi(w);   // at 1 s
        const auto at = [&](uint32_t ms) { mm::platform::setTestNowMs(ms); w.net.tick1s(); return starts; };
        for (uint32_t t : {2000u, 4000u, 8000u, 16000u, 32000u, 64000u}) at(t);   // waits of 1, 2, 4, 8, 16 and 32 s
        REQUIRE(starts == 7);
        CHECK(at(123999) == 7);   // the next wait is the minute, not 64 s
        CHECK(at(124000) == 8);
        CHECK(at(183999) == 8);
        CHECK(at(184000) == 9);
    }
}

// A refusal that comes in a completion after the start returned, as dns_sd, Windows and Avahi report one, counts as a failed start.
TEST_CASE("a refusal reported after the start returned shows on the card and backs off like a failed start") {
    MdnsOverWifi mdns;
    static int starts = 0;
    starts = 0;
    mm::platform::HostMdns responder;
    responder.begin = [](const char*) { ++starts; return true; };   // accepted at once
    responder.error = [] { return "a service was refused"; };   // refused in the completion that follows
    mm::platform::setHostMdns(responder);
    {
        WiFiNetwork w;
        joinHomeOverWifi(w);   // at 1 s: started
        REQUIRE(starts == 1);
        const auto at = [&](uint32_t ms) { mm::platform::setTestNowMs(ms); w.net.tick1s(); return starts; };
        CHECK(at(1000) == 1);   // the refusal arrives: stopped, waiting 1 s
        CHECK(std::string(w.net.status()).find("mDNS failed (a service was refused)") != std::string::npos);
        CHECK(at(1999) == 1);
        CHECK(at(2000) == 2);
        CHECK(at(2000) == 2);   // refused again: the wait doubles
        CHECK(at(3999) == 2);
        CHECK(at(4000) == 3);
    }
}

// The wait is compared as a signed difference, so it holds across the wrap of the millisecond clock after 49 days.
TEST_CASE("a backoff that ends past the wrap of the millisecond clock still waits its time") {
    MdnsOverWifi mdns;
    static int starts = 0;
    starts = 0;
    mm::platform::HostMdns responder;
    responder.begin = [](const char*) { ++starts; return false; };
    responder.error = [] { return "a service was refused"; };
    mm::platform::setHostMdns(responder);
    mm::platform::setTestNowMs(0xFFFFFC19u);   // 999 ms before the wrap
    {
        WiFiNetwork w;
        joinHomeOverWifi(w);   // refused: the retry is due at 1 ms past the wrap
        REQUIRE(starts == 1);
        const auto at = [&](uint32_t ms) { mm::platform::setTestNowMs(ms); w.net.tick1s(); return starts; };
        CHECK(at(0xFFFFFFFFu) == 1);
        CHECK(at(1) == 2);
    }
}

// A start that fails halfway still holds the name or the services it announced, so the next interface change withdraws them all the same.
TEST_CASE("a responder that refused a service is stopped when the interface changes, like one that announced everything") {
    MdnsOverWifi mdns;
    static int ends = 0, starts = 0;
    ends = starts = 0;
    mm::platform::HostMdns refusing;
    refusing.begin = [](const char*) { ++starts; return false; };   // the name answers, a service does not
    refusing.end = [] { ++ends; };
    refusing.error = [] { return "a service was refused"; };
    mm::platform::setHostMdns(refusing);
    {
        WiFiNetwork w;
        joinHomeOverWifi(w);
        CHECK(std::string(w.net.status()).find("mDNS failed (a service was refused)") != std::string::npos);
        const int before = starts;
        switchToEthernet(w);
        CHECK(ends >= 1);   // withdrawn, though it announced only part of it
        w.net.tick1s();
        CHECK(starts == before + 1);   // and started at once on the new interface, its backoff forgotten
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
        answering = true;   // the daemon came up: the retry after the first wait announces the name
        mm::platform::setTestNowMs(2000);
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
