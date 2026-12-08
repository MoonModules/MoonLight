#pragma once

/// The PreviewDriver test rig: a capturing broadcaster and the real Layer, Layouts and Drivers path, shared by the preview's test files.

#include "doctest.h"
#include "light/drivers/PreviewDriver.h"
#include "light/drivers/Drivers.h"
#include "light/layers/Layer.h"
#include "light/layouts/Layouts.h"
#include "platform/platform_clock.h"   // setTestNowMs

#include <cstdint>
#include <vector>

namespace {

// -Wnon-virtual-dtor: the base's destructor is protected on purpose, and this stack-local double cannot copy that trick; MSVC carries no such flag, so the pragma is skipped there.
#ifndef _MSC_VER
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wnon-virtual-dtor"
#endif
/// Captures both message types by type byte: 0x03 list chunks (24-byte header) to lastCoord, 0x02 frames (9-byte header) to lastFrame; dropCoord and acceptNext report "slot busy" for the retry and drop paths.
struct CaptureBroadcaster : mm::BinaryBroadcaster {
    /// List chunks captured.
    int coordMsgs = 0;
    /// Color frames captured.
    int frameMsgs = 0;
    /// The last list chunk, header and body.
    std::vector<uint8_t> lastCoord;
    /// The last color frame, header and body.
    std::vector<uint8_t> lastFrame;
    /// False refuses the next color frame, as a busy slot does.
    bool acceptNext = true;
    /// True refuses every list chunk, as a busy slot does.
    bool dropCoord = false;
    /// The registered inbound-message sink (the driver): tests speak the pull protocol through it.
    ClientMessageSink* sink = nullptr;
    /// Registers the driver as the sink.
    void setClientMessageSink(ClientMessageSink* s) override { sink = s; }
    /// A client in `slot` posts a standing [0x51][stride][fps] frame request.
    void ask(uint8_t stride, uint8_t fps = 0, int slot = 0) {
        const uint8_t m[3] = {0x51, stride, fps};
        if (sink) sink->onClientMessage(slot, m, 3);
    }
    /// A client asks for the coordinate table ([0x52], one byte).
    void askTable(int slot = 0) {
        const uint8_t m[1] = {0x52};
        if (sink) sink->onClientMessage(slot, m, 1);
    }
    /// A client asks for the chunk of `list` from `offset` ([0x52][list][offset:u32]): list 0 positions, list 1 driver indexes.
    void askListFrom(uint8_t list, uint32_t offset, int slot = 0) {
        const uint8_t m[6] = {0x52, list, uint8_t(offset), uint8_t(offset >> 8), uint8_t(offset >> 16), uint8_t(offset >> 24)};
        if (sink) sink->onClientMessage(slot, m, 6);
    }
    /// A client asks for the positions from `offset`.
    void askTableFrom(uint32_t offset, int slot = 0) { askListFrom(0, offset, slot); }
    /// One producer thread, so every acquire is granted (the "may return true unconditionally" case in BinaryBroadcaster).
    bool tryAcquireSend() override { return true; }
    /// Nothing to release on one thread.
    void releaseSend() override {}

    /// Color frames accepted by the one resumable send every /wsp message takes.
    int bufferedFrames = 0;
    /// Sends refused because one was still in flight, the newest-wins drops.
    int bufferedDropped = 0;
    /// The bufferedSendIdle() polls a send stays in flight: above 0 models a slow link.
    int bufferedDrains = 0;
    /// cancelBufferedSend() calls while a send was in flight.
    int bufferedCanceled = 0;
    /// The body pointer of the send in flight, for the resize-safety test.
    const uint8_t* lastBody = nullptr;
    /// Captures a chunk or a frame by its type byte, or refuses it as a busy or slow link does.
    bool sendBufferedFrame(const uint8_t* header, size_t headerLen,
                           const uint8_t* body, size_t bodyLen) override {
        if (active_) { bufferedDropped++; return false; }   // newest-wins backpressure
        const uint8_t type = headerLen ? header[0] : 0;
        if (type == 0x03) {
            if (dropCoord) return false;       // the table send refused (slot busy)
            coordMsgs++;
            lastCoord.assign(header, header + headerLen);
            lastCoord.insert(lastCoord.end(), body, body + bodyLen);
        } else {
            if (!acceptNext) return false;     // the color frame refused
            bufferedFrames++; frameMsgs++;
            lastFrame.assign(header, header + headerLen);
            lastFrame.insert(lastFrame.end(), body, body + bodyLen);
        }
        lastBody = body;
        remaining_ = bufferedDrains;       // >0 → stays "in flight" to model a slow link
        active_ = (remaining_ > 0);
        return true;
    }
    /// True once the send in flight has drained its polls.
    bool bufferedSendIdle() const MM_NONBLOCKING override {
        if (active_ && remaining_ > 0) { --remaining_; if (remaining_ == 0) active_ = false; }
        return !active_;
    }
    /// Drops the send in flight.
    void cancelBufferedSend() override { if (active_) bufferedCanceled++; active_ = false; }
    /// Off models a send that only waits for the transport's turn; on, one the transport's turn left bytes of.
    bool refusing = true;
    /// True while a send is in flight and refusing is on.
    bool bufferedSendBackpressured() const MM_NONBLOCKING override { return active_ && refusing; }

    /// The little-endian u32 at byte `o` of `b`. 0x03 carries a 24-byte header, then positions or driver indexes unless the identity flag is set; 0x02 a 9-byte header, then colors (the wire format in PreviewDriver.h).
    static uint32_t u32le(const std::vector<uint8_t>& b, size_t o) {
        return b[o] | (b[o + 1] << 8) | (b[o + 2] << 16) | (static_cast<uint32_t>(b[o + 3]) << 24);
    }
    /// The chunk's light count, -1 before any chunk.
    int coordCount() const { return lastCoord.size() >= 5 ? static_cast<int>(u32le(lastCoord, 1)) : -1; }
    /// The frame's light count, -1 before any frame.
    int frameCount() const { return lastFrame.size() >= 5 ? static_cast<int>(u32le(lastFrame, 1)) : -1; }
    /// The chunk's stride.
    int coordStride() const { return lastCoord.size() >= kCoordHeader ? lastCoord[11] | (lastCoord[12] << 8) : -1; }
    /// The list chunk's header length.
    static constexpr size_t kCoordHeader = 24;
    /// The table's extent on axis 0, 1 or 2: the real largest coordinate, never scaled.
    int coordExtent(int axis) const { return lastCoord.size() >= kCoordHeader ? lastCoord[5 + 2 * axis] | (lastCoord[6 + 2 * axis] << 8) : -1; }
    /// Set when the layer is identity-mapped: the positions follow from the extents and the stride, so the body is empty.
    bool coordIdentity() const { return lastCoord.size() >= kCoordHeader && (lastCoord[14] & 1); }
    /// The positions the body carries, six bytes each.
    size_t coordBodyLights() const { return lastCoord.size() >= kCoordHeader ? (lastCoord.size() - kCoordHeader) / 6 : 0; }
    /// Light k's coordinate on axis 0, 1 or 2, from the body.
    int coordPos(size_t k, int axis) const {
        const size_t at = kCoordHeader + k * 6 + static_cast<size_t>(axis) * 2;
        return lastCoord[at] | (lastCoord[at + 1] << 8);
    }
    /// The color frame's stride, the table's it rides on.
    int frameStride() const { return lastFrame.size() >= 9 ? lastFrame[5] | (lastFrame[6] << 8) : -1; }
    /// The chunk's layout epoch.
    int coordEpoch() const { return lastCoord.size() >= kCoordHeader ? lastCoord[13] : -1; }
    /// The u32 at byte `at` of the chunk, 0 before any chunk.
    uint32_t coordU32(size_t at) const { return lastCoord.size() >= kCoordHeader ? lastCoord[at] | (lastCoord[at + 1] << 8) | (lastCoord[at + 2] << 16) | (uint32_t{lastCoord[at + 3]} << 24) : 0; }
    /// The chunk's list: 0 positions, 1 driver indexes.
    int coordList() const { return lastCoord.size() >= kCoordHeader ? lastCoord[15] : -1; }
    /// The chunk's first entry within its list.
    uint32_t coordOffset() const { return coordU32(16); }
    /// The list's length.
    uint32_t coordTotal() const { return coordU32(20); }
    /// Entry k of a list 1 chunk: a driver index, u32 when the wide flag is set, u16 otherwise.
    uint32_t coordIndex(size_t k) const {
        if (lastCoord[14] & 2) return coordU32(kCoordHeader + k * 4);
        const size_t at = kCoordHeader + k * 2;
        return lastCoord[at] | (lastCoord[at + 1] << 8);
    }
    /// The frame's layout epoch.
    int frameEpoch() const { return lastFrame.size() >= 9 ? lastFrame[7] : -1; }
    /// The lights the body carries, which must equal what the header advertises or the browser misreads every frame.
    int frameBodyLights() const { return lastFrame.size() >= 9 ? static_cast<int>((lastFrame.size() - 9) / 3) : -1; }
    /// The frame's drop count.
    int frameDrops() const { return lastFrame.size() >= 9 ? lastFrame[8] : -1; }

private:
    mutable bool active_ = false;     // a buffered send is in flight
    mutable int remaining_ = 0;       // bufferedSendIdle polls left before it goes idle
};
#ifndef _MSC_VER
#pragma GCC diagnostic pop
#endif

/// PreviewDriver under Drivers, over a Layer and one layout, with a CaptureBroadcaster: the full real path (sparse driver buffer and layout coordinates).
struct PreviewRig {
    /// The layouts group holding the one layout.
    mm::Layouts group;
    /// The layer over the group.
    mm::Layer layer;
    /// The drivers module holding the preview.
    mm::Drivers drivers;
    /// The driver under test, owned by drivers' child array.
    mm::PreviewDriver* preview;
    /// The broadcaster the preview sends to.
    CaptureBroadcaster cap;

    /// Wires `layout` with `cpl` channels per light through the layer to the preview.
    PreviewRig(mm::LayoutBase* layout, uint8_t cpl = 3) {
        group.addChild(layout);
        layer.setLayouts(&group);
        layer.setChannelsPerLight(cpl);
        layer.defineControls();
        layer.applyState();

        preview = new mm::PreviewDriver();
        preview->setBroadcaster(&cap);
        drivers.addChild(preview);
        // Single-core: with the render split on, the preview reads Drivers' handoff buffer (unit_Drivers_rendersplit.cpp); these cases pin the driver's own path.
        drivers.multicore = false;
        drivers.setLayer(&layer);          // passBufferToDrivers wires preview's source + layer
        drivers.defineControls();
        drivers.applyState();
    }

    /// The rig's own clock, in ms.
    uint32_t now = 2000;
    /// One tick, 100 ms after the last, on the rig's own clock.
    void step() { now += 100; mm::platform::setTestNowMs(now); preview->tick(); }

    /// A client asks for `stride`, the tick serves the request, and the table and a frame follow.
    void serve(uint8_t stride) {
        cap.ask(stride);
        mm::platform::setTestNowMs(2000); preview->tick();
        mm::platform::setTestNowMs(0);
        produce();
    }

    /// Builds and sends the table and a frame directly, bypassing tick, so no standing [0x52] leaks into the tick-driven tests that follow.
    void produce() {
        preview->buildCoordTable();
        preview->sendCoordTable();
        preview->sendFrame();
    }
};

} // namespace
