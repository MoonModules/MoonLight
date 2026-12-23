/// @module MappingLUT

#include "doctest.h"
#include "light/layers/MappingLUT.h"
#include "platform/platform_heap.h"   // setTestMaxAllocBlock, allocatedBytes, allocatedCount

#include <vector>

// Restores the maxAllocBlock cap to 0 (unlimited) on scope exit so a forced-paging case can't leak the cap into later tests.
struct BlockCapGuard {
    ~BlockCapGuard() {
        mm::platform::setTestMaxAllocBlock(0);
        mm::platform::setTestOutsidePiece(0);
    }
};
/// Cap the largest block at one page above the network's block, with page-sized fragments outside it: a single table of more than a page is cut from the block and given back, and the pages fit the fragments.
static void capBlockAtOnePage() {
    const size_t page = static_cast<size_t>(mm::MappingLUT::kPageEntries) * sizeof(mm::nrOfLightsType);
    mm::platform::setTestMaxAllocBlock(page + mm::platform::MIN_FREE_BLOCK);
    mm::platform::setTestOutsidePiece(page);
}

// A fresh LUT carries no mapping (hasLUT==false, logicalCount==0); BlendMap takes the fast identity copy path.
TEST_CASE("MappingLUT default is identity (no LUT)") {
    mm::MappingLUT lut;
    CHECK(!lut.hasLUT());
    CHECK(lut.logicalCount() == 0);
}

// setIdentity(N) declares a 1:1 mapping for N lights without allocating a LUT; forEachDestination still iterates correctly.
TEST_CASE("MappingLUT setIdentity") {
    mm::MappingLUT lut;
    lut.setIdentity(256);
    CHECK(!lut.hasLUT());
    CHECK(lut.logicalCount() == 256);

    // forEachDestination in identity mode returns the logical index
    std::vector<mm::nrOfLightsType> dests;
    lut.forEachDestination(42, [&](mm::nrOfLightsType idx) { dests.push_back(idx); });
    REQUIRE(dests.size() == 1);
    CHECK(dests[0] == 42);
}

// Each logical light can map to a different count of physical lights; forEachDestination yields every mapped index in order.
TEST_CASE("MappingLUT 1:N mapping") {
    mm::MappingLUT lut;
    // 4 logical lights, each maps to different number of physical lights
    CHECK(lut.build(4, 10));
    CHECK_FALSE(!lut.hasLUT());

    // Logical 0 → physical {0, 3}
    mm::nrOfLightsType map0[] = {0, 3};
    lut.setMapping(0, map0, 2);

    // Logical 1 → physical {1, 2, 5, 7}
    mm::nrOfLightsType map1[] = {1, 2, 5, 7};
    lut.setMapping(1, map1, 4);

    // Logical 2 → physical {4}
    mm::nrOfLightsType map2[] = {4};
    lut.setMapping(2, map2, 1);

    // Logical 3 → physical {6, 8, 9}
    mm::nrOfLightsType map3[] = {6, 8, 9};
    lut.setMapping(3, map3, 3);

    lut.finalize();

    CHECK(lut.logicalCount() == 4);
    CHECK(lut.destinationCount() == 10);

    // Verify each logical index maps correctly
    std::vector<mm::nrOfLightsType> dests;

    dests.clear();
    lut.forEachDestination(0, [&](mm::nrOfLightsType idx) { dests.push_back(idx); });
    REQUIRE(dests.size() == 2);
    CHECK(dests[0] == 0);
    CHECK(dests[1] == 3);

    dests.clear();
    lut.forEachDestination(1, [&](mm::nrOfLightsType idx) { dests.push_back(idx); });
    REQUIRE(dests.size() == 4);
    CHECK(dests[0] == 1);
    CHECK(dests[1] == 2);
    CHECK(dests[2] == 5);
    CHECK(dests[3] == 7);

    dests.clear();
    lut.forEachDestination(2, [&](mm::nrOfLightsType idx) { dests.push_back(idx); });
    REQUIRE(dests.size() == 1);
    CHECK(dests[0] == 4);

    dests.clear();
    lut.forEachDestination(3, [&](mm::nrOfLightsType idx) { dests.push_back(idx); });
    REQUIRE(dests.size() == 3);
    CHECK(dests[0] == 6);
    CHECK(dests[1] == 8);
    CHECK(dests[2] == 9);
}

// Where no single block fits (the test cap forces it), build() pages the destinations, and the mapping reads back as a single block's does; isPaged() confirms the paging engaged.
TEST_CASE("MappingLUT paged destinations read back identically") {
    BlockCapGuard guard;
    capBlockAtOnePage();   // a 5000-destination array cut from the block is refused, and the table pages

    mm::MappingLUT lut;
    REQUIRE(lut.build(3, 5000));
    CHECK(lut.isPaged());  // the fallback engaged

    // Logical 1's run spans well past one 4096-entry page → exercises the page-boundary walk in forEachDestination. Build runs of known values.
    std::vector<mm::nrOfLightsType> run0, run1, run2;
    for (mm::nrOfLightsType i = 0; i < 100; i++) run0.push_back(i);
    for (mm::nrOfLightsType i = 0; i < 4000; i++) run1.push_back(static_cast<mm::nrOfLightsType>(1000 + i)); // crosses the 4096 page boundary
    for (mm::nrOfLightsType i = 0; i < 50; i++) run2.push_back(static_cast<mm::nrOfLightsType>(9000 + i));

    lut.setMapping(0, run0.data(), static_cast<mm::nrOfLightsType>(run0.size()));
    lut.setMapping(1, run1.data(), static_cast<mm::nrOfLightsType>(run1.size()));
    lut.setMapping(2, run2.data(), static_cast<mm::nrOfLightsType>(run2.size()));
    lut.finalize();

    auto collect = [&](mm::nrOfLightsType li) {
        std::vector<mm::nrOfLightsType> out;
        lut.forEachDestination(li, [&](mm::nrOfLightsType idx) { out.push_back(idx); });
        return out;
    };
    CHECK(collect(0) == run0);
    CHECK(collect(1) == run1);  // the boundary-straddling run round-trips exactly
    CHECK(collect(2) == run2);
    CHECK(lut.destinationCount() == run0.size() + run1.size() + run2.size());
}

// build() fails only on genuine heap exhaustion, which a host cannot force, so this pins the paged path's success; the Layer sparse-mapping degrade test covers the failure.
TEST_CASE("MappingLUT single-block path when a block fits (not paged)") {
    BlockCapGuard guard;
    mm::platform::setTestMaxAllocBlock(1 << 20);  // 1 MB block — fits any small LUT
    mm::MappingLUT lut;
    REQUIRE(lut.build(1, 10));
    CHECK_FALSE(lut.isPaged());  // single contiguous block taken
    mm::nrOfLightsType m[] = {0, 3};
    lut.setMapping(0, m, 2);
    lut.finalize();
    std::vector<mm::nrOfLightsType> out;
    lut.forEachDestination(0, [&](mm::nrOfLightsType idx) { out.push_back(idx); });
    REQUIRE(out.size() == 2);
    CHECK(out[0] == 0);
    CHECK(out[1] == 3);
}

// free() releases memory and resets counts; build() can be called again to install a fresh mapping.
TEST_CASE("MappingLUT free and rebuild") {
    mm::MappingLUT lut;
    lut.build(4, 8);
    lut.free();
    CHECK(!lut.hasLUT());
    CHECK(lut.logicalCount() == 0);

    // Can rebuild after free
    CHECK(lut.build(2, 4));
    mm::nrOfLightsType map[] = {0, 1};
    lut.setMapping(0, map, 2);
    lut.setMapping(1, map, 2);
    lut.finalize();
    CHECK(lut.logicalCount() == 2);
}

// A region moving every frame rebuilds the table each time, so a rebuild at about the same size keeps its blocks and maps as a fresh table does.
TEST_CASE("MappingLUT rebuild at the same size keeps its blocks") {
    BlockCapGuard guard;
    mm::platform::setTestMaxAllocBlock(1 << 20);
    mm::MappingLUT lut;
    REQUIRE(lut.build(4, 8));
    const size_t bytes = mm::platform::allocatedBytes();
    const uint32_t blocks = mm::platform::allocatedCount();
    lut.setOverwrites(false);

    REQUIRE(lut.build(4, 8));
    CHECK(mm::platform::allocatedBytes() == bytes);
    CHECK(mm::platform::allocatedCount() == blocks);
    CHECK(lut.overwrites());   // a rebuild starts as a fresh table
    mm::nrOfLightsType m[] = {2, 5};
    for (mm::nrOfLightsType i = 0; i < 4; i++) lut.setMapping(i, m, 2);
    lut.finalize();
    std::vector<mm::nrOfLightsType> out;
    lut.forEachDestination(3, [&](mm::nrOfLightsType idx) { out.push_back(idx); });
    REQUIRE(out.size() == 2);
    CHECK(out[1] == 5);

    REQUIRE(lut.build(40, 80));   // grown: allocated afresh
    CHECK(mm::platform::allocatedBytes() > bytes);
}

// A layer's fold meets its lights in wire order, so the table is built in place (counted, turned into runs, each light placed in its cell's run) and maps as one filled in logical order does.
TEST_CASE("MappingLUT built in place maps as one filled in logical order") {
    BlockCapGuard guard;
    const size_t page = static_cast<size_t>(mm::MappingLUT::kPageEntries) * sizeof(mm::nrOfLightsType);
    for (const size_t cap : {size_t{1} << 20, page + mm::platform::MIN_FREE_BLOCK}) {   // a single block, then pages: one page past the network's block, under more than a page of destinations
        mm::platform::setTestMaxAllocBlock(cap);
        mm::platform::setTestOutsidePiece(cap == page + mm::platform::MIN_FREE_BLOCK ? page : 0);   // the pages fit the fragments outside the block
        // Wire order (logical, physical): cell 2 first, cell 0 split around it, cell 1 empty, and cell 3 past a page.
        std::vector<std::pair<mm::nrOfLightsType, mm::nrOfLightsType>> wire = {{2, 7}, {0, 3}, {2, 8}, {0, 4}, {3, 9}};
        std::vector<mm::nrOfLightsType> run3 = {9};
        for (mm::nrOfLightsType k = 0; k < mm::MappingLUT::kPageEntries; k++) {
            wire.push_back({3, static_cast<mm::nrOfLightsType>(100 + k)});
            run3.push_back(static_cast<mm::nrOfLightsType>(100 + k));
        }
        mm::MappingLUT lut;
        REQUIRE(lut.beginBuild(4));
        for (const auto& [li, dest] : wire) lut.count(li);
        REQUIRE(lut.startRuns());
        for (const auto& [li, dest] : wire) lut.place(li, dest);
        lut.endBuild();

        CHECK(lut.hasLUT());
        CHECK(lut.isPaged() == (cap != size_t{1} << 20));
        CHECK(lut.destinationCount() == wire.size());
        const std::vector<std::vector<mm::nrOfLightsType>> want = {{3, 4}, {}, {7, 8}, run3};
        for (mm::nrOfLightsType li = 0; li < 4; li++) {
            std::vector<mm::nrOfLightsType> got;
            lut.forEachDestination(li, [&](mm::nrOfLightsType idx) { got.push_back(idx); });
            CHECK(got == want[li]);
        }
    }
}

// The reserve is checked against the whole pages a paged table allocates: 4,097 destinations take two pages, not 4,097 entries.
TEST_CASE("MappingLUT refuses pages that would reach into the mapping tier's reserve") {
    BlockCapGuard guard;
    const size_t page = static_cast<size_t>(mm::MappingLUT::kPageEntries) * sizeof(mm::nrOfLightsType);
    const size_t reserve = mm::platform::kTierReserve[static_cast<uint8_t>(mm::platform::MemoryTier::Mapping)];
    mm::platform::setTestMaxAllocBlock(page);   // no block holds two pages, so the table pages, each page from the heap outside the largest block
    mm::platform::setTestFreeHeap(reserve + page + 1024);   // room for one page above the reserve, not two
    mm::MappingLUT lut;
    CHECK_FALSE(lut.build(4, mm::MappingLUT::kPageEntries + 1));
    mm::platform::setTestFreeHeap(reserve + 2 * page + 1024);   // room for both
    CHECK(lut.build(4, mm::MappingLUT::kPageEntries + 1));
    CHECK(lut.isPaged());
    mm::platform::setTestFreeHeap(0);
}
