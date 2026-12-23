/// @module platform

/// Pins the memory tiers: each tier leaves more free than the one above it, so a lower tier is refused where a higher one still fits.

#include "doctest.h"
#include "core/module/MoonModule.h"
#include "platform/platform_heap.h"

namespace {

using mm::platform::MemoryTier;

/// Pins the test heap for one case and gives the host's unlimited heap back after it.
struct TestHeap {
    TestHeap(size_t freeBytes, size_t largestBlock) {
        mm::platform::setTestFreeHeap(freeBytes);
        mm::platform::setTestMaxAllocBlock(largestBlock);
    }
    ~TestHeap() {
        mm::platform::setTestFreeHeap(0);
        mm::platform::setTestMaxAllocBlock(0);
    }
};

/// A module of one role, so its buffers allocate in that role's tier.
struct RoleModule : mm::MoonModule {
    mm::ModuleRole role_;
    explicit RoleModule(mm::ModuleRole r) : role_(r) {}
    mm::ModuleRole role() const MM_NONBLOCKING override { return role_; }
};

}  // namespace

TEST_CASE("A lower memory tier is refused where a higher one still fits") {
    TestHeap heap(54 * 1024, 0);   // 4 KB asked: 50 KB would be left
    CHECK(mm::platform::fitsWithReserve(4096, MemoryTier::Lights));
    CHECK(mm::platform::fitsWithReserve(4096, MemoryTier::AllLights));
    CHECK(mm::platform::fitsWithReserve(4096, MemoryTier::Effect));
    CHECK_FALSE(mm::platform::fitsWithReserve(4096, MemoryTier::Mapping));   // keeps 56 KB
    CHECK_FALSE(mm::platform::fitsWithReserve(4096, MemoryTier::Optional));  // keeps 64 KB, the most
}

TEST_CASE("Every tier above the lights gives back a piece cut from the network's largest block, where the lights tier keeps it") {
    TestHeap heap(200 * 1024, 48 * 1024);
    mm::platform::setTestOutsidePiece(8 * 1024);   // fragments of 8 KB outside the 48 KB block
    void* lights = mm::platform::allocInTier(12 * 1024, MemoryTier::Lights);
    CHECK(lights != nullptr);   // the lights take from the block
    mm::platform::free(lights);
    for (MemoryTier tier : {MemoryTier::AllLights, MemoryTier::Effect, MemoryTier::Mapping, MemoryTier::Optional}) {
        CHECK(mm::platform::allocInTier(12 * 1024, tier) == nullptr);   // cut from the block, 36 KB of it would be left
        CHECK(mm::platform::maxAllocBlock() == 48 * 1024);              // and given back
    }
    mm::platform::setTestOutsidePiece(0);
}

TEST_CASE("A piece the fragments outside the largest block hold fits every tier, the block at the network's minimum") {
    TestHeap heap(100 * 1024, mm::platform::MIN_FREE_BLOCK);
    mm::platform::setTestOutsidePiece(1024);
    for (MemoryTier tier : {MemoryTier::AllLights, MemoryTier::Effect, MemoryTier::Mapping, MemoryTier::Optional}) {
        void* p = mm::platform::allocInTier(192, tier);
        CHECK(p != nullptr);
        mm::platform::free(p);
    }
    mm::platform::setTestOutsidePiece(0);
}

TEST_CASE("A piece from the fragments fits a tier above the lights with the largest block already under the network's minimum, since it leaves that block as it was") {
    TestHeap heap(100 * 1024, 36 * 1024);
    mm::platform::setTestOutsidePiece(1024);
    void* p = mm::platform::allocInTier(512, MemoryTier::Optional);
    CHECK(p != nullptr);
    mm::platform::free(p);
    mm::platform::setTestOutsidePiece(0);
}

TEST_CASE("The low-memory signal answers the network's own room: the heap under HEAP_RESERVE or the largest block under MIN_FREE_BLOCK") {
    {
        TestHeap heap(50 * 1024, 48 * 1024);   // under the optional tier's 64 KB, above the network's room
        CHECK_FALSE(mm::platform::shortOfMemory());
        CHECK_FALSE(mm::platform::fitsWithReserve(1024, MemoryTier::Optional));   // new optional memory waits
    }
    {
        TestHeap heap(30 * 1024, 28 * 1024);
        CHECK(mm::platform::shortOfMemory());
    }
    {
        TestHeap heap(200 * 1024, 36 * 1024);
        CHECK(mm::platform::shortOfMemory());
    }
}

TEST_CASE("A module's buffers allocate in its role's tier: an effect's is refused where a driver's fits") {
    TestHeap heap(54 * 1024, 0);
    RoleModule effect(mm::ModuleRole::Effect), driver(mm::ModuleRole::Driver), service(mm::ModuleRole::Service);
    CHECK(effect.memoryTier() == MemoryTier::Effect);
    CHECK(driver.memoryTier() == MemoryTier::Lights);
    CHECK(service.memoryTier() == MemoryTier::Optional);
    mm::ScratchBuffer<uint8_t> effectBuf(effect), driverBuf(driver);
    CHECK_FALSE(effectBuf.resize(8 * 1024));   // 46 KB left, inside the effect tier's 48 KB: refused
    CHECK(driverBuf.resize(8 * 1024));
}
