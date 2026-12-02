#pragma once

#include "light/util/light_types.h"  // nrOfLightsType
#include "core/util/HeapBytes.h"  // heap(): the bytes with their memory type
#include "platform/platform_heap.h"   // free, alloc, maxAllocBlock

#include <cstring>
#include <limits>

namespace mm {

/// The table mapping each logical light to the physical lights it drives: one, none or many, with no table at all on the sequential identity fast path.
///
/// @technical
///
/// ## Four mapping kinds
///
/// Identity (a plain grid) needs no table; a shuffled map (serpentine), an unmapped light (a sparse layout) and a multimap (mirroring) each need one.
///
/// ## Compressed sparse row
///
/// One array indexes each logical light into a run, the other holds the flat destinations, and the container supplies the total, so every destination is in bounds.
///
/// ## Paged destinations
///
/// A large map on a board without PSRAM can outgrow the largest free block, so the destinations split into power-of-two pages; the output is identical either way.
class MappingLUT {
public:
    /// An empty table, in identity mode until one is built.
    MappingLUT() = default;
    /// Release whatever the table allocated.
    ~MappingLUT() { free(); }

    /// Never copied: the table owns its allocations and two owners would double-free them.
    MappingLUT(const MappingLUT&) = delete;
    MappingLUT& operator=(const MappingLUT&) = delete;

    /// How many destinations one page holds, sized to fit a fragmented heap. A power of two, so the page split is a shift and a mask: Xtensa has no hardware divide.
    static constexpr nrOfLightsType kPageEntries = 4096;
    /// The shift that turns a destination index into a page number.
    static constexpr nrOfLightsType kPageShift = 12;
    /// The mask that turns a destination index into a slot within its page.
    static constexpr nrOfLightsType kPageMask = kPageEntries - 1;
    /// How many pages the table can hold, capping it at 256K destinations.
    static constexpr int kMaxPages = 64;
    static_assert((kPageEntries & kPageMask) == 0, "kPageEntries must be a power of two");

    /// Fast path: logical == physical, no table needed. `hasLUT` returns false.
    void setIdentity(nrOfLightsType count) {
        free();
        identity_ = true;
        logicalCount_ = count;
    }

    /// Map no lights and hold no table, used when a masked frame cannot be mapped safely.
    void setEmpty() {
        free();
        identity_ = false;
    }

    /// Allocate a table filled in logical order by `setMapping`, in three tiers: a single block, then pages, then refusal; false only when memory genuinely cannot hold it.
    bool build(nrOfLightsType logicalCount, nrOfLightsType maxDestinations) {
        return beginBuild(logicalCount) && sizeDestinations(maxDestinations);
    }

    /// Start a table built in place as a compressed sparse row: `count` each destination, `startRuns`, `place` each again in order, `endBuild`, which readers wait for. False when memory refuses; the same size keeps the blocks.
    bool beginBuild(nrOfLightsType logicalCount) {
        freePages();
        identity_ = false;
        overwrites_ = true;
        logicalCount_ = logicalCount;
        destinationCount_ = 0;
        destinationCapacity_ = 0;
        // Guard byte-size multiplication on 32-bit size_t (e.g. ESP32-S3 with PSRAM).
        if (static_cast<size_t>(logicalCount) >= std::numeric_limits<size_t>::max() / sizeof(nrOfLightsType)) {
            free();
            return false;
        }
        // Only the destinations array can hit the fragmentation cliff; offsets is small.
        const size_t offsetBytes = (static_cast<size_t>(logicalCount) + 1) * sizeof(nrOfLightsType);
        if (!(offsets_ && offsetsBytes_ == offsetBytes)) {
            platform::free(offsets_);
            offsets_ = static_cast<nrOfLightsType*>(platform::alloc(offsetBytes));
            if (!offsets_) { free(); return false; }
            offsetsBytes_ = offsetBytes;
        }
        std::memset(offsets_, 0, offsetBytes);
        return true;
    }

    /// Count one destination of logical light `li`, in an in-place build's first pass.
    void count(nrOfLightsType li) {
        if (li < logicalCount_) offsets_[li]++;
    }

    /// Turn the counts into each light's run start, the cursors `place` advances, and size the destinations at their total; false when memory refuses, leaving the identity fast path.
    bool startRuns() {
        nrOfLightsType running = 0;
        for (nrOfLightsType i = 0; i < logicalCount_; i++) {
            const nrOfLightsType c = offsets_[i];
            offsets_[i] = running;
            running += c;
        }
        offsets_[logicalCount_] = running;
        return sizeDestinations(running);
    }

    /// Place `dest` as the next destination of logical light `li`, in an in-place build's second pass; bounded, so a second pass that disagrees with the first costs a destination, not memory.
    void place(nrOfLightsType li, nrOfLightsType dest) {
        if (li >= logicalCount_ || offsets_[li] >= destinationCapacity_) return;
        writeDestination(offsets_[li]++, dest);
    }

    /// Close an in-place build: each cursor, now at its run's end, which is the next run's start, moves up one light.
    void endBuild() {
        for (nrOfLightsType i = logicalCount_; i > 0; i--) offsets_[i] = offsets_[i - 1];
        offsets_[0] = 0;
        destinationCount_ = offsets_[logicalCount_];
    }

    /// Fill one logical entry's destinations (call sequentially, idx 0..logicalCount-1)
    void setMapping(nrOfLightsType logicalIdx, const nrOfLightsType* physicals, nrOfLightsType count) {
        if (!offsets_ || logicalIdx >= logicalCount_) return;
        offsets_[logicalIdx] = destinationCount_;
        for (nrOfLightsType i = 0; i < count && destinationCount_ < destinationCapacity_; i++) {
            writeDestination(destinationCount_, physicals[i]);
            destinationCount_++;
        }
    }

    /// Call after all setMapping calls to close the last offset
    void finalize() {
        if (offsets_) {
            offsets_[logicalCount_] = destinationCount_;
        }
    }

    /// Release the table and return to the identity fast path.
    void free() {
        if (offsets_) { platform::free(offsets_); offsets_ = nullptr; }
        if (destinations_) { platform::free(destinations_); destinations_ = nullptr; }
        offsetsBytes_ = 0;
        destinationsBytes_ = 0;
        freePages();
        logicalCount_ = 0;
        destinationCount_ = 0;
        destinationCapacity_ = 0;
        identity_ = true;
        overwrites_ = true;
    }

    /// Whether output uses a mapping instead of the identity fast path. @xref{four-mapping-kinds}
    bool hasLUT() const { return !identity_; }
    /// Whether the destinations are split into pages.
    bool isPaged() const { return paged_; }
    /// How many logical lights the table covers.
    nrOfLightsType logicalCount() const { return logicalCount_; }
    /// How many physical destinations the table holds in total.
    nrOfLightsType destinationCount() const { return destinationCount_; }

    /// Whether each physical destination is written by at most one logical light, which lets blendMap plain-copy, around four times faster than the additive path.
    bool overwrites() const { return overwrites_; }
    /// Declare whether destinations are distinct, which chooses the copy or additive blend.
    void setOverwrites(bool v) { overwrites_ = v; }

    /// The bytes the table uses, which is zero in identity mode.
    size_t memoryUsed() const {
        if (!offsets_) return 0;
        return static_cast<size_t>(logicalCount_ + 1) * sizeof(nrOfLightsType)
             + static_cast<size_t>(destinationCount_) * sizeof(nrOfLightsType);
    }

    /// The same bytes with the memory type they live in; the pages come from one allocator, so the first one's address tells theirs.
    HeapBytes heap() const {
        if (!offsets_) return {};
        const size_t offsets = static_cast<size_t>(logicalCount_ + 1) * sizeof(nrOfLightsType);
        return heapOf(offsets_, offsets) + heapOf(paged_ ? pages_[0] : destinations_, memoryUsed() - offsets);
    }

    /// The bytes a prospective build would take, which paging does not change.
    static size_t estimateBytes(nrOfLightsType logicalCount, nrOfLightsType maxDest) {
        return static_cast<size_t>(logicalCount + 1) * sizeof(nrOfLightsType)
             + static_cast<size_t>(maxDest) * sizeof(nrOfLightsType);
    }

    /// The first physical destination of a logical light, or `missing` for an unmapped cell.
    nrOfLightsType firstDestination(nrOfLightsType logicalIdx, nrOfLightsType missing) const {
        if (logicalIdx >= logicalCount_) return missing;
        if (identity_) return logicalIdx;
        if (!offsets_) return missing;
        const nrOfLightsType slot = offsets_[logicalIdx];
        if (slot >= offsets_[logicalIdx + 1]) return missing;
        return paged_ ? pages_[slot >> kPageShift][slot & kPageMask] : destinations_[slot];
    }

    /// Walk the physical destinations of one logical light, on the hot path. @xref{compressed-sparse-row}
    template<typename F>
    void forEachDestination(nrOfLightsType logicalIdx, F&& callback) const {
        if (identity_) {
            callback(logicalIdx);
            return;
        }
        if (!offsets_ || logicalIdx >= logicalCount_) return;
        nrOfLightsType start = offsets_[logicalIdx];
        nrOfLightsType end = offsets_[logicalIdx + 1];
        if (!paged_) {
            // The common case, where the branch predicts not-taken and this stays flat.
            for (nrOfLightsType i = start; i < end; i++) {
                callback(destinations_[i]);
            }
            return;
        }
        // One run can straddle a page boundary, so recompute the page when the slot wraps.
        for (nrOfLightsType i = start; i < end; i++) {
            const nrOfLightsType* page = pages_[i >> kPageShift];
            callback(page[i & kPageMask]);
        }
    }

    /// One light's channels, the common three unrolled since it runs per light on a gather.
    static void copyLight(uint8_t* d, const uint8_t* s, size_t cpl) MM_NONBLOCKING {
        if (cpl == 3) { d[0] = s[0]; d[1] = s[1]; d[2] = s[2]; }
        else std::memcpy(d, s, cpl);
    }

private:

    /// Size the destinations at `total`, false when memory refuses, which returns the table to identity.
    bool sizeDestinations(nrOfLightsType total) {
        if (static_cast<size_t>(total) > std::numeric_limits<size_t>::max() / sizeof(nrOfLightsType)) {
            free();
            return false;
        }
        destinationCapacity_ = total;
        destinationCount_ = 0;
        if (allocateDestinations(static_cast<size_t>(total) * sizeof(nrOfLightsType), total)) return true;
        free();
        return false;
    }

    /// Release the pages, in reverse order, giving the allocator its best chance to coalesce the blocks.
    void freePages() {
        for (int i = pageCount_ - 1; i >= 0; i--) {
            platform::free(pages_[i]);
            pages_[i] = nullptr;
        }
        pageCount_ = 0;
        paged_ = false;
    }

    /// Tier the destinations allocation, false only on tier 3. @xref{paged-destinations}
    bool allocateDestinations(size_t destBytes, nrOfLightsType maxDestinations) {
        if (destBytes == 0) {   // nothing to map, so no block is held for it
            platform::free(destinations_);
            destinations_ = nullptr;
            destinationsBytes_ = 0;
            paged_ = false;
            return true;
        }
        if (destinations_ && destinationsBytes_ == destBytes) { paged_ = false; return true; }   // the same size keeps the block
        platform::free(destinations_);
        destinations_ = nullptr;
        destinationsBytes_ = 0;

        // A zero maxAllocBlock means unlimited, so the host exercises the flat path too.
        size_t maxBlock = platform::maxAllocBlock();
        if (maxBlock == 0 || maxBlock >= destBytes) {
            destinations_ = static_cast<nrOfLightsType*>(platform::alloc(destBytes));
            if (destinations_) { destinationsBytes_ = destBytes; paged_ = false; return true; }
            // Fall through to paging if the single alloc lost a race.
        }

        // Refuse rather than cram the heap: starving the stacks fails somewhere else instead.
        size_t freeHeap = platform::freeHeap();
        if (freeHeap != 0) {  // 0 == host (unlimited) → always page-able
            size_t budget = freeHeap > platform::HEAP_RESERVE
                                ? freeHeap - platform::HEAP_RESERVE : 0;
            if (budget < destBytes) return false;
        }

        // Tier 2: page it.
        int needed = static_cast<int>((maxDestinations + kPageEntries - 1) / kPageEntries);
        if (needed > kMaxPages) return false;
        for (int p = 0; p < needed; p++) {
            pages_[p] = static_cast<nrOfLightsType*>(
                platform::alloc(static_cast<size_t>(kPageEntries) * sizeof(nrOfLightsType)));
            if (!pages_[p]) {
                // Partial failure: unwind the pages we got (reverse order).
                for (int q = p - 1; q >= 0; q--) { platform::free(pages_[q]); pages_[q] = nullptr; }
                pageCount_ = 0;
                return false;
            }
        }
        pageCount_ = needed;
        paged_ = true;
        return true;
    }

    void writeDestination(nrOfLightsType slot, nrOfLightsType value) {
        if (paged_) pages_[slot >> kPageShift][slot & kPageMask] = value;
        else        destinations_[slot] = value;
    }

    bool identity_ = true;
    bool paged_ = false;
    nrOfLightsType logicalCount_ = 0;
    nrOfLightsType* offsets_ = nullptr;
    nrOfLightsType* destinations_ = nullptr;   // tier-1 single block (null when paged)
    size_t offsetsBytes_ = 0;                   // what offsets_ holds, which a rebuild at the same size keeps
    size_t destinationsBytes_ = 0;              // and destinations_
    nrOfLightsType* pages_[kMaxPages] = {};     // tier-2 pages (empty when single)
    int pageCount_ = 0;
    nrOfLightsType destinationCount_ = 0;
    nrOfLightsType destinationCapacity_ = 0;
    bool overwrites_ = true;   // single-write destinations → blendMap may copy
};

} // namespace mm
