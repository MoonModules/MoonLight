/// @module PreviewDriver

#include "preview_rig.h"
#include "core/module/Scheduler.h"
#include "core/system/HttpServerModule.h"
#include "light/layouts/GridLayout.h"
#include "light/layouts/PanelLayout.h"
#include "../core/http_loopback.h"   // WsClient: the browser's side of /wsp

#include <algorithm>   // std::all_of
#include <array>
#include <string>
#include <vector>

// PreviewDriver's list chunks: a mapped layout's positions, and on request their driver indexes, a chunk at a time between frames.

// Positions travel in chunks, each asked by the offset the browser holds, so a large layout's list never holds the link for its whole transfer: a large mapped layout's full table took 21 s from a 3 fps board over WiFi.
TEST_CASE("PreviewDriver sends a mapped layout's positions in chunks that cover every light once") {
    mm::GridLayout g;
    g.width = 128; g.height = 128; g.depth = 1; g.serpentine = true;   // snaked, so mapped: 16,384 positions
    PreviewRig rig(&g);
    std::vector<int> seen(128 * 128, 0);
    uint32_t known = 0;
    for (int chunk = 0; chunk < 8 && known < 128u * 128u; chunk++) {
        rig.cap.askTableFrom(known);
        rig.preview->sendCoordTable();
        REQUIRE(rig.cap.coordOffset() == known);
        CHECK(rig.cap.coordTotal() == 128u * 128u);
        CHECK(rig.cap.coordCount() == static_cast<int>(rig.cap.coordBodyLights()));
        for (size_t k = 0; k < rig.cap.coordBodyLights(); k++) seen[static_cast<size_t>(rig.cap.coordPos(k, 1)) * 128 + static_cast<size_t>(rig.cap.coordPos(k, 0))]++;
        known += static_cast<uint32_t>(rig.cap.coordBodyLights());
    }
    CHECK(rig.cap.coordMsgs >= 2);                     // 16,384 positions take more than one chunk
    CHECK(known == 128u * 128u);
    CHECK(std::all_of(seen.begin(), seen.end(), [](int n) { return n == 1; }));
}

// The browser asks the next chunk as soon as one arrives, so the device alternates: one chunk, then a frame, and the picture stays live while a long list fills in.
TEST_CASE("PreviewDriver sends a frame between every two position chunks") {
    mm::GridLayout g;
    g.width = 128; g.height = 128; g.depth = 1; g.serpentine = true;
    PreviewRig rig(&g);
    rig.cap.ask(1);
    rig.cap.coordMsgs = 0; rig.cap.frameMsgs = 0;
    auto askNext = [&] { rig.cap.askTableFrom(rig.cap.coordOffset() + static_cast<uint32_t>(rig.cap.coordBodyLights())); };
    rig.cap.askTableFrom(0);
    rig.step();                                        // a new client's first chunk outranks a frame
    REQUIRE(rig.cap.coordMsgs == 1);
    CHECK(rig.cap.frameMsgs == 0);
    askNext();                                         // asked at once, as the browser does
    rig.step();                                        // but a frame goes first
    CHECK(rig.cap.coordMsgs == 1);
    CHECK(rig.cap.frameMsgs == 1);
    rig.step();                                        // then the asked chunk
    CHECK(rig.cap.coordMsgs == 2);
    CHECK(rig.cap.coordOffset() > 0u);
    mm::platform::setTestNowMs(0);
}

// A chunk carries at most one frame's bytes, so a large list fills in as many slots as the link allows rather than in thousands of small ones.
TEST_CASE("PreviewDriver sizes a position chunk to the frame it alternates with") {
    mm::GridLayout g;
    g.width = 128; g.height = 128; g.depth = 1; g.serpentine = true;   // 16,384 positions
    PreviewRig rig(&g);
    rig.serve(1);                                      // full detail: a frame of 16,384 colors
    rig.cap.askTableFrom(0);
    rig.preview->sendCoordTable();
    CHECK(rig.cap.coordBodyLights() == 128u * 128u / 2);   // half the positions: 6 bytes each against 3 per color
    rig.serve(8);                                      // 1/8: a frame of 256 colors
    rig.cap.askTableFrom(0);
    rig.preview->sendCoordTable();
    CHECK(rig.cap.coordBodyLights() == 4096u);         // never fewer than 4,096 positions
}

// The browser asks the next chunk as each arrives, so a chunk is nearly always pending: a frame the link left bytes of still counts as a drop then, or a slow link would read clean while a long list fills and the controller would refine into congestion.
TEST_CASE("a frame the link left bytes of counts as a drop while a chunk waits behind it") {
    mm::GridLayout g;
    g.width = 128; g.height = 128; g.depth = 1; g.serpentine = true;
    PreviewRig rig(&g);
    rig.cap.ask(1);
    rig.step();                                        // a frame, nothing pending
    REQUIRE(rig.cap.frameMsgs >= 1);
    rig.cap.bufferedDrains = 6;                        // the next frame drains slowly
    rig.cap.refusing = true;                           // and every transport turn leaves bytes of it
    rig.step();                                        // that frame is now in flight
    rig.cap.askTableFrom(0);                           // a chunk is asked while it drains
    rig.step(); rig.step();                            // frames due behind a backpressured frame
    rig.cap.bufferedDrains = 0;
    while (!rig.cap.bufferedSendIdle()) {}
    const int framesBefore = rig.cap.frameMsgs;
    rig.step();                                        // the chunk
    CHECK(rig.cap.coordMsgs == 1);
    rig.step();                                        // then the next frame, reporting the drops
    REQUIRE(rig.cap.frameMsgs == framesBefore + 1);
    CHECK(rig.cap.frameDrops() > 0);
    mm::platform::setTestNowMs(0);
}

// A client that already holds the whole list may still ask past its end (a duplicate, a reconnect): it gets the header alone, never bytes past the cache.
TEST_CASE("PreviewDriver answers a chunk asked at or past the list's end with no positions") {
    mm::GridLayout g;
    g.width = 32; g.height = 32; g.depth = 1; g.serpentine = true;   // 1,024 positions
    PreviewRig rig(&g);
    for (const uint32_t offset : {1024u, 5000u}) {
        rig.cap.askTableFrom(offset);
        REQUIRE(rig.preview->sendCoordTable());
        CHECK(rig.cap.coordCount() == 0);
        CHECK(rig.cap.coordBodyLights() == 0u);
        CHECK(rig.cap.coordOffset() == 1024u);       // clamped to the total
        CHECK(rig.cap.coordTotal() == 1024u);
    }
}

// The numbers overlay labels each light with its driver index, which a mapped list's order no longer gives: the browser asks list 1 for it, only while numbers show.
TEST_CASE("PreviewDriver sends each listed light's driver index on request, in the list's order") {
    mm::PanelLayout p;
    p.panelWidth = 8; p.panelHeight = 4;   // snaked rows, so mapped
    PreviewRig rig(&p);
    rig.cap.askTableFrom(0);
    REQUIRE(rig.preview->sendCoordTable());
    std::vector<std::array<int, 2>> pos;
    for (size_t k = 0; k < rig.cap.coordBodyLights(); k++) pos.push_back({rig.cap.coordPos(k, 0), rig.cap.coordPos(k, 1)});
    REQUIRE(pos.size() == 32u);
    rig.cap.askListFrom(1, 0);
    REQUIRE(rig.preview->sendCoordTable());
    CHECK(rig.cap.coordList() == 1);
    CHECK(rig.cap.coordCount() == 32);
    CHECK(rig.cap.coordTotal() == 32u);
    // The truth, from the layout's own walk: each place's driver index.
    struct Ctx { int idx[4][8]; } truth{};
    p.placeLights(mm::CoordSink{[](void* c, mm::nrOfLightsType i, mm::lengthType x, mm::lengthType y, mm::lengthType) {
        static_cast<Ctx*>(c)->idx[y][x] = static_cast<int>(i);
    }, nullptr, &truth});
    int wrong = 0;
    for (size_t k = 0; k < pos.size(); k++) if (static_cast<int>(rig.cap.coordIndex(k)) != truth.idx[pos[k][1]][pos[k][0]]) wrong++;
    CHECK(wrong == 0);
}

// An identity grid's list position is its driver index, so its index list is the header alone.
TEST_CASE("PreviewDriver answers an identity grid's index request with no entries") {
    mm::GridLayout g; g.width = 16; g.height = 16; g.depth = 1;
    PreviewRig rig(&g);
    rig.cap.askListFrom(1, 0);
    REQUIRE(rig.preview->sendCoordTable());
    CHECK(rig.cap.coordIdentity());
    CHECK(rig.cap.coordCount() == 0);
    CHECK(rig.cap.coordBodyLights() == 0u);
}

// The browser's path end to end: a client on /wsp asks for the table and frames, and both cross the real server whole, past 64 KiB.
namespace {
// What a client on /wsp receives for a layout after asking for the table and full-detail frames.
struct LiveReceipt { std::string table, frame; };
LiveReceipt receiveOverServer(mm::LayoutBase& layout) {
    using namespace http_loopback;
    mm::Scheduler s;
    s.setup();
    struct Server {
        mm::HttpServerModule http;
        explicit Server(mm::Scheduler& s) { http.setScheduler(&s); http.port = 18099; http.setup(); }
        ~Server() { http.release(); }
    } sv(s);
    PreviewRig rig(&layout);
    rig.preview->setBroadcaster(&sv.http);
    WsClient c{sv.http, {}, {}};
    if (!c.open(18099, "/wsp")) return {};
    const uint8_t askTable[1] = {0x52};
    const uint8_t askFrames[3] = {0x51, 1, 25};
    if (!c.sendBinary(askTable, sizeof(askTable)) || !c.sendBinary(askFrames, sizeof(askFrames))) return {};
    std::string table, frame;
    std::vector<uint8_t> opcodes;
    for (int i = 0; i < 3000 && frame.empty(); i++) {
        rig.preview->tick();
        const std::string m = c.message(opcodes, 1);
        if (m.empty()) { mm::platform::delayMs(1); continue; }
        if (static_cast<uint8_t>(m[0]) == 0x03) table = m;
        if (static_cast<uint8_t>(m[0]) == 0x02) frame = m;
    }
    rig.preview->setBroadcaster(nullptr);
    return {table, frame};
}
}  // namespace

TEST_CASE("a mapped layout's first position chunk and its frames past 64 KiB reach a client through the server") {
    mm::PanelLayout panel;
    panel.panelWidth = 160; panel.panelHeight = 160;   // snaked, so mapped
    const LiveReceipt r = receiveOverServer(panel);
    const size_t lights = 160 * 160;
    REQUIRE(r.table.size() > CaptureBroadcaster::kCoordHeader);
    const std::vector<uint8_t> head(r.table.begin(), r.table.begin() + CaptureBroadcaster::kCoordHeader);
    const size_t chunk = CaptureBroadcaster::u32le(head, 1);
    CHECK(chunk > 0u);
    CHECK(chunk < lights);                             // one chunk, not the whole list
    CHECK(r.table.size() == CaptureBroadcaster::kCoordHeader + chunk * 6);
    CHECK(CaptureBroadcaster::u32le(head, 20) == lights);   // the total the browser fills toward
    CHECK(r.frame.size() == 9 + lights * 3);
}

TEST_CASE("an identity-mapped grid's table is its header alone, and its frames past 64 KiB reach the client") {
    mm::GridLayout g;
    g.width = 160; g.height = 160; g.depth = 1;
    const LiveReceipt r = receiveOverServer(g);
    CHECK(r.table.size() == CaptureBroadcaster::kCoordHeader);
    CHECK(r.frame.size() == 9 + 160 * 160 * 3);
}
