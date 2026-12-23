/// The out-of-line half of ScratchBuffer: the resize that owns memory.

#include "core/util/ScratchBuffer.h"

#include "core/module/MoonModule.h"    // full definition: the dynamic-bytes readout
#include "platform/platform_heap.h"   // free, alloc, fitsWithReserve in the owner's tier

#include <cstring>              // memset, memcpy

namespace mm {

ScratchBufferBase::~ScratchBufferBase() {
    resizeBytes(0);   // frees raw_ + subtracts our bytes from owner_; ModuleResource's destructor unlinks it
}

namespace {
// Internal RAM where `ram` asks for it, else, or when internal RAM refuses, the heap's default.
void* allocPlaced(std::size_t bytes, ScratchRam ram) {
    const bool internal = ram == ScratchRam::Internal || (ram == ScratchRam::AboveFloor && platform::internalAboveFloor() >= bytes);
    void* p = internal ? platform::allocInternal(bytes) : nullptr;
    return p ? p : platform::alloc(bytes);
}
}  // namespace

bool ScratchBufferBase::resizeBytes(std::size_t bytes, ScratchRam ram) {
    if (bytes == bytes_) return raw_ != nullptr || bytes == 0;  // no-op fast path

    const HeapBytes old = heapOf(raw_, bytes_);
    if (raw_) { platform::free(raw_); raw_ = nullptr; }
    bytes_ = 0;

    // Checked after the free, so a buffer resized in place counts only what it grows by.
    if (bytes > 0 && platform::fitsWithReserve(bytes, owner_.memoryTier())) {
        raw_ = allocPlaced(bytes, ram);
        if (raw_) {
            std::memset(raw_, 0, bytes);
            bytes_ = bytes;
        }
        // alloc failed → raw_ stays null, bytes_ stays 0 (the caller's `if (!buf)` guard fires)
    }

    owner_.moveDynamicBytes(old, heapOf(raw_, bytes_));   // keep owner_'s memory readout current
    return bytes_ == bytes;
}

bool ScratchBufferBase::ensureBytes(std::size_t bytes, std::size_t minBytes) {
    if (bytes <= bytes_) return true;
    std::size_t grown = bytes_ ? bytes_ : minBytes;
    while (grown < bytes) grown *= 2;
    // The doubled size first, then the exact one, which is how a nearly full heap still takes one more row.
    return growTo(grown) || (grown != bytes && growTo(bytes));
}

bool ScratchBufferBase::growTo(std::size_t want) {
    if (!platform::fitsWithReserve(want, owner_.memoryTier())) return false;
    void* fresh = platform::alloc(want);
    if (!fresh) return false;
    if (raw_) std::memcpy(fresh, raw_, bytes_);
    std::memset(static_cast<uint8_t*>(fresh) + bytes_, 0, want - bytes_);
    owner_.moveDynamicBytes(heapOf(raw_, bytes_), heapOf(fresh, want));
    if (raw_) platform::free(raw_);
    raw_ = fresh;
    bytes_ = want;
    return true;
}

} // namespace mm
