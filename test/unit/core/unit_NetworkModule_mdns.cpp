/// @module NetworkModule
/// Unit tests for the local name: the Network card's mDNS line, a responder's refusals and their backoff, and the responder a computer lends.

#include "doctest.h"
#include "platform_config.h"   // pulls in platform::hasWiFi before NetworkModule.h
#include "core/system/SystemModule.h"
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

namespace {
// A computer's responder lent over WiFi that counts its starts and stops; it refuses while `refusing` holds: at the start, or with `late` in the completion after an accepted start.
struct CountingResponder : MdnsOverWifi {
    static inline int starts = 0, ends = 0;
    static inline bool refusing = true, late = false;
    explicit CountingResponder(bool lateRefusal = false) {
        starts = ends = 0;
        refusing = true;
        late = lateRefusal;
        mm::platform::HostMdns responder;
        responder.begin = [](const char*) { ++starts; return late || !refusing; };
        responder.end = [] { ++ends; };
        responder.error = [] { return refusing ? "a service was refused" : ""; };
        mm::platform::setHostMdns(responder);
    }
    // One tick at `ms`, and the starts so far.
    int at(WiFiNetwork& w, uint32_t ms) {
        mm::platform::setTestNowMs(ms);
        w.net.tick1s();
        return starts;
    }
};
}  // namespace

// A refusal that lasts re-announces the services that work with every retry, so the retries back off: 1 s, then twice as long each time, up to a minute.
TEST_CASE("a responder that keeps refusing is asked again after 1, 2 and 4 s, and at once after it answers") {
    CountingResponder r;
    {
        WiFiNetwork w;
        joinHomeOverWifi(w);   // at 1000 ms: the first start, refused
        REQUIRE(r.starts == 1);
        CHECK(r.at(w, 1500) == 1);   // waiting out 1 s
        CHECK(r.at(w, 2000) == 2);   // then 2 s
        CHECK(r.at(w, 3999) == 2);
        CHECK(r.at(w, 4000) == 3);   // then 4 s
        CHECK(r.at(w, 7999) == 3);
        r.refusing = false;
        CHECK(r.at(w, 8000) == 4);   // announced
        CHECK(std::string(w.net.status()).find(".local") != std::string::npos);
    }
}

// The waits double to a minute and stay there, so a refusal that lasts costs one re-announcement a minute.
TEST_CASE("a responder that never answers is asked again at most once a minute") {
    CountingResponder r;
    {
        WiFiNetwork w;
        joinHomeOverWifi(w);   // at 1 s
        for (uint32_t t : {2000u, 4000u, 8000u, 16000u, 32000u, 64000u}) r.at(w, t);   // waits of 1, 2, 4, 8, 16 and 32 s
        REQUIRE(r.starts == 7);
        CHECK(r.at(w, 123999) == 7);   // the next wait is the minute, not 64 s
        CHECK(r.at(w, 124000) == 8);
        CHECK(r.at(w, 183999) == 8);
        CHECK(r.at(w, 184000) == 9);
    }
}

// A refusal that comes in a completion after the start returned, as dns_sd, Windows and Avahi report one, counts as a failed start.
TEST_CASE("a refusal reported after the start returned shows on the card and backs off like a failed start") {
    CountingResponder r(/*lateRefusal=*/true);   // accepted at once, refused in the completion that follows
    {
        WiFiNetwork w;
        joinHomeOverWifi(w);   // at 1 s: started
        REQUIRE(r.starts == 1);
        CHECK(r.at(w, 1000) == 1);   // the refusal arrives: stopped, waiting 1 s
        CHECK(std::string(w.net.status()).find("mDNS failed (a service was refused)") != std::string::npos);
        CHECK(r.at(w, 1999) == 1);
        CHECK(r.at(w, 2000) == 2);
        CHECK(r.at(w, 2000) == 2);   // refused again: the wait doubles
        CHECK(r.at(w, 3999) == 2);
        CHECK(r.at(w, 4000) == 3);
    }
}

// The wait is compared as a signed difference, so it holds across the wrap of the millisecond clock after 49 days.
TEST_CASE("a backoff that ends past the wrap of the millisecond clock still waits its time") {
    CountingResponder r;
    mm::platform::setTestNowMs(0xFFFFFC19u);   // 999 ms before the wrap
    {
        WiFiNetwork w;
        joinHomeOverWifi(w);   // refused: the retry is due at 1 ms past the wrap
        REQUIRE(r.starts == 1);
        CHECK(r.at(w, 0xFFFFFFFFu) == 1);
        CHECK(r.at(w, 1) == 2);
    }
}

// The reason a failed start gave clearing means the responder answers again, so it starts then rather than when its wait ends.
TEST_CASE("a responder whose refusal clears during the wait starts at once") {
    CountingResponder r;
    {
        WiFiNetwork w;
        joinHomeOverWifi(w);   // at 1 s: refused
        r.at(w, 2000);
        r.at(w, 4000);   // refused three times: the next wait ends at 8 s
        REQUIRE(r.starts == 3);
        r.refusing = false;
        CHECK(r.at(w, 5000) == 4);   // started, three seconds before the wait ends
    }
}

// A start that stays clean through the wait it ended on starts the backoff over, so a later refusal waits 1 s, not twice the last wait.
TEST_CASE("a responder that stayed clean through its wait backs off from 1 s again") {
    CountingResponder r;
    {
        WiFiNetwork w;
        joinHomeOverWifi(w);   // at 1 s: refused, waiting 1 s
        r.at(w, 2000);   // refused, waiting 2 s
        r.refusing = false;
        REQUIRE(r.at(w, 3000) == 3);   // the reason cleared: started, and clean through the 2 s that follow
        r.at(w, 5000);
        r.refusing = true;   // refused later, in a completion
        CHECK(r.at(w, 6000) == 3);   // stopped, waiting 1 s
        CHECK(r.at(w, 6999) == 3);
        CHECK(r.at(w, 7000) == 4);
    }
}

// A rename is a new name to announce, so it starts at once whatever wait the old name was in.
TEST_CASE("a rename during the wait starts the responder under the new name at once") {
    CountingResponder r;
    mm::SystemModule sys;
    sys.rebuildControls();
    for (uint8_t i = 0; i < sys.controls().count(); i++)
        if (std::strcmp(sys.controls()[i].name, "deviceName") == 0) std::strcpy(static_cast<char*>(sys.controls()[i].ptr), "MM-Old");
    {
        WiFiNetwork w;
        w.net.setSystemModule(&sys);
        joinHomeOverWifi(w);   // at 1 s: refused, waiting 1 s
        r.at(w, 2000);   // refused, waiting 2 s
        REQUIRE(r.starts == 2);
        for (uint8_t i = 0; i < sys.controls().count(); i++)
            if (std::strcmp(sys.controls()[i].name, "deviceName") == 0) std::strcpy(static_cast<char*>(sys.controls()[i].ptr), "MM-New");
        CHECK(r.at(w, 2500) == 3);   // started under the new name, inside the old name's wait
    }
}

// A start that fails halfway still holds the name or the services it announced, so the next interface change withdraws them all the same.
TEST_CASE("a responder that refused a service is stopped when the interface changes, like one that announced everything") {
    CountingResponder r;   // the name answers, a service does not
    {
        WiFiNetwork w;
        joinHomeOverWifi(w);
        CHECK(std::string(w.net.status()).find("mDNS failed (a service was refused)") != std::string::npos);
        const int before = r.starts;
        switchToEthernet(w);
        CHECK(r.ends >= 1);   // withdrawn, though it announced only part of it
        w.net.tick1s();
        CHECK(r.starts == before + 1);   // and started at once on the new interface, its backoff forgotten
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
