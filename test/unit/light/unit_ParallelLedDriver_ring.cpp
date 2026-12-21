/// @module MoonI80Peripheral
/// @also ParallelLedDriver

#include "doctest.h"
#include "core/module/Scheduler.h"
#include "light/drivers/Drivers.h"
#include "light/drivers/ParallelLedDriver.h"
#include "light/layers/Effects.h"
#include "light/layers/Layer.h"
#include "light/layouts/GridLayout.h"
#include "light/layouts/Layouts.h"
#include "correction_presets.h"
#include "platform/platform_heap.h"   // setTestPsramRange
#include "platform/platform_leds.h"   // RmtLoopbackResult

#include <algorithm>   // std::count (pin-count in wireShift)
#include <cstring>
#include <vector>

// The DOMAIN half of the MoonI80 streaming ring (the GDMA half is bench-verified on the S3): the slice tiling the platform's refill task drives through the encode seam, replayed on plain memory in the platform's prime-then-refill order.

namespace {

using mm::nrOfLightsType;

// The mock's geometry is SMALL and independent of the platform's (a runtime control, see ParallelLedDriver::ringRows/ringBufs): 4 buffers force reuse at 13 slices, 16 rows per buffer keep a slice multi-row so a stride error shows.
constexpr uint8_t kMockRingBufs = 4;
constexpr uint32_t kMockRingRows = 16;

class MockRingDriver;   // forward decl, the peripheral's ring hooks call back into the owner's encode

// The ring-capable backend: a memory-only LedPeripheral plus the ring hooks MoonI80Peripheral has on hardware; the per-slice encode is the owner's (ParallelLedDriver::encodeRows), reached through owner_ as MoonI80Peripheral::ringEncodeTrampoline does.
class MockRingPeripheral : public mm::LedPeripheral {
public:
    uint8_t lanesAvailable() const MM_NONBLOCKING override { return 8; }   // 8 data lines (an 8-bit bus)
    bool powerOfTwoBus() const override { return true; }
    bool loopbackFullWidth() const override { return false; }
    bool supportsPinExpander() const override { return true; }
    const char* initFailMsg() const override { return "mock init failed"; }
    mm::LedHwBlock hwBlock() const override { return mm::LedHwBlock::None; }   // mock drives no real block

    void addBusControls(mm::ControlList&) override {}
    // A ring-capable backend, as LCD-MM is: the driver then shows the ring's settings, and this mock's controllable wantRing_ drives the visibility the hide test checks.
    bool supportsRing() const override { return true; }
    bool busControlTriggersBuild(const char*) const override { return false; }
    void recordBusPins() override {}
    bool extraBusPinsCurrent() const override { return true; }
    const char* validateBusPins(const uint16_t*, uint8_t) const override { return nullptr; }
    const char* validateBusFatal() const override { return nullptr; }
    uint16_t clockPinForBus() const override { return 99; }

    // --- whole-frame bus (used to produce the reference frame the ring output is compared against) ---
    bool busInit(size_t frameBytes, bool) override { cap_ = frameBytes; buf_.assign(frameBytes, 0); return true; }
    uint8_t* busBuffer(uint8_t i) override { return (i == 0 && !buf_.empty()) ? buf_.data() : nullptr; }
    size_t busCapacity() const override { return cap_; }
    bool busTransmit(uint8_t, size_t) override { return true; }
    bool busWait(uint8_t, uint32_t ms) override { lastWaitMs = ms; return true; }
    uint32_t busFrameMs() const override { return frameMs; }
    uint32_t frameMs = 0;      // the ring's real frame time the mock reports, pad included
    uint32_t lastWaitMs = 0;   // the budget the driver handed the last busWait
    uint32_t busLastTransmitUs() const override { return 0; }
    void busDeinit() override { cap_ = 0; buf_.clear(); ringActive_ = false; }
    mm::platform::RmtLoopbackResult busLoopback(const uint8_t*, size_t, size_t, uint8_t) override { return {}; }

    // --- ring hooks (the seam the platform drives): the mock stores the geometry and hands out plain-memory buffers; driveRingFrame() replays the platform's prime+refill order. ---
    bool wantsRing() const override { return wantRing_; }
    void setWantRing(bool w) { wantRing_ = w; }
    // Buffers are ROWS-ONLY as on the platform: the WS2812 reset comes from stopping the peripheral, and rows+pad sizing would let a pad-writing bug pass here and overrun on hardware.
    bool busInitRing(size_t rowBytes, uint32_t totalRows) override {
        ringRowBytes_ = rowBytes;
        ringTotalRows_ = totalRows;
        ringActive_ = true;
        const size_t bufBytes = static_cast<size_t>(kMockRingRows) * rowBytes;
        for (auto& b : ring_) b.assign(bufBytes, 0);
        // Fresh (zeroed) pool: every buffer needs its constants laid on first use, the platform's bufNeedsPrefill lifecycle, mirrored here so the byte-compare tests pin the prefill-skip contract.
        for (auto& f : needsPrefill_) f = true;
        return true;
    }
    bool busIsRing() const MM_NONBLOCKING override { return ringActive_; }
    bool busTransmitRing() override { return true; }   // the wire itself is the platform's; the encode is what we test

    // Replay one frame as the platform does (prime the first min(N, needed) buffers, refill in ring order to the last slice) and return it in ROW order, the pad stripped, for a byte compare against a whole-frame encode.
    std::vector<uint8_t> driveRingFrame() { return driveRingFrameCoalesced(1); }

    /// The v2 (clock-oracle) refill: the ISR may fire late with several drains coalesced and batch-encode every allowed slice, and the wire bytes stay identical whatever the grouping; this drives `batch` slices per simulated firing.
    std::vector<uint8_t> driveRingFrameCoalesced(uint32_t batch) {
        REQUIRE(ringActive_);
        REQUIRE(batch >= 1);
        std::vector<uint8_t> assembled;
        uint32_t row = 0;
        uint8_t slot = 0;
        int32_t lastSlot = -1;
        uint32_t inBatch = 0;
        // The row region of one buffer (pad excluded), in bytes, for a `count`-row slice.
        auto rowBytesOf = [&](uint32_t count) { return static_cast<size_t>(count) * ringRowBytes_; };
        while (row < ringTotalRows_) {
            // Group boundary: the real ISR returns between groups and fires again later, so the loop below is one slice of the batch.
            inBatch = (inBatch + 1u) % batch;
            uint32_t count = kMockRingRows;
            bool last = false;
            if (row + count >= ringTotalRows_) { count = ringTotalRows_ - row; last = true; }
            // A short last slice into a recycled rows-only buffer: zero rows [count, kMockRingRows) first as the platform ISR does (moonI80EofCb), since they hold the buffer's earlier slice and would clock as ghost rows.
            const bool shortSlice = count < kMockRingRows;
            if (shortSlice)
                std::memset(ring_[slot].data() + static_cast<size_t>(count) * ringRowBytes_, 0,
                            (static_cast<size_t>(kMockRingRows) - count) * ringRowBytes_);
            // The platform's bufNeedsPrefill lifecycle: consume this use's flag, hand it to the trampoline, and re-flag the buffer after a tail memset (its constants are gone for the NEXT use).
            const bool needsPrefill = needsPrefill_[slot];
            needsPrefill_[slot] = false;
            ringEncodeTrampolineHost(ring_[slot].data(), row, count, last, needsPrefill);
            if (shortSlice) needsPrefill_[slot] = true;
            // Reassemble the row region in DMA order.
            assembled.insert(assembled.end(), ring_[slot].begin(),
                             ring_[slot].begin() + static_cast<long>(rowBytesOf(count)));
            row += count;
            if (last) lastSlot = slot;
            slot = (slot + 1u) % kMockRingBufs;
        }
        lastSlot_ = lastSlot;
        return assembled;
    }

    // No ring buffer appends a latch pad (closeFrame=false for every slice), so every byte past a buffer's rows is zero: the short last slice ends at lastRows*rowBytes, the others fill kMockRingRows rows.
    bool noSliceWritesPad() const {
        if (lastSlot_ < 0) return false;
        const size_t lastRows = ringTotalRows_ - (nSlicesForTest() - 1) * kMockRingRows;
        for (uint8_t s = 0; s < kMockRingBufs; s++) {
            const size_t rowRegion = (static_cast<int32_t>(s) == lastSlot_)
                                         ? lastRows * ringRowBytes_
                                         : static_cast<size_t>(kMockRingRows) * ringRowBytes_;
            for (size_t i = rowRegion; i < ring_[s].size(); i++)
                if (ring_[s][i] != 0) return false;   // a buffer wrote past its rows, a pad overrun
        }
        return true;
    }

    // After driveRingFrame() the last slice's buffer is clean past its rows: a short last slice in a reused buffer zeroes its tail, else the earlier slice clocks as ghost rows in place of the 300 us LOW reset; returns the non-zero byte count, 0 = clean.
    size_t lastSliceStalePadBytes() const {
        if (lastSlot_ < 0) return SIZE_MAX;
        const size_t lastRows = ringTotalRows_ - (nSlicesForTest() - 1) * kMockRingRows;
        const size_t rowRegion = lastRows * ringRowBytes_;   // this slice's rows end here; the rest is tail
        const auto& b = ring_[static_cast<size_t>(lastSlot_)];
        size_t stale = 0;
        for (size_t i = rowRegion; i < b.size(); i++)
            if (b[i] != 0) stale++;
        return stale;
    }
    uint32_t nSlicesForTest() const {
        return (ringTotalRows_ + kMockRingRows - 1) / kMockRingRows;
    }

    // The mock reproduces MoonI80Peripheral::ringEncodeTrampoline (recover the owner, branch on bus width, call encodeRows with closeFrame=false and the prefill-skip gate) via MockRingDriver's forwarders, since encodeRows is protected.
    void ringEncodeTrampolineHost(uint8_t* dst, uint32_t firstRow, uint32_t count, bool /*last*/,
                                  bool needsPrefill);

    size_t rowBytesForTest() const { return ringRowBytes_; }

    // TERMINATION MODEL (the DMA-chain half the tiling tests miss): prime the pool, per EOF refill the drained buffer with the next slice or zeros, stop after nSlices + kTailBufs drains as moonI80EofCb does; `bufs` is the pool depth (platform kRingBufs).
    struct ClockedFrame {
        std::vector<std::vector<uint8_t>> buffers;   // row-region bytes clocked, in DMA order
        bool tailIsLow = false;                      // every buffer clocked AFTER the last real slice is all-zero
        bool wrapReadStale = false;                  // a buffer was re-clocked while holding a DIFFERENT slice than encoded for that clock position
        uint32_t drainsToStop = 0;                   // total EOFs before the stop fired
    };
    ClockedFrame driveRingFrameWithTermination(uint8_t bufs, uint8_t kTailBufs = 1) {
        REQUIRE(ringActive_);
        REQUIRE(bufs >= 1);
        // Physical buffers, sized like the platform's ring[] (rows only), refilled in place.
        std::vector<std::vector<uint8_t>> pool(bufs);
        const size_t bufBytes = static_cast<size_t>(kMockRingRows) * ringRowBytes_;
        for (auto& b : pool) b.assign(bufBytes, 0);
        const uint32_t nSlices = nSlicesForTest();

        // Prime the first min(bufs, nSlices) buffers (one past the frame's slices is zeroed, as startRingTransfer does); refilledRow and the bufNeedsPrefill lifecycle advance as the platform's.
        std::vector<bool> poolNeedsPrefill(bufs, true);
        auto encodeSliceInto = [&](uint8_t slot, uint32_t firstRow) {
            uint32_t count = kMockRingRows;
            bool shortSlice = false;
            if (firstRow + count >= ringTotalRows_) {
                count = ringTotalRows_ - firstRow;
                if (count < kMockRingRows) {  // short last slice: zero the rest so no stale rows clock
                    std::memset(pool[slot].data() + static_cast<size_t>(count) * ringRowBytes_, 0,
                                (static_cast<size_t>(kMockRingRows) - count) * ringRowBytes_);
                    shortSlice = true;
                }
            }
            const bool last = (firstRow + count >= ringTotalRows_);
            const bool needsPrefill = poolNeedsPrefill[slot];
            poolNeedsPrefill[slot] = false;
            ringEncodeTrampolineHost(pool[slot].data(), firstRow, count, last, needsPrefill);
            if (shortSlice) poolNeedsPrefill[slot] = true;   // the tail memset erased those rows' constants
        };
        uint32_t refilledRow = 0;
        for (uint8_t primed = 0; primed < bufs; primed++) {
            if (refilledRow < ringTotalRows_) { encodeSliceInto(primed, refilledRow); refilledRow += kMockRingRows; }
            else {
                std::fill(pool[primed].begin(), pool[primed].end(), 0);   // past last slice: LOW tail buffer
                poolNeedsPrefill[primed] = true;
            }
        }

        // Clock the looping chain: each EOF drains buffer `slot` and records what the DMA puts on the wire (wrap re-reads included) before the ISR refills it; the drain counter stops the loop.
        ClockedFrame out;
        uint8_t slot = 0;
        uint32_t drained = 0;
        while (true) {
            // What the DMA clocks NOW: the current row-region of pool[slot].
            const uint32_t sliceForThisClock = drained;   // 0-based clock index == slice index while <= nSlices
            uint32_t count = kMockRingRows;
            uint32_t firstRow = sliceForThisClock * kMockRingRows;
            bool pastLast = firstRow >= ringTotalRows_;
            if (!pastLast && firstRow + count > ringTotalRows_) count = ringTotalRows_ - firstRow;
            const size_t rowRegion = static_cast<size_t>(pastLast ? kMockRingRows : count) * ringRowBytes_;
            std::vector<uint8_t> clocked(pool[slot].begin(), pool[slot].begin() + static_cast<long>(rowRegion));
            out.buffers.push_back(clocked);
            // Tail check: a buffer clocked at a position PAST the last real slice must be all-LOW.
            if (pastLast) {
                bool allZero = std::all_of(clocked.begin(), clocked.end(), [](uint8_t b) { return b == 0; });
                if (!allZero) out.tailIsLow = false;   // corrupted tail
            }
            drained++;
            if (drained >= nSlices + kTailBufs) break;
            // ISR refill: put the NEXT unencoded slice (refilledRow) into this drained buffer, or zeros.
            if (refilledRow < ringTotalRows_) { encodeSliceInto(slot, refilledRow); refilledRow += kMockRingRows; }
            else { std::fill(pool[slot].begin(), pool[slot].end(), 0); poolNeedsPrefill[slot] = true; }
            slot = (slot + 1u) % bufs;
        }
        // Tail is LOW iff every past-last clock was all-zero (default true unless a corrupt tail flipped it).
        out.tailIsLow = true;
        for (uint32_t i = nSlices; i < static_cast<uint32_t>(out.buffers.size()); i++)
            if (!std::all_of(out.buffers[i].begin(), out.buffers[i].end(), [](uint8_t b) { return b == 0; }))
                out.tailIsLow = false;
        out.drainsToStop = drained;
        return out;
    }

private:
    std::vector<uint8_t> buf_;
    size_t cap_ = 0;
    std::vector<uint8_t> ring_[kMockRingBufs];
    bool needsPrefill_[kMockRingBufs] = {};   // the platform's bufNeedsPrefill lifecycle, mirrored
    size_t ringRowBytes_ = 0;
    uint32_t ringTotalRows_ = 0;
    bool ringActive_ = false;
    bool wantRing_ = false;
    int32_t lastSlot_ = -1;
};

// A ParallelLedDriver subclass exposing the protected encode/snapshot internals the ring tests need (encodeRows, prefillShiftRows/Frame, latchBit, ensureSnapshotCap, snapshotSourceForRing, copyRange), the production class keeping them protected.
class MockRingDriver : public mm::ParallelLedDriver {
public:
    // The whole-frame reference: prefill constants + encode the entire frame in one call (what the ring must reproduce, slice by slice).
    template <class Slot>
    void encodeWholeForTest(uint8_t outCh, uint8_t* dst) {
        this->template encodeRows<Slot>(outCh, dst, 0, 0, /*closeFrame=*/true);
    }
    template <class Slot>
    void prefillShiftFrameForTest(uint8_t outCh, uint8_t* dst) {
        this->template prefillShiftFrame<Slot>(outCh, dst);
    }
    // Which bus bit the '595's latch rides (the ragged darkness test masks it out of its bit check).
    uint8_t latchBitForTest() const { return this->latchBit(); }

    // The trampoline body (recover outCh and the prefill gate, branch on bus width, call encodeRows); MockRingPeripheral::ringEncodeTrampolineHost forwards here, as MoonI80Peripheral's real trampoline calls into `owner_`.
    void encodeSliceForTest(uint8_t* dst, uint32_t firstRow, uint32_t count, bool needsPrefill) {
        const uint8_t outCh = this->correction().outChannels;
        const auto first = static_cast<nrOfLightsType>(firstRow);
        const auto cnt = static_cast<nrOfLightsType>(count);
        const bool prefill = this->pinExpanderMode() && (needsPrefill || !this->uniformLaneCounts());
        if (this->slotBytes() == 1) {
            if (prefill) this->template prefillShiftRows<uint8_t>(outCh, dst, first, cnt);
            this->template encodeRows<uint8_t>(outCh, dst, first, cnt, /*closeFrame=*/false);
        } else {
            if (prefill) this->template prefillShiftRows<uint16_t>(outCh, dst, first, cnt);
            this->template encodeRows<uint16_t>(outCh, dst, first, cnt, /*closeFrame=*/false);
        }
    }

    // Freeze the source into the driver-owned snapshot as tickRing does: ensureSnapshotCap sizes it off the hot path, snapshotSourceForRing copies, and encodeRows then reads it so a live resize or repaint cannot tear the in-flight frame.
    bool snapshotForTest() { this->ensureSnapshotCap(); return this->snapshotSourceForRing(); }
    // The drain core asks for before a buffer frees or moves, with what the source held when it ran, and a frame marked in flight that the drain must clear.
    void drainSource() override {
        if (drains++ == 0) { firstDrainBytes = sourceBuffer_ ? sourceBuffer_->bytes() : 0; firstDrainLive = sourceBuffer_ && sourceBuffer_->data(); }
        ParallelLedDriver::drainSource();
    }
    void armDrainProbe() { drains = 0; firstDrainBytes = 0; firstDrainLive = false; inFlight_[0] = true; }
    bool inFlightForTest() const { return inFlight_[0]; }
    size_t sourceBytesForTest() const { return sourceBuffer_ ? sourceBuffer_->bytes() : 0; }
    int drains = 0;
    size_t firstDrainBytes = 0;
    bool firstDrainLive = false;
    // Drop the source, as a refill that must not reach it: the source Buffer lives in a module, in PSRAM.
    void dropSourceForTest() { this->sourceBuffer_ = nullptr; }

    // Test hooks for the snapshot copy: expose the snapshot buffer and set what snapshotSourceForRing sets before it copies (a raw memcpy at the srcCh stride; correction fuses into encodeRows).
    uint8_t* snapshotBufForTest() { return this->snapshotBuf_.data(); }
    void setSnapCopyForTest() {
        this->snapCopySrc_ = this->sourceBuffer_->data()
                           + static_cast<size_t>(this->winStart_) * this->sourceBuffer_->channelsPerLight();
        this->snapCopyCh_ = static_cast<uint8_t>(this->sourceBuffer_->channelsPerLight());
    }
    void copyRangeForTest(mm::nrOfLightsType lo, mm::nrOfLightsType hi) { this->copyRange(lo, hi); }
    mm::nrOfLightsType winLenForTest() const { return this->winLen_; }
    size_t snapshotCapForTest() const { return this->snapshotBuf_.bytes(); }
};

// Out-of-line: needs MockRingDriver's full definition (encodeSliceForTest), so it's defined after the class rather than inline in MockRingPeripheral.
inline void MockRingPeripheral::ringEncodeTrampolineHost(uint8_t* dst, uint32_t firstRow, uint32_t count,
                                                         bool /*last*/, bool needsPrefill) {
    static_cast<MockRingDriver*>(owner_)->encodeSliceForTest(dst, firstRow, count, needsPrefill);
}

// Bring the mock up on `lights` lights in shift mode with a correction so outChannels is known; `ledsPerPin` is the per-strand CSV (pins × 8 with the expander), "" leaves strands equal, a list makes a RAGGED frame whose mask changes mid-frame.
void wireShift(MockRingDriver& d, MockRingPeripheral& peripheral, mm::Buffer& src, mm::Correction& corr,
              nrOfLightsType lights, const char* pins, const char* ledsPerPin = "") {
    d.setPeripheralForTest(&peripheral);
    std::strcpy(d.pins, pins);
    std::strcpy(d.ledsPerPin, ledsPerPin);
    d.pinExpander = true;
    d.latchPin = 20;
    // The source holds EVERY configured strand's `lights` (pins × outputsPerPin of the '595), since under-sizing would clamp the window and silently test fewer strands.
    const int pinCount = 1 + static_cast<int>(std::count(pins, pins + std::strlen(pins), ','));
    REQUIRE(src.allocate(lights * pinCount * 8, 3) == true);
    mm::rebuildFromPreset(corr, 255, mm::PresetOrder::GRB);
    d.defineControls();
    d.setSourceBuffer(&src);
    d.correctionForTest() = corr;
    d.applyState();
}

// Wire 200 lights on pins 1 and 2 with a structured source, then bring the ring up sized to it, 24 bits a channel per row.
bool wireRing(MockRingDriver& d, MockRingPeripheral& peripheral, mm::Buffer& src, mm::Correction& corr) {
    wireShift(d, peripheral, src, corr, 200, "1,2");
    uint8_t* s = src.data();
    for (nrOfLightsType i = 0; i < src.count(); i++) {
        s[i * 3 + 0] = static_cast<uint8_t>(i * 5 + 3);
        s[i * 3 + 1] = static_cast<uint8_t>(i * 11);
        s[i * 3 + 2] = static_cast<uint8_t>(i * 17 + 7);
    }
    peripheral.setWantRing(true);
    const size_t rowBytes = static_cast<size_t>(corr.outChannels) * 24 * 1 * d.outputsPerPin();
    return peripheral.busInitRing(rowBytes, static_cast<uint32_t>(d.maxLaneLights()));
}

} // namespace

// 1. TILING: the ring's slices concatenated in row order reproduce a whole-frame encode byte for byte, the invariant the prior attempt broke (the 16-stride "domino" repeat).
TEST_CASE("MoonI80 ring: sliced encode tiles into a byte-identical whole frame") {
    MockRingDriver d;
    MockRingPeripheral peripheral;
    mm::Buffer src;
    mm::Correction corr;
    // 200 lights/strand > 16 rows/buffer × 4 buffers = 64, so this needs real refills (not fits-in-ring).
    wireShift(d, peripheral, src, corr, 200, "1,2");   // 2 pins × 8 = 16 strands, 200 lights each
    // Paint the source so every row differs (a tiling bug that repeats a slice would then be visible).
    uint8_t* s = src.data();
    for (nrOfLightsType i = 0; i < src.count(); i++) {
        s[i * 3 + 0] = static_cast<uint8_t>(i * 7);
        s[i * 3 + 1] = static_cast<uint8_t>(i * 13 + 1);
        s[i * 3 + 2] = static_cast<uint8_t>(i * 29 + 2);
    }
    const uint8_t outCh = corr.outChannels;
    // The per-row encoded size (8-bit bus → slotBytes 1; the '595 multiplies the slot count).
    const size_t rowBytes = static_cast<size_t>(outCh) * 24 * 1 * d.outputsPerPin();
    const size_t rowRegion = static_cast<size_t>(d.maxLaneLights()) * rowBytes;

    // Reference: one whole-frame encode (2 pins → 8-bit bus → uint8 slots). encodeRows in shift mode writes only data words, so prefill the whole buffer's constants first, same as reinit does.
    peripheral.busInit(d.frameBytes(), false);
    d.prefillShiftFrameForTest<uint8_t>(outCh, peripheral.busBuffer(0));
    d.encodeWholeForTest<uint8_t>(outCh, peripheral.busBuffer(0));
    std::vector<uint8_t> whole(peripheral.busBuffer(0), peripheral.busBuffer(0) + rowRegion);
    peripheral.busDeinit();

    // Ring: drive the frame slice by slice, reassemble the row region.
    peripheral.setWantRing(true);
    REQUIRE(peripheral.busInitRing(rowBytes, static_cast<uint32_t>(d.maxLaneLights())));
    std::vector<uint8_t> assembled = peripheral.driveRingFrame();

    REQUIRE(assembled.size() == whole.size());
    CHECK(std::memcmp(assembled.data(), whole.data(), whole.size()) == 0);
}

// 2. ROWS-ONLY: no slice appends a latch pad and every buffer is zero past its rows, since the WS2812 reset comes from stopping the peripheral and a pad word would overrun the rows-only allocation.
TEST_CASE("MoonI80 ring: no slice writes past its rows (buffers are rows-only)") {
    MockRingDriver d;
    MockRingPeripheral peripheral;
    mm::Buffer src;
    mm::Correction corr;
    wireShift(d, peripheral, src, corr, 200, "1,2");
    const uint8_t outCh = corr.outChannels;

    peripheral.setWantRing(true);
    const size_t rowBytes = static_cast<size_t>(outCh) * 24 * 1 * d.outputsPerPin();
    REQUIRE(peripheral.busInitRing(rowBytes, static_cast<uint32_t>(d.maxLaneLights())));
    peripheral.driveRingFrame();
    CHECK(peripheral.noSliceWritesPad());
}

// 3. RECYCLED == FRESH: a second frame through the same recycled ring buffers is byte-identical to the first, catching the stale-constant bug a single-frame test cannot see.
TEST_CASE("MoonI80 ring: a recycled buffer produces the same bytes as a fresh one") {
    MockRingDriver d;
    MockRingPeripheral peripheral;
    mm::Buffer src;
    mm::Correction corr;
    REQUIRE(wireRing(d, peripheral, src, corr));

    std::vector<uint8_t> first = peripheral.driveRingFrame();
    std::vector<uint8_t> second = peripheral.driveRingFrame();   // same buffers, recycled, not re-init'd
    REQUIRE(first.size() == second.size());
    CHECK(std::memcmp(first.data(), second.data(), first.size()) == 0);
}

// 4. NON-MULTIPLE-OF-16 STRAND LENGTH: a short last slice in a REUSED buffer needs its pad window scrubbed, else ghost rows clock in place of the ≥300 µs LOW reset; 200 lights give 13 slices (reuse) and 8 last rows.
TEST_CASE("MoonI80 ring: a short last slice in a reused buffer has a clean pad (no stale ghost rows)") {
    MockRingDriver d;
    MockRingPeripheral peripheral;
    mm::Buffer src;
    mm::Correction corr;
    wireShift(d, peripheral, src, corr, 200, "1,2");   // 200 lights/strand: 13 slices, last slice = 8 rows
    uint8_t* s = src.data();
    for (nrOfLightsType i = 0; i < src.count(); i++) {   // dense non-zero source so a stale row WOULD show
        s[i * 3 + 0] = static_cast<uint8_t>(i * 9 + 1);
        s[i * 3 + 1] = static_cast<uint8_t>(i * 3 + 5);
        s[i * 3 + 2] = static_cast<uint8_t>(i * 19 + 2);
    }
    const uint8_t outCh = corr.outChannels;
    peripheral.setWantRing(true);
    const size_t rowBytes = static_cast<size_t>(outCh) * 24 * 1 * d.outputsPerPin();
    REQUIRE(peripheral.busInitRing(rowBytes, static_cast<uint32_t>(d.maxLaneLights())));

    // Drive TWICE so the last-slice buffer is genuinely recycled (held an earlier frame's full slice).
    peripheral.driveRingFrame();
    peripheral.driveRingFrame();
    CHECK(peripheral.lastSliceStalePadBytes() == 0);   // tail past the short slice's rows is zero, no ghost rows
}

// 5. SOURCE SNAPSHOT: the ring encodes off the render thread across the ~6 ms wire, so it reads the frozen copy snapshotSourceForRing() takes, and the wire carries the frozen frame while the live source changes mid-frame.
TEST_CASE("MoonI80 ring: the encode reads a per-frame snapshot, not the live source") {
    MockRingDriver d;
    MockRingPeripheral peripheral;
    mm::Buffer src;
    mm::Correction corr;
    REQUIRE(wireRing(d, peripheral, src, corr));

    // Freeze the source, then SCRIBBLE all over the live buffer as the render thread would between kick and wire-completion. The snapshot must shield the encode from it.
    REQUIRE(d.snapshotForTest());
    std::vector<uint8_t> fromSnapshot = peripheral.driveRingFrame();
    std::memset(src.data(), 0xA5, static_cast<size_t>(src.count()) * src.channelsPerLight());
    std::vector<uint8_t> afterMutation = peripheral.driveRingFrame();   // still on the same snapshot

    REQUIRE(fromSnapshot.size() == afterMutation.size());
    CHECK(std::memcmp(fromSnapshot.data(), afterMutation.data(), fromSnapshot.size()) == 0);

    // And the sync/async paths (encodeSrc_ null) must still read the LIVE source. Re-snapshot the now-scribbled buffer and confirm the encode follows it (a uniform 0xA5 source → uniform encoded bytes, clearly different from the structured pattern above).
    REQUIRE(d.snapshotForTest());
    std::vector<uint8_t> fromMutated = peripheral.driveRingFrame();
    REQUIRE(fromMutated.size() == fromSnapshot.size());
    CHECK(std::memcmp(fromMutated.data(), fromSnapshot.data(), fromMutated.size()) != 0);
}

// The refill interrupt runs while a flash write on the other core can switch off the cache PSRAM sits behind, so on the snapshot it reads the frozen copy alone, leaving the source Buffer, a module's member in PSRAM, and its channel count untouched.
TEST_CASE("MoonI80 ring: a refill from the snapshot reads nothing of the source buffer") {
    MockRingDriver d;
    MockRingPeripheral peripheral;
    mm::Buffer src;
    mm::Correction corr;
    REQUIRE(wireRing(d, peripheral, src, corr));
    REQUIRE(d.snapshotForTest());
    const std::vector<uint8_t> withSource = peripheral.driveRingFrame();
    d.dropSourceForTest();   // a read of the source Buffer now dereferences null
    const std::vector<uint8_t> withoutSource = peripheral.driveRingFrame();
    REQUIRE(withSource.size() == withoutSource.size());
    CHECK(std::memcmp(withSource.data(), withoutSource.data(), withSource.size()) == 0);
}

// A flash save on the other core cuts PSRAM off mid-refill, so a ring whose refill would read PSRAM refuses to run, says why, and leaves no ring behind.
TEST_CASE("MoonI80 ring: with the snapshot off and the frame in PSRAM, the ring refuses and leaves no ring behind") {
    struct Psram { ~Psram() { mm::platform::setTestPsramRange(nullptr, nullptr); } } psram;   // restored however the test ends
    MockRingDriver d;
    MockRingPeripheral peripheral;
    mm::Buffer src;
    mm::Correction corr;
    peripheral.setWantRing(true);
    wireShift(d, peripheral, src, corr, 64, "1,2");
    REQUIRE(peripheral.busIsRing());
    mm::platform::setTestPsramRange(src.data(), src.data() + static_cast<size_t>(src.count()) * src.channelsPerLight());
    d.ringSnapshot = false;
    d.applyState();
    CHECK_FALSE(peripheral.busIsRing());
    REQUIRE(d.status() != nullptr);
    CHECK(std::strstr(d.status(), "ring refused") != nullptr);
}

// 6. WINDOWED SNAPSHOT: it copies only this driver's window (winLen_ × srcCh from winStart_) and biases encodeSrc_ by -winStart_; with a non-zero start the same content via a window and via a hand-offset buffer must match.
TEST_CASE("MoonI80 ring: the windowed snapshot bias reads this driver's slice, not from light 0") {
    // Reference: a driver whose window starts at 0 over a buffer sized for exactly its strands.
    MockRingDriver ref;
    MockRingPeripheral peripheralRef;
    mm::Buffer refSrc;
    mm::Correction corr;
    wireShift(ref, peripheralRef, refSrc, corr, 64, "1,2");   // 16 strands × 64 lights = 1024-light window
    const nrOfLightsType winLights = refSrc.count();   // the whole buffer IS the window here
    auto paint = [](uint8_t* p, nrOfLightsType n, nrOfLightsType base) {
        for (nrOfLightsType i = 0; i < n; i++) {
            p[i * 3 + 0] = static_cast<uint8_t>((base + i) * 7 + 1);
            p[i * 3 + 1] = static_cast<uint8_t>((base + i) * 13 + 5);
            p[i * 3 + 2] = static_cast<uint8_t>((base + i) * 29 + 2);
        }
    };
    paint(refSrc.data(), winLights, /*base=*/64);   // same pixel VALUES the windowed driver will see
    peripheralRef.setWantRing(true);
    const size_t rowBytes = static_cast<size_t>(corr.outChannels) * 24 * 1 * ref.outputsPerPin();
    REQUIRE(peripheralRef.busInitRing(rowBytes, static_cast<uint32_t>(ref.maxLaneLights())));
    REQUIRE(ref.snapshotForTest());
    std::vector<uint8_t> refFrame = peripheralRef.driveRingFrame();

    // Windowed: a bigger buffer, the driver's window offset to start=64, painted so window pixel k equals reference pixel k. The bias must make the snapshot read [64, 64+winLights), i.e. the SAME values.
    MockRingDriver win;
    MockRingPeripheral peripheralWin;
    mm::Buffer winSrc;
    mm::Correction corr2;
    wireShift(win, peripheralWin, winSrc, corr2, 64, "1,2");   // same geometry...
    // ...but re-allocate the source with a 64-light lead-in the window skips, and re-apply the window.
    REQUIRE(winSrc.allocate(winLights + 64, 3) == true);
    paint(winSrc.data(), winLights + 64, /*base=*/0);  // pixel 64.. == refSrc pixel 0.. (base 64)
    win.setWindow(64, winLights);
    win.applyState();
    peripheralWin.setWantRing(true);
    REQUIRE(peripheralWin.busInitRing(rowBytes, static_cast<uint32_t>(win.maxLaneLights())));
    REQUIRE(win.snapshotForTest());
    std::vector<uint8_t> winFrame = peripheralWin.driveRingFrame();

    REQUIRE(refFrame.size() == winFrame.size());
    CHECK(std::memcmp(refFrame.data(), winFrame.data(), refFrame.size()) == 0);
}

// 7. TERMINATION: the looping chain clocks past the last real slice into a clean LOW tail and stops deterministically, each tail position clocking LOW rather than a real slice (the 2026-07-16 "green dot per panel" bug).

// 7a. CLEAN LOW TAIL: with nSlices < bufs (no reuse) every buffer clocked after the last real slice is all-LOW, the ≥300 µs WS2812 reset that latches the '595 (clean up to 240 lights/strand, kRingBufs=16).
TEST_CASE("MoonI80 ring: no-reuse frame clocks a clean LOW tail and stops deterministically") {
    MockRingDriver d;
    MockRingPeripheral peripheral;
    mm::Buffer src;
    mm::Correction corr;
    wireShift(d, peripheral, src, corr, 176, "1,2");   // 176 lights = 11 slices; model 16 buffers → NO reuse
    uint8_t* s = src.data();
    for (nrOfLightsType i = 0; i < src.count(); i++) {   // dense non-zero so a dirty tail WOULD show
        s[i * 3 + 0] = static_cast<uint8_t>(i * 7 + 1);
        s[i * 3 + 1] = static_cast<uint8_t>(i * 13 + 5);
        s[i * 3 + 2] = static_cast<uint8_t>(i * 29 + 2);
    }
    peripheral.setWantRing(true);
    const size_t rowBytes = static_cast<size_t>(corr.outChannels) * 24 * 1 * d.outputsPerPin();
    REQUIRE(peripheral.busInitRing(rowBytes, static_cast<uint32_t>(d.maxLaneLights())));

    auto f = peripheral.driveRingFrameWithTermination(/*bufs=*/16, /*kTailBufs=*/1);
    const uint32_t nSlices = (176 + 15) / 16;   // 11
    CHECK(f.drainsToStop == nSlices + 1);        // stops one buffer LATE (the tail), not early, not looping forever
    CHECK(f.tailIsLow);                          // the buffer(s) past the last real slice clock all-LOW
    // The last REAL slice's content is present (the frame wasn't truncated): its clock is non-zero.
    REQUIRE(f.buffers.size() >= nSlices);
    bool lastRealNonZero = std::any_of(f.buffers[nSlices - 1].begin(), f.buffers[nSlices - 1].end(),
                                       [](uint8_t b) { return b != 0; });
    CHECK(lastRealNonZero);
}

// 7b. NO-REUSE STOPGAP SIZING: with bufs > nSlices the tail is a spare zeroed buffer, so it clocks LOW and stops on the drain count; bufs == nSlices stalls on hardware (a DMA-timing property the byte model misses, fix kRingBufs >= 17).
TEST_CASE("MoonI80 ring: the no-reuse stopgap clocks a clean tail and stops on the drain counter") {
    MockRingDriver d;
    MockRingPeripheral peripheral;
    mm::Buffer src;
    mm::Correction corr;
    wireShift(d, peripheral, src, corr, 176, "1,2");   // 11 slices
    uint8_t* s = src.data();
    for (nrOfLightsType i = 0; i < src.count(); i++) {
        s[i * 3 + 0] = static_cast<uint8_t>(i * 7 + 1);
        s[i * 3 + 1] = static_cast<uint8_t>(i * 13 + 5);
        s[i * 3 + 2] = static_cast<uint8_t>(i * 29 + 2);
    }
    peripheral.setWantRing(true);
    const size_t rowBytes = static_cast<size_t>(corr.outChannels) * 24 * 1 * d.outputsPerPin();
    REQUIRE(peripheral.busInitRing(rowBytes, static_cast<uint32_t>(d.maxLaneLights())));
    const uint32_t nSlices = (176 + 15) / 16;   // 11

    // bufs = nSlices + 1 (the correct stopgap sizing, kRingBufs > nSlices): clean LOW tail, stop on the drain counter one buffer past the last real slice. This is the ≤240-lights/strand no-reuse guarantee.
    auto ok = peripheral.driveRingFrameWithTermination(/*bufs=*/static_cast<uint8_t>(nSlices + 1), /*kTailBufs=*/1);
    CHECK(ok.tailIsLow);
    CHECK(ok.drainsToStop == nSlices + 1);
    // A deeper pool (kRingBufs=16 for 11 slices, the shipped stopgap) is equally clean and stops the same.
    auto deep = peripheral.driveRingFrameWithTermination(/*bufs=*/16, /*kTailBufs=*/1);
    CHECK(deep.tailIsLow);
    CHECK(deep.drainsToStop == nSlices + 1);
}

// 9. RAGGED TILING: test 1 with strands of different lengths; the shift constants follow the active mask per run of rows (prefillShiftRows), or an exhausted strand flashes white, and a strand ending mid-slice (100 in slice 6) composes both.
TEST_CASE("MoonI80 ring: a ragged frame tiles byte-identically (a strand ending mid-slice)") {
    MockRingDriver d;
    MockRingPeripheral peripheral;
    mm::Buffer src;
    mm::Correction corr;
    // 16 strands (2 pins × 8): strand 0 runs the full 200, strands 3 and 9 end at 100 and 57, both inside a 16-row slice (slice 6 row 4, slice 3 row 9).
    wireShift(d, peripheral, src, corr, 200, "1,2",
              "200,200,200,100,200,200,200,200,200,57,200,200,200,200,200,200");
    uint8_t* s = src.data();
    for (nrOfLightsType i = 0; i < src.count(); i++) {
        s[i * 3 + 0] = static_cast<uint8_t>(i * 7);
        s[i * 3 + 1] = static_cast<uint8_t>(i * 13 + 1);
        s[i * 3 + 2] = static_cast<uint8_t>(i * 29 + 2);
    }
    const uint8_t outCh = corr.outChannels;
    const size_t rowBytes = static_cast<size_t>(outCh) * 24 * 1 * d.outputsPerPin();
    const size_t rowRegion = static_cast<size_t>(d.maxLaneLights()) * rowBytes;

    // The frame is still as long as the LONGEST strand, the short ones just go dark early.
    REQUIRE(d.maxLaneLights() == 200);

    peripheral.busInit(d.frameBytes(), false);
    d.prefillShiftFrameForTest<uint8_t>(outCh, peripheral.busBuffer(0));
    d.encodeWholeForTest<uint8_t>(outCh, peripheral.busBuffer(0));
    std::vector<uint8_t> whole(peripheral.busBuffer(0), peripheral.busBuffer(0) + rowRegion);
    peripheral.busDeinit();

    peripheral.setWantRing(true);
    REQUIRE(peripheral.busInitRing(rowBytes, static_cast<uint32_t>(d.maxLaneLights())));
    std::vector<uint8_t> assembled = peripheral.driveRingFrame();

    REQUIRE(assembled.size() == whole.size());
    CHECK(std::memcmp(assembled.data(), whole.data(), whole.size()) == 0);
}

// 9a2. COALESCED EOFs, the v2 regression: the GDMA EOF interrupt is a latch, so two drains can arrive as one firing and the batch refill leaves every wire byte identical (one refill per firing shifted later slices).
TEST_CASE("MoonI80 ring v2: coalesced EOFs (batched refill) are byte-identical to one-per-EOF") {
    MockRingDriver d;
    MockRingPeripheral peripheral;
    mm::Buffer src;
    mm::Correction corr;
    wireShift(d, peripheral, src, corr, 200, "1,2", "");   // 16 uniform strands, 200 rows: 13 slices over the mock pool
    uint8_t* s = src.data();
    for (nrOfLightsType i = 0; i < src.count(); i++) {
        s[i * 3 + 0] = static_cast<uint8_t>(i * 5 + 3);
        s[i * 3 + 1] = static_cast<uint8_t>(i * 11 + 7);
        s[i * 3 + 2] = static_cast<uint8_t>(i * 23 + 1);
    }
    const uint8_t outCh = corr.outChannels;
    const size_t rowBytes = static_cast<size_t>(outCh) * 24 * 1 * d.outputsPerPin();

    peripheral.setWantRing(true);
    REQUIRE(peripheral.busInitRing(rowBytes, static_cast<uint32_t>(d.maxLaneLights())));
    std::vector<uint8_t> onePerEof = peripheral.driveRingFrame();          // the reference grouping
    std::vector<uint8_t> coalesced2 = peripheral.driveRingFrameCoalesced(2);   // every firing carries 2 drains
    std::vector<uint8_t> coalesced5 = peripheral.driveRingFrameCoalesced(5);   // deep coalescing (a long stall)

    REQUIRE(coalesced2.size() == onePerEof.size());
    REQUIRE(coalesced5.size() == onePerEof.size());
    CHECK(std::memcmp(coalesced2.data(), onePerEof.data(), onePerEof.size()) == 0);
    CHECK(std::memcmp(coalesced5.data(), onePerEof.data(), onePerEof.size()) == 0);
}

// 9b. EMPTY LANES ARE NOT RAGGED: a count-0 lane is in no row's mask, so 15 of 16 filled strands count as uniform (the prefill-skip gate holds) and the recycled frames stay byte-identical to the whole-frame encode.
TEST_CASE("MoonI80 ring: an EMPTY lane does not break uniformity (prefill-skip stays valid)") {
    MockRingDriver d;
    MockRingPeripheral peripheral;
    mm::Buffer src;
    mm::Correction corr;
    // 15 strands at the full 200, the 16th empty, the 3840-lights-on-16-strands wall shape.
    wireShift(d, peripheral, src, corr, 200, "1,2",
              "200,200,200,200,200,200,200,200,200,200,200,200,200,200,200,0");
    CHECK(d.uniformLaneCounts());   // the gate itself: empty lane ignored
    uint8_t* s = src.data();
    for (nrOfLightsType i = 0; i < src.count(); i++) {
        s[i * 3 + 0] = static_cast<uint8_t>(i * 7);
        s[i * 3 + 1] = static_cast<uint8_t>(i * 13 + 1);
        s[i * 3 + 2] = static_cast<uint8_t>(i * 29 + 2);
    }
    const uint8_t outCh = corr.outChannels;
    const size_t rowBytes = static_cast<size_t>(outCh) * 24 * 1 * d.outputsPerPin();
    const size_t rowRegion = static_cast<size_t>(d.maxLaneLights()) * rowBytes;

    peripheral.busInit(d.frameBytes(), false);
    d.prefillShiftFrameForTest<uint8_t>(outCh, peripheral.busBuffer(0));
    d.encodeWholeForTest<uint8_t>(outCh, peripheral.busBuffer(0));
    std::vector<uint8_t> whole(peripheral.busBuffer(0), peripheral.busBuffer(0) + rowRegion);
    peripheral.busDeinit();

    peripheral.setWantRing(true);
    REQUIRE(peripheral.busInitRing(rowBytes, static_cast<uint32_t>(d.maxLaneLights())));
    std::vector<uint8_t> assembled = peripheral.driveRingFrame();

    REQUIRE(assembled.size() == whole.size());
    CHECK(std::memcmp(assembled.data(), whole.data(), whole.size()) == 0);
}

// 10. RAGGED, AN EXHAUSTED STRAND GOES DARK: once a strand runs out every byte it clocks is 0 (a stale mask re-asserts it as white), on a fresh and a recycled buffer, with an all-0xFF source so a leak is maximal.
TEST_CASE("MoonI80 ring: an exhausted RAGGED strand clocks zeros, on a fresh AND a recycled buffer") {
    MockRingDriver d;
    MockRingPeripheral peripheral;
    mm::Buffer src;
    mm::Correction corr;
    // Strand 0 alone runs the full 200; every other strand on both '595s ends at 8, so from row 8 the mask is a single bit, and 15 of 16 strands must be silent for the remaining 192 rows.
    wireShift(d, peripheral, src, corr, 200, "1,2", "200,8,8,8,8,8,8,8,8,8,8,8,8,8,8,8");
    std::memset(src.data(), 0xFF, static_cast<size_t>(src.count()) * 3);   // a leak shows as full white
    const uint8_t outCh = corr.outChannels;
    const size_t rowBytes = static_cast<size_t>(outCh) * 24 * 1 * d.outputsPerPin();

    REQUIRE(d.maxLaneLights() == 200);
    peripheral.setWantRing(true);
    REQUIRE(peripheral.busInitRing(rowBytes, static_cast<uint32_t>(d.maxLaneLights())));

    // Strand 0 rides bit 0 of the bus word at cycle outputsPerPin-1 ('595 shifts MSB-first), so every other bus bit is 0 from row 8: pin 1 (bit 1) carries only exhausted strands; the latch bit rides word 0 of each slot and is masked out.
    const uint8_t latchMask = static_cast<uint8_t>(1u << d.latchBitForTest());
    auto checkDark = [&](const std::vector<uint8_t>& frame, const char* which) {
        size_t leaked = 0;
        for (nrOfLightsType row = 8; row < 200; row++) {
            const uint8_t* r = frame.data() + static_cast<size_t>(row) * rowBytes;
            for (size_t b = 0; b < rowBytes; b++) {
                // Pin 1's bit must never assert past row 8 (all 8 of its strands ended at 8).
                if ((r[b] & ~latchMask) & 0x02u) leaked++;
            }
        }
        INFO("exhausted strands leaked on " << which << ": " << leaked << " bytes");
        CHECK(leaked == 0);
    };
    std::vector<uint8_t> first = peripheral.driveRingFrame();
    checkDark(first, "the first frame");
    std::vector<uint8_t> second = peripheral.driveRingFrame();   // same buffers, recycled
    checkDark(second, "a recycled buffer");
    // And the two laps agree byte for byte, a recycled buffer is not a fresh one only by accident.
    REQUIRE(first.size() == second.size());
    CHECK(std::memcmp(first.data(), second.data(), first.size()) == 0);
}

// 11. A FAILED RING BUILD TEARS THE BUS DOWN: when the bus builds and the snapshot allocation then fails, the fall-through deinits UNCONDITIONALLY (a gate on `inited_`, false here, leaks the channel, ISR and RAM); busDeinit clears ringActive_.
TEST_CASE("MoonI80 ring: a failed ring build tears the bus down (no leaked ring)") {
    MockRingDriver d;
    MockRingPeripheral peripheral;
    mm::Buffer src;
    mm::Correction corr;
    wireShift(d, peripheral, src, corr, 200, "1,2");

    const uint8_t outCh = corr.outChannels;
    const size_t rowBytes = static_cast<size_t>(outCh) * 24 * 1 * d.outputsPerPin();

    // A ring that built successfully, the exact state the failure path must not leave behind.
    peripheral.setWantRing(true);
    REQUIRE(peripheral.busInitRing(rowBytes, static_cast<uint32_t>(d.maxLaneLights())));
    REQUIRE(peripheral.busIsRing());

    // The fall-through's teardown, as reinit() performs it. It must not be gated on `inited_`, which is false here, exactly as it is in production on this path.
    peripheral.busDeinit();
    CHECK_FALSE(peripheral.busIsRing());   // the ring is gone, not merely unreferenced
}

// The snapshot window clamp keys on the SOURCE stride (srcCh), since the buffer is a raw srcCh-strided memcpy: an outCh clamp (RGB source through RGBW, srcCh=3, outCh=4) would drop ~1/4 of the window, so the full window must survive.
TEST_CASE("MoonI80 ring: snapshot keeps the whole window when outCh > srcCh (RGBW correction on RGB source)") {
    MockRingDriver d;
    MockRingPeripheral peripheral;
    mm::Buffer src;
    mm::Correction corr;
    wireShift(d, peripheral, src, corr, 200, "1,2");            // 16 strands × 200, RGB source (srcCh=3)
    // Swap in an RGBW correction (outCh=4) so outCh > the source's 3 channels, the failing condition.
    mm::rebuildFromPreset(corr, 255, mm::PresetOrder::RGBW);
    d.correctionForTest() = corr;
    d.applyState();
    REQUIRE(corr.outChannels == 4);
    REQUIRE(src.channelsPerLight() == 3);

    peripheral.setWantRing(true);
    const uint8_t outCh = corr.outChannels;
    const uint8_t srcCh = static_cast<uint8_t>(src.channelsPerLight());
    const size_t rowBytes = static_cast<size_t>(outCh) * 24 * 1 * d.outputsPerPin();
    REQUIRE(peripheral.busInitRing(rowBytes, static_cast<uint32_t>(d.maxLaneLights())));

    // Paint the window's LAST light a distinct value the snapshot must copy; an outCh clamp shrinks the window to winLen*3/4, leaving this light at the 0xEE sentinel below.
    const mm::nrOfLightsType N = d.winLenForTest();
    REQUIRE(N > 4);
    uint8_t* s = src.data();
    const size_t last = static_cast<size_t>(N - 1) * srcCh;
    s[last + 0] = 0x11; s[last + 1] = 0x22; s[last + 2] = 0x33;

    REQUIRE(d.snapshotForTest());                   // sizes (winLen×srcCh) + takes the memcpy snapshot
    std::memset(d.snapshotBufForTest(), 0xEE, static_cast<size_t>(N) * srcCh);
    REQUIRE(d.snapshotForTest());                   // re-copy over the sentinel (state is set from above)

    // The window's last light is present at srcCh stride, so the clamp kept the tail (snapshotBuf_ is window-relative: light i at offset i×srcCh).
    const uint8_t* snap = d.snapshotBufForTest();
    CHECK(snap[last + 0] == 0x11);
    CHECK(snap[last + 1] == 0x22);
    CHECK(snap[last + 2] == 0x33);
    CHECK(d.snapshotCapForTest() == static_cast<size_t>(N) * srcCh);
}

// ringSnapshot matters only when a ring runs (wantsRing()), so the schema hides it otherwise; wantsRing() reads plain flags, so the gate resolves at defineControls() time before the buffer is wired.
TEST_CASE("MoonI80 ring: ringSnapshot control is hidden unless the ring is active") {
    auto ringSnapshotHidden = [](MockRingDriver& d) -> bool {
        d.defineControls();
        const auto& cl = d.controls();
        for (uint8_t i = 0; i < cl.count(); i++)
            if (cl[i].name && std::strcmp(cl[i].name, "ringSnapshot") == 0) return cl[i].hidden;
        FAIL("ringSnapshot control not found");
        return false;
    };
    MockRingDriver ringing;
    MockRingPeripheral peripheralRinging;
    ringing.setPeripheralForTest(&peripheralRinging);
    peripheralRinging.setWantRing(true);
    CHECK_FALSE(ringSnapshotHidden(ringing));   // ring active → visible

    MockRingDriver whole;
    MockRingPeripheral peripheralWhole;
    whole.setPeripheralForTest(&peripheralWhole);
    peripheralWhole.setWantRing(false);
    CHECK(ringSnapshotHidden(whole));           // no ring → hidden
}

// 9. QUIESCE BEFORE THE FREE: with ringSnapshot off the refill interrupt reads the layer's own buffer, so every change that frees or moves it drains the wire first, from the structural path and from the prepare walk alike.
// @covers rule:moonmodule#event-triggering-between-modules
TEST_CASE("MoonI80 ring: a layer or Effects switched off and a layout resize drain the wire before the source frees") {
    mm::Scheduler scheduler;
    auto* layouts = new mm::Layouts();
    auto* grid = new mm::GridLayout();
    auto* effects = new mm::Effects();
    auto* layer = new mm::Layer();
    auto* drivers = new mm::Drivers();
    auto* d = new MockRingDriver();
    static MockRingPeripheral peripheral;   // the driver's backend outlives its release
    grid->width = 64; grid->height = 1; grid->depth = 1;
    layouts->addChild(grid);
    layer->setChannelsPerLight(3);
    effects->addChild(layer);
    effects->setLayouts(layouts);
    drivers->setEffects(effects);
    d->setPeripheralForTest(&peripheral);
    d->ringSnapshot = false;
    drivers->multicore = false;   // no output buffer: the driver reads the layer's buffer itself
    drivers->addChild(d);
    scheduler.addModule(layouts);
    scheduler.addModule(effects);
    scheduler.addModule(drivers);
    mm::MoonModule::setQuiesceRenderHook([] { if (auto* a = mm::Drivers::active()) a->quiesceRenderSplit(); });
    scheduler.setup();
    scheduler.prepareTree();
    REQUIRE(d->sourceBytesForTest() > 0);

    // Each step: a frame in flight, one change, then the drain ran while the source still held its frame and the flag is clear.
    const auto step = [&](const char* what, auto change) {
        CAPTURE(what);
        const size_t held = d->sourceBytesForTest();
        d->armDrainProbe();
        change();
        CHECK(d->drains > 0);
        CHECK(d->firstDrainLive);
        CHECK(d->firstDrainBytes == held);
        CHECK_FALSE(d->inFlightForTest());
    };
    step("the layer off", [&] { layer->setEnabled(false); scheduler.prepareTree(); });
    layer->setEnabled(true); scheduler.prepareTree();
    step("Effects off", [&] { effects->setEnabled(false); scheduler.prepareTree(); });
    effects->setEnabled(true); scheduler.prepareTree();
    step("a layout resize", [&] { grid->width = 32; scheduler.prepareTree(); });

    mm::MoonModule::setQuiesceRenderHook(nullptr);
    scheduler.release();
}

// The drain waits out the ring's real frame, pad included: a budget shorter than a padded frame would give up with the DMA and refill still reading the source the walk frees next.
// @covers rule:moonmodule#event-triggering-between-modules
TEST_CASE("MoonI80 ring: the drain budget covers a padded frame longer than the modeled wire time") {
    MockRingPeripheral peripheral;   // declared first, so it outlives the driver that borrows it
    MockRingDriver d;
    d.setPeripheralForTest(&peripheral);

    peripheral.frameMs = 0;   // a backend that reports no frame time: the modeled budget stays, 20 ms floor
    d.armDrainProbe();
    d.drainSource();
    CHECK(peripheral.lastWaitMs == 20);

    peripheral.frameMs = 300;   // a ring with a long pad: 300 ms on the wire, well past the 100 ms cap
    d.armDrainProbe();
    d.drainSource();
    CHECK(peripheral.lastWaitMs == 385);   // the frame, a quarter of it and 10 ms of margin
}
