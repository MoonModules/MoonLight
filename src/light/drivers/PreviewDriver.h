#pragma once

#include "core/util/format.h"   // formatTo: nonblocking formatting into a fixed buffer
#include "light/drivers/DriverBase.h"

#include "light/util/light_types.h"  // lengthType, nrOfLightsType
#include "core/util/BinaryBroadcaster.h"
#include "platform/platform_clock.h"   // millis
#include "platform/platform_heap.h"   // alloc, free, maxAllocBlock

#include <algorithm>  // min over the three axes
#include <bit>     // endian, bit_floor, countr_zero: the position cache and its levels
#include <limits>  // numeric_limits for the memory-derived point cap

namespace mm {

/// Streams a true-shape 3D preview of the layer to the web UI.
/// @card PreviewDriver.png
///
/// Only the real lights are sent, at their real positions, so a sphere, ring or arbitrary map shows in its true shape. It is the one boot-wired driver.
///
/// It streams on its own WebSocket channel so a large frame never delays the control plane. It sends only while a viewer is watching, and moving heads show their beam.
///
/// @guide
///
/// ## Close it when you do not need it
///
/// The device renders preview frames only while the preview pane is open. Dismissing the pane stops that work entirely, which frees the device and keeps the UI responsive on a large layout. Worth doing while you edit effects on a big wall.
///
/// ## It thins itself out
///
/// The preview starts with every eighth light along each axis, jumps to the detail the last visit carried, and refines as far as the connection carries. Short of full detail it shows a regular sample: the status reads `2 watching · 1/4`.
///
/// It keeps at least 24 lights along the long edge; a slow link lowers the rate instead.
///
/// ## If the preview looks choppy
///
/// The connection is the cause, not the device: frames are dropped rather than queued, so the wall itself is never held up. Lower `targetFps` to keep full detail at a slower rate.
///
/// @technical
///
/// **Point list.** The preview sends a point list, not a dense grid: positions once at mapping time, channels per frame. The browser posts the standing request it wants, in @xref{the-wire-format}; no request means no work.
///
/// ## The wire format
///
/// --8<-- [start:wire-format]
/// ```text
/// 0x03 coordinate table, sent only in answer to a client's request:
///      [0x03][count:u32][bx:u16][by:u16][bz:u16][stride:u16][epoch:u8][flags:u8][(x,y,z):u16x3 x count]
///      bx, by, bz are the largest coordinate on each axis. Flag bit 0, identity: light i sits at its raster place, so the body is empty
///      and point k of the lattice at `stride` is x = (k % cx)·stride, y = (k / cx % cy)·stride, z = (k / (cx·cy))·stride, with cx = ceil((bx+1)/stride).
///      Otherwise the body is every point's real position, coarsest level first (the lights stride 64 keeps, then those 32 adds, down to 1), so a coarser stride's table is a prefix of a finer one.
/// 0x02 per-frame channels:
///      [0x02][count:u32][stride:u16][epoch:u8][drops:u8][(r,g,b) x count]
/// 0x04 per-frame aim, only for a rig whose fixtures carry pan and tilt:
///      [0x04][count:u32][stride:u16][epoch:u8][reserved:u8][(pan,tilt):u8x2 x count]
/// Client requests: [0x51][stride][fps] standing, [0x52] one-shot table, sent at the standing stride, coarser where memory binds, finer where that stride keeps no light.
/// A new geometry (epoch) is served at stride 8 or coarser until a client asks again, so its first table and frame are small.
/// ```
/// --8<-- [end:wire-format]
///
/// ## Its own channel, and why
///
/// Preview frames are lossy and large; control-plane state is small and latency-sensitive. Sharing one WebSocket queues the small messages behind the big ones, which reads as a flickering connection indicator, so each gets its own.
class PreviewDriver : public DriverBase, public BinaryBroadcaster::ClientMessageSink {
public:
    /// Not user-editable: deleting it from the UI would silently kill the 3D preview.
    bool userEditable() const override { return false; }
    /// Running in safe mode, which leaves the lights to the screen.
    bool heldInSafeMode() const override { return false; }

    /// The rate the preview aims for: lower for detail, raise for smoothness.
    uint8_t targetFps = 24;

    /// Set the sink each message is pushed to, and register as its inbound-message sink.
    void setBroadcaster(BinaryBroadcaster* b) {
        broadcaster_ = b;
        if (b) b->setClientMessageSink(this);
    }

    /// Handle a client request, a standing frame request or a one-shot table request, which arrives on the transport thread; single-byte fields, so the encode reader tolerates the race.
    void onClientMessage(int slot, const uint8_t* payload, int len) override {
        if (slot < 0 || slot >= kMaxRequestSlots || len < 1) return;
        if (payload[0] == 0x51 && len >= 2) {
            const uint8_t stride = payload[1];
            if (stride < 1 || stride > 64) return;
            // Powers of two only, the strides the position cache holds as prefixes.
            reqStride_[slot] = std::bit_floor(stride);
            reqFps_[slot] = (len >= 3 && payload[2] >= 1 && payload[2] <= 25) ? payload[2] : 0;
        } else if (payload[0] == 0x52) {
            tableRequested_ = true;
        }
    }
    /// Drop a departed client's standing request, so its slot stops being served.
    void onClientGone(int slot) override {
        if (slot < 0 || slot >= kMaxRequestSlots) return;
        reqStride_[slot] = 0;   // a dead client's request dies with its slot
        reqFps_[slot] = 0;
    }

    /// Test-only: the currently served downsample factor, 1 being full resolution.
    nrOfLightsType downscaleForTest() const { return downscale_; }
    /// Test-only: how many lights the position cache holds, the finest table's count.
    nrOfLightsType keptCountForTest() const { return keptCount_; }

    /// Preview shows the raw logical buffer, no correction.
    bool hasCorrectionControls() const override { return false; }
    /// A picture of the output for the browser, not an output of its own.
    bool drivesLights() const override { return false; }

    /// Bind the target frame rate, which is the ceiling the browser trades resolution toward.
    void defineDriverControls() override {
        controls_.addControl("targetFps", targetFps, 1, 25);
    }

    /// Point the driver at the same sparse buffer the other drivers read, with no copy.
    void setSourceBuffer(Buffer* buf) override {
        sourceBuffer_ = buf;
    }

    /// Rebuild the coordinate table for the new geometry and start a fresh epoch, canceling any in-flight send first since a resize reallocs the buffer a half-sent frame reads.
    void prepare() override {
        // Cancel BEFORE the rebuild: an in-flight send holds a pointer about to dangle.
        if (broadcaster_) broadcaster_->cancelBufferedSend();
        else freePreviewBuffers();            // no broadcaster wired: nothing streams, release the buffers
        // A NEW epoch, so every client's table cache misses and each asks for a fresh one.
        epoch_++;
        // Served coarse until each client asks again: a new layout's size is unknown to the browser, and its full table can take seconds.
        for (volatile uint8_t& rs : reqStride_) if (rs && rs < kNewGeometryStride) rs = kNewGeometryStride;
        // Staging is sized for the finest frame here, so a stride change on the tick reuses it.
        if (layer_ && layer_->layouts()) {
            const nrOfLightsType finest = layer_->layouts()->totalLightCount();
            const nrOfLightsType capPts = maxPreviewPoints();
            const size_t maxPts = finest < capPts ? finest : capPts;
            // Sized to this geometry, so a layout that shrank returns what a larger one grew.
            if (stagingCap_ > maxPts * 3u) freeStaging();
            ensureStaging(maxPts * 3u);
        }
        buildPositionCache();
        buildCoordTable();
        refreshStatus();   // surface an index-cache alloc miss in the tab
    }

    /// Free the preview buffers, then release the base.
    void release() override {
        freePreviewBuffers();
        DriverBase::release();
    }

    /// No control changes the transport structure, so nothing here re-runs prepare.
    bool affectsPrepare(const char* /*name*/) const override { return false; }

    /// Serve a requested table, then stream one frame on @xref{its-own-channel-and-why|its own channel} if the previous one finished draining; blocking, since the socket write and the resize are real.
    void tick() MM_NONBLOCKING override {
        // The PULL model: no standing request means no gather, no send, nothing at all.
        if (!broadcaster_) return;
        nrOfLightsType wantStride = 0;
        uint8_t wantFps = 255;
        for (int i = 0; i < kMaxRequestSlots; i++) {
            const uint8_t rs = reqStride_[i];
            if (!rs) continue;
            if (rs > wantStride) wantStride = rs;                       // coarsest wins
            const uint8_t rf = reqFps_[i] ? reqFps_[i] : targetFps;
            if (rf < wantFps) wantFps = rf;                             // slowest wins
        }
        if (wantStride == 0) return;                                    // nobody asked: no work
        if (wantFps > targetFps) wantFps = targetFps;                   // the control is the ceiling
        if (wantFps == 0) return;

        uint32_t now = platform::millis();
        if (now - lastSendTime_ < 1000u / wantFps) return;              // rate: the served request

        // TRY-acquire, never block: a skipped preview frame is invisible, a blocked encode is not.
        SendLease lease{broadcaster_};
        if (!lease) return;

        lastSendTime_ = now;   // only after we own the sender: a skipped slot must retry next tick

        // Gated on an idle slot, since the staging buffer and the position cache are the bodies a drain reads.
        const bool idle = broadcaster_->bufferedSendIdle();
        if ((wantStride != downscale_ || coordCount_ == 0) && idle) {
            downscale_ = wantStride;
            buildCoordTable();
        }
        if (coordCount_ == 0) return;   // nothing previewable (empty layout / staging alloc miss)

        // A requested table outranks the next frame: the asker can render nothing until it lands.
        if (tableRequested_) {
            if (idle) {
                buildCoordTable();
                if (sendCoordTable()) tableRequested_ = false;
            }
            return;
        }

        // Drop-new, and the drop is REPORTED, so the client adapts on a real congestion signal.
        if (idle) {
            // ALTERNATE: one send is in flight at a time, so back-to-back calls lose every aim frame.
            if (aimTurn_ && sendAim()) {
                aimTurn_ = false;
            } else {
                if (!sendFrame() && dropsSinceLast_ < 255) dropsSinceLast_++;
                aimTurn_ = true;
            }
        } else if (broadcaster_->bufferedSendBackpressured() && dropsSinceLast_ < 255) {
            // Only a frame the transport's turn left bytes of counts: one waiting for that turn reflects a slow host loop, which coarsening leaves as slow.
            dropsSinceLast_++;
        }
    }

    /// Select the table for the served stride: closed-form for an identity-mapped layer, a prefix of the position cache otherwise, so a stride change is a lookup.
    void buildCoordTable() {
        coordCount_ = 0;
        if (!layer_ || !layer_->layouts() || layer_->layouts()->totalLightCount() == 0) return;

        // EXTENT, not size: an 8-wide grid spans 0 to 7, and the browser centers on this.
        auto extent = [](lengthType size) -> uint16_t { return size > 0 ? static_cast<uint16_t>(size - 1) : 0; };
        bx_ = extent(layer_->physicalWidth());
        by_ = extent(layer_->physicalHeight());
        bz_ = extent(layer_->physicalDepth());

        // The REQUESTED stride, so a coarse first picture costs a coarse table: a large mapped layout's full table takes seconds on a slow link.
        nrOfLightsType s = std::bit_floor(downscale_ > 0 ? downscale_ : nrOfLightsType{1});
        if (identityMapped()) {
            const lengthType ax = layer_->physicalWidth()  > 0 ? layer_->physicalWidth()  : 1;
            const lengthType ay = layer_->physicalHeight() > 0 ? layer_->physicalHeight() : 1;
            const lengthType az = layer_->physicalDepth()  > 0 ? layer_->physicalDepth()  : 1;
            auto latticeCount = [&](nrOfLightsType step) {
                return static_cast<uint32_t>((ax + step - 1) / step) * ((ay + step - 1) / step) * ((az + step - 1) / step);
            };
            // Memory coarsens it further, in powers of two so every stride the browser asks divides it.
            const nrOfLightsType cap = maxPreviewPoints();
            while (latticeCount(s) > cap) s *= 2;
            coordCount_ = static_cast<nrOfLightsType>(latticeCount(s));
        } else {
            // The cache IS the table's body: when it failed to allocate, the status says so.
            if (keptIdxAllocFailed_ || keptCount_ == 0) return;
            if (s < cacheStride_) s = cacheStride_;
            // A layout with no light on the asked lattice (a small ring at stride 8) is served at the coarsest stride that keeps one, or it would never preview.
            while (s > cacheStride_ && keptAtLevel_[std::countr_zero(s)] == 0) s /= 2;
            coordCount_ = keptAtLevel_[std::countr_zero(s)];
        }
        previewStride_ = s;
        // The frames gather into staging, so it is sized for this table's full-detail frame.
        if (coordCount_ && !ensureStaging(static_cast<size_t>(coordCount_) * 3)) coordCount_ = 0;
    }

    /// Walk the layout once per geometry into the position cache, coarsest level first, so every stride's table is a prefix of it.
    void buildPositionCache() {
        keptCount_ = 0;
        cacheStride_ = 1;
        keptIdxAllocFailed_ = false;
        for (auto& k : keptAtLevel_) k = 0;
        if (!layer_ || !layer_->layouts() || identityMapped()) { freeKeptIndex(); publishHeapBytes(); return; }
        Layouts* layouts = layer_->layouts();
        // A gap is a real preview position, drawn dark, so it counts like any other light.
        nrOfLightsType perLevel[kLevels] = {};
        layouts->placeLights(CoordSink{[](void* c, nrOfLightsType, lengthType x, lengthType y, lengthType z) {
            if (validLayoutSlot(x, y, z)) static_cast<nrOfLightsType*>(c)[levelOf(x, y, z)]++;
        }, nullptr, perLevel});
        // keptAtLevel_[l] is what a stride of 2^l keeps: the lights of level l and every coarser one.
        nrOfLightsType run = 0;
        for (int l = kLevels - 1; l >= 0; l--) { run += perLevel[l]; keptAtLevel_[l] = run; }
        // MEMORY sets the finest level cached; a coarser one only loses the finest detail.
        const nrOfLightsType cap = maxPreviewPoints();
        int finest = 0;
        while (finest < kLevels - 1 && keptAtLevel_[finest] > cap) finest++;
        cacheStride_ = nrOfLightsType{1} << finest;
        const nrOfLightsType need = keptAtLevel_[finest];
        if (need == 0) return;
        if (keptIdxCap_ != need) {
            // Sized to exactly this geometry, so a layout that shrank returns what a larger one grew.
            freeKeptIndex();
            keptIdx_ = static_cast<nrOfLightsType*>(platform::alloc(static_cast<size_t>(need) * sizeof(nrOfLightsType)));
            keptPos_ = static_cast<uint16_t*>(platform::alloc(static_cast<size_t>(need) * kPosBytes));
            if (keptIdx_ && keptPos_) keptIdxCap_ = need;
            else freeKeptIndex();
            publishHeapBytes();
        }
        keptIdxAllocFailed_ = keptIdxCap_ < need;
        if (keptIdxAllocFailed_) return;
        // Each level's bucket starts where the coarser ones end and bounds its fill, so a second walk that places differently (a script drawing at random) stays inside; within a level the lights keep their wiring order.
        struct FillCtx { PreviewDriver* self; nrOfLightsType at[kLevels]; nrOfLightsType end[kLevels]; int finest; };
        FillCtx fc{this, {}, {}, finest};
        for (int l = finest; l < kLevels; l++) { fc.at[l] = keptAtLevel_[l] - perLevel[l]; fc.end[l] = keptAtLevel_[l]; }
        layouts->placeLights(CoordSink{[](void* c, nrOfLightsType idx, lengthType x, lengthType y, lengthType z) {
            auto* p = static_cast<FillCtx*>(c);
            if (!validLayoutSlot(x, y, z)) return;
            const int l = levelOf(x, y, z);
            if (l < p->finest || p->at[l] == p->end[l]) return;
            const nrOfLightsType k = p->at[l]++;
            uint16_t* pos = p->self->keptPos_ + static_cast<size_t>(k) * 3;
            pos[0] = static_cast<uint16_t>(x);
            pos[1] = static_cast<uint16_t>(y);
            pos[2] = static_cast<uint16_t>(z);
            p->self->keptIdx_[k] = idx;
        }, nullptr, &fc});
        keptCount_ = need;
    }

    /// The coarsest power-of-two stride, as a level 0 to 6 (1 to 64), that still keeps this position; 0 on an axis divides by any stride.
    static int levelOf(lengthType x, lengthType y, lengthType z) {
        auto tz = [](lengthType v) { return v == 0 ? kLevels - 1 : std::min(std::countr_zero(static_cast<unsigned>(v)), kLevels - 1); };
        return std::min({tz(x), tz(y), tz(z)});
    }

    /// Answer a table request, returning whether the send was accepted or the slot was busy.
    bool sendCoordTable() {
        if (!broadcaster_ || coordCount_ == 0) return false;
        uint8_t h[kTableHeader];
        h[0] = 0x03;
        h[1] = static_cast<uint8_t>(coordCount_ & 0xFF);
        h[2] = static_cast<uint8_t>((coordCount_ >> 8) & 0xFF);
        h[3] = static_cast<uint8_t>((coordCount_ >> 16) & 0xFF);
        h[4] = static_cast<uint8_t>((coordCount_ >> 24) & 0xFF);
        h[5] = static_cast<uint8_t>(bx_ & 0xFF); h[6] = static_cast<uint8_t>(bx_ >> 8);
        h[7] = static_cast<uint8_t>(by_ & 0xFF); h[8] = static_cast<uint8_t>(by_ >> 8);
        h[9] = static_cast<uint8_t>(bz_ & 0xFF); h[10] = static_cast<uint8_t>(bz_ >> 8);
        h[11] = static_cast<uint8_t>(previewStride_ & 0xFF);
        h[12] = static_cast<uint8_t>(previewStride_ >> 8);
        h[13] = epoch_;
        const bool identity = identityMapped();
        h[14] = identity ? kFlagIdentity : 0;
        // A mapped layout's body is its position cache as it is, little-endian on every target.
        const auto* body = identity ? nullptr : reinterpret_cast<const uint8_t*>(keptPos_);
        const size_t bodyLen = identity ? 0 : static_cast<size_t>(coordCount_) * kPosBytes;
        return broadcaster_->sendBufferedFrame(h, sizeof(h), body, bodyLen);
    }

    /// Stream one aim message, so the preview can draw where each moving head points; it costs nothing on a rig without motion, where the first line is a flag test.
    bool sendAim() {
        Layer* l = layer();
        if (!l) return false;
        const FixtureChannels& fc = l->fixtureChannels();
        if (!fc.movable()) return false;                 // the common case: one branch, then out
        if (!broadcaster_ || !sourceBuffer_ || !sourceBuffer_->data() || coordCount_ == 0) return false;

        const uint8_t* src = sourceBuffer_->data();
        const uint8_t cpl = sourceBuffer_->channelsPerLight();
        const nrOfLightsType n = sourceBuffer_->count();
        if (cpl == 0 || n == 0) return false;
        uint8_t header[kFrameHeader];
        header[0] = 0x04;
        header[1] = static_cast<uint8_t>(coordCount_ & 0xFF);
        header[2] = static_cast<uint8_t>((coordCount_ >> 8) & 0xFF);
        header[3] = static_cast<uint8_t>((coordCount_ >> 16) & 0xFF);
        header[4] = static_cast<uint8_t>((coordCount_ >> 24) & 0xFF);
        header[5] = static_cast<uint8_t>(previewStride_ & 0xFF);
        header[6] = static_cast<uint8_t>(previewStride_ >> 8);
        header[7] = epoch_;
        header[8] = 0;   // reserved: keeps the header the same width as 0x02's

        // In the COORD TABLE's order, or a mapped layout pairs each beam with a different fixture.
        const size_t bodyBytes = static_cast<size_t>(coordCount_) * 2;
        // Staging is sized for RGB at the table build and aim needs less, so a miss bails rather than overruns.
        if (!staging_ || stagingCap_ < bodyBytes) return false;
        const nrOfLightsType s = previewStride_;
        struct AimCtx {
            uint8_t* out; size_t at; const uint8_t* src; nrOfLightsType n; uint8_t cpl;
            uint8_t panOff, tiltOff;
            void emit(nrOfLightsType idx) {
                const uint8_t* px = (idx < n) ? src + static_cast<size_t>(idx) * cpl : nullptr;
                out[at++] = (px && panOff  != FixtureChannels::kAbsent && panOff  < cpl)
                                ? px[panOff]  : 128;
                out[at++] = (px && tiltOff != FixtureChannels::kAbsent && tiltOff < cpl)
                                ? px[tiltOff] : 128;
            }
        };
        AimCtx aim{staging_, 0, src, n, cpl, fc.pan, fc.tilt};
        if (identityMapped()) {
            const lengthType W = layer_->physicalWidth(), H = layer_->physicalHeight();
            const lengthType az = layer_->physicalDepth() > 0 ? layer_->physicalDepth() : 1;
            const lengthType ay = H > 0 ? H : 1, ax = W > 0 ? W : 1;
            for (lengthType z = 0; z < az; z += s)
                for (lengthType y = 0; y < ay; y += s)
                    for (lengthType x = 0; x < ax; x += s)
                        aim.emit(static_cast<nrOfLightsType>(static_cast<size_t>(z) * H * W
                                                             + static_cast<size_t>(y) * W + x));
        } else {
            for (nrOfLightsType k = 0; k < coordCount_; k++) aim.emit(keptIdx_[k]);
        }
        return broadcaster_->sendBufferedFrame(header, sizeof(header), staging_, aim.at);
    }

    /// Stream one color frame, gathered into staging in the coord table's order.
    bool sendFrame() {
        if (!broadcaster_ || !sourceBuffer_ || !sourceBuffer_->data() || coordCount_ == 0) return false;
        const uint8_t* src = sourceBuffer_->data();
        const uint8_t cpl = sourceBuffer_->channelsPerLight();
        const nrOfLightsType n = sourceBuffer_->count();
        // The table's stride, which follows the request: one color per table point, in its order.
        const nrOfLightsType s = previewStride_;
        const nrOfLightsType sendCount = coordCount_;

        // The epoch and stride pair is the client's table-cache key; drops is its congestion signal.
        uint8_t header[kFrameHeader];
        header[0] = 0x02;
        header[1] = static_cast<uint8_t>(sendCount & 0xFF);
        header[2] = static_cast<uint8_t>((sendCount >> 8) & 0xFF);
        header[3] = static_cast<uint8_t>((sendCount >> 16) & 0xFF);
        header[4] = static_cast<uint8_t>((sendCount >> 24) & 0xFF);
        header[5] = static_cast<uint8_t>(s & 0xFF);
        header[6] = static_cast<uint8_t>(s >> 8);
        header[7] = epoch_;
        header[8] = dropsSinceLast_;

        if (s == 1 && cpl == 3 && sendCount <= n && identityMapped()) {
            // Full resolution on the identity lattice: the producer buffer IS the payload, drained with no copy at all. A mapped table is in level order, so it gathers below.
            const bool ok = broadcaster_->sendBufferedFrame(header, sizeof(header),
                                                            src, static_cast<size_t>(sendCount) * 3);
            if (ok) dropsSinceLast_ = 0;
            return ok;
        }

        // Gathered into staging, in the coord table's exact subset and order, or the browser drops it.
        const size_t bodyBytes = static_cast<size_t>(sendCount) * 3;
        if (!staging_ || stagingCap_ < bodyBytes) return false;   // alloc miss: skip, lossy channel
        struct ColCtx {
            uint8_t* out; size_t at; const uint8_t* src; nrOfLightsType n; uint8_t cpl;
            void emit(nrOfLightsType idx) {
                const uint8_t* px = (idx < n) ? src + static_cast<size_t>(idx) * cpl : nullptr;
                out[at++] = px ? px[0] : 0;
                out[at++] = (px && cpl >= 2) ? px[1] : 0;
                out[at++] = (px && cpl >= 3) ? px[2] : 0;
            }
        };
        ColCtx col{staging_, 0, src, n, cpl};
        if (identityMapped()) {
            const lengthType W = layer_->physicalWidth(), H = layer_->physicalHeight();
            const lengthType az = layer_->physicalDepth() > 0 ? layer_->physicalDepth() : 1;
            const lengthType ay = H > 0 ? H : 1, ax = W > 0 ? W : 1;
            // Every s-th light, in the lattice order the browser computes.
            for (lengthType z = 0; z < az; z += s)
                for (lengthType y = 0; y < ay; y += s)
                    for (lengthType x = 0; x < ax; x += s)
                        col.emit(static_cast<nrOfLightsType>(static_cast<size_t>(z) * H * W
                                                             + static_cast<size_t>(y) * W + x));
        } else {
            // The position cache's prefix for this stride, in the table's order.
            for (nrOfLightsType k = 0; k < coordCount_; k++) col.emit(keptIdx_[k]);
        }
        const bool ok = broadcaster_->sendBufferedFrame(header, sizeof(header), staging_, col.at);
        if (ok) dropsSinceLast_ = 0;
        return ok;
    }

private:
    /// Free the preview buffers, canceling any in-flight send so no drain outlives its buffer.
    void freePreviewBuffers() {
        if (broadcaster_) broadcaster_->cancelBufferedSend();
        freeKeptIndex();
        freeStaging();
        publishHeapBytes();
    }

    /// Free the non-grid index cache, which the next geometry's cache walk regrows at its own size; the caller publishes the readout.
    void freeKeptIndex() {
        if (keptIdx_) { platform::free(keptIdx_); keptIdx_ = nullptr; keptIdxCap_ = 0; keptCount_ = 0; }
        if (keptPos_) { platform::free(keptPos_); keptPos_ = nullptr; }
    }

    /// Free the staging buffer, which the next table regrows at its own size; the caller publishes the readout.
    void freeStaging() {
        if (staging_) { platform::free(staging_); staging_ = nullptr; stagingCap_ = 0; }
    }

    /// Grow the one stable staging buffer the resumable drain reads across transport ticks.
    bool ensureStaging(size_t bytes) {
        if (stagingCap_ >= bytes) return staging_ != nullptr;
        auto* grown = static_cast<uint8_t*>(platform::alloc(bytes));
        if (!grown) return false;
        if (staging_) platform::free(staging_);
        staging_ = grown;
        stagingCap_ = bytes;
        publishHeapBytes();
        return true;
    }

    /// Publish who is watching and at what stride, or warn when the index cache could not fit.
    void refreshStatus() {
        if (keptIdxAllocFailed_) {
            setStatus("no memory for the preview positions", Severity::Warning);
        } else if (lastClients_ > 0) {
            // Who is watching, and at what resolution they asked to be served.
            mm::formatTo(statusBuf_, sizeof(statusBuf_), "%d watching · 1/%u",
                          lastClients_, static_cast<unsigned>(downscale_));
            setStatus(statusBuf_, Severity::Status);
        } else {
            clearStatus();
        }
    }

    /// Refresh the watcher count in the status when it changes, and only then.
    void tick1s() MM_NONBLOCKING override {
        const int c = broadcaster_ ? broadcaster_->subscriberCount() : 0;
        if (c != lastClients_ || downscale_ != lastShownStride_) {
            lastClients_ = c;
            lastShownStride_ = downscale_;
            refreshStatus();
        }
        MoonModule::tick1s();
    }
    int lastClients_ = 0;
    nrOfLightsType lastShownStride_ = 0;
    char statusBuf_[40]{};
    bool keptIdxAllocFailed_ = false;     ///< a mapped layout's position cache could not allocate, so the preview stays empty
    nrOfLightsType* keptIdx_ = nullptr;   ///< sparse layouts: kept lights' buffer indices, coord-table order
    nrOfLightsType keptIdxCap_ = 0, keptCount_ = 0;
    static constexpr int kLevels = 7;                       ///< strides 1 to 64, the browser's powers of two
    nrOfLightsType keptAtLevel_[kLevels] = {};              ///< the cache prefix a stride of 2^l keeps
    nrOfLightsType cacheStride_ = 1;                        ///< the finest stride memory let the cache hold
    /// Each kept light's real (x,y,z): the table's body, so a table never re-walks placeLights.
    uint16_t* keptPos_ = nullptr;

protected:
    /// This driver's heap: the base scratch plus the kept-index cache, for the memory readout.
    HeapBytes driverHeapBytes() const override {
        return DriverBase::driverHeapBytes()
             + heapOf(keptIdx_, static_cast<size_t>(keptIdxCap_) * sizeof(nrOfLightsType))
             + heapOf(keptPos_, static_cast<size_t>(keptIdxCap_) * kPosBytes)
             + heapOf(staging_, stagingCap_);
    }

private:

    /// Whether the layer is identity-mapped: light i sits at its raster place, so no placeLights walk and no positions are needed, and Drivers passed the box buffer.
    bool identityMapped() const { return layer_ && !layer_->lut().hasLUT(); }

    /// How many points the table may hold: memory is the only bound, with a floor so any board previews something.
    nrOfLightsType maxPreviewPoints() const {
        // NO display cap: memory is the only bound, and everything else self-degrades where it binds.
        constexpr size_t kReserve = 32u * 1024u;     // leave this much contiguous headroom
        // RGB in staging, plus the position cache and its index on a mapped layout.
        const size_t kBytesPerPoint = identityMapped() ? 3u : 3u + kPosBytes + sizeof(nrOfLightsType);
        constexpr nrOfLightsType kFloor = 1024;      // always previewable (hard-downsampled) on any board
        constexpr uint32_t kTypeMax = static_cast<uint32_t>(std::numeric_limits<nrOfLightsType>::max());
        const size_t block = platform::maxAllocBlock();
        // maxAllocBlock() returns 0 = "unlimited / not reported" (host, test default).
        if (block == 0) return static_cast<nrOfLightsType>(kTypeMax);
        const size_t usable = block > kReserve ? block - kReserve : 0;
        uint32_t memPts = static_cast<uint32_t>(usable / kBytesPerPoint);
        if (memPts < kFloor) memPts = kFloor;
        if (memPts > kTypeMax) memPts = kTypeMax;
        return static_cast<nrOfLightsType>(memPts);
    }

    Buffer* sourceBuffer_ = nullptr;
    BinaryBroadcaster* broadcaster_ = nullptr;
    bool aimTurn_ = false;          ///< alternates color/aim so each gets its own send slot
    uint8_t* staging_ = nullptr;           ///< stable body for gathered frames (see ensureStaging)
    size_t stagingCap_ = 0;
    nrOfLightsType coordCount_ = 0;        ///< lights the lattice keeps = the streamed 0x03/0x02 count
    nrOfLightsType previewStride_ = 1;     ///< wire field: the lattice/downscale factor (1 = full res)
    uint16_t bx_ = 0, by_ = 0, bz_ = 0;   ///< the largest coordinate on each axis
    uint32_t lastSendTime_ = 0;
    static constexpr size_t kTableHeader = 15;          ///< [0x03][count:u32][bx:u16][by:u16][bz:u16][stride:u16][epoch][flags]
    static constexpr uint8_t kFlagIdentity = 0x01;       ///< the table has no body: positions follow from the extents
    static constexpr size_t kPosBytes = 3 * sizeof(uint16_t);   ///< one light's (x,y,z) in the cache and on the wire
    static_assert(kTableHeader <= BinaryBroadcaster::kMaxHeaderLen, "the table header fits the transport's header");
    static constexpr size_t kFrameHeader = 9;            ///< 0x02 and 0x04: [type][count:u32][stride:u16][epoch][drops or reserved]
    static_assert(kFrameHeader <= BinaryBroadcaster::kMaxHeaderLen, "the frame header fits the transport's header");
    static_assert(std::endian::native == std::endian::little, "the position cache goes on the wire as it is, little-endian");
    /// The client slots, written on the transport thread and read on the encode one: single bytes, benign to race.
    static constexpr int kMaxRequestSlots = 8;
    static constexpr uint8_t kNewGeometryStride = 8;   ///< a new epoch's stride until a client asks again: the browser's coarse start
    volatile uint8_t reqStride_[kMaxRequestSlots] = {};   ///< 0 = no standing request in this slot
    volatile uint8_t reqFps_[kMaxRequestSlots] = {};      ///< 0 = use the targetFps control
    volatile bool tableRequested_ = false;                ///< a [0x52] is owed the table
    uint8_t epoch_ = 0;             ///< bumped per geometry rebuild; the table-cache key's half
    uint8_t dropsSinceLast_ = 0;    ///< frames discarded at the source since the last delivered one

    /// The coarsest standing client request; 1 is full resolution and the value with no request.
    nrOfLightsType downscale_ = 1;
};

} // namespace mm
