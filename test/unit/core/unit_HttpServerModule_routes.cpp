/// @module HttpServerModule
///
/// The module routes read a name the way the client encodes it, and every upload route asks for its length, driven over loopback.

#include "doctest.h"
#include "core/util/JsonUtil.h"   // the type list parses as one document
#include "core/module/Scheduler.h"
#include "core/util/ModuleFactory.h"
#include "core/system/HttpServerModule.h"
#include "core/system/DevicesModule.h"   // the boards a receivers text names
#include "core/system/FirmwareUpdateModule.h"   // g_otaBytesTotal: the size an accepted image announced
#include "core/system/WledPacket.h"      // a board announcing itself
#include "platform/platform_clock.h"   // millis, delayMs, setTestNowMs
#include "platform/platform_net.h"   // TcpConnection
#include "platform/platform_ota.h"   // updateMode, UpdateMode
#include "http_loopback.h"
#include "filesystem_fixture.h"   // KnobBench: a module whose file a live write must leave configured

#include <algorithm>
#include <cstring>
#include <string>

namespace {

constexpr uint16_t kTestPort = 18094;   // 18090 to 18093 belong to the connections, SD card, subscription and upload tests
constexpr uint16_t kImagePort = 18096;  // the image upload left unfinished lingers on its port, as the upload tests' do, so it has its own
using namespace http_loopback;

struct Dial : public mm::MoonModule {};
struct Rack : public mm::MoonModule {
    const char* acceptsChildRoles() const override { return "generic"; }
};

// One raw request on the test port.
std::string request(mm::HttpServerModule& http, const std::string& req) { return requestOnce(http, kTestPort, req); }

std::string withBody(const char* head, const std::string& body) {
    return std::string(head) + " HTTP/1.1\r\nContent-Length: " + std::to_string(body.size()) + "\r\n\r\n" + body;
}

/// A scheduler holding one `Rack`, served on the test port.
struct RackServer {
    mm::Scheduler s;
    Rack* rack = new Rack();
    mm::HttpServerModule http;
    RackServer() {
        rack->setName("Rack");
        s.addModule(rack);
        http.port = kTestPort;
        http.setScheduler(&s);
        http.setup();
    }
    ~RackServer() {
        http.release();
        s.deleteTree(rack);
    }
};

/// What a request whose body comes after its headers met: the slowest tick while the body was held back, and the reply once it came.
struct LateBody { uint32_t slowestTickMs = 0; std::string reply; };

/// Send `method path` with its headers alone, tick while the body is held back, then send `body` and read the reply.
LateBody sendBodyLate(mm::HttpServerModule& http, const std::string& request, const std::string& body) {
    LateBody out;
    const std::string head = request + " HTTP/1.1\r\nContent-Length: " + std::to_string(body.size()) + "\r\n\r\n";
    mm::platform::TcpConnection client;
    if (!connectAndAccept(http, client, kTestPort)) return out;
    if (!client.write(reinterpret_cast<const uint8_t*>(head.data()), head.size())) return out;
    for (int i = 0; i < 20; i++) {   // the headers are read, and the body has not come
        const uint32_t start = mm::platform::millis();
        http.tick20ms();
        out.slowestTickMs = std::max(out.slowestTickMs, mm::platform::millis() - start);
        mm::platform::delayMs(1);
    }
    if (!client.write(reinterpret_cast<const uint8_t*>(body.data()), body.size())) return out;
    out.reply = pumpUntil(http, client, 12);
    client.close();
    return out;
}

/// A module with one control a route can set.
struct Level : public mm::MoonModule {
    uint8_t level = 0;
    void defineControls() override { controls_.addControl("level", level, 0, 255); }
};

// A module with a receivers text, declared as a service declares one.
struct Sender : public mm::MoonModule {
    char receivers[64] = "192.168.1.125, MM-Eye, 10.0.0.9";
    void defineControls() override {
        controls_.addText("receivers", receivers, sizeof(receivers));
        controls_.setReceiversField(controls_.count() - 1);
    }
};

// A board announcing itself under `name` from 192.168.1.`last`.
void announce(mm::DevicesModule& devices, const char* name, uint8_t last) {
    const uint8_t ip[4] = {192, 168, 1, last};
    uint8_t pkt[mm::WledPacket::kSize];
    mm::WledPacket::build(pkt, ip, name, /*boardType=*/34, /*lightsOn=*/true);
    mm::WledPacket::stampMarker(pkt);
    devices.injectPacketForTest(pkt, sizeof(pkt), ip);
}

mm::MoonModule* childNamed(mm::MoonModule* parent, const char* name) {
    for (uint8_t i = 0; i < parent->childCount(); i++)
        if (parent->child(i) && std::strcmp(parent->child(i)->name(), name) == 0) return parent->child(i);
    return nullptr;
}

} // namespace

TEST_CASE("a module whose name holds a space is moved, replaced, renamed and deleted through its percent-encoded path, as it is read") {
    static bool registered = false;
    if (!registered) { mm::ModuleFactory::registerType<Dial>("RouteDial"); registered = true; }
    mm::Scheduler s;
    auto* rack = new Rack();
    rack->setName("Rack");
    s.addModule(rack);
    auto* a = new Dial(); a->setName("Dial A"); rack->addChild(a);
    auto* b = new Dial(); b->setName("Dial B"); rack->addChild(b);
    mm::HttpServerModule http;
    http.port = kTestPort;
    http.setScheduler(&s);
    http.setup();

    CHECK(request(http, withBody("POST /api/modules/Dial%20A/move", "{\"to\":1}")).rfind("HTTP/1.1 200", 0) == 0);
    CHECK(rack->child(1) == childNamed(rack, "Dial A"));
    CHECK(request(http, withBody("POST /api/modules/Dial%20B/replace", "{\"type\":\"RouteDial\",\"name\":\"Dial C\"}")).rfind("HTTP/1.1 200", 0) == 0);
    CHECK(childNamed(rack, "Dial C") != nullptr);
    mm::MoonModule* c = childNamed(rack, "Dial C");
    // The whole answer, read until the server closes, since the name is in the body that can arrive after the status line.
    mm::platform::TcpConnection client;
    REQUIRE(connectAndAccept(http, client, kTestPort));
    const std::string patch = withBody("PATCH /api/modules/Dial%20C", "{\"name\":\"Dial D\"}");
    REQUIRE(client.write(reinterpret_cast<const uint8_t*>(patch.data()), patch.size()));
    const std::string renamed = readUntilClosed(http, client);
    client.close();
    CHECK(renamed.rfind("HTTP/1.1 200", 0) == 0);
    CHECK(renamed.find("\"name\":\"Dial D\"") != std::string::npos);
    CHECK(childNamed(rack, "Dial D") == c);
    CHECK(request(http, "DELETE /api/modules/Dial%20A HTTP/1.1\r\n\r\n").rfind("HTTP/1.1 200", 0) == 0);
    CHECK(childNamed(rack, "Dial A") == nullptr);

    http.release();
    s.deleteTree(rack);
}

TEST_CASE("a firmware upload without a Content-Length is refused with 411, as every upload route refuses it") {
    mm::HttpServerModule http;
    http.port = kTestPort;
    http.setup();
    CHECK(request(http, "POST /api/firmware/upload HTTP/1.1\r\n\r\nxx").rfind("HTTP/1.1 411", 0) == 0);
    http.release();
}

// An Android package runs to tens of megabytes, past the 8 MB a request body holds elsewhere: a firmware image meets the platform's own ceiling, which otaBegin applies.
TEST_CASE("a firmware image past 8 MB reaches the install route rather than a 413"
          * doctest::skip(mm::platform::updateMode() != mm::platform::UpdateMode::Self)) {
    mm::HttpServerModule http;
    http.port = kImagePort;
    http.setup();
    mm::g_otaBytesTotal = 0;
    const std::string reply = requestOnce(http, kImagePort, "POST /api/firmware/upload HTTP/1.1\r\nContent-Length: 20000000\r\n\r\nPK");
    CHECK(reply.rfind("HTTP/1.1 413", 0) != 0);
    CHECK(mm::g_otaBytesTotal == 20000000u);   // the install route took the image and announced its size
    CHECK(requestOnce(http, kImagePort, "POST /api/modules HTTP/1.1\r\nContent-Length: 20000000\r\n\r\n{").rfind("HTTP/1.1 413", 0) == 0);   // any other body keeps the cap
    http.release();
    std::strncpy(mm::g_otaStatus, "idle", sizeof(mm::g_otaStatus));   // the abandoned install ends here, or the next install route answers 409
    mm::g_otaBytesTotal = 0;
}

// The route reads the URL on a device that updates itself; a container or a read-only build folder answers 501 first.
TEST_CASE("an image URL longer than the MoonBase handoff takes is refused with 400 rather than fetched cut short"
          * doctest::skip(mm::platform::updateMode() != mm::platform::UpdateMode::Self)) {
    mm::HttpServerModule http;
    http.port = kTestPort;
    http.setup();
    const std::string longUrl = "https://example.com/" + std::string(300, 'a') + ".bin";
    mm::platform::TcpConnection client;
    REQUIRE(connectAndAccept(http, client, kTestPort));
    const std::string req = withBody("POST /api/firmware/url", "{\"url\":\"" + longUrl + "\"}");
    REQUIRE(client.write(reinterpret_cast<const uint8_t*>(req.data()), req.size()));
    const std::string reply = readUntilClosed(http, client);   // the whole answer: the reason follows the status line
    client.close();
    CHECK(reply.rfind("HTTP/1.1 400", 0) == 0);
    CHECK(reply.find("url too long") != std::string::npos);
    http.release();
}

// The route reads the body MoonBase reads, so a script's request works on both images, and names why it refuses one.
TEST_CASE("the firmware URL route takes the bare URL as MoonBase does, and names a missing, unreadable or too long one"
          * doctest::skip(mm::platform::updateMode() != mm::platform::UpdateMode::Self)) {
    mm::HttpServerModule http;
    http.port = kTestPort;
    http.setup();
    const struct { std::string body; const char* why; } cases[] = {
        {"http://192.168.1.10/fw.bin", "url must start with https://"},   // bare, read: refused only for its scheme
        {"{}", "url required"},
        {"https://host/my file.bin", "url unreadable: JSON {url} or a bare URL"},   // the refusal names the two forms it reads
        {"{\"url\":\"https://host/\xc3\xa9.bin\"}", "url unreadable"},
        {"{\"url\":\"https://host/fw.bin\"", "url unreadable"},   // an object cut short before its closing brace
        {"{\"url\":\"https://host/\\q.bin\"}", "url unreadable"},   // an escape JSON does not have
        {"https://host/" + std::string(239, 'a') + ".bin", "url too long"},   // 256 characters, 1 past the 255 the MoonBase handoff takes
    };
    for (const auto& c : cases) {
        mm::platform::TcpConnection client;
        REQUIRE(connectAndAccept(http, client, kTestPort));
        const std::string req = withBody("POST /api/firmware/url", c.body);
        REQUIRE(client.write(reinterpret_cast<const uint8_t*>(req.data()), req.size()));
        const std::string reply = readUntilClosed(http, client);
        client.close();
        CHECK_MESSAGE(reply.rfind("HTTP/1.1 400", 0) == 0, c.body);
        CHECK_MESSAGE(reply.find(c.why) != std::string::npos, c.body);
    }
    http.release();
}

// Nothing authenticates an image fetched over plain http, so the route refuses it before any download, as ESP-IDF's esp_https_ota does.
TEST_CASE("a firmware URL over plain http is refused with 400 rather than fetched"
          * doctest::skip(mm::platform::updateMode() != mm::platform::UpdateMode::Self)) {
    mm::HttpServerModule http;
    http.port = kTestPort;
    http.setup();
    mm::platform::TcpConnection client;
    REQUIRE(connectAndAccept(http, client, kTestPort));
    const std::string req = withBody("POST /api/firmware/url", "{\"url\":\"http://192.168.1.10/fw.bin\"}");
    REQUIRE(client.write(reinterpret_cast<const uint8_t*>(req.data()), req.size()));
    const std::string reply = readUntilClosed(http, client);
    client.close();
    CHECK(reply.rfind("HTTP/1.1 400", 0) == 0);
    CHECK(reply.find("url must start with https://") != std::string::npos);
    http.release();
}

// A digest in another form than GitHub's 64 hex digits is refused before the download, rather than failing the install after it.
TEST_CASE("a firmware URL whose sha256 is no 64 hex digits is refused with 400"
          * doctest::skip(mm::platform::updateMode() != mm::platform::UpdateMode::Self)) {
    mm::HttpServerModule http;
    http.port = kTestPort;
    http.setup();
    for (const char* digest : {"sha256:0123", "zz", "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef0"}) {
        mm::platform::TcpConnection client;
        REQUIRE(connectAndAccept(http, client, kTestPort));
        const std::string req = withBody("POST /api/firmware/url", std::string("{\"url\":\"https://example.com/p.bin\",\"sha256\":\"") + digest + "\"}");
        REQUIRE(client.write(reinterpret_cast<const uint8_t*>(req.data()), req.size()));
        const std::string reply = readUntilClosed(http, client);
        client.close();
        CHECK_MESSAGE(reply.rfind("HTTP/1.1 400", 0) == 0, digest);
        CHECK_MESSAGE(reply.find("sha256 must be 64 hex digits") != std::string::npos, digest);
    }
    http.release();
}

// A name past what a module holds is refused on every route that names one, rather than cut short into a name that could match another module.
TEST_CASE("a module route whose name does not fit is refused with 400 on move, replace, rename, delete and read alike") {
    RackServer server;
    mm::HttpServerModule& http = server.http;
    const std::string longName(40, 'x');
    CHECK(request(http, withBody(("POST /api/modules/" + longName + "/move").c_str(), "{\"to\":0}")).rfind("HTTP/1.1 400", 0) == 0);
    CHECK(request(http, withBody(("POST /api/modules/" + longName + "/replace").c_str(), "{\"type\":\"RouteDial\"}")).rfind("HTTP/1.1 400", 0) == 0);
    CHECK(request(http, "DELETE /api/modules/" + longName + " HTTP/1.1\r\n\r\n").rfind("HTTP/1.1 400", 0) == 0);
    CHECK(request(http, withBody(("PATCH /api/modules/" + longName).c_str(), "{\"name\":\"X\"}")).rfind("HTTP/1.1 400", 0) == 0);
    const std::string pastAName(mm::MoonModule::kNameLen + 4, 'y');   // fits the route, not a module's name
    CHECK(request(http, "GET /api/modules/" + pastAName + " HTTP/1.1\r\n\r\n").rfind("HTTP/1.1 400", 0) == 0);
    CHECK(request(http, "DELETE /api/modules/" + pastAName + " HTTP/1.1\r\n\r\n").rfind("HTTP/1.1 400", 0) == 0);
    CHECK(request(http, "GET /api/modules/Rack HTTP/1.1\r\n\r\n").rfind("HTTP/1.1 200", 0) == 0);
}

// `?live=1` applies a document that marks nothing to save; it is read as a whole query parameter, so `xlive=1` and `live=10` are plain requests.
TEST_CASE("PATCH /api/state?live=1 applies without marking the tree to save, and only that exact parameter does") {
    static bool registered = false;
    if (!registered) { mm::ModuleFactory::registerType<Dial>("LiveDial"); registered = true; }
    RackServer server;
    mm::HttpServerModule& http = server.http;
    Rack* rack = server.rack;

    const std::string doc = R"({"Rack":{"A":{"type":"LiveDial"}}})";
    CHECK(request(http, withBody("PATCH /api/state?live=1", doc)).rfind("HTTP/1.1 200", 0) == 0);
    CHECK(childNamed(rack, "A") != nullptr);
    CHECK_FALSE(rack->dirty());
    for (const char* path : {"PATCH /api/state?xlive=1", "PATCH /api/state?live=10"}) {
        rack->clearDirty();
        const std::string another = std::string(R"({"Rack":{"B)") + (path[17] == 'x' ? "x" : "y") + R"(":{"type":"LiveDial"}}})";
        CHECK(request(http, withBody(path, another)).rfind("HTTP/1.1 200", 0) == 0);
        CHECK(rack->dirty());   // an ordinary request: saved
    }
}

// A show driving this device over `?live=1` meets a configured edit still waiting for its save: that edit goes to flash first, so the file keeps it.
TEST_CASE("PATCH /api/state?live=1 saves the configured edit still waiting first, so the file keeps the configured value") {
    KnobBench b("live_http");
    mm::HttpServerModule http;
    http.port = kTestPort;
    http.setScheduler(&b.scheduler);
    http.setup();
    REQUIRE(b.configureLevel());
    CHECK(request(http, withBody("PATCH /api/state?live=1", KnobBench::kLiveLevel)).rfind("HTTP/1.1 200", 0) == 0);
    CHECK(b.knob->level == 200);
    CHECK(b.fileKeepsConfigured());
    http.release();
}

// An ESP32 pushing a look sends its headers, then holds the small body back for the delayed ACK, and a lost segment comes a resend later. Every push once answered 400, then the eye froze waiting on the render loop.
TEST_CASE("a state document whose body comes after its headers applies, and the frame keeps running meanwhile") {
    static bool registered = false;
    if (!registered) { mm::ModuleFactory::registerType<Dial>("WaitDial"); registered = true; }
    RackServer server;
    const LateBody late = sendBodyLate(server.http, "PATCH /api/state?live=1", R"({"Rack":{"Waited":{"type":"WaitDial"}}})");
    CHECK(late.slowestTickMs < 20);
    CHECK(late.reply.rfind("HTTP/1.1 200", 0) == 0);
    CHECK(childNamed(server.rack, "Waited") != nullptr);
}

// The late-body race was fixed for state documents first, while every other route with a body still answered 400 on hardware: one rule now holds for each.
TEST_CASE("any request whose body comes after its headers is answered whole, and the frame keeps running meanwhile") {
    RackServer server;
    auto* knob = new Level();
    knob->setName("Knob");
    server.rack->addChild(knob);
    knob->rebuildControls();
    const LateBody late = sendBodyLate(server.http, "POST /api/control", R"({"module":"Knob","control":"level","value":7})");
    CHECK(late.slowestTickMs < 20);
    CHECK(late.reply.rfind("HTTP/1.1 200", 0) == 0);
    CHECK(knob->level == 7);
}

// A byte every few seconds once kept a slot forever, the stall guard seeing progress each time: a body now owes a minimum in every window.
TEST_CASE("a body that trickles a byte a second is answered 400 once its window ends, its slot free again") {
    struct Clock { ~Clock() { mm::platform::setTestNowMs(0); } } clock;
    mm::platform::setTestNowMs(1000);
    RackServer server;
    const std::string body(100, ' ');
    const std::string head = "POST /api/control HTTP/1.1\r\nContent-Length: 100\r\n\r\n";
    mm::platform::TcpConnection client;
    REQUIRE(connectAndAccept(server.http, client, kTestPort));
    REQUIRE(client.write(reinterpret_cast<const uint8_t*>(head.data()), head.size()));
    std::string reply;
    for (int second = 1; second <= 12 && reply.empty(); second++) {
        REQUIRE(client.write(reinterpret_cast<const uint8_t*>(body.data()), 1));
        mm::platform::setTestNowMs(1000 + second * 1000);
        for (int i = 0; i < 3; i++) { mm::platform::delayMs(1); server.http.tick20ms(); }
        char buf[256];
        const int n = client.read(reinterpret_cast<uint8_t*>(buf), sizeof(buf));
        if (n > 0) reply.assign(buf, static_cast<size_t>(n));
    }
    CHECK(reply.rfind("HTTP/1.1 400", 0) == 0);
    client.close();
}

namespace {
// Sends one raw request and reads until the server closes, the whole answer.
std::string requestWhole(mm::HttpServerModule& http, const std::string& req) {
    mm::platform::TcpConnection client;
    if (!connectAndAccept(http, client, kTestPort)) return {};
    if (!client.write(reinterpret_cast<const uint8_t*>(req.data()), req.size())) return {};
    std::string out = readUntilClosed(http, client);
    client.close();
    return out;
}
}  // namespace

// Every page load built every registered module to read its defaults, 0.6 s and a burst of allocations on a classic ESP32, which once ran it out of memory.
TEST_CASE("the type list arrives whole with its tag, and a browser holding that tag is answered 304 with no body") {
    if (mm::ModuleFactory::typeCount() == 0) mm::ModuleFactory::registerType<Dial>("RouteDial");
    RackServer server;
    const std::string full = requestWhole(server.http, "GET /api/types HTTP/1.1\r\n\r\n");
    REQUIRE(full.rfind("HTTP/1.1 200", 0) == 0);
    const size_t at = full.find("\r\n\r\n");
    REQUIRE(at != std::string::npos);
    mm::json::JsonDoc doc;
    CHECK(mm::json::parse(full.c_str() + at + 4, doc));
    for (uint8_t i = 0; i < mm::ModuleFactory::typeCount(); i++)
        if (const char* name = mm::ModuleFactory::typeName(i))
            CHECK(full.find(std::string("\"name\":\"") + name + "\"") != std::string::npos);
    const size_t tagAt = full.find("ETag: ");
    REQUIRE(tagAt != std::string::npos);
    const std::string tag = full.substr(tagAt + 6, full.find("\r\n", tagAt) - tagAt - 6);

    const std::string again = requestWhole(server.http, "GET /api/types HTTP/1.1\r\nIf-None-Match: " + tag + "\r\n\r\n");
    CHECK(again.rfind("HTTP/1.1 304", 0) == 0);
    CHECK(again.find("\r\n\r\n") + 4 == again.size());   // headers only
}

namespace {
// A module whose release, like Network's or the camera's, would shut down state its live instance owns.
struct ReleaseCounter : public mm::MoonModule {
    static inline int releases = 0;
    void release() override { releases++; mm::MoonModule::release(); }
};
}  // namespace

// Found as mDNS going silent each time a browser opened the page: the defaults probe released a NetworkModule, which freed the live one's mDNS stack.
TEST_CASE("the type list reads each type's defaults from an unreleased probe, so a page load shuts down nothing a live module owns") {
    static bool registered = false;
    if (!registered) { mm::ModuleFactory::registerType<ReleaseCounter>("ReleaseCounter"); registered = true; }
    RackServer server;
    ReleaseCounter::releases = 0;
    const std::string full = requestWhole(server.http, "GET /api/types HTTP/1.1\r\n\r\n");
    REQUIRE(full.find("\"name\":\"ReleaseCounter\"") != std::string::npos);
    CHECK(ReleaseCounter::releases == 0);
}

namespace {

// The full state with a Sender whose receivers text is `receivers`, as the device list hears MM-S31 at .125 and MM-Eye at .30.
std::string stateWithReceivers(const char* receivers) {
    RackServer server;
    mm::DevicesModule devices;
    devices.setup();
    devices.applyState();
    announce(devices, "MM-S31", 125);
    announce(devices, "MM-Eye", 30);
    auto* sender = new Sender();
    sender->setName("Sender");
    std::strcpy(sender->receivers, receivers);
    server.rack->addChild(sender);
    sender->rebuildControls();
    mm::platform::TcpConnection client;
    REQUIRE(connectAndAccept(server.http, client, kTestPort));
    const char* req = "GET /api/state HTTP/1.1\r\nHost: test\r\n\r\n";
    REQUIRE(client.write(reinterpret_cast<const uint8_t*>(req), std::strlen(req)));
    const std::string reply = readUntilClosed(server.http, client);
    client.close();
    devices.release();
    return reply;
}

}  // namespace

// An address says nothing about which board it is: the state names each board the device list knows, and leaves a desk or a computer alone.
TEST_CASE("a receivers text carries the boards the device list knows among its entries, each address with its name and each name with its address") {
    const std::string reply = stateWithReceivers("192.168.1.125, MM-Eye, 10.0.0.9");
    CHECK(reply.find(R"("known":{"192.168.1.125":"MM-S31","MM-Eye":"192.168.1.30"})") != std::string::npos);   // 10.0.0.9 is no board heard
}

// The interface tells a receivers text by its `known`, so a text naming no board still carries it, empty, and the note can follow an edit.
TEST_CASE("a receivers text naming no board the device list knows carries an empty known") {
    CHECK(stateWithReceivers("10.0.0.9").find(R"("known":{})") != std::string::npos);
}
