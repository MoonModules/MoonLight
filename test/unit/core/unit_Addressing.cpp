/// @module Addressing

/// One rule for reaching many receivers: each mode sends exactly where it says, a network proven to drop multicast adds a broadcast copy, and a stream reaches only receivers on a network this device holds.

#include "doctest.h"
#include "core/util/Addressing.h"
#include "core/util/NameResolver.h"   // resolveReceivers, which marks each receiver on-link or not
#include "platform/platform_net.h"     // netOnLink, setTestOnLinkNetwork

#include <string>
#include <vector>

namespace {
/// The addresses one send reached, as dotted text.
struct Recorder {
    std::vector<std::string> to;
    void operator()(const uint8_t ip[4]) {
        to.push_back(std::to_string(ip[0]) + "." + std::to_string(ip[1]) + "." + std::to_string(ip[2]) + "." + std::to_string(ip[3]));
    }
};
mm::Receiver receiver(uint8_t a, uint8_t b, uint8_t c, uint8_t d) {
    mm::Receiver h;
    h.ip[0] = a; h.ip[1] = b; h.ip[2] = c; h.ip[3] = d;
    return h;
}
const mm::Receiver kReceivers[3] = {receiver(192, 168, 1, 10), receiver(0, 0, 0, 0), receiver(192, 168, 1, 12)};
const uint8_t kGroup[4] = {239, 255, 77, 78};
}  // namespace

TEST_CASE("unicast sends a copy to each receiver, skipping one not resolved yet") {
    Recorder r;
    mm::sendAddressed(mm::Addressing::Unicast, mm::Traffic::Occasional, kReceivers, 3, kGroup, r);
    CHECK(r.to == std::vector<std::string>{"192.168.1.10", "192.168.1.12"});
}

TEST_CASE("multicast sends one copy to the group, and broadcast one to every device") {
    Recorder m;
    mm::sendAddressed(mm::Addressing::Multicast, mm::Traffic::Occasional, kReceivers, 3, kGroup, m);
    CHECK(m.to == std::vector<std::string>{"239.255.77.78"});
    Recorder b;
    mm::sendAddressed(mm::Addressing::Broadcast, mm::Traffic::Occasional, kReceivers, 3, kGroup, b);
    CHECK(b.to == std::vector<std::string>{"255.255.255.255"});
    Recorder both;
    mm::sendAddressed(mm::Addressing::MulticastBroadcast, mm::Traffic::Occasional, kReceivers, 3, kGroup, both);
    CHECK(both.to == std::vector<std::string>{"239.255.77.78", "255.255.255.255"});
}

TEST_CASE("a network proven to drop multicast adds a broadcast copy to occasional traffic, never to a light stream") {
    mm::NetworkPath::current().multicastDropped = true;
    Recorder occasional, stream;
    mm::sendAddressed(mm::Addressing::Multicast, mm::Traffic::Occasional, kReceivers, 3, kGroup, occasional);
    mm::sendAddressed(mm::Addressing::Multicast, mm::Traffic::FrameRate, kReceivers, 3, kGroup, stream);
    mm::NetworkPath::current().multicastDropped = false;
    CHECK(occasional.to == std::vector<std::string>{"239.255.77.78", "255.255.255.255"});
    CHECK(stream.to == std::vector<std::string>{"239.255.77.78"});   // a broadcast copy per universe would flood the LAN
}

TEST_CASE("an address is on-link inside a held network by its mask, and multicast and the broadcast always are") {
    const uint8_t own[4] = {10, 0, 0, 5}, mask[4] = {255, 0, 0, 0};
    mm::platform::setTestOnLinkNetwork(own, mask);
    const uint8_t inside[4] = {10, 200, 1, 1}, outside[4] = {11, 0, 0, 1}, group[4] = {239, 255, 0, 1};
    CHECK(mm::platform::netOnLink(inside));
    CHECK_FALSE(mm::platform::netOnLink(outside));
    CHECK(mm::platform::netOnLink(group));
    CHECK(mm::platform::netOnLink(mm::kBroadcastAddress));
    const uint8_t none[4] = {};
    CHECK_FALSE(mm::platform::inNetwork(inside, none, mask));   // an unaddressed interface holds no network
}

// Every other case answers from one test network; this one walks the machine's own interfaces, as a running device does, so the walk and the watcher it starts run under test.
TEST_CASE("the host's own interfaces hold loopback and no documentation address") {
    mm::platform::setTestOnLinkNetwork(nullptr, nullptr);   // back to the interfaces; the next case's setup sets its network again
    const uint8_t loopback[4] = {127, 0, 0, 1}, testNet[4] = {203, 0, 113, 1};   // RFC 5737 TEST-NET-3, routed nowhere
    CHECK(mm::platform::netHolds(loopback));     // every machine that runs the suite has lo up
    CHECK_FALSE(mm::platform::netHolds(testNet));
    CHECK(mm::platform::netOnLink(loopback));   // the same answer through the scope rule
}

// The stream protocols are local-network ones, so a receiver behind the gateway is a stale address that would flood the uplink: 25 Mbit/s through a travel router's VPN on 2026-12-10.
TEST_CASE("a stream skips a receiver on no network this device holds, occasional traffic still reaches it, and the status names it") {
    const uint8_t travel[4] = {192, 168, 8, 150}, mask[4] = {255, 255, 255, 0};
    mm::platform::setTestOnLinkNetwork(travel, mask);
    mm::Receiver list[mm::kMaxReceivers];
    uint8_t n = 0;
    mm::resolveReceivers("192.168.8.20, 192.168.1.156", list, n);
    REQUIRE(n == 2);
    Recorder stream, occasional;
    mm::sendAddressed(mm::Addressing::Unicast, mm::Traffic::FrameRate, list, n, kGroup, stream);
    mm::sendAddressed(mm::Addressing::Unicast, mm::Traffic::Occasional, list, n, kGroup, occasional);
    CHECK(stream.to == std::vector<std::string>{"192.168.8.20"});
    CHECK(occasional.to == std::vector<std::string>{"192.168.8.20", "192.168.1.156"});
    char status[64];
    REQUIRE(mm::describeOffLink(status, sizeof(status), list, n));
    CHECK(std::string(status) == "192.168.1.156 not on this network: skipped");

    SUBCASE("back on the receiver's network, the next resolution sends to it again") {
        const uint8_t home[4] = {192, 168, 1, 147};
        mm::platform::setTestOnLinkNetwork(home, mask);
        mm::resolveReceivers("192.168.8.20, 192.168.1.156", list, n);
        Recorder again;
        mm::sendAddressed(mm::Addressing::Unicast, mm::Traffic::FrameRate, list, n, kGroup, again);
        CHECK(again.to == std::vector<std::string>{"192.168.1.156"});
        CHECK(mm::describeOffLink(status, sizeof(status), list, n));   // now the travel receiver is the one skipped
        CHECK(std::string(status) == "192.168.8.20 not on this network: skipped");
    }
}

// A routed lighting network, a VPN peer or a container on a bridge reaches its receivers through a gateway, which the Network card's `routedReceivers` allows.
TEST_CASE("with routed receivers allowed, a stream reaches a receiver beyond this device's networks, and no status names it") {
    const uint8_t own[4] = {172, 17, 0, 2}, mask[4] = {255, 255, 0, 0};   // a container's bridge network
    mm::platform::setTestOnLinkNetwork(own, mask);
    struct Allow { Allow() { mm::NetworkPath::current().routedReceivers = true; } ~Allow() { mm::NetworkPath::current().routedReceivers = false; } } allow;
    mm::Receiver list[mm::kMaxReceivers];
    uint8_t n = 0;
    mm::resolveReceivers("192.168.1.156", list, n);
    REQUIRE(n == 1);
    CHECK_FALSE(list[0].onLink);   // the fact stays as it is; the setting lets the stream past it
    Recorder stream;
    mm::sendAddressed(mm::Addressing::Unicast, mm::Traffic::FrameRate, list, n, kGroup, stream);
    CHECK(stream.to == std::vector<std::string>{"192.168.1.156"});
    char status[64];
    CHECK_FALSE(mm::describeOffLink(status, sizeof(status), list, n));
}
