// The PreviewDriver test rig: a capturing broadcaster and the real Layer, Layouts and Drivers path, shared by the preview's test files.
#pragma once

#include "doctest.h"
#include "light/drivers/PreviewDriver.h"
#include "light/drivers/Drivers.h"
#include "light/layers/Layer.h"
#include "light/layouts/Layouts.h"
#include "platform/platform_clock.h"   // setTestNowMs

#include <cstdint>
#include <vector>

namespace {

// Captures both message types by type byte: 0x03 list chunks (24-byte header) to lastCoord, 0x02 frames (9-byte header) to lastFrame; dropCoord and acceptNext report "slot busy" for the retry and drop paths.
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
    // A client asks for the chunk of `list` from `offset` ([0x52][list][offset:u32]): list 0 positions, list 1 driver indexes.
    void askListFrom(uint8_t list, uint32_t offset, int slot = 0) {
        const uint8_t m[6] = {0x52, list, uint8_t(offset), uint8_t(offset >> 8), uint8_t(offset >> 16), uint8_t(offset >> 24)};
        if (sink) sink->onClientMessage(slot, m, 6);
    }
    void askTableFrom(uint32_t offset, int slot = 0) { askListFrom(0, offset, slot); }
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

    // 0x03: a 24-byte header, then positions or driver indexes unless the identity flag is set; 0x02: a 9-byte header, then colors (the wire format in PreviewDriver.h)
    static uint32_t u32le(const std::vector<uint8_t>& b, size_t o) {
        return b[o] | (b[o + 1] << 8) | (b[o + 2] << 16) | (static_cast<uint32_t>(b[o + 3]) << 24);
    }
    int coordCount() const { return lastCoord.size() >= 5 ? static_cast<int>(u32le(lastCoord, 1)) : -1; }
    int frameCount() const { return lastFrame.size() >= 5 ? static_cast<int>(u32le(lastFrame, 1)) : -1; }
    int coordStride() const { return lastCoord.size() >= kCoordHeader ? lastCoord[11] | (lastCoord[12] << 8) : -1; }
    static constexpr size_t kCoordHeader = 24;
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
    // The color frame's stride, the table's it rides on.
    int frameStride() const { return lastFrame.size() >= 9 ? lastFrame[5] | (lastFrame[6] << 8) : -1; }
    int coordEpoch() const { return lastCoord.size() >= kCoordHeader ? lastCoord[13] : -1; }
    uint32_t coordU32(size_t at) const { return lastCoord.size() >= kCoordHeader ? lastCoord[at] | (lastCoord[at + 1] << 8) | (lastCoord[at + 2] << 16) | (uint32_t{lastCoord[at + 3]} << 24) : 0; }
    int coordList() const { return lastCoord.size() >= kCoordHeader ? lastCoord[15] : -1; }
    uint32_t coordOffset() const { return coordU32(16); }
    uint32_t coordTotal() const { return coordU32(20); }
    // Entry k of a list 1 chunk: a driver index, u32 when the wide flag is set, u16 otherwise.
    uint32_t coordIndex(size_t k) const {
        if (lastCoord[14] & 2) return coordU32(kCoordHeader + k * 4);
        const size_t at = kCoordHeader + k * 2;
        return lastCoord[at] | (lastCoord[at + 1] << 8);
    }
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

    // One tick, 100 ms after the last, on the rig's own clock.
    uint32_t now = 2000;
    void step() { now += 100; mm::platform::setTestNowMs(now); preview->tick(); }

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
