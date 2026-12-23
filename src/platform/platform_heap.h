#pragma once
/// The platform's heap: allocation, PSRAM against internal RAM, executable memory and the free and total figures per type.
///
/// One concern of the platform interface ([platform.h](platform.h) gathers them all), so a file includes the concerns it uses and an edit to one rebuilds its users alone.
///
/// @technical
///
/// ## Internal RAM for what an interrupt reads
///
/// A PSRAM-resident encode source measured about 595 microseconds per slice refill against a 151 microsecond drain budget. So a buffer an interrupt reads per byte comes from `allocInternal` rather than the PSRAM-first `alloc`.
///
/// ## The floor follows the network stack
///
/// Where the network stack queues into PSRAM, internal RAM holds WiFi's own receive buffers, the stacks and what interrupts read, so the floor is the 40 KB those buffers need. Where the network shares internal RAM, each unacknowledged segment lands there too, and the floor is 100 KB.
///
/// A PSRAM firmware on a board whose PSRAM did not come up gets the higher floor, since lwIP falls back to internal RAM there.
///
/// ## Memory tiers
///
/// A buffer allocates in its owner's tier, `MoonModule::memoryTier`, which follows the module's role: a driver the lights, a layer all its lights, an effect, a modifier the mapping, a service the optional tier.
///
/// A layer reduced for memory allocates in the lights tier, so a board short of memory still lights its lights; the preview sizes itself to the block every tier above the lights keeps, with a floor of 256 points past it.
///
/// Every tier above the lights also keeps MIN_FREE_BLOCK as its largest free block, since the network needs that block whoever splits it. Which block a piece comes out of the heap decides, so `allocInTier` allocates, then checks, and gives back a piece that cut it. The lights take from it, so a board that lights its lights only that way still does.
///
/// The low-memory signal fires where the network's own room is gone, and asks every module to give back what is optional. Above that, the optional tier refuses new optional memory under its reserve and keeps what already runs.
///

#include "platform/platform_base.h"   // target flags, MM_NONBLOCKING and the compiler macros
#include <cstdint>  // SIZE_MAX: fitsWithReserve's whole-allocation block
#include <new>      // std::nothrow_t, for InternalRamObject's allocation

namespace mm::platform {

#ifndef ESP_PLATFORM   // host-test seams, which no ESP32 code calls
/// Report this much free heap, as a board short of memory would; 0 restores the host's unreported figure.
void setTestFreeHeap(size_t bytes);
/// Report this much free internal RAM, as a PSRAM-less board under load would; 0 restores the host's unreported figure.
void setTestFreeInternalHeap(size_t bytes);
/// Report this much free in the pool lwIP queues TCP segments into, as a board whose segments sit in PSRAM would; 0 restores the host's unreported figure.
void setTestFreeSendHeap(size_t bytes);
/// Report addresses in [begin, end) as PSRAM, as a board with PSRAM places a buffer; null restores the host's none.
void setTestPsramRange(const void* begin, const void* end);
#endif

/// Allocate, preferring PSRAM where the target has it.
void* alloc(size_t bytes);
/// Release what `alloc` returned.
void free(void* ptr);

/// Allocate internal RAM only, for buffers a hot ISR reads per byte; free with `free`: @xref{internal-ram-for-what-an-interrupt-reads}.
void* allocInternal(size_t bytes);

/// A type a cache-safe interrupt reads inherits this, so `new` places it in internal RAM. PSRAM sits behind the flash cache, which a flash write on the other core can switch off mid-interrupt.
struct InternalRamObject {
    /// Internal RAM, or null when there is none to give.
    static void* operator new(size_t bytes) noexcept { return allocInternal(bytes); }
    /// The same, for `new (std::nothrow)`.
    static void* operator new(size_t bytes, const std::nothrow_t&) noexcept { return allocInternal(bytes); }
    /// Return the allocation above.
    static void operator delete(void* ptr) noexcept { free(ptr); }
};

/// Record what the system holds before MoonLight starts, and on a computer the thread it starts on, once, at the top of mm_main.
void recordSystemHeap();
/// What the system took before MoonLight started, less the task stacks then running, which the task snapshot counts: total and the PSRAM part, 0 where the platform cannot tell.
void systemHeap(size_t& total, size_t& psram);
/// One memory type's heap read in one pass: its size, what is free, its largest free block, and its block headers (used less allocated).
struct HeapType { size_t total = 0, free = 0, largest = 0, overhead = 0; };
/// Internal RAM's and PSRAM's heap, one walk of each, so a sheet reads them together; PSRAM's zeros where the board has none, and zeros where the platform reports no heap.
void heapTypes(HeapType& internal, HeapType& psram);
/// What MoonLight's own code holds, counted where it allocates (alloc, allocInternal, new, and on an ESP32 allocCaps): total and the PSRAM part, 0 where it is uncounted.
void moonlightHeap(size_t& total, size_t& psram);

/// A computer's own memory sheet: the process's resident memory and the machine's available memory, 0 on a board, whose heap figures say it.
void processMemory(size_t& resident, size_t& available);

/// Bytes taken on purpose through alloc and allocInternal.
size_t allocatedBytes();
/// The high-water mark of allocatedBytes.
size_t allocatedPeak();
/// Live block count, separating one grown buffer from a per-frame allocation.
uint32_t allocatedCount();

/// True when the pointer resolves to external (PSRAM) memory; always false on host.
bool ptrIsPsram(const void* p);

/// Allocate memory the CPU can fetch from, for MoonLive's emitted code; nullptr when exhausted.
void* allocExec(size_t bytes);
/// Release an allocExec block; the size is for backends that need it, and ESP32 ignores it.
void  freeExec(void* ptr, size_t bytes);

/// Copy emitted code into an allocExec block and make it executable; `len` may be any length.
void  writeExec(void* dst, const void* src, size_t len);
/// Total free heap, internal plus PSRAM where the target has it.
size_t freeHeap();
/// Free internal RAM, which is what the stack, HTTP and WiFi reserve is checked against.
size_t freeInternalHeap();
/// Free bytes of the pool lwIP queues unacknowledged TCP segments into: PSRAM where the board has it and `CONFIG_SPIRAM_TRY_ALLOCATE_WIFI_LWIP` routes lwIP there, internal RAM otherwise; 0 where unreported.
size_t freeSendHeap();
/// Whether block `p` came from the pool freeSendHeap reports, so holding it shrinks what a send can queue.
bool sendHeapHolds(const void* p);
/// Largest contiguous block of any memory type, PSRAM included.
size_t maxAllocBlock();
/// Largest contiguous block of internal RAM, the scarce one, so this is the memory-pressure KPI.
size_t maxInternalAllocBlock();

/// Largest contiguous block of executable memory, which is what bounds a MoonLive script's size.
size_t maxExecAllocBlock();

/// Cap what maxAllocBlock reports, 0 being no cap, so a test reaches the paged-destinations fallback on an unfragmented heap.
void setTestMaxAllocBlock(size_t bytes);
/// Refuse every allocation of at least `bytes`, 0 being none refused, so a test meets out-of-memory on a growing buffer. Host only.
void setTestAllocRefusedFrom(size_t bytes);
/// The largest piece the heap holds outside its largest block, 0 being none set: a larger allocation is cut from the block maxAllocBlock caps, which shrinks by it until it is freed, so a test meets a fragmented heap. Host only.
void setTestOutsidePiece(size_t bytes);
/// Total heap capacity, internal plus PSRAM.
size_t totalHeap();
/// Total internal heap capacity.
size_t totalInternalHeap();

/// Heap to keep free for stack, HTTP, WiFi and overhead: the reserve of the most needed tier, which every other tier keeps more than.
constexpr size_t HEAP_RESERVE = 32768;
/// The largest free block to keep: a TLS record, an HTTP response and a WiFi burst each need one contiguous block, so free heap in small pieces is short of memory too.
constexpr size_t MIN_FREE_BLOCK = 40 * 1024;

/// The memory tiers, the most needed first. Each leaves more free than the one above it, as Linux keeps a watermark per memory zone, so the room a higher tier needs stays free of a lower one: @xref{memory-tiers}.
enum class MemoryTier : uint8_t {
    Lights,      ///< the drivers and a layer at its floor: the lights stay on
    AllLights,   ///< a layer's buffer at full size
    Effect,      ///< what an effect holds
    Mapping,     ///< the mapping tables of a layer and its modifiers
    Optional,    ///< what a board gives back first: services, a picture, a crossfade, a look read ahead
};
/// The free heap each tier leaves, one per MemoryTier: 8 KB apart, which separates the tiers and still leaves a board of 4 MB its room.
inline constexpr size_t kTierReserve[] = {HEAP_RESERVE, 40 * 1024, 48 * 1024, 56 * 1024, 64 * 1024};
/// Whether `bytes` fit with `tier`'s reserve left, its largest piece `blockBytes` (all of it, by default) in one free block: the check before an allocation. A platform reporting 0 for a figure sets no limit there.
inline bool fitsWithReserve(size_t bytes, MemoryTier tier = MemoryTier::Lights, size_t blockBytes = SIZE_MAX) {
    const size_t piece = blockBytes < bytes ? blockBytes : bytes;
    const size_t free = freeHeap(), block = maxAllocBlock();
    if (block != 0 && block < piece) return false;
    const size_t reserve = kTierReserve[static_cast<uint8_t>(tier)];
    return free == 0 || (free > reserve && free - reserve >= bytes);
}
/// `bytes` from `allocate` for `tier`, or null: checked before, and above the lights tier given back when it cut the largest block under MIN_FREE_BLOCK, which no figure foretells on a fragmented heap.
inline void* allocInTier(size_t bytes, MemoryTier tier, void* (*allocate)(size_t) = alloc) {
    if (!fitsWithReserve(bytes, tier)) return nullptr;
    if (tier == MemoryTier::Lights) return allocate(bytes);
    const size_t before = maxAllocBlock();
    void* p = allocate(bytes);
    const size_t after = p ? maxAllocBlock() : 0;
    if (after != 0 && after < MIN_FREE_BLOCK && after < before) {
        free(p);
        return nullptr;
    }
    return p;
}
/// Whether the network's own room is gone, the heap under HEAP_RESERVE or its largest block under MIN_FREE_BLOCK: what the low-memory signal answers. A platform reporting 0 for a figure sets no limit there.
inline bool shortOfMemory() {
    const size_t free = freeHeap(), block = maxAllocBlock();
    return (free != 0 && free < HEAP_RESERVE) || (block != 0 && block < MIN_FREE_BLOCK);
}
/// The internal RAM a board keeps free, which an allocator that takes what is left stops at: WiFi, HTTP and the UI need it. @xref{the-floor-follows-the-network-stack}
size_t internalFreeFloor();
/// The floor where the network stack shares internal RAM with everything else.
constexpr size_t kInternalFreeFloor = 100 * 1024;
/// The floor where the network stack queues into PSRAM, leaving internal RAM to WiFi's own receive buffers, the stacks and what interrupts read.
constexpr size_t kInternalFreeFloorPsramNet = 40 * 1024;
/// The internal RAM above the floor in `freeInternal`, what an allocator that keeps the floor may take; SIZE_MAX for 0, the platform reporting no free figure.
inline size_t internalAboveFloor(size_t freeInternal = freeInternalHeap()) {
    if (freeInternal == 0) return SIZE_MAX;
    const size_t floor = internalFreeFloor();
    return freeInternal > floor ? freeInternal - floor : 0;
}

}  // namespace mm::platform
