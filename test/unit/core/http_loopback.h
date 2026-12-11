#pragma once

/// Loopback helpers the HTTP server tests share: connect a client and let the server accept it, tick until a reply arrives, read a close, make a payload.

#include "core/system/HttpServerModule.h"
#include "platform/platform_clock.h"   // delayMs
#include "platform/platform_net.h"   // TcpConnection

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>
#include <thread>
#include <vector>

namespace http_loopback {

using CR = mm::platform::TcpConnection::ConnectResult;

/// 127.0.0.1, where the test's server listens.
inline constexpr uint8_t kLoopback[4] = {127, 0, 0, 1};

/// Connects `client` to the server on `port`, then ticks once so the server accepts it.
inline bool connectAndAccept(mm::HttpServerModule& http, mm::platform::TcpConnection& client, uint16_t port) {
    if (!client.connectStart(kLoopback, port)) return false;
    CR r = CR::Pending;
    for (int i = 0; i < 500 && r == CR::Pending; i++) {
        r = client.connectPoll();
        if (r == CR::Pending) mm::platform::delayMs(1);
    }
    if (r != CR::Connected) return false;
    mm::platform::delayMs(5);
    http.tick20ms();
    return true;
}

/// Ticks the server, accumulating what the client reads, until it holds at least `wantAtLeast` bytes or `maxTicks` is spent.
inline std::string pumpUntil(mm::HttpServerModule& http, mm::platform::TcpConnection& client,
                             size_t wantAtLeast, int maxTicks = 3000) {
    std::string out;
    char buf[4096];
    for (int i = 0; i < maxTicks && out.size() < wantAtLeast; i++) {
        http.tick20ms();
        const int n = client.read(reinterpret_cast<uint8_t*>(buf), sizeof(buf));
        if (n > 0) out.append(buf, static_cast<size_t>(n));
        else mm::platform::delayMs(1);
    }
    return out;
}

/// Sends one raw request on its own connection and returns the reply once its status line has arrived.
inline std::string requestOnce(mm::HttpServerModule& http, uint16_t port, const std::string& req) {
    mm::platform::TcpConnection client;
    if (!connectAndAccept(http, client, port)) return {};
    if (!client.write(reinterpret_cast<const uint8_t*>(req.data()), req.size())) return {};
    std::string reply = pumpUntil(http, client, 12);
    client.close();
    return reply;
}

/// Tick the server and read `client` until the server closes it: the whole answer.
inline std::string readUntilClosed(mm::HttpServerModule& http, mm::platform::TcpConnection& client) {
    std::string out;
    char buf[4096];
    for (int i = 0; i < 3000; i++) {
        http.tick20ms();
        const int n = client.read(reinterpret_cast<uint8_t*>(buf), sizeof(buf));
        if (n > 0) out.append(buf, static_cast<size_t>(n));
        else if (n == 0) break;   // the server closed: the answer is complete
        else mm::platform::delayMs(1);
    }
    return out;
}

/// What a read answers after the server closes the socket: -1 while the close is in flight, then 0.
inline int readAfterClose(mm::platform::TcpConnection& client) {
    char buf[32];
    int got = -1;
    for (int ms = 0; ms < 200 && got == -1; ms++) {
        got = client.read(reinterpret_cast<uint8_t*>(buf), sizeof(buf));
        if (got == -1) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    return got;
}

/// Connects `client`, posts `body` to `path` and returns the reply once its status line has arrived.
inline std::string postSmall(mm::HttpServerModule& http, mm::platform::TcpConnection& client, uint16_t port,
                             const char* path, const std::string& body) {
    if (!connectAndAccept(http, client, port)) return {};
    const std::string req = std::string("POST /api/file?path=") + path + " HTTP/1.1\r\nContent-Length: " +
                            std::to_string(body.size()) + "\r\n\r\n" + body;
    if (!client.write(reinterpret_cast<const uint8_t*>(req.data()), req.size())) return {};
    return pumpUntil(http, client, 12);
}

/// A deterministic byte pattern, longer than one 4 KB transfer chunk when `n` is, so an upload spans several ticks.
inline std::string pattern(size_t n) {
    std::string s(n, '\0');
    for (size_t i = 0; i < n; i++) s[i] = static_cast<char>('A' + (i % 26));
    return s;
}

/// One masked client frame of up to 125 bytes, as a browser sends it (RFC 6455 §5.3).
inline std::vector<uint8_t> clientFrame(const uint8_t* payload, size_t n, uint8_t opcode) {
    std::vector<uint8_t> f = {static_cast<uint8_t>(0x80 | opcode), static_cast<uint8_t>(0x80 | n), 1, 2, 3, 4};
    for (size_t i = 0; i < n; i++) f.push_back(payload[i] ^ f[2 + (i & 3)]);
    return f;
}

/// A text frame, or a control frame carrying `text`.
inline std::vector<uint8_t> clientFrame(const char* text, uint8_t opcode = 0x1) {
    return clientFrame(reinterpret_cast<const uint8_t*>(text), std::strlen(text), opcode);
}

/// A WebSocket client over loopback, reading the server's unmasked frames as the server ticks.
struct WsClient {
    /// The server under test, ticked while the client waits.
    mm::HttpServerModule& http;
    /// The client's end of the loopback connection.
    mm::platform::TcpConnection conn;
    /// Bytes read but not yet a whole frame.
    std::vector<uint8_t> in;

    /// Connect and upgrade to a WebSocket on `path`, true once the server answers 101.
    bool open(uint16_t port, const char* path = "/ws") {
        if (!connectAndAccept(http, conn, port)) return false;
        const std::string upgrade = std::string("GET ") + path + " HTTP/1.1\r\nHost: test\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n"
                                    "Sec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\r\nSec-WebSocket-Version: 13\r\n\r\n";
        if (!conn.write(reinterpret_cast<const uint8_t*>(upgrade.data()), upgrade.size())) return false;
        std::string handshake;
        for (int i = 0; i < 300 && handshake.find("\r\n\r\n") == std::string::npos; i++) {
            http.tick20ms();
            char buf[512];
            const int n = conn.read(reinterpret_cast<uint8_t*>(buf), sizeof(buf));
            if (n > 0) handshake.append(buf, n);
            mm::platform::delayMs(1);
        }
        return handshake.rfind("HTTP/1.1 101", 0) == 0;
    }

    /// One text frame, or a control frame carrying `text`.
    bool send(const char* text, uint8_t opcode = 0x1) {
        const auto f = clientFrame(text, opcode);
        return conn.write(f.data(), f.size());
    }

    /// One binary frame of up to 125 bytes, such as a preview request.
    bool sendBinary(const uint8_t* payload, size_t n) {
        const auto f = clientFrame(payload, n, 0x2);
        return conn.write(f.data(), f.size());
    }

    /// Subscribe and take the whole first document until its stream ends: a client waiting for patches.
    bool settleOn(const char* subscribe) {
        std::vector<uint8_t> opcodes;
        return send(subscribe) && message(opcodes).rfind("{\"modules\":[", 0) == 0 && message(opcodes, 20).empty();
    }

    /// The next whole message and the opcode of each of its frames, empty when none arrives within `ticks`.
    std::string message(std::vector<uint8_t>& opcodes, int ticks = 2000) {
        std::string out;
        opcodes.clear();
        for (int i = 0; i < ticks; i++) {
            http.tick20ms();
            uint8_t buf[4096];
            const int n = conn.read(buf, sizeof(buf));
            if (n > 0) in.insert(in.end(), buf, buf + n);
            while (in.size() >= 2) {
                size_t len = in[1] & 0x7F, hdr = 2;
                if (len == 126) { if (in.size() < 4) break; len = (size_t(in[2]) << 8) | in[3]; hdr = 4; }
                else if (len == 127) {   // the 64-bit form a message of 64 KiB or more takes (RFC 6455 §5.2)
                    if (in.size() < 10) break;
                    len = 0;
                    for (int k = 0; k < 8; k++) len = (len << 8) | in[2 + k];
                    hdr = 10;
                }
                if (in.size() < hdr + len) break;
                opcodes.push_back(in[0] & 0x0F);
                const bool fin = (in[0] & 0x80) != 0;
                out.append(reinterpret_cast<const char*>(in.data() + hdr), len);
                in.erase(in.begin(), in.begin() + static_cast<long>(hdr + len));
                if (fin) return out;
            }
            if (n <= 0) mm::platform::delayMs(1);
        }
        return "";
    }
};

}  // namespace http_loopback
