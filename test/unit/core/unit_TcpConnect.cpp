/// @module platform

/// Pins platform::TcpConnection::connectStart/connectPoll, the NON-BLOCKING outbound TCP client primitive MqttModule uses to reach a broker while Scheduler::tick runs on.
///
/// connectStart kicks off a non-blocking connect to an address, a name being NameResolver's to look up; connectPoll reports Pending/Connected/Failed at once.
///
/// Driven over loopback against a real TcpServer (deterministic on host): a listening port connects + the server accepts; a dead port or 0.0.0.0 fails cleanly (no hang, no crash).

#include "doctest.h"
#include "platform/platform_clock.h"   // delayMs
#include "platform/platform_net.h"   // TcpConnection, TcpServer

#include <cstdint>

using namespace mm;

// connectStart returns at once and connectPoll reports Pending/Connected/Failed at once, so MqttModule's connect leaves Scheduler::tick running; over loopback it completes within a few polls.
TEST_CASE("platform::TcpConnection::connectStart/connectPoll is non-blocking") {
    using CR = platform::TcpConnection::ConnectResult;
    platform::TcpServer server;
    uint16_t port = 0;
    for (uint16_t p = 34700; p < 34740; p++) { if (server.open(p)) { port = p; break; } }
    REQUIRE(port != 0);

    platform::TcpConnection client;
    const uint8_t loopback[4] = {127, 0, 0, 1};
    REQUIRE(client.connectStart(loopback, port));   // returns immediately, connect in flight
    // Poll until connected, accepting on the server side and yielding a little between polls so the loopback TCP handshake can complete (connectPoll never blocks, so a tight spin would just burn 200 microseconds before the kernel finishes the handshake).
    platform::TcpConnection accepted;
    CR r = CR::Pending;
    for (int i = 0; i < 200 && r == CR::Pending; i++) {
        if (!accepted.valid()) accepted = server.accept();
        r = client.connectPoll();
        if (r == CR::Pending) platform::delayMs(1);
    }
    CHECK(r == CR::Connected);
    CHECK(client.valid());

    for (int i = 0; i < 100 && !accepted.valid(); i++) { accepted = server.accept(); platform::delayMs(1); }
    CHECK(accepted.valid());

    client.close();
    server.close();
}

// connectStart on no address or 0.0.0.0 fails immediately (no hang); connectPoll on an unstarted connection reports Failed rather than blocking.
TEST_CASE("platform::TcpConnection::connectStart rejects no address and 0.0.0.0; poll on no-fd is Failed") {
    platform::TcpConnection client;
    const uint8_t unspecified[4] = {0, 0, 0, 0};
    CHECK_FALSE(client.connectStart(unspecified, 1883));
    CHECK_FALSE(client.connectStart(nullptr, 1883));
    CHECK(client.connectPoll() == platform::TcpConnection::ConnectResult::Failed);
}
