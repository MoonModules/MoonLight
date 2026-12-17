/// @module HttpServerModule
///
/// A control client receives its subscribed modules in full and an outline of the rest, in fragments; two roots show what a subscription leaves out, read off a real socket.

#include "doctest.h"
#include "core/system/HttpServerModule.h"
#include "core/module/Scheduler.h"
#include "core/module/MoonModule.h"
#include "core/util/JsonSink.h"
#include "core/util/JsonUtil.h"
#include "http_loopback.h"
#include "platform/platform_clock.h"   // delayMs
#include "platform/platform_heap.h"   // setTestMaxAllocBlock, setTestFreeSendHeap, setTestAllocRefusedFrom
#include "platform/platform_net.h"   // TcpConnection

#include <algorithm> // std::max
#include <cstdio>    // std::snprintf, the wide module's control names
#include <cstring>
#include <string>    // std::string: named explicitly, GCC does not pull it in transitively
#include <vector>

namespace {

using namespace http_loopback;

struct Knob : public mm::MoonModule {
    uint8_t value = 10;
    void defineControls() override { controls_.addControl("value", value, 0, 100); }
};

// Forty controls, enough to need several fragments at the stream's fragment size.
struct Wide : public mm::MoonModule {
    static constexpr int kCount = 40;
    uint8_t values[kCount] = {};
    void defineControls() override {
        static char names[kCount][4];
        for (int i = 0; i < kCount; i++) {
            std::snprintf(names[i], sizeof(names[i]), "c%02d", i);
            controls_.addControl(names[i], values[i]);
        }
    }
};

struct Box : public mm::MoonModule {};

// Root A holds K; root B holds L and the wide module W.
struct Tree {
    mm::Scheduler s;
    Box* a = new Box();
    Box* b = new Box();
    Knob* k = new Knob();
    Knob* l = new Knob();
    Wide* w = new Wide();
    Tree() {
        a->setName("A"); b->setName("B"); k->setName("K"); l->setName("L"); w->setName("W");
        a->addChild(k);
        b->addChild(l);
        b->addChild(w);
        s.addModule(a);
        s.addModule(b);
        s.setup();
    }
    ~Tree() { mm::Scheduler::deleteTree(a); mm::Scheduler::deleteTree(b); }
};

std::string whole(mm::HttpServerModule& http, const mm::HttpServerModule::Subscription* sub) {
    mm::HttpServerModule::TreeCursor c;
    c.sub = sub;
    mm::JsonSink sink;
    http.writeTreeFragment(sink, c, 0);
    return std::string(sink.data(), sink.size());
}

// The JSON object a module starts, up to the first closing brace after its name: enough to see whether controls ride with it.
std::string objectOf(const std::string& doc, const char* name) {
    const std::string key = std::string("{\"name\":\"") + name + "\"";
    const size_t at = doc.find(key);
    if (at == std::string::npos) return "";
    return doc.substr(at, doc.find("\"children\"", at) == std::string::npos ? std::string::npos : doc.find("\"children\"", at) - at);
}

mm::HttpServerModule::Subscription subscribed(const char* body) {
    mm::HttpServerModule::Subscription sub;
    sub.parse(body);
    return sub;
}

}  // namespace

TEST_CASE("a full state written in fragments of any size equals the state written at once") {
    Tree t;
    mm::HttpServerModule http;
    http.setScheduler(&t.s);
    const std::string once = whole(http, nullptr);
    REQUIRE(once.rfind("{\"modules\":[", 0) == 0);
    for (size_t target : {size_t(1), size_t(7), size_t(64), size_t(2048)}) {
        mm::HttpServerModule::TreeCursor c;
        std::string joined;
        int fragments = 0;
        bool done = false;
        while (!done && fragments < 100000) {
            mm::JsonSink sink;
            done = http.writeTreeFragment(sink, c, target);
            joined.append(sink.data(), sink.size());
            fragments++;
        }
        CHECK(joined == once);
        if (target < once.size()) CHECK(fragments > 1);
    }
}

namespace {
// A select, a palette and a list whose options and rows run to many kilobytes, as Drivers' palette and the fixture profile list do.
struct Lots : public mm::MoonModule, public mm::ListSource {
    static constexpr int kOptions = 200;
    mm::ListRow listRowCount() const override { return 60; }
    void writeListRow(mm::JsonSink& sink, mm::ListRow row) const override { sink.appendf("{\"id\":%u,\"name\":\"profile %02u\"}", row, row); }
    void writeListRowDetail(mm::JsonSink& sink, mm::ListRow row) const override {
        sink.appendf("{\"channels\":\"red green blue white amber uv dimmer strobe pan tilt\",\"row\":%u}", row);
    }
    void writeListOptionSets(mm::JsonSink& sink) const override { sink.append("\"kinds\":[\"rgb\",\"rgbw\"]"); }
    uint8_t pick = 0, palette = 0;
    static void paletteOptions(mm::JsonSink& sink) {
        const auto one = [&](int i) { sink.appendf("%s{\"name\":\"palette %03d\",\"colors\":\"ff0000 00ff00 0000ff ffffff\"}", i > 0 ? "," : "", i); };
        if (sink.optionIndex() >= 0) { if (sink.optionIndex() < kOptions) one(sink.optionIndex()); return; }
        for (int i = 0; i < kOptions; i++) one(i);
    }
    void defineControls() override {
        static char names[kOptions][40];
        static const char* options[kOptions];
        for (int i = 0; i < kOptions; i++) {
            std::snprintf(names[i], sizeof(names[i]), "an option with a long name, number %03d", i);
            options[i] = names[i];
        }
        controls_.addSelect("pick", pick, options, kOptions);
        controls_.addPalette("palette", palette, paletteOptions, kOptions);
        controls_.addList("profiles", *this);
    }
};
}  // namespace

// A classic ESP32's page never got its state: one control of 11 to 17 KB went into a single fragment, which no free block that size could hold.
TEST_CASE("a control larger than a fragment streams a row or an option at a time, and reassembles to the whole") {
    mm::Scheduler s;
    auto* lots = new Lots();
    lots->setName("Lots");
    s.addModule(lots);
    s.setup();
    mm::HttpServerModule http;
    http.setScheduler(&s);
    const std::string once = whole(http, nullptr);
    REQUIRE(once.size() > 4 * 2048);
    for (size_t target : {size_t(1), size_t(64), size_t(2048)}) {
        mm::HttpServerModule::TreeCursor c;
        std::string joined;
        size_t largest = 0;
        bool done = false;
        for (int fragments = 0; !done && fragments < 100000; fragments++) {
            mm::JsonSink sink;
            done = http.writeTreeFragment(sink, c, target);
            joined.append(sink.data(), sink.size());
            largest = std::max(largest, sink.size());
        }
        CHECK(joined == once);
        CHECK(largest < target + 200);   // the target and one option past it, never a whole control
    }
    mm::Scheduler::deleteTree(lots);
}

TEST_CASE("one module's JSON is its entry in the full state, children included") {
    Tree t;
    mm::HttpServerModule http;
    http.setScheduler(&t.s);
    mm::HttpServerModule::TreeCursor c;
    c.single = t.b;
    mm::JsonSink sink;
    CHECK(http.writeTreeFragment(sink, c, 0));
    const std::string b(sink.data(), sink.size());
    CHECK(whole(http, nullptr).find(b) != std::string::npos);
}

TEST_CASE("a module outside the subscription is sent as its outline, its shape kept and its controls left out") {
    Tree t;
    mm::HttpServerModule http;
    http.setScheduler(&t.s);
    const auto sub = subscribed("{\"subscribe\":[\"A\"]}");
    const std::string doc = whole(http, &sub);
    CHECK(objectOf(doc, "K").find("\"controls\"") != std::string::npos);
    CHECK(objectOf(doc, "B").find("\"controls\"") == std::string::npos);
    CHECK(objectOf(doc, "L").find("\"controls\"") == std::string::npos);
    CHECK(doc.find("{\"name\":\"W\"") != std::string::npos);   // the outline keeps every module
    CHECK(doc.size() < whole(http, nullptr).size());
}

TEST_CASE("a subscribed module deep in the tree brings its own controls and not its parent's") {
    Tree t;
    mm::HttpServerModule http;
    http.setScheduler(&t.s);
    const auto sub = subscribed("{\"subscribe\":[\"L\"]}");
    const std::string doc = whole(http, &sub);
    CHECK(objectOf(doc, "L").find("\"controls\"") != std::string::npos);
    CHECK(objectOf(doc, "B").find("\"controls\"") == std::string::npos);
    CHECK(objectOf(doc, "W").find("\"controls\"") == std::string::npos);
}

// A status bar reads System's own controls, so naming it alone keeps the modules under it out of every push, as HttpServerModule.h's State by subscription describes.
TEST_CASE("a module named alone is sent in full without its children, and a root beside it keeps its descendants") {
    Tree t;
    mm::HttpServerModule http;
    http.setScheduler(&t.s);
    const auto sub = subscribed("{\"subscribe\":[\"A\"],\"only\":[\"B\"]}");
    CHECK(sub.covers(t.a));
    CHECK(sub.covers(t.k));    // the root's child
    CHECK(sub.covers(t.b));    // the module named alone
    CHECK_FALSE(sub.covers(t.l));   // its children are not
    CHECK_FALSE(sub.covers(t.w));
    const std::string doc = whole(http, &sub);
    CHECK(objectOf(doc, "K").find("\"controls\"") != std::string::npos);
    CHECK(objectOf(doc, "L").find("\"controls\"") == std::string::npos);
    // A name in both lists counts with its descendants.
    const auto both = subscribed("{\"subscribe\":[\"B\"],\"only\":[\"B\"]}");
    CHECK(both.covers(t.l));
    // Only-names alone, with an empty root list, as a page with no root shown sends.
    const auto bare = subscribed("{\"subscribe\":[],\"only\":[\"L\"]}");
    CHECK(bare.covers(t.l));
    CHECK_FALSE(bare.covers(t.b));
    CHECK_FALSE(bare == sub);
}

TEST_CASE("the subscribe message names modules, and a star subscribes to the whole tree") {
    mm::HttpServerModule::Subscription sub;
    CHECK(sub.parse("{\"subscribe\":[\"A\",\"System\"]}"));
    CHECK(sub.count == 2);
    CHECK(!sub.all);
    CHECK(sub.parse("{\"subscribe\":[\"*\"]}"));
    CHECK(sub.all);
    CHECK(sub.count == 0);
    CHECK(!sub.parse("{\"subscribe\":\"A\"}"));   // not an array: no subscription read
    CHECK(sub.parse("{\"subscribe\":[\"1\",\"2\",\"3\",\"4\",\"5\",\"6\",\"7\",\"8\",\"9\",\"10\"]}"));
    CHECK(sub.count == mm::HttpServerModule::Subscription::kMaxModules);
    CHECK(sub.parse("{\"subscribe\":[]}"));   // an empty list is the outline alone
    CHECK(sub.count == 0);
}

TEST_CASE("a client is patched only with the modules it subscribes to") {
    Tree t;
    mm::HttpServerModule http;
    http.setScheduler(&t.s);
    http.subscribeForTest(0, "{\"subscribe\":[\"A\"]}");
    http.subscribeForTest(1, "{\"subscribe\":[\"B\"]}");
    http.subscribeForTest(2, "{\"subscribe\":[]}");
    http.baselineLeafHashesForTest();
    t.k->value = 70;
    t.l->value = 71;
    mm::JsonSink outs[3];
    http.buildClientPatchesForTest(outs, 3);
    const std::string a(outs[0].data()), b(outs[1].data()), none(outs[2].data());
    CHECK(a.find("\"path\":\"K/value\"") != std::string::npos);
    CHECK(a.find("L/value") == std::string::npos);
    CHECK(b.find("\"path\":\"L/value\"") != std::string::npos);
    CHECK(b.find("K/value") == std::string::npos);
    CHECK(none == "{\"patch\":[]}");
}

TEST_CASE("a subscription entry matches a module's type as well as its name") {
    Tree t;
    mm::HttpServerModule http;
    http.setScheduler(&t.s);
    t.l->setTypeName("Dial");
    const auto sub = subscribed("{\"subscribe\":[\"Dial\"]}");
    const std::string doc = whole(http, &sub);
    CHECK(objectOf(doc, "L").find("\"controls\"") != std::string::npos);
    CHECK(objectOf(doc, "K").find("\"controls\"") == std::string::npos);
}

TEST_CASE("a subscription change resyncs that client alone, and the same subscription again does not") {
    Tree t;
    mm::HttpServerModule http;
    http.setScheduler(&t.s);
    http.clearFullResyncForTest();
    http.subscribeForTest(0, "{\"subscribe\":[\"A\"]}");
    CHECK(http.clientResyncPendingForTest(0));
    CHECK(!http.clientResyncPendingForTest(1));
    CHECK(!http.fullResyncPendingForTest());
    http.subscribeForTest(1, "{\"subscribe\":[\"A\"]}");
    http.subscribeForTest(1, "{\"subscribe\":[\"A\"]}");
    CHECK(http.clientResyncPendingForTest(1));
}

namespace {

constexpr uint16_t kTestPort = 18092;   // 18090 and 18091 belong to the connections and SD card tests

// Released however the test ends: a live server left behind keeps the static hooks pointing at it.
struct Served {
    Tree t;
    mm::HttpServerModule http;
    Served() { http.setScheduler(&t.s); http.port = kTestPort; http.setup(); }
    ~Served() { http.release(); }
};

}  // namespace

TEST_CASE("the full state streams as one fragmented message that reassembles to the subscribed document") {
    // A board whose largest block is 16 KB takes 2 KB fragments; a host's would hold this tree in one.
    struct Block { Block() { mm::platform::setTestMaxAllocBlock(16384); } ~Block() { mm::platform::setTestMaxAllocBlock(0); } } block;
    Served sv;
    WsClient c{sv.http, {}, {}};
    REQUIRE(c.open(kTestPort));
    REQUIRE(c.send("{\"subscribe\":[\"B\"]}"));
    std::vector<uint8_t> opcodes;
    const std::string message = c.message(opcodes);
    REQUIRE(opcodes.size() > 1);   // W's forty controls take more than one fragment
    CHECK(opcodes.front() == 0x1);
    for (size_t i = 1; i < opcodes.size(); i++) CHECK(opcodes[i] == 0x0);
    const auto expected = subscribed("{\"subscribe\":[\"B\"]}");
    CHECK(message == whole(sv.http, &expected));
}

// Below the headroom the stream once waited for room a classic ESP32 never has, so its page got no state. It now takes its turn with the other sends.
TEST_CASE("the state stream still arrives whole while internal RAM is short") {
    struct Heap { ~Heap() { mm::platform::setTestFreeSendHeap(0); } } heap;   // restored however the test ends
    Served sv;
    WsClient c{sv.http, {}, {}};
    REQUIRE(c.open(kTestPort));
    mm::platform::setTestFreeSendHeap(mm::HttpServerModule::kSendHeadroom - 1);
    REQUIRE(c.send("{\"subscribe\":[\"B\"]}"));
    std::vector<uint8_t> opcodes;
    const std::string message = c.message(opcodes);
    const auto expected = subscribed("{\"subscribe\":[\"B\"]}");
    CHECK(message == whole(sv.http, &expected));
}

TEST_CASE("a client that subscribes is sent a full state, and the client already there is not") {
    Served sv;
    WsClient first{sv.http, {}, {}}, second{sv.http, {}, {}};
    REQUIRE(first.open(kTestPort));
    REQUIRE(first.send("{\"subscribe\":[\"A\"]}"));
    std::vector<uint8_t> opcodes;
    REQUIRE(first.message(opcodes).rfind("{\"modules\":[", 0) == 0);

    REQUIRE(second.open(kTestPort));
    REQUIRE(second.send("{\"subscribe\":[\"B\"]}"));
    CHECK(second.message(opcodes).rfind("{\"modules\":[", 0) == 0);
    CHECK(first.message(opcodes, 50).empty());   // no patch is due and no document is owed
}

TEST_CASE("a Ping is answered with a Pong carrying the same payload") {
    Served sv;
    WsClient c{sv.http, {}, {}};
    REQUIRE(c.open(kTestPort));
    REQUIRE(c.send("are you there", 0x9));
    std::vector<uint8_t> opcodes;
    CHECK(c.message(opcodes) == "are you there");
    REQUIRE(opcodes.size() == 1);
    CHECK(opcodes[0] == 0xA);
}

TEST_CASE("a Close is answered with a Close echoing its status code, and the connection ends") {
    Served sv;
    WsClient c{sv.http, {}, {}};
    REQUIRE(c.open(kTestPort));
    REQUIRE(c.send("\x03\xe8" "bye", 0x8));   // 1000, normal closure, and a reason
    std::vector<uint8_t> opcodes;
    CHECK(c.message(opcodes) == "\x03\xe8");
    REQUIRE(opcodes.size() == 1);
    CHECK(opcodes[0] == 0x8);
    uint8_t buf[16];
    int n = -1;
    for (int i = 0; i < 300 && n != 0; i++) { sv.http.tick20ms(); n = c.conn.read(buf, sizeof(buf)); mm::platform::delayMs(1); }
    CHECK(n == 0);   // the server closed its side
}

TEST_CASE("a client asking for its view again gets it, carrying the id it asked with") {
    Served sv;
    WsClient c{sv.http, {}, {}};
    REQUIRE(c.open(kTestPort));
    REQUIRE(c.send("{\"subscribe\":[\"A\"]}"));
    std::vector<uint8_t> opcodes;
    const std::string first = c.message(opcodes);
    CHECK(first.find("\"resync\"") == std::string::npos);   // the subscription's answer carries no id
    REQUIRE(c.send("{\"resync\":7}"));
    const std::string again = c.message(opcodes);
    CHECK(again.rfind("{\"modules\":[", 0) == 0);
    const std::string tail = ",\"resync\":7}";
    REQUIRE(again.size() > tail.size());
    CHECK(again.compare(again.size() - tail.size(), tail.size(), tail) == 0);
}

TEST_CASE("a Ping while the full state streams is answered between frames, and the document stays whole") {
    Served sv;
    WsClient c{sv.http, {}, {}};
    REQUIRE(c.open(kTestPort));
    REQUIRE(c.send("{\"subscribe\":[\"B\"]}"));
    REQUIRE(c.send("mid", 0x9));
    // Every frame read whole: a Pong landing inside a data frame would break the framing the reader walks.
    std::string document, pong;
    bool fin = false;
    std::vector<uint8_t> opcodes;
    for (int i = 0; i < 2000 && (!fin || pong.empty()); i++) {
        sv.http.tick20ms();
        uint8_t buf[4096];
        const int n = c.conn.read(buf, sizeof(buf));
        if (n > 0) c.in.insert(c.in.end(), buf, buf + n);
        while (c.in.size() >= 2) {
            size_t len = c.in[1] & 0x7F, hdr = 2;
            if (len == 126) { if (c.in.size() < 4) break; len = (size_t(c.in[2]) << 8) | c.in[3]; hdr = 4; }
            if (c.in.size() < hdr + len) break;
            const uint8_t op = c.in[0] & 0x0F;
            const std::string body(reinterpret_cast<const char*>(c.in.data() + hdr), len);
            if (op == 0xA) pong = body;
            else { opcodes.push_back(op); document += body; if (c.in[0] & 0x80) fin = true; }
            c.in.erase(c.in.begin(), c.in.begin() + static_cast<long>(hdr + len));
        }
        if (n <= 0) mm::platform::delayMs(1);
    }
    CHECK(pong == "mid");
    REQUIRE(fin);
    const auto expected = subscribed("{\"subscribe\":[\"B\"]}");
    CHECK(document == whole(sv.http, &expected));
}

TEST_CASE("a tree changed between fragments still ends the document in valid JSON") {
    Tree t;
    mm::HttpServerModule http;
    http.setScheduler(&t.s);
    mm::HttpServerModule::TreeCursor c;
    std::string joined;
    bool done = false;
    int fragments = 0;
    while (!done && fragments < 100000) {
        mm::JsonSink sink;
        done = http.writeTreeFragment(sink, c, 16);
        joined.append(sink.data(), sink.size());
        // Mid-way through B, its wide child goes: the cursor's path now names a module that is not there.
        if (++fragments == 40) { t.b->removeChild(t.w); delete t.w; t.w = nullptr; }
    }
    REQUIRE(done);
    mm::json::JsonDoc doc;
    CHECK(mm::json::parse(joined.c_str(), doc));
}

TEST_CASE("patches and the WLED frame wait while a client's document is under way") {
    Served sv;
    WsClient c{sv.http, {}, {}};
    REQUIRE(c.open(kTestPort));
    REQUIRE(c.send("{\"subscribe\":[\"A\"]}"));
    std::vector<uint8_t> opcodes;
    REQUIRE(c.message(opcodes).rfind("{\"modules\":[", 0) == 0);
    sv.http.holdStreamForTest(0);   // a document under way, as a slow client's would be
    sv.t.k->value = 99;
    sv.http.tick1s();               // the per-second push: the patch and the WLED frame both due
    uint8_t buf[256];
    mm::platform::delayMs(20);
    CHECK(c.conn.read(buf, sizeof(buf)) == -1);   // nothing written into the open message
}

TEST_CASE("a client that never subscribes is sent the WLED frame and no module state") {
    Served sv;
    WsClient c{sv.http, {}, {}};
    REQUIRE(c.open(kTestPort));
    for (int i = 0; i < 3; i++) { sv.http.tick20ms(); sv.http.tick1s(); }
    std::vector<uint8_t> opcodes;
    const std::string first = c.message(opcodes, 200);
    REQUIRE(!first.empty());
    CHECK(first.rfind("{\"state\":", 0) == 0);
    CHECK(first.find("\"modules\"") == std::string::npos);
    CHECK(first.find("\"patch\"") == std::string::npos);
}

namespace {
// A served tree with one client subscribed to root B and its first document read: where a patch test starts.
struct SubscribedToB {
    Served sv;
    WsClient c{sv.http, {}, {}};
    SubscribedToB() {
        REQUIRE(c.open(kTestPort));
        REQUIRE(c.settleOn("{\"subscribe\":[\"B\"]}"));
    }
};
}  // namespace

// Under memory pressure a patch was sent as far as its buffer got: invalid JSON the page rejected, the change lost until the value moved again.
TEST_CASE("a patch memory cuts short is never sent, and the client takes its whole state again") {
    struct Refuse { ~Refuse() { mm::platform::setTestAllocRefusedFrom(0); } } refuse;   // restored however the test ends
    SubscribedToB b;
    Served& sv = b.sv;
    WsClient& c = b.c;
    std::vector<uint8_t> opcodes;

    sv.t.l->value = 3;
    sv.t.l->notifyValuesChanged();
    mm::platform::delayMs(50);                   // past the early patch's pacing
    mm::platform::setTestAllocRefusedFrom(2048);   // the patch's first 2 KB block is refused
    sv.http.tick20ms();
    mm::platform::setTestAllocRefusedFrom(0);
    const std::string next = c.message(opcodes);
    CHECK(next.rfind("{\"modules\":[", 0) == 0);   // the whole state again, not a cut patch
    CHECK(objectOf(next, "L").find("\"value\":3") != std::string::npos);
}

// The second's walk holds what it gathered until it ends, so a value that goes out early meanwhile would be overtaken by the older one the walk took.
TEST_CASE("a value sent early while the second's walk is under way is the last one the client sees") {
    SubscribedToB b;
    Served& sv = b.sv;
    WsClient& c = b.c;
    std::vector<uint8_t> opcodes;

    sv.t.l->value = 1;
    sv.http.tick1s();                      // the walk starts
    REQUIRE(!sv.http.stepValueWalkForTest(9));   // past B's four leaves and L's five: the walk holds L at 1
    sv.t.l->value = 2;
    sv.t.l->notifyValuesChanged();         // and 2 goes out on the next tick

    std::string last;
    const std::string key = "\"path\":\"L/value\",\"value\":";
    for (std::string m = c.message(opcodes, 200); !m.empty(); m = c.message(opcodes, 200))
        for (size_t at = m.find(key); at != std::string::npos; at = m.find(key, at + 1))
            last = m.substr(at + key.size(), 1);
    CHECK(last == "2");
}

namespace {
// Twelve patches of W's forty values, about 1.2 KB each, sent while the socket is stalled: what a busy page sends a slow peer.
void sendWidePatches(Served& sv, uint8_t rounds) {
    for (uint8_t round = 1; round <= rounds; round++) {
        for (uint8_t& v : sv.t.w->values) v = round;
        sv.t.w->notifyValuesChanged();
        mm::platform::delayMs(45);   // past the early patch's pacing
        sv.http.tick20ms();
    }
}
// The last value of W/c00 among every message the client still receives, empty when the server closed it first.
std::string lastWideValue(WsClient& c) {
    std::vector<uint8_t> opcodes;
    std::string last;
    const std::string key = "\"path\":\"W/c00\",\"value\":";
    for (std::string m = c.message(opcodes, 200); !m.empty(); m = c.message(opcodes, 200))
        for (size_t at = m.find(key); at != std::string::npos; at = m.find(key, at + 1))
            last = m.substr(at + key.size(), 2);
    return last;
}
// `rounds` of those patches behind a stalled socket, which then moves again.
void sendStalled(Served& sv, uint8_t rounds) {
    mm::platform::setTestTcpWriteStalled(true);
    sendWidePatches(sv, rounds);
    mm::platform::setTestTcpWriteStalled(false);
}
struct Unstall { ~Unstall() { mm::platform::setTestTcpWriteStalled(false); mm::platform::setTestFreeSendHeap(0); } };
}  // namespace

// A peer reading slower than a busy page writes keeps the client: a dozen patches wait behind the send, and all arrive once it moves.
// @covers rule:mooncore#a-lossy-channel-drops-at-the-source
TEST_CASE("patches that pile up behind a slow socket keep the client, and all arrive once it moves") {
    Unstall unstall;
    SubscribedToB b;
    sendStalled(b.sv, 12);   // about 14 KB behind the send
    CHECK(lastWideValue(b.c) == "12");
}

// The backlog is bounded by RAM: past 32 KB behind a stalled send the client is closed, to reconnect to a fresh document.
TEST_CASE("a backlog past its bound closes the client") {
    Unstall unstall;
    SubscribedToB b;
    sendStalled(b.sv, 40);   // about 48 KB, past the 32 KB bound
    CHECK(lastWideValue(b.c).empty());   // closed: no patch reaches it
}

// Where the backlog shares the send heap, it keeps the headroom the waiting send drains into: with that heap low, a second frame closes the client rather than stall the send.
TEST_CASE("a backlog that would take the send heap's headroom closes the client") {
    Unstall unstall;
    SubscribedToB b;
    mm::platform::setTestFreeSendHeap(mm::HttpServerModule::kSendFloor - 1);   // below the floor: the send waits, and the backlog shares its heap
    sendWidePatches(b.sv, 4);
    mm::platform::setTestFreeSendHeap(0);
    CHECK(lastWideValue(b.c).empty());
}

// The head every preview offer below carries, as PreviewDriver's frames carry theirs.
static constexpr uint8_t kPreviewHead[3] = {1, 2, 3};

// Offer `body` behind kPreviewHead on the preview slot.
static bool offerPreview(mm::HttpServerModule& http, const std::string& body) {
    return http.sendBufferedFrame(kPreviewHead, sizeof(kPreviewHead), reinterpret_cast<const uint8_t*>(body.data()), body.size());
}

TEST_CASE("a preview frame arrives whole as one binary message, and an offer while it leaves is refused") {
    Served sv;
    WsClient c{sv.http, {}, {}};
    REQUIRE(c.open(kTestPort, "/wsp"));
    const std::string body(20000, 'p');   // more than one tick's chunk on a small board
    REQUIRE(offerPreview(sv.http, body));
    CHECK_FALSE(offerPreview(sv.http, body));
    std::vector<uint8_t> opcodes;
    const std::string message = c.message(opcodes);
    REQUIRE(opcodes.size() == 1);
    CHECK(opcodes[0] == 0x2);
    CHECK(message == std::string("\x01\x02\x03", 3) + body);
    CHECK(sv.http.bufferedSendIdle());
}

TEST_CASE("a preview message of 64 KiB or more arrives whole") {
    Served sv;
    WsClient c{sv.http, {}, {}};
    REQUIRE(c.open(kTestPort, "/wsp"));
    std::string body(200000, '\0');   // a 33,334-light table at 6 bytes a light
    for (size_t i = 0; i < body.size(); i++) body[i] = static_cast<char>(i * 7);
    REQUIRE(offerPreview(sv.http, body));
    std::vector<uint8_t> opcodes;
    const std::string message = c.message(opcodes, 20000);
    REQUIRE(opcodes.size() == 1);
    CHECK(opcodes[0] == 0x2);
    CHECK(message.size() == body.size() + sizeof(kPreviewHead));
    CHECK(message == std::string("\x01\x02\x03", 3) + body);
    CHECK(sv.http.bufferedSendIdle());
}

// The producer's drop count follows this flag, so a frame waiting for its first transport turn must not read as a refusing link.
TEST_CASE("a preview frame is backpressured only once a transport turn left bytes of it") {
    Served sv;
    WsClient c{sv.http, {}, {}};
    REQUIRE(c.open(kTestPort, "/wsp"));
    std::string body(1024 * 1024, '\x5a');   // sixteen turns at 64 KiB each
    REQUIRE(offerPreview(sv.http, body));
    CHECK_FALSE(sv.http.bufferedSendIdle());
    CHECK_FALSE(sv.http.bufferedSendBackpressured());   // armed, no turn yet
    // A 512 KiB block caps a turn at 64 KiB, so the turn ends with bytes left whatever the socket takes: a Windows loopback takes the whole frame in one write.
    mm::platform::setTestMaxAllocBlock(512 * 1024);
    // The first tick may not reach the send (the Windows loop's timer).
    for (int i = 0; i < 50 && !sv.http.bufferedSendBackpressured(); i++) sv.http.tick20ms();
    CHECK(sv.http.bufferedSendBackpressured());
    CHECK_FALSE(sv.http.bufferedSendIdle());
    std::vector<uint8_t> opcodes;
    CHECK(c.message(opcodes, 20000).size() == body.size() + sizeof(kPreviewHead));
    mm::platform::setTestMaxAllocBlock(0);
    CHECK(sv.http.bufferedSendIdle());
    CHECK_FALSE(sv.http.bufferedSendBackpressured());
}

// A phone app the system suspended kept its /wsp socket open and unread, and every other viewer's next frame waited the 10 s stall guard: a preview client standing still 2 s is closed.
// @covers rule:mooncore#a-lossy-channel-drops-at-the-source
TEST_CASE("a preview client whose send stands still past the preview's stall window is closed, and the next frame goes") {
    struct Restore { ~Restore() { mm::platform::setTestTcpWriteStalled(false); mm::platform::setTestNowMs(0); } } restore;
    mm::platform::setTestNowMs(1000);
    Served sv;
    WsClient c{sv.http, {}, {}};
    REQUIRE(c.open(kTestPort, "/wsp"));
    REQUIRE(sv.http.subscriberCount() == 1);
    mm::platform::setTestTcpWriteStalled(true);   // the client stopped reading: its socket takes no byte
    REQUIRE(offerPreview(sv.http, std::string(1000, 'p')));
    sv.http.tick20ms();
    mm::platform::setTestNowMs(1000 + mm::HttpServerModule::kPreviewStallMs - 100);
    sv.http.tick20ms();
    CHECK(sv.http.subscriberCount() == 1);   // inside the window: kept, a slow reader's gap
    CHECK_FALSE(sv.http.bufferedSendIdle());
    mm::platform::setTestNowMs(1000 + mm::HttpServerModule::kPreviewStallMs + 100);
    sv.http.tick20ms();
    CHECK(sv.http.subscriberCount() == 0);   // past it: closed, and the frame is done
    CHECK(sv.http.bufferedSendIdle());
    CHECK(offerPreview(sv.http, std::string(1000, 'q')));
}

TEST_CASE("GET /api/state answers the whole state, written a fragment at a time") {
    Served sv;
    mm::platform::TcpConnection client;
    REQUIRE(connectAndAccept(sv.http, client, kTestPort));
    const char* req = "GET /api/state HTTP/1.1\r\nHost: test\r\n\r\n";
    REQUIRE(client.write(reinterpret_cast<const uint8_t*>(req), std::strlen(req)));
    std::string reply;
    char buf[4096];
    for (int i = 0; i < 3000; i++) {
        sv.http.tick20ms();
        const int n = client.read(reinterpret_cast<uint8_t*>(buf), sizeof(buf));
        if (n > 0) reply.append(buf, static_cast<size_t>(n));
        else if (n == 0) break;   // the server closed: the answer is complete
        else mm::platform::delayMs(1);
    }
    const size_t at = reply.find("\r\n\r\n");
    REQUIRE(at != std::string::npos);
    CHECK(reply.rfind("HTTP/1.1 200", 0) == 0);
    CHECK(reply.substr(at + 4) == whole(sv.http, nullptr));   // W's forty controls take more than one fragment
}

// One buffer once held the cut frame of one client at a time, so a second client cut in the same tick lost the first one's frame.
TEST_CASE("two clients whose frames are cut in the same tick each have their frame applied") {
    Served sv;
    WsClient a{sv.http, {}, {}}, b{sv.http, {}, {}};
    REQUIRE(a.open(kTestPort));
    REQUIRE(b.open(kTestPort));
    const auto fa = clientFrame("{\"module\":\"K\",\"control\":\"value\",\"value\":42}");
    const auto fb = clientFrame("{\"module\":\"L\",\"control\":\"value\",\"value\":43}");
    REQUIRE(a.conn.write(fa.data(), 10));
    REQUIRE(b.conn.write(fb.data(), 10));
    mm::platform::delayMs(5);
    sv.http.tick20ms();   // both halves read: each client keeps its own
    REQUIRE(a.conn.write(fa.data() + 10, fa.size() - 10));
    REQUIRE(b.conn.write(fb.data() + 10, fb.size() - 10));
    for (int i = 0; i < 50 && (sv.t.k->value != 42 || sv.t.l->value != 43); i++) {
        mm::platform::delayMs(1);
        sv.http.tick20ms();
    }
    CHECK(sv.t.k->value == 42);
    CHECK(sv.t.l->value == 43);
}
