/// @module PreviewDriver

#include "doctest.h"
#include "core/module/Scheduler.h"
#include "light/drivers/PreviewDriver.h"
#include "light/drivers/Drivers.h"
#include "light/layers/Layer.h"
#include "light/layers/Effects.h"
#include "light/layouts/Layouts.h"
#include "light/layouts/GridLayout.h"
#include "light/layouts/PanelLayout.h"
#include "light/layouts/RingLayout.h"
#include "light/layouts/SphereLayout.h"
#include "platform/platform_clock.h"   // setTestNowMs
#include "platform/platform_heap.h"   // setTestMaxAllocBlock
#include "core/system/HttpServerModule.h"
#include "../core/http_loopback.h"   // WsClient: the browser's side of /wsp

#include <algorithm>   // std::all_of
#include <vector>
#include <cstring>

// PreviewDriver sends a 0x03 table of the real lights' positions, then per-frame 0x02 RGB indexed by light. Pinned here: the table holds exactly lightCount positions (a sphere's shell, not its box), and the frame agrees.

namespace {

// Captures both message types by type byte: 0x03 tables (15-byte header) to lastCoord, 0x02 frames (9-byte header) to lastFrame; dropCoord and acceptNext report "slot busy" for the retry and drop paths.
// -Wnon-virtual-dtor: the base's destructor is protected on purpose, and this stack-local double cannot copy that trick; MSVC carries no such flag, so the pragma is skipped there.
#ifndef _MSC_VER
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wnon-virtual-dtor"
#endif
struct CaptureBroadcaster : mm::BinaryBroadcaster {
    int coordMsgs = 0, frameMsgs = 0;
    std::vector<uint8_t> lastCoord, lastFrame;
    bool acceptNext = true;        // false → a color-frame send is refused (slot busy)
    bool dropCoord = false;        // true → a coord-table send is refused (slot busy)
    // The registered inbound-message sink (the driver): tests speak the pull protocol through it.
    ClientMessageSink* sink = nullptr;
    void setClientMessageSink(ClientMessageSink* s) override { sink = s; }
    // Convenience: a client in `slot` posts a standing [0x51][stride][fps] frame request.
    void ask(uint8_t stride, uint8_t fps = 0, int slot = 0) {
        const uint8_t m[3] = {0x51, stride, fps};
        if (sink) sink->onClientMessage(slot, m, 3);
    }
    // Convenience: a client asks for the coordinate table ([0x52], one byte).
    void askTable(int slot = 0) {
        const uint8_t m[1] = {0x52};
        if (sink) sink->onClientMessage(slot, m, 1);
    }
    // Single-threaded test transport: one producer thread, so there is no race to exclude, grant unconditionally (the "may return true unconditionally" case in BinaryBroadcaster).
    bool tryAcquireSend() override { return true; }
    void releaseSend() override {}

    // The one resumable send every /wsp message takes. `bufferedDrains` keeps a send in flight for that many bufferedSendIdle() polls, a slow link; bufferedDropped counts the newest-wins drops.
    int bufferedFrames = 0, bufferedDropped = 0;
    int bufferedDrains = 0;            // ticks a send stays active (set >0 to model a slow link)
    int bufferedCanceled = 0;          // cancelBufferedSend() calls while a send was active
    const uint8_t* lastBody = nullptr; // body pointer of the in-flight send (for resize-safety test)
    bool sendBufferedFrame(const uint8_t* header, size_t headerLen,
                           const uint8_t* body, size_t bodyLen) override {
        if (active_) { bufferedDropped++; return false; }   // newest-wins backpressure
        const uint8_t type = headerLen ? header[0] : 0;
        if (type == 0x03) {
            if (dropCoord) return false;       // simulate the table send refused (slot busy)
            coordMsgs++;
            lastCoord.assign(header, header + headerLen);
            lastCoord.insert(lastCoord.end(), body, body + bodyLen);
        } else {
            if (!acceptNext) return false;     // simulate the color frame refused
            bufferedFrames++; frameMsgs++;
            lastFrame.assign(header, header + headerLen);
            lastFrame.insert(lastFrame.end(), body, body + bodyLen);
        }
        lastBody = body;
        remaining_ = bufferedDrains;       // >0 → stays "in flight" to model a slow link
        active_ = (remaining_ > 0);
        return true;
    }
    bool bufferedSendIdle() const MM_NONBLOCKING override {
        if (active_ && remaining_ > 0) { --remaining_; if (remaining_ == 0) active_ = false; }
        return !active_;
    }
    void cancelBufferedSend() override { if (active_) bufferedCanceled++; active_ = false; }
    // Off models a send that only waits for the transport's turn; on, one the transport's turn left bytes of.
    bool refusing = true;
    bool bufferedSendBackpressured() const MM_NONBLOCKING override { return active_ && refusing; }

    // 0x03 = [type][count:u32][bx:u16][by:u16][bz:u16][stride:u16][epoch][flags] (15-byte header), then (x,y,z):u16 per light unless the identity flag is set; 0x02 = [type][count:u32][stride:u16][epoch][drops] (9-byte header)
    static uint32_t u32le(const std::vector<uint8_t>& b, size_t o) {
        return b[o] | (b[o + 1] << 8) | (b[o + 2] << 16) | (static_cast<uint32_t>(b[o + 3]) << 24);
    }
    int coordCount() const { return lastCoord.size() >= 5 ? static_cast<int>(u32le(lastCoord, 1)) : -1; }
    int frameCount() const { return lastFrame.size() >= 5 ? static_cast<int>(u32le(lastFrame, 1)) : -1; }
    int coordStride() const { return lastCoord.size() >= kCoordHeader ? lastCoord[11] | (lastCoord[12] << 8) : -1; }
    static constexpr size_t kCoordHeader = 15;
    // The table's extent on axis 0, 1 or 2: the real largest coordinate, never scaled.
    int coordExtent(int axis) const { return lastCoord.size() >= kCoordHeader ? lastCoord[5 + 2 * axis] | (lastCoord[6 + 2 * axis] << 8) : -1; }
    // Set when the layer is identity-mapped: the positions follow from the extents and the stride, so the body is empty.
    bool coordIdentity() const { return lastCoord.size() >= kCoordHeader && (lastCoord[14] & 1); }
    // The positions the body carries, six bytes each.
    size_t coordBodyLights() const { return lastCoord.size() >= kCoordHeader ? (lastCoord.size() - kCoordHeader) / 6 : 0; }
    // Light k's coordinate on axis 0, 1 or 2, from the body.
    int coordPos(size_t k, int axis) const {
        const size_t at = kCoordHeader + k * 6 + static_cast<size_t>(axis) * 2;
        return lastCoord[at] | (lastCoord[at + 1] << 8);
    }
    // The color frame's own stride, which the link paces independently of the table's.
    int frameStride() const { return lastFrame.size() >= 9 ? lastFrame[5] | (lastFrame[6] << 8) : -1; }
    int coordEpoch() const { return lastCoord.size() >= kCoordHeader ? lastCoord[13] : -1; }
    int frameEpoch() const { return lastFrame.size() >= 9 ? lastFrame[7] : -1; }
    // The lights the BODY carries, which must equal what the header advertises or the browser misreads every frame.
    int frameBodyLights() const { return lastFrame.size() >= 9 ? static_cast<int>((lastFrame.size() - 9) / 3) : -1; }
    int frameDrops() const { return lastFrame.size() >= 9 ? lastFrame[8] : -1; }

private:
    mutable bool active_ = false;     // a buffered send is in flight
    mutable int remaining_ = 0;       // bufferedSendIdle polls left before it goes idle
};
#ifndef _MSC_VER
#pragma GCC diagnostic pop
#endif

// Wire PreviewDriver under Drivers, over a Layer + single layout, with a CaptureBroadcaster, the full real path (sparse driver buffer + layout coords).
struct PreviewRig {
    mm::Layouts group;
    mm::Layer layer;
    mm::Drivers drivers;
    mm::PreviewDriver* preview;   // owned by drivers' child array
    CaptureBroadcaster cap;

    PreviewRig(mm::LayoutBase* layout, uint8_t cpl = 3) {
        group.addChild(layout);
        layer.setLayouts(&group);
        layer.setChannelsPerLight(cpl);
        layer.defineControls();
        layer.applyState();

        preview = new mm::PreviewDriver();
        preview->setBroadcaster(&cap);
        drivers.addChild(preview);
        // Single-core: with the render split on, Drivers would own a handoff buffer and the preview would read that, a contract unit_Drivers_rendersplit.cpp tests; these cases pin the driver's own path.
        drivers.multicore = false;
        drivers.setLayer(&layer);          // passBufferToDrivers wires preview's source + layer
        drivers.defineControls();
        drivers.applyState();
    }

    // A client asks for `stride`, the tick serves the request, and the table and a frame follow.
    void serve(uint8_t stride) {
        cap.ask(stride);
        mm::platform::setTestNowMs(2000); preview->tick();
        mm::platform::setTestNowMs(0);
        produce();
    }

    void produce() {
        // Drives the build/send methods directly (bypassing tick), so no [0x52] is posted: a standing tableRequested_ flag would leak into the tick-driven tests that follow.
        preview->buildCoordTable();
        preview->sendCoordTable();
        preview->sendFrame();
    }
};

} // namespace

// A sphere sends its SHELL lights (210), not the dense 9x9x9 box (729).
TEST_CASE("PreviewDriver coordinate table carries the real lights, not the box") {
    mm::SphereLayout s;
    s.radius = 4;                         // 210 shell lights, 9^3 box
    PreviewRig rig(&s);
    rig.produce();

    REQUIRE(rig.cap.coordMsgs > 0);
    CHECK(rig.cap.coordCount() == 210);   // the shell, not 729
    CHECK(rig.cap.coordStride() == 1);    // small → exact, no downsample
    CHECK_FALSE(rig.cap.coordIdentity());   // a mapped layout carries its positions
    CHECK(rig.cap.coordBodyLights() == 210u);
}

// The device serves the stride the client requests and measures no link itself, since only the receiver sees the end-to-end rate: the stride changes when a request arrives, and never otherwise.
TEST_CASE("PreviewDriver adopts the client-requested stride, and only then") {
    mm::GridLayout g; g.width = 64; g.height = 64; g.depth = 1;
    PreviewRig rig(&g);

    uint32_t t = 1000;
    auto tickAt = [&](int n) { for (int i=0;i<n;i++){ t += 100; mm::platform::setTestNowMs(t); rig.preview->tick(); } };

    const int coordsBefore = rig.cap.coordMsgs;
    tickAt(50);                                       // 5 s with NO standing request: pure silence
    CHECK(rig.cap.frameMsgs == 0);
    CHECK(rig.cap.coordMsgs == coordsBefore);

    rig.cap.ask(4);                                   // a client asks for 1/4
    tickAt(1);
    CHECK(rig.preview->downscaleForTest() == 4);      // served exactly as requested

    tickAt(50);                                       // the request is STANDING, no drift back
    CHECK(rig.preview->downscaleForTest() == 4);
    CHECK(rig.cap.coordMsgs == coordsBefore);         // and no table was volunteered for it

    rig.cap.ask(1);                                   // the client asks for full detail again
    tickAt(1);
    CHECK(rig.preview->downscaleForTest() == 1);
    mm::platform::setTestNowMs(0);
}

// Garbage from the network must not steer the lattice: hints outside [1, 64] are ignored.
TEST_CASE("PreviewDriver ignores an out-of-range stride request") {
    mm::GridLayout g; g.width = 32; g.height = 32; g.depth = 1;
    PreviewRig rig(&g);
    rig.cap.ask(4);                                   // a real standing request first
    mm::platform::setTestNowMs(1000); rig.preview->tick();
    CHECK(rig.preview->downscaleForTest() == 4);
    rig.cap.ask(200);                                 // garbage: ignored at the store
    mm::platform::setTestNowMs(1100); rig.preview->tick();
    CHECK(rig.preview->downscaleForTest() == 4);      // the real request still stands
    mm::platform::setTestNowMs(0);
}

TEST_CASE("PreviewDriver per-frame RGB count matches the coordinate table") {
    mm::SphereLayout s;
    s.radius = 4;
    PreviewRig rig(&s);
    rig.produce();

    REQUIRE(rig.cap.frameMsgs > 0);
    CHECK(rig.cap.frameCount() == 210);
    // 0x02 = [0x02][count:u32][stride:u16][epoch][drops] (9-byte hdr) + count*3 RGB bytes
    CHECK(rig.cap.lastFrame.size() == 9u + 210u * 3u);
}

// A small grid sends every light at its grid position (stride 1, exact).
TEST_CASE("PreviewDriver small grid sends all lights exactly") {
    mm::GridLayout g;
    g.width = 8; g.height = 8; g.depth = 1;   // 64 lights
    PreviewRig rig(&g);
    rig.produce();

    CHECK(rig.cap.coordCount() == 64);
    CHECK(rig.cap.frameCount() == 64);
    CHECK(rig.cap.coordStride() == 1);
}

// Regression: the staging buffer only grew, so a layout that shrank kept the memory a larger one had taken (48 KB after 128x128 went back to 64x64).
TEST_CASE("PreviewDriver returns the memory a larger layout took when the layout shrinks") {
    mm::GridLayout g;
    g.width = 64; g.height = 64; g.depth = 1;
    PreviewRig rig(&g);
    rig.produce();
    CHECK(rig.preview->dynamicBytes() == 64u * 64u * 3u);

    g.width = 32; g.height = 32;
    rig.group.applyState();
    rig.layer.applyState();
    rig.drivers.applyState();
    rig.produce();
    CHECK(rig.preview->dynamicBytes() == 32u * 32u * 3u);
}

// Regression: prepare freed the oversized index cache AFTER the table filled it, so a sparse layout that shrank sent its frames by the slow per-light walk until the next table.
TEST_CASE("PreviewDriver keeps its index cache filled when a sparse layout shrinks") {
    mm::SphereLayout s;
    s.radius = 8;
    PreviewRig rig(&s);
    s.radius = 4;
    rig.group.applyState();
    rig.layer.applyState();
    rig.drivers.applyState();
    CHECK(rig.preview->keptCountForTest() == 210);   // the 210 shell lights of radius 4, cached
}

// A large layout is SPATIALLY downsampled on a regular per-axis lattice, and the table and the color frame carry the same stride.
TEST_CASE("PreviewDriver downsamples on a regular spatial lattice when a client asks coarser") {
    // There is no display cap: a host serves any layout at full detail, and coarseness exists only as a client request. Ask for 1/2 and pin the lattice.
    mm::GridLayout g;
    g.width = 200; g.height = 200; g.depth = 1;
    PreviewRig rig(&g);
    rig.cap.ask(2);                               // the client requests 1/2
    mm::platform::setTestNowMs(2000); rig.preview->tick();   // adopt the request
    mm::platform::setTestNowMs(0);
    rig.produce();

    CHECK(rig.cap.frameStride() == 2);            // served exactly as asked
    CHECK(rig.cap.frameCount() == 100 * 100);     // ceil(200/2) per axis
    CHECK(rig.cap.coordStride() == 2);            // the table follows the request
    CHECK(rig.cap.coordCount() == 100 * 100);

    // An identity-mapped grid sends no positions: the browser computes the lattice from the extents and the stride, as the device's loop walks it.
    CHECK(rig.cap.coordIdentity());
    CHECK(rig.cap.coordBodyLights() == 0u);
    CHECK(rig.cap.coordExtent(0) == 199);
    CHECK(rig.cap.coordExtent(1) == 199);
    CHECK(rig.cap.coordExtent(2) == 0);
}

// A sparse layout under the cap is not downsampled for its big bounding box: the bound is its light count, so a radius-8 sphere's ~812 shell lights in a 17³ box go at stride 1.
TEST_CASE("PreviewDriver keeps a sparse large-box layout at full resolution") {
    mm::SphereLayout s;
    s.radius = 8;                                 // big box (17³), shell light-count under the cap
    PreviewRig rig(&s);
    rig.produce();

    CHECK(rig.cap.coordCount() > 0);
    CHECK(rig.cap.coordCount() <= 4096);          // the shell fits the display cap...
    CHECK(rig.cap.coordStride() == 1);            // ...so it is sent whole, not downsampled
    CHECK(rig.cap.coordCount() == rig.cap.frameCount());
}

// Default fps is the rate-limited preview stream rate.
TEST_CASE("PreviewDriver targetFps default") {
    mm::PreviewDriver driver;
    CHECK(driver.targetFps == 24);
}

// Regression: a table refused under backpressure is retried and color frames wait for it, or the browser skips every frame (count mismatch) and the preview freezes for the session.
TEST_CASE("a table request outranks frames, is retried while refused, and frames then resume") {
    mm::GridLayout g; g.width = 16; g.height = 16; g.depth = 1;   // 256 lights, full res
    PreviewRig rig(&g);
    rig.cap.frameMsgs = 0;                     // ignore any frame from rig construction
    rig.cap.coordMsgs = 0;
    rig.cap.ask(1);                            // a viewer wants frames...
    rig.cap.askTable();                        // ...and asked for the positions first
    rig.cap.dropCoord = true;                  // but every table send is refused (slot busy)

    uint32_t t = 1000;
    auto tick = [&] { t += 100; mm::platform::setTestNowMs(t); rig.preview->tick(); };

    // Pump tick(). The owed 0x03 outranks frames, so while it cannot go out, NOTHING does: a 0x02 now would carry a count the asker cannot map.
    for (int i = 0; i < 5; i++) tick();
    CHECK(rig.cap.frameMsgs == 0);
    CHECK(rig.cap.coordMsgs == 0);

    rig.cap.dropCoord = false;                 // the slot frees
    tick();                                    // the owed table lands
    tick();                                    // and frames resume
    CHECK(rig.cap.coordMsgs == 1);             // sent exactly once, not spammed
    CHECK(rig.cap.frameMsgs > 0);
    CHECK(rig.cap.coordCount() == rig.cap.frameCount());

    mm::platform::setTestNowMs(0);
}

// Regression: deleting the active Layer once left PreviewDriver holding a freed layer_, and the next prepare crashed the device; passBufferToDrivers now clears the drivers' layer to a safe idle state.
TEST_CASE("PreviewDriver tolerates the active Layer being deleted") {
    mm::GridLayout g; g.width = 16; g.height = 16; g.depth = 1;
    mm::Layouts group; group.addChild(&g);
    mm::Effects layers;
    auto* layer = new mm::Layer();
    layer->setChannelsPerLight(3);
    layers.addChild(layer);
    layers.setLayouts(&group);
    layers.defineControls();

    mm::Drivers drivers;
    auto* preview = new mm::PreviewDriver();
    CaptureBroadcaster cap;
    preview->setBroadcaster(&cap);
    drivers.addChild(preview);
    drivers.setEffects(&layers);          // container-bound: layer_ re-resolved at prepareTree
    drivers.defineControls();

    layers.applyState();
    drivers.applyState();
    REQUIRE(preview->layer() == layer);  // wired to the active Layer

    // Remove the only Layer, then rebuild, activeLayer() now returns null.
    layers.removeChild(layer);
    layer->release();
    mm::Scheduler::deleteTree(layer);    // free it — a stale pointer would now dangle

    layers.applyState();
    drivers.applyState();              // must NOT deref the freed Layer
    CHECK(preview->layer() == nullptr);  // cleared, not dangling

    // And producing a frame on the empty pipeline is a safe no-op (no crash).
    preview->buildCoordTable();
    preview->sendFrame();
    CHECK(cap.frameMsgs == 0);           // nothing to send with no layer
}

// The pull model: a table goes only when a client asks ([0x52]), never on a timer, per frame or on a connect; a client whose cache misses asks. Driven through tick() with a frozen clock.
TEST_CASE("PreviewDriver sends the coordinate table only when a client asks, never on its own") {
    mm::platform::setTestNowMs(100000);
    PreviewRig rig(new mm::GridLayout(), 3);
    rig.cap.ask(1);                      // a standing frame request, but NO table request
    rig.cap.coordMsgs = 0;

    // 3 seconds of frames: the table is never volunteered.
    for (int t = 1; t <= 30; t++) {
        mm::platform::setTestNowMs(100000 + t * 100);
        rig.preview->tick();
    }
    CHECK(rig.cap.frameMsgs > 0);
    CHECK(rig.cap.coordMsgs == 0);

    // The client asks: the next tick answers, exactly once.
    rig.cap.askTable();
    mm::platform::setTestNowMs(104100); rig.preview->tick();
    mm::platform::setTestNowMs(104200); rig.preview->tick();
    CHECK(rig.cap.coordMsgs == 1);

    mm::platform::setTestNowMs(0);       // restore the real clock for other tests
}

// A full-detail frame goes through the resumable send with the driver's own buffer as its body, no copy: the box buffer for an identity-mapped grid, the mapped output buffer otherwise.
TEST_CASE("PreviewDriver routes a dense full-res frame through the resumable buffered send") {
    mm::GridLayout g; g.width = 16; g.height = 16; g.depth = 1;   // dense, no LUT (identity)
    PreviewRig rig(&g);
    rig.cap.bufferedFrames = 0;
    rig.produce();
    CHECK(rig.cap.bufferedFrames == 1);                      // went through sendBufferedFrame
    CHECK(rig.cap.frameCount() == 256);                      // the full grid, full res
    CHECK(rig.cap.frameCount() == rig.cap.coordCount());     // table + frame agree
    CHECK(rig.cap.lastBody == rig.layer.buffer().data());    // body IS the dense box buffer (no copy)
}

// A sparse layout's frame streams the mapped driver buffer, only the real lights in driver order, as the LED drivers read it: coordCount is the shell count and the frame goes whole.
TEST_CASE("PreviewDriver buffered send uses the sparse driver buffer, not the dense box") {
    mm::SphereLayout s; s.radius = 4;            // 210 shell lights in a 9^3 = 729 box
    PreviewRig rig(&s);
    rig.cap.bufferedFrames = 0;
    rig.produce();
    CHECK(rig.cap.bufferedFrames == 1);                      // full res → resumable buffered send
    CHECK(rig.cap.frameCount() == 210);                      // the SHELL, not 729 — the driver buffer
    CHECK(rig.cap.frameCount() == rig.cap.coordCount());     // table + frame agree (lockstep)
    CHECK(rig.cap.lastBody != rig.layer.buffer().data());    // NOT the dense box — the mapped output
}

// An identity-mapped strip strides in x only, so the kept lights are columns 0, s, 2s: the color pass reads each by its closed-form index and packs them in the table's order, which a painted column pins.
TEST_CASE("PreviewDriver dense downsample packs colors by closed-form index, in lattice order") {
    const int width = 240;
    mm::GridLayout g; g.width = width; g.height = 1; g.depth = 1;
    PreviewRig rig(&g);
    rig.cap.ask(4);                                    // the client requests 1/4 (no cap forces one)
    mm::platform::setTestNowMs(2000); rig.preview->tick();
    mm::platform::setTestNowMs(0);
    rig.produce();                                     // ask for + receive the table (pull model)
    const int s = rig.cap.frameStride();
    REQUIRE(s == 4);                                   // served exactly as asked
    const int kept = rig.cap.frameCount();
    REQUIRE(kept == (width + s - 1) / s);              // ceil(width/s) — closed-form count

    // Paint the 2nd kept column (x = s) bright green; the rest black.
    uint8_t* buf = rig.layer.buffer().data();
    std::memset(buf, 0, static_cast<size_t>(width) * 3);
    buf[s * 3 + 1] = 150;                              // G at column x=s (the 2nd kept light)

    rig.preview->sendFrame();
    // 0x02 = 7-byte hdr + (r,g,b)×kept. The 2nd kept light is the 2nd triple → its G byte at 7+3+1.
    REQUIRE(rig.cap.lastFrame.size() == 9u + static_cast<size_t>(kept) * 3u);
    CHECK(rig.cap.lastFrame[9 + 3 + 1] == 150);        // painted column landed at the 2nd position
    CHECK(rig.cap.lastFrame[9 + 1] == 0);              // column 0 is black (1st position)

    mm::platform::setTestMaxAllocBlock(0);
}

// A 320-wide grid's coarse frame steps the real columns 0, 8, 16: sampling byte-scaled positions instead painted a few large tiles that did not resemble the grid.
TEST_CASE("PreviewDriver coarse colors follow the real columns once an axis exceeds 255") {
    mm::GridLayout g;
    g.width = 320; g.height = 200; g.depth = 1;
    PreviewRig rig(&g);
    rig.serve(8);

    CHECK(rig.cap.coordStride() == 8);
    CHECK(rig.cap.coordCount() == 40 * 25);
    REQUIRE(rig.cap.frameStride() == 8);
    CHECK(rig.cap.frameCount() == 40 * 25);   // ceil(320/8) by ceil(200/8)

    const int lights = 320 * 200;
    CHECK(rig.cap.coordIdentity());
    CHECK(rig.cap.coordExtent(0) == 319);   // the real extent, not squeezed into a byte
    CHECK(rig.cap.coordExtent(1) == 199);
    CHECK(rig.cap.coordExtent(2) == 0);

    uint8_t* buf = rig.layer.buffer().data();
    REQUIRE(buf);
    std::memset(buf, 0, static_cast<size_t>(lights) * 3u);
    buf[8 * 3 + 1] = 150;   // real column 8, the second kept light

    rig.preview->sendFrame();
    REQUIRE(rig.cap.frameCount() == 40 * 25);
    REQUIRE(rig.cap.frameBodyLights() == 40 * 25);
    CHECK(rig.cap.lastFrame[9 + 3 + 1] == 150);   // column 8 landed at the second slot
    CHECK(rig.cap.lastFrame[9 + 1] == 0);         // column 0 stays black

    mm::platform::setTestNowMs(0);
}

// At the browser's detail floor (24 lights on the long edge) a 384-wide wall still carries a readable lattice. Sampling the scaled drawing bytes at that stride collapses to far fewer unique columns.
TEST_CASE("PreviewDriver coarse frame on a 384-wide wall keeps a uniform real-column lattice") {
    mm::GridLayout g;
    g.width = 384; g.height = 256; g.depth = 1;
    PreviewRig rig(&g);
    const int s = 16;   // detailStrideCap(384): 384/16 = 24 lights along the long edge
    rig.serve(s);

    REQUIRE(rig.cap.frameStride() == s);
    CHECK(rig.cap.frameCount() == (384 + s - 1) / s * ((256 + s - 1) / s));
    CHECK(rig.cap.frameCount() == 24 * 16);

    CHECK(rig.cap.coordIdentity());
    CHECK(rig.cap.coordExtent(0) == 383);
    CHECK(rig.cap.coordExtent(1) == 255);

    // Paint every real kept column a distinct red, so a collapse onto scaled bytes would collide.
    uint8_t* buf = rig.layer.buffer().data();
    REQUIRE(buf);
    const int lights = 384 * 256;
    std::memset(buf, 0, static_cast<size_t>(lights) * 3u);
    for (int x = 0; x < 384; x += s) buf[x * 3] = static_cast<uint8_t>(40 + x / s);

    rig.preview->sendFrame();
    REQUIRE(rig.cap.frameBodyLights() == 24 * 16);
    for (int i = 0; i < 24; i++) {
        CHECK(rig.cap.lastFrame[9 + static_cast<size_t>(i) * 3] == static_cast<uint8_t>(40 + i));
    }

    mm::platform::setTestNowMs(0);
}

// A snaked panel past 255 is mapped, so its table carries real 16-bit positions: every one of its 768 places, each once, none squeezed into a byte.
TEST_CASE("PreviewDriver sends a snaked 384-wide panel's real columns at full detail") {
    mm::PanelLayout p;
    p.panelWidth = 384; p.panelHeight = 2;   // rows first, snaked
    PreviewRig rig(&p);
    rig.produce();

    CHECK_FALSE(rig.cap.coordIdentity());
    REQUIRE(rig.cap.coordBodyLights() == 768u);
    CHECK(rig.cap.coordExtent(0) == 383);
    CHECK(rig.cap.coordExtent(1) == 1);
    std::vector<int> seen(768, 0);
    for (size_t k = 0; k < 768; k++) {
        const int x = rig.cap.coordPos(k, 0), y = rig.cap.coordPos(k, 1);
        REQUIRE(x < 384);
        REQUIRE(y < 2);
        seen[static_cast<size_t>(y) * 384 + static_cast<size_t>(x)]++;
    }
    CHECK(std::all_of(seen.begin(), seen.end(), [](int n) { return n == 1; }));
}

// The same panel at a coarse stride keeps every 16th real column, so 384 wide leaves 24 lights, each the light at its own column.
TEST_CASE("PreviewDriver strides a snaked 384-wide panel on its real columns") {
    mm::PanelLayout p;
    p.panelWidth = 384; p.panelHeight = 2;
    PreviewRig rig(&p);
    const int s = 16;
    rig.serve(s);

    REQUIRE(rig.cap.frameStride() == s);
    REQUIRE(rig.cap.frameCount() == 24);   // row 0's columns 0, 16, ... 368; row 1 sits off the lattice
    // Painted on the layer's grid, then mapped to the wiring by the drivers' own composite, as a frame is.
    uint8_t* buf = rig.layer.buffer().data();
    REQUIRE(buf);
    std::memset(buf, 0, 768u * 3u);
    for (int x = 0; x < 384; x += s) buf[x * 3] = static_cast<uint8_t>(40 + x / s);
    mm::platform::setTestNowMs(5000);
    rig.drivers.tick();
    mm::platform::setTestNowMs(0);
    REQUIRE(rig.cap.frameBodyLights() == 24);
    REQUIRE(rig.cap.coordBodyLights() == 24u);
    // Each color is the light at the table's position for it, whatever order the table holds.
    for (size_t i = 0; i < 24; i++) CHECK(rig.cap.lastFrame[9 + i * 3] == static_cast<uint8_t>(40 + rig.cap.coordPos(i, 0) / s));
}

// At full detail a mapped table is in level order, not wiring order, so the light buffer cannot ride as the payload: each color still belongs to its table position.
TEST_CASE("PreviewDriver sends a snaked panel's full-detail colors in its table's order") {
    mm::PanelLayout p;
    p.panelWidth = 384; p.panelHeight = 2;
    PreviewRig rig(&p);
    rig.serve(1);
    REQUIRE(rig.cap.coordBodyLights() == 768u);

    // Painted on the layer's grid, each light's color naming its own place.
    uint8_t* buf = rig.layer.buffer().data();
    REQUIRE(buf);
    for (int y = 0; y < 2; y++)
        for (int x = 0; x < 384; x++) {
            uint8_t* px = buf + (static_cast<size_t>(y) * 384 + static_cast<size_t>(x)) * 3;
            px[0] = static_cast<uint8_t>(x & 0xFF); px[1] = static_cast<uint8_t>(x >> 8); px[2] = static_cast<uint8_t>(y);
        }
    mm::platform::setTestNowMs(5000);
    rig.drivers.tick();
    mm::platform::setTestNowMs(0);
    REQUIRE(rig.cap.frameBodyLights() == 768u);
    int wrong = 0;
    for (size_t i = 0; i < 768; i++) {
        const uint8_t* c = &rig.cap.lastFrame[9 + i * 3];
        if (c[0] + 256 * c[1] != rig.cap.coordPos(i, 0) || c[2] != rig.cap.coordPos(i, 1)) wrong++;
    }
    CHECK(wrong == 0);
}

// Memory can coarsen the table past the request; the browser asks powers of two and derives coarser frames from the finer tables it holds, so the table's stride must divide every one it asks.
TEST_CASE("PreviewDriver keeps a memory-bound table's stride a power of two, so it divides every frame stride") {
    struct Block { Block() { mm::platform::setTestMaxAllocBlock(32768 + 15000); } ~Block() { mm::platform::setTestMaxAllocBlock(0); } } block;   // room for about 5,000 points
    mm::GridLayout g;
    g.width = 200; g.height = 200; g.depth = 1;
    PreviewRig rig(&g);
    rig.serve(1);

    CHECK(rig.cap.coordStride() == 4);       // stride 3 would fit too, but 3 divides no stride the browser asks
    REQUIRE(rig.cap.frameStride() == 4);
    CHECK(rig.cap.frameCount() == 50 * 50);
}

// ADAPTIVE FRAME RATE: while a buffered send is still draining (a slow link), tick() must NOT start a new frame, it waits for bufferedSendIdle(). So the effective rate self-limits to the link.
TEST_CASE("PreviewDriver gates the next frame on the buffered send draining (adaptive fps)") {
    mm::GridLayout g; g.width = 16; g.height = 16; g.depth = 1;
    PreviewRig rig(&g);
    rig.cap.ask(1);                    // a standing request: the pull model serves only the asked
    rig.cap.bufferedDrains = 3;        // each send stays "in flight" for 3 idle-polls (slow link)

    uint32_t t = 1000;
    auto tick = [&] { t += 100; mm::platform::setTestNowMs(t); rig.preview->tick(); };

    tick();                            // first loop: coord table + first buffered frame starts
    const int after1 = rig.cap.bufferedFrames;
    CHECK(after1 == 1);
    tick();                            // send still draining → must NOT start a second frame
    tick();
    CHECK(rig.cap.bufferedFrames == after1);   // gated: no new frame while busy
    CHECK(rig.cap.bufferedDropped == 0);       // it WAITED, didn't spam-and-drop

    mm::platform::setTestNowMs(0);
}

// The drop count is the browser's one congestion signal, so it counts only frames the transport's turn left bytes of: a host loop slower than the request leaves frames waiting for the transport's turn, and coarsening those would not help.
// Eight ticks of a 16x16 grid at full detail whose sends each take three transport turns; `refusing` says whether a turn leaves bytes.
static int dropsOverEightTicks(bool refusing) {
    mm::GridLayout g; g.width = 16; g.height = 16; g.depth = 1;
    PreviewRig rig(&g);
    rig.cap.ask(1);
    rig.cap.bufferedDrains = 3;
    rig.cap.refusing = refusing;
    uint32_t t = 1000;
    for (int i = 0; i < 8; i++) { t += 100; mm::platform::setTestNowMs(t); rig.preview->tick(); }
    mm::platform::setTestNowMs(0);
    REQUIRE(rig.cap.bufferedFrames >= 2);
    return rig.cap.frameDrops();
}

TEST_CASE("a frame due while the last one waits for the transport's turn is not counted as a drop") {
    CHECK(dropsOverEightTicks(false) == 0);
}

TEST_CASE("a frame due after a transport turn left bytes of the last one is counted as a drop") {
    CHECK(dropsOverEightTicks(true) > 0);
}

TEST_CASE("PreviewDriver cancels an in-flight buffered send on rebuild (resize safety)") {
    mm::GridLayout g; g.width = 16; g.height = 16; g.depth = 1;
    PreviewRig rig(&g);
    rig.cap.bufferedDrains = 10;       // keep a send "in flight" so a rebuild interrupts it

    rig.preview->sendFrame();          // start a buffered send (stays active for 10 polls)
    CHECK(rig.cap.bufferedFrames >= 1);
    const int cancelsBefore = rig.cap.bufferedCanceled;

    // A resize: rebuild the pipeline. PreviewDriver::prepare must cancel the active send BEFORE the buffer is reallocated.
    g.width = 32; g.height = 32;
    rig.layer.applyState();          // reallocs the producer buffer (the body the send pointed at)
    rig.preview->applyState();       // must cancel the in-flight send

    CHECK(rig.cap.bufferedCanceled == cancelsBefore + 1);   // the stale send was canceled
}

TEST_CASE("a wedged link never blocks a tick, never closes a client, and resumes when it drains") {
    // The producer only arms messages and every socket byte moves on the transport tick, so a link that stops draining holds one frame, costs the render nothing, and the producer cannot disconnect anyone.
    mm::GridLayout g; g.width = 16; g.height = 16; g.depth = 1;
    PreviewRig rig(&g);
    rig.cap.ask(1);                    // a standing request: the pull model serves only the asked
    rig.cap.bufferedDrains = 1000;     // effectively wedged: stays in flight for 1000 idle-polls

    const int tableAtSetup = rig.cap.coordMsgs;   // the rig's prepare already delivered the table
    uint32_t t = 1000;
    for (int i = 0; i < 100; i++) { t += 100; mm::platform::setTestNowMs(t); rig.preview->tick(); }
    CHECK(rig.cap.bufferedFrames == 1);            // ONE frame parked in the slot, nothing spammed
    CHECK(rig.cap.coordMsgs == tableAtSetup);      // and no table churn either
    CHECK(rig.cap.bufferedDropped == 0);           // held, not spam-and-dropped

    rig.cap.bufferedDrains = 0;        // the link recovers
    while (!rig.cap.bufferedSendIdle()) {}
    const int before = rig.cap.bufferedFrames;
    for (int i = 0; i < 3; i++) { t += 100; mm::platform::setTestNowMs(t); rig.preview->tick(); }
    CHECK(rig.cap.bufferedFrames > before);        // and the stream simply resumes

    mm::platform::setTestNowMs(0);
}

// A moving head's AIM reaches the preview, so the browser can draw where the beam points. The wire carries pan/tilt, never a rendered look, so a richer visual later is a client change alone.
TEST_CASE("PreviewDriver streams aim for a rig whose fixtures move") {
    mm::GridLayout grid;
    grid.width = 1; grid.height = 4; grid.depth = 1;      // a 1D chain of 4 heads
    PreviewRig rig(&grid, /*cpl=*/6);                      // RGBW + pan + tilt

    mm::FixtureChannels fc;
    fc.pan  = mm::FixtureChannels::kMotionBase;
    fc.tilt = mm::FixtureChannels::kMotionBase + 1;
    rig.layer.setFixtureChannels(fc);

    // Aim each head differently, so a message that collapsed them would be visible.
    auto& buf = rig.layer.buffer();
    REQUIRE(buf.data());
    for (mm::nrOfLightsType i = 0; i < buf.count(); i++) {
        buf.data()[i * buf.channelsPerLight() + fc.pan]  = static_cast<uint8_t>(10 + i * 20);
        buf.data()[i * buf.channelsPerLight() + fc.tilt] = static_cast<uint8_t>(200 - i * 20);
    }

    rig.preview->buildCoordTable();
    rig.cap.lastFrame.clear();
    CHECK(rig.preview->sendAim());

    const auto& f = rig.cap.lastFrame;
    REQUIRE(f.size() >= 9);
    CHECK(f[0] == 0x04);                                   // the aim opcode
    REQUIRE(f.size() == 9 + static_cast<size_t>(buf.count()) * 2);
    for (mm::nrOfLightsType i = 0; i < buf.count(); i++) {
        CHECK(f[9 + i * 2 + 0] == static_cast<uint8_t>(10 + i * 20));    // pan, per head
        CHECK(f[9 + i * 2 + 1] == static_cast<uint8_t>(200 - i * 20));   // tilt
    }
}

// The requirement this feature had to meet: a rig WITHOUT motion pays nothing for it. Most rigs are strips and panels, and they must not gain a per-frame message, a gather, or an allocation because moving heads exist.
TEST_CASE("A rig with no moving heads sends no aim message at all") {
    mm::GridLayout grid;
    grid.width = 4; grid.height = 4; grid.depth = 1;
    PreviewRig rig(&grid);                                 // plain RGB, no fixture channels set

    rig.preview->buildCoordTable();
    rig.cap.lastFrame.clear();
    CHECK_FALSE(rig.preview->sendAim());                   // declines before doing any work
    CHECK(rig.cap.lastFrame.empty());                      // and nothing reached the wire
}

// The table follows the requested stride, so a coarse first picture costs a coarse table: a large mapped layout's full table took 21 s from a 3 fps board over WiFi.
TEST_CASE("PreviewDriver sends the table at the requested stride, as small as the frame") {
    mm::GridLayout g;
    g.width = 16; g.height = 16; g.depth = 1;
    PreviewRig rig(&g);
    rig.cap.ask(4);                                   // a slow link: 1/4
    mm::platform::setTestNowMs(2000); rig.preview->tick();
    mm::platform::setTestNowMs(0);
    rig.produce();

    CHECK(rig.cap.coordStride() == 4);
    CHECK(rig.cap.coordCount() == 4 * 4);             // ceil(16/4) per axis
    CHECK(rig.cap.frameStride() == 4);
    CHECK(rig.cap.frameCount() == rig.cap.coordCount());
}

// The position cache is walked once per geometry, coarsest level first, so a stride change serves a prefix of it: re-walking a 135,200-light mapped layout stalled the board's render for 175 ms.
TEST_CASE("PreviewDriver changes stride on a mapped layout without walking the layout") {
    struct CountingGrid : mm::GridLayout {
        mutable int walks = 0;
        void placeLights(const mm::CoordSink& sink) const override { walks++; mm::GridLayout::placeLights(sink); }
    } g;
    g.width = 32; g.height = 32; g.depth = 1; g.serpentine = true;   // snaked, so mapped
    PreviewRig rig(&g);
    REQUIRE_FALSE(rig.cap.coordIdentity());
    const int walksAtSetup = g.walks;
    uint32_t t = 2000;
    for (const int s : {2, 4, 1, 8}) {
        rig.cap.ask(static_cast<uint8_t>(s));
        t += 100; mm::platform::setTestNowMs(t); rig.preview->tick();
        rig.cap.askTable();
        t += 100; mm::platform::setTestNowMs(t); rig.preview->tick();
        CHECK(rig.cap.coordStride() == s);
        CHECK(rig.cap.coordCount() == (32 / s) * (32 / s));
        CHECK(rig.cap.coordBodyLights() == static_cast<size_t>(rig.cap.coordCount()));
        for (size_t k = 0; k < rig.cap.coordBodyLights(); k++) {   // the prefix holds exactly this stride's lights
            CHECK(rig.cap.coordPos(k, 0) % s == 0);
            CHECK(rig.cap.coordPos(k, 1) % s == 0);
        }
    }
    CHECK(g.walks == walksAtSetup);
    mm::platform::setTestNowMs(0);
}

// A browser cannot know a new layout's size before its first table, so a new geometry is served coarse until the client asks again; a large mapped layout at its old full detail froze the preview for its table's whole transfer.
TEST_CASE("PreviewDriver serves a new geometry at 1/8 until the client asks again") {
    mm::GridLayout g;
    g.width = 64; g.height = 64; g.depth = 1;
    PreviewRig rig(&g);
    rig.cap.ask(1);
    uint32_t t = 2000;
    auto tick = [&] { t += 100; mm::platform::setTestNowMs(t); rig.preview->tick(); };
    tick();
    REQUIRE(rig.cap.frameStride() == 1);

    g.width = 128; g.height = 128;
    rig.layer.applyState();
    rig.preview->applyState();                        // a new epoch
    tick();
    CHECK(rig.cap.frameStride() == 8);
    CHECK(rig.cap.frameCount() == 16 * 16);

    rig.cap.ask(1);                                   // the browser, having sized the new layout
    tick(); tick();
    CHECK(rig.cap.frameStride() == 1);
    CHECK(rig.cap.frameCount() == 128 * 128);
    mm::platform::setTestNowMs(0);
}

// A small ring has no light on the stride-8 lattice, and a browser that gets no table learns no edge, so it would sit dark at the coarse start: the table comes at the coarsest stride that keeps a light.
TEST_CASE("PreviewDriver serves a layout with no light on the asked lattice at a stride that keeps one") {
    mm::RingLayout ring;                              // 24 lights within 0..7, none at the origin
    PreviewRig rig(&ring);
    rig.cap.ask(8);
    rig.cap.askTable();
    for (uint32_t t = 2000; t <= 2400; t += 100) { mm::platform::setTestNowMs(t); rig.preview->tick(); }
    mm::platform::setTestNowMs(0);
    REQUIRE(rig.cap.coordMsgs > 0);
    CHECK(rig.cap.coordCount() > 0);
    CHECK(rig.cap.coordStride() < 8);
    CHECK(rig.cap.frameMsgs > 0);
    CHECK(rig.cap.frameCount() == rig.cap.coordCount());
}

// The cache is sized by a counting walk and filled by a second one; a layout whose walks place differently (a script drawing at random) must not write past a level's bucket.
TEST_CASE("PreviewDriver fills its position cache within bounds when a layout's two walks disagree") {
    struct Flip : mm::LayoutBase {
        mutable bool coarse = true;
        mm::nrOfLightsType lightCount() const override { return 2000; }
        void placeLights(const mm::CoordSink& sink) const override {
            mm::LightEmitter e{&sink};
            // The counting walk sees x = 64, high levels; the filling walk sees x = 65, all level 0.
            for (int i = 0; i < 2000; i++) { if (!e.addLight(coarse ? 64 : 65, static_cast<mm::lengthType>(i % 100), 0)) break; }
            coarse = !coarse;
        }
    } lay;
    PreviewRig rig(&lay);
    lay.coarse = true;
    rig.preview->buildPositionCache();
    // Every slot stays inside the cache, which a sanitizer build checks; the count is the first walk's.
    CHECK(rig.preview->keptCountForTest() == 2000);
}

// The SPARSE path at a coarse stride: a mapped layout gathers through the cached index built at the table's stride, so the frame's body matches its header and the table.
TEST_CASE("PreviewDriver strides a mapped layout's colors without re-walking the layout") {
    mm::SphereLayout sph;
    sph.radius = 8;
    PreviewRig rig(&sph);
    rig.cap.ask(2);                                   // a slow link, on a layout with no dense grid
    mm::platform::setTestNowMs(2000); rig.preview->tick();
    mm::platform::setTestNowMs(0);
    rig.produce();

    CHECK(rig.cap.coordStride() == 2);
    CHECK(rig.cap.frameStride() == 2);
    CHECK(rig.cap.coordBodyLights() == static_cast<size_t>(rig.cap.coordCount()));
    // The header's count IS the body's: a mismatch is the bug this pins.
    CHECK(rig.cap.frameCount() == rig.cap.coordCount());
    CHECK(rig.cap.frameBodyLights() == rig.cap.frameCount());
}

// A light's level is the coarsest power of two dividing all its axes, capped at 64: coordinate 128 still counts as kept at stride 64, never dropped by the cap.
TEST_CASE("PreviewDriver keeps a sparse light whose axes share a factor above the cache's cap") {
    mm::SphereLayout sph;
    sph.radius = 64;                                  // its shell reaches coordinate 128, whose level is capped at 64
    PreviewRig rig(&sph);
    rig.serve(64);
    CHECK(rig.cap.frameStride() == 64);
    CHECK(rig.cap.frameBodyLights() == rig.cap.frameCount());

    // The truth, counted independently: every shell light whose axes are all divisible by 64.
    mm::SphereLayout ref;
    ref.radius = 64;
    struct Ctx { int keep; } cx{0};
    ref.placeLights(mm::CoordSink{[](void* c, mm::nrOfLightsType, mm::lengthType x,
                                     mm::lengthType y, mm::lengthType z) {
        if (x % 64 == 0 && y % 64 == 0 && z % 64 == 0) static_cast<Ctx*>(c)->keep++;
    }, nullptr, &cx});
    REQUIRE(cx.keep > 0);
    CHECK(rig.cap.frameCount() == cx.keep);
}

TEST_CASE("PreviewDriver skips out-of-range invalid layout coordinates") {
    struct MixedLayout : mm::LayoutBase {
        mm::nrOfLightsType lightCount() const override { return 3; }
        void placeLights(const mm::CoordSink& sink) const override {
            sink.addLight(0, 0, 0, 0);
            sink.addGap(1, mm::kInvalidLayoutCoord, 0, 0);
            sink.addLight(2, 2, 0, 0);
        }
    } mixed;
    PreviewRig rig(&mixed);
    rig.produce();
    CHECK(rig.cap.coordCount() == 2);
    CHECK(rig.cap.frameCount() == 2);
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

TEST_CASE("a mapped layout's table and frames past 64 KiB reach a client through the server") {
    mm::PanelLayout panel;
    panel.panelWidth = 160; panel.panelHeight = 160;   // snaked, so mapped: 153,600 bytes of positions
    const LiveReceipt r = receiveOverServer(panel);
    const size_t lights = 160 * 160;
    REQUIRE(r.table.size() == CaptureBroadcaster::kCoordHeader + lights * 6);
    CHECK(CaptureBroadcaster::u32le(std::vector<uint8_t>(r.table.begin(), r.table.begin() + 5), 1) == lights);
    CHECK(r.frame.size() == 9 + lights * 3);
}

TEST_CASE("an identity-mapped grid's table is its header alone, and its frames past 64 KiB reach the client") {
    mm::GridLayout g;
    g.width = 160; g.height = 160; g.depth = 1;
    const LiveReceipt r = receiveOverServer(g);
    CHECK(r.table.size() == CaptureBroadcaster::kCoordHeader);
    CHECK(r.frame.size() == 9 + 160 * 160 * 3);
}
