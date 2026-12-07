/// @module Hub75Driver

/// The HUB75 drive on a circular DMA chain: repeated planes walked on a simulated panel, the frame split into descriptor nodes, the transition bit a minimum refresh picks, and the depth that fits a budget.

#include "doctest.h"
#include "platform/Hub75Bus.h"
#include "platform/Hub75Encode.h"
#include "unit/light/hub75_test_frames.h"

#include <algorithm>
#include <cstdint>
#include <vector>

using hub75test::kLayout;
using hub75test::encodeFilled;
using hub75test::slot;

namespace {

/// Words the panel lights per (row, plane) over `frames` displayed frames of `out` walked in `hub75ForEachRun` order, the panel tracked exactly: OE lights the LATCHED (row, plane) for one word at the row address the word names, the latch word loads its group's data and moves the address. `addressOk` is false when a lit word's address is not the latched row.
struct PanelWalk {
    std::vector<std::vector<size_t>> lit;   ///< lit words per [plane][row] in the last frame
    bool addressOk = true;
};

/// The panel's latch: the (row, plane) OE lights, empty until the first latch word.
struct PanelLatch {
    int row = -1, plane = -1;
};

/// One bus word on the panel: an OE word lights the latched (row, plane) at the address it names, a latch word loads its group.
void walkWord(const mm::Hub75Geometry& geo, uint16_t v, size_t group, uint16_t addrMask, PanelLatch& latch, PanelWalk& w) {
    const uint8_t addrBits = mm::hub75AddressBits(geo.scanRate);
    // The first frame starts with an empty latch; the walk loops, so only later frames are counted.
    if ((v & (1u << kLayout.oe)) && latch.row >= 0) {
        if ((v & addrMask) != mm::detail::hub75AddrMask(static_cast<uint16_t>(latch.row), addrBits)) w.addressOk = false;
        w.lit[latch.plane][latch.row]++;
    }
    if (v & (1u << kLayout.lat)) {
        latch.plane = static_cast<int>(group / geo.scanRows());
        latch.row = static_cast<int>(group % geo.scanRows());
    }
}

PanelWalk walkPanel(const mm::Hub75Geometry& geo, const std::vector<uint8_t>& out, int frames) {
    PanelWalk w;
    const size_t pass = geo.passWords();
    uint16_t addrMask = 0;
    for (uint8_t b = 0; b < mm::hub75AddressBits(geo.scanRate); b++) addrMask |= static_cast<uint16_t>(1u << (kLayout.a + b));
    PanelLatch latch;
    for (int f = 0; f < frames; f++) {
        w.lit.assign(geo.bitDepth, std::vector<size_t>(geo.scanRows(), 0));
        mm::hub75ForEachRun(geo, [&](size_t off, size_t len) {
            REQUIRE(off % (pass * 2) == 0);
            REQUIRE(len % (pass * 2) == 0);
            for (size_t word = off / 2; word < (off + len) / 2; word++) walkWord(geo, slot(out, word), word / pass, addrMask, latch, w);
        });
    }
    return w;
}

}  // namespace

// One geometry walked on the simulated panel: every row and plane lit its binary weight, the expected weight from the formula rather than the encoder: windowed planes 2^p of 2^(t-1), repeated planes the full window 2^(p-t+1) times.
void checkPanelWeights(const mm::Hub75Geometry& geo) {
    CAPTURE(geo.width); CAPTURE(geo.scanRate); CAPTURE(geo.bitDepth); CAPTURE(geo.transitionBit); CAPTURE(geo.brightness);
    REQUIRE(geo.valid());
    const PanelWalk w = walkPanel(geo, encodeFilled(geo, 0), 3);
    CHECK(w.addressOk);
    const uint8_t t = geo.transition();
    const size_t pass = geo.rowWords() + mm::hub75HoldWords(geo.rowWords(), t);
    REQUIRE(pass == geo.passWords());
    auto rounded = [&](uint64_t weight, uint64_t over) { return (static_cast<uint64_t>(pass - 1) * geo.brightness * weight + 255 * over / 2) / (255 * over); };
    for (uint8_t p = 0; p < geo.bitDepth; p++) {
        const uint64_t expected = p < t ? rounded(1u << p, 1u << (t - 1)) : rounded(1, 1) * (1u << (p - t + 1));
        CAPTURE(p);
        for (uint16_t r = 0; r < geo.scanRows(); r++) REQUIRE(w.lit[p][r] == expected);
    }
}

TEST_CASE("HUB75 repeated planes: a simulated panel lights every row and plane its binary weight, at every depth and transition bit, looped") {
    struct Shape { uint16_t w, h; uint8_t scan; };
    // Narrow rows (hold words at the higher t) and wide rows, scan 16 and 32.
    const Shape shapes[] = {{8, 32, 16}, {64, 32, 16}, {8, 64, 32}, {64, 64, 32}};
    std::vector<mm::Hub75Geometry> geos;
    for (const auto& sh : shapes)
        for (uint8_t depth = 2; depth <= 8; depth++)
            for (uint8_t t = 1; t <= depth; t++) {
                mm::Hub75Geometry geo;
                geo.width = sh.w; geo.height = sh.h; geo.scanRate = sh.scan; geo.bitDepth = depth; geo.transitionBit = t;
                geos.push_back(geo);   // full brightness
                geo.brightness = 100;
                geos.push_back(geo);
            }
    for (const auto& geo : geos) checkPanelWeights(geo);
}

TEST_CASE("HUB75 repeated planes: with the transition bit at the depth the frame is byte for byte the plain windowed one") {
    for (uint8_t depth = 2; depth <= 8; depth++)
        for (uint16_t width : {uint16_t(8), uint16_t(64)}) {
            mm::Hub75Geometry plain;
            plain.width = width; plain.height = 32; plain.scanRate = 16; plain.bitDepth = depth; plain.brightness = 180;
            mm::Hub75Geometry explicitT = plain;
            explicitT.transitionBit = depth;
            CHECK(explicitT.transition() == plain.transition());
            CHECK(encodeFilled(plain, 0xB7) == encodeFilled(explicitT, 0xB7));
            // The plain drive is one run over the whole frame.
            size_t runs = 0, total = 0;
            mm::hub75ForEachRun(plain, [&](size_t off, size_t len) { CHECK(off == total); total += len; runs++; });
            CHECK(runs == 1);
            CHECK(total == plain.frameBytes());
            CHECK(plain.wireBytes() == plain.frameBytes());
        }
}

TEST_CASE("HUB75 repeated planes: the frame stores each plane once and the wire shows plane p from t up 2^(p-t+1) times") {
    mm::Hub75Geometry geo;
    geo.width = 16; geo.height = 32; geo.scanRate = 16; geo.bitDepth = 6;
    const size_t plainBytes = geo.frameBytes();
    for (uint8_t t = 1; t <= 6; t++) {
        geo.transitionBit = t;
        CAPTURE(t);
        // passesPerRow is t plus the repeats, which has the closed form t + 2^(6-t+1) - 2.
        size_t passes = t;
        for (uint8_t p = t; p < 6; p++) passes += static_cast<size_t>(1) << (p - t + 1);
        CHECK(geo.passesPerRow() == passes);
        CHECK(geo.passesPerRow() == static_cast<size_t>(t) + (static_cast<size_t>(2) << (6 - t)) - 2);
        // The wire bytes are the runs' sum; the stored frame is bitDepth planes whatever t, and its pass follows the hold words of t.
        size_t total = 0;
        mm::hub75ForEachRun(geo, [&](size_t, size_t len) { total += len; });
        CHECK(total == geo.wireBytes());
        CHECK(geo.frameBytes() == 6 * geo.scanRows() * geo.passWords() * 2);
        CHECK(geo.passesPerRow() * geo.scanRows() * geo.passWords() * 2 == geo.wireBytes());
    }
    geo.transitionBit = 6;
    CHECK(geo.frameBytes() == plainBytes);
}

TEST_CASE("HUB75 repeated planes: hold words follow the windowed planes only") {
    CHECK(mm::hub75HoldWords(16, 1) == 0);   // no windowed plane
    CHECK(mm::hub75HoldWords(16, 6) == 17);  // 33-word pass at six windowed planes
    CHECK(mm::hub75HoldWords(16, 3) == 0);   // 2^(3-2) = 2 words stretch, 16 is wide for t = 3
    CHECK(mm::hub75HoldWords(2, 3) == 3);    // pass of 2^2 + 1 = 5 words
    mm::Hub75Geometry geo;
    geo.width = 8; geo.height = 32; geo.scanRate = 16; geo.bitDepth = 8;
    geo.transitionBit = 4;
    CHECK(geo.holdWords() == mm::hub75HoldWords(geo.rowWords(), 4));
}

TEST_CASE("HUB75 repeated planes: a transition bit above the depth is invalid, 0 and 1 to the depth are valid") {
    mm::Hub75Geometry geo;
    geo.width = 16; geo.height = 32; geo.scanRate = 16; geo.bitDepth = 5;
    for (uint8_t t = 0; t <= 5; t++) { geo.transitionBit = t; CHECK(geo.valid()); }
    geo.transitionBit = 6;
    CHECK_FALSE(geo.valid());
    geo.transitionBit = 255;
    CHECK_FALSE(geo.valid());
    std::vector<uint8_t> rgb(static_cast<size_t>(geo.width) * geo.height * 3, 0xFF), out(geo.frameBytes() + 64, 0);
    CHECK(mm::hub75Encode(rgb.data(), out.data(), geo) == 0);
}

TEST_CASE("Chunks cover the frame exactly and none exceeds the node limit") {
    for (size_t align : {2u, 4u, 32u, 64u}) {
        for (size_t bytes : {size_t(2), size_t(4092), size_t(4093), size_t(24576), size_t(98304), size_t(257'000)}) {
            const size_t mount = (bytes + align - 1) / align * align;
            const mm::Hub75Chunks c = mm::hub75Chunks(mount, 4092, align);
            REQUIRE(c.chunk > 0);
            CHECK(c.chunk <= 4092);
            const size_t last = mount - (c.count - 1) * c.chunk;
            CHECK(last > 0);
            CHECK(last <= c.chunk);
            CHECK((c.count - 1) * c.chunk + last == mount);
        }
    }
}

TEST_CASE("All chunks but the last are equal and a multiple of the alignment") {
    const mm::Hub75Chunks c = mm::hub75Chunks(98304, 4092, 64);
    CHECK(c.chunk == 4032);
    CHECK(c.chunk % 64 == 0);
    CHECK(c.count == 25);
    const mm::Hub75Chunks w = mm::hub75Chunks(24576, 4092, 4);
    CHECK(w.chunk == 4092);
    CHECK(w.count == 7);
}

TEST_CASE("A frame that fits one node is one chunk, and a limit below the alignment yields none") {
    CHECK(mm::hub75Chunks(2048, 4092, 4).count == 1);
    CHECK(mm::hub75Chunks(2048, 3, 4).count == 0);
    CHECK(mm::hub75Chunks(0, 4092, 4).count == 0);
}

TEST_CASE("The chunk never ends inside a bus word, even for an alignment below it") {
    CHECK(mm::hub75Chunks(10000, 4095, 1).chunk % 2 == 0);
}

namespace {

/// A 64x64 panel at 1/32 scan: the wall the default keeps on the plain drive.
mm::Hub75Geometry wall64(uint8_t bitDepth) {
    mm::Hub75Geometry g;
    g.width = 64; g.height = 64; g.scanRate = 32; g.bitDepth = bitDepth;
    return g;
}

}  // namespace

TEST_CASE("The default minimum refresh is the plain drive on a 64x64 1/32 panel at 6 bits, the fastest there") {
    const mm::Hub75Geometry g = wall64(6);
    CHECK(mm::hub75TransitionFor(g, mm::kHub75PclkHz, mm::kHub75MinRefreshMax) == 6);
    // The plain drive refreshes at the clock over 6 planes x 32 rows x 64 words, which sits under the default: no setting but the top is met by it.
    CHECK(g.refreshHz(mm::kHub75PclkHz) == 1627);
}

namespace {
// Whether `g`'s transition bit gives the highest refresh of every bit at its depth.
bool isFastest(const mm::Hub75Geometry& g) {
    for (uint8_t t = 1; t <= g.bitDepth; t++) {
        mm::Hub75Geometry o = g;
        o.transitionBit = t;
        if (o.refreshHz(mm::kHub75PclkHz) > g.refreshHz(mm::kHub75PclkHz)) return false;
    }
    return true;
}
}  // namespace

TEST_CASE("A lower minimum refresh gives a lower or equal transition bit, and each one meets the setting or is the fastest") {
    for (uint8_t depth = 2; depth <= 8; depth++) {
        const mm::Hub75Geometry g = wall64(depth);
        uint8_t before = depth;
        for (int hz = mm::kHub75MinRefreshMax - 1; hz >= mm::kHub75MinRefreshMin; hz -= 7) {
            CAPTURE(depth);
            CAPTURE(hz);
            const uint8_t t = mm::hub75TransitionFor(g, mm::kHub75PclkHz, static_cast<uint16_t>(hz));
            CHECK(t >= 1);
            CHECK(t <= depth);
            CHECK(t <= before);
            before = t;
            mm::Hub75Geometry at = g;
            at.transitionBit = t;
            // A drive meets the setting, or no drive does and it is the fastest.
            if (at.refreshHz(mm::kHub75PclkHz) < static_cast<uint32_t>(hz)) CHECK(isFastest(at));
        }
    }
}

TEST_CASE("A minimum refresh no drive meets gives the fastest drive, and a backend that cannot repeat planes the plain one") {
    const mm::Hub75Geometry g = wall64(6);
    CHECK(mm::hub75TransitionFor(g, mm::kHub75PclkHz, 1999) == 6);   // the plain drive's 1,627 Hz is the highest this wall reaches
    CHECK(mm::hub75TransitionFor(g, 0, mm::kHub75MinRefreshMin) == 6);
    CHECK(mm::hub75TransitionFor(g, mm::kHub75PclkHz, mm::kHub75MinRefreshMin) == 1);   // 60 Hz is met all the way down
}

TEST_CASE("At 8 bits on a 64x64 1/32 panel the default takes the repeated drive that outruns the plain one's hold words") {
    mm::Hub75Geometry g = wall64(8);
    g.transitionBit = 8;
    CHECK(g.refreshHz(mm::kHub75PclkHz) == 605);   // the plain drive, slowed by the hold words of its top plane
    CHECK(mm::hub75TransitionFor(g, mm::kHub75PclkHz, mm::kHub75MinRefreshMax) == 7);   // the top is the fastest drive
    CHECK(mm::hub75TransitionFor(g, mm::kHub75PclkHz, 1500) == 7);   // above every drive: the fastest
    g.transitionBit = 7;
    CHECK(g.refreshHz(mm::kHub75PclkHz) == 1085);
}

TEST_CASE("A frame's duty is the plain formula at the plain drive and rises as the transition bit falls") {
    mm::Hub75Geometry g = wall64(6);
    // The plain drive: the planes' windows over the words of one pass each.
    uint64_t lit = 0;
    for (uint8_t p = 0; p < 6; p++) lit += g.windowWords(p);
    const uint64_t words = static_cast<uint64_t>(6) * g.passWords();
    CHECK(g.dutyPercent() == static_cast<uint8_t>((lit * 100 + words / 2) / words));
    CHECK(g.dutyPercent() == 33);
    uint8_t before = g.dutyPercent();
    for (int t = 5; t >= 1; t--) {
        g.transitionBit = static_cast<uint8_t>(t);
        CAPTURE(t);
        CHECK(g.dutyPercent() > before);
        before = g.dutyPercent();
    }
    CHECK(before >= 90);   // t = 1 repeats every plane from the second up: close to a full window
}

TEST_CASE("The depth fitting prices the chain's descriptors with the frame and raises the transition bit until they fit") {
    const mm::Hub75Geometry g = wall64(6);
    const uint32_t clk = mm::kHub75PclkHz;
    const uint16_t minHz = 60;   // t = 1 meets it: the most repeats, the most nodes
    const mm::Hub75Drive roomy = mm::hub75DriveFitting(g, SIZE_MAX, 12, clk, minHz);
    CHECK(roomy.bitDepth == 6);
    CHECK(roomy.transitionBit == 1);
    mm::Hub75Geometry at = g;
    at.transitionBit = 1;
    const size_t need = at.frameBytes() + mm::hub75ChainNodes(at, mm::kHub75NodeAlign) * 12;
    // Exactly the frame and its nodes fit; one byte less raises t, since fewer repeats take fewer nodes.
    CHECK(mm::hub75DriveFitting(g, need, 12, clk, minHz).transitionBit == 1);
    const mm::Hub75Drive tight = mm::hub75DriveFitting(g, need - 1, 12, clk, minHz);
    CHECK(tight.bitDepth == 6);
    CHECK(tight.transitionBit > 1);
    // The plain drive is one run, so it always fits the budget its frame fits, and the depth drops only when the frame and its few nodes cannot.
    at.transitionBit = 6;
    const size_t plain = at.frameBytes() + mm::hub75ChainNodes(at, mm::kHub75NodeAlign) * 12;
    CHECK(mm::hub75DriveFitting(g, plain, 12, clk, minHz).transitionBit >= 1);
    CHECK(mm::hub75DriveFitting(g, plain - 1, 12, clk, minHz).bitDepth == 5);
    // A backend with no chain of ours (nodeBytes 0) pays the frame alone.
    CHECK(mm::hub75DriveFitting(g, g.frameBytes(), 0, 0, minHz).bitDepth == 6);
}

TEST_CASE("The chain's node count is the sum of every run's chunks, one run at the plain drive") {
    mm::Hub75Geometry g = wall64(6);
    CHECK(mm::hub75ChainNodes(g, 4) == mm::hub75Chunks(g.frameBytes(), mm::kHub75NodeMaxBytes, 4).count);
    g.transitionBit = 4;   // planes 0 to 3 one run, plane 4 twice, plane 5 four times
    size_t want = 0;
    mm::hub75ForEachRun(g, [&](size_t, size_t bytes) { want += mm::hub75Chunks(bytes, mm::kHub75NodeMaxBytes, 4).count; });
    CHECK(mm::hub75ChainNodes(g, 4) == want);
    CHECK(want > mm::hub75Chunks(g.frameBytes(), mm::kHub75NodeMaxBytes, 4).count);
}

// The mount walks this one sequence, so a node past the list or a gap in the frame shows here rather than as a wrapped pool on a panel.
TEST_CASE("The chain's nodes cover each lap exactly, none past the engine's limit, and only the last one closes the chain") {
    for (uint8_t depth = 2; depth <= 8; depth++)
        for (uint8_t t = 1; t <= depth; t++) {
            mm::Hub75Geometry g = wall64(depth);
            g.transitionBit = t;
            CAPTURE(depth); CAPTURE(t);
            const size_t align = mm::kHub75NodeAlign, mount = (g.frameBytes() + align - 1) / align * align;
            // One lap's expected nodes: every run cut into chunks, at the run's own offset, the last node reading on through the pad.
            std::vector<std::pair<size_t, size_t>> lap;
            mm::hub75ForEachRun(g, [&](size_t offset, size_t b) {
                const mm::Hub75Chunks cut = mm::hub75Chunks(b, mm::kHub75NodeMaxBytes, align);
                for (size_t k = 0; k < cut.count; k++) lap.emplace_back(offset + k * cut.chunk, std::min(cut.chunk, b - k * cut.chunk));
            });
            lap.back().second = mount - lap.back().first;
            std::vector<std::pair<size_t, size_t>> nodes;
            size_t finals = 0;
            mm::hub75ForEachNode(g, align, mount, 3, [&](size_t start, size_t length, bool final) {
                nodes.emplace_back(start, length);
                finals += final;
                CHECK(length <= 4095);
            });
            REQUIRE(nodes.size() == 3 * lap.size());
            for (size_t i = 0; i < nodes.size(); i++) CHECK(nodes[i] == lap[i % lap.size()]);
            CHECK(finals == 1);
        }
}

// A small panel's lap takes microseconds, so the chain holds as many laps as keep its end-of-chain interrupts 0.5 ms apart.
TEST_CASE("A fast lap is mounted several times over, so the end-of-chain interrupt comes at most every half millisecond") {
    mm::Hub75Geometry tiny;
    tiny.width = 8; tiny.height = 8; tiny.scanRate = 4; tiny.bitDepth = 2; tiny.transitionBit = 2;
    REQUIRE(tiny.valid());
    const uint32_t laps = mm::hub75LapsPerEof(tiny, mm::kHub75PclkHz);
    CHECK(laps > 1);
    CHECK(tiny.refreshHz(mm::kHub75PclkHz) / laps <= 1'000'000 / mm::kHub75MinEofUs);   // interrupts a second
    CHECK(mm::hub75LapsPerEof(wall64(6), mm::kHub75PclkHz) == 1);   // a 64x64 lap is long enough on its own
    CHECK(mm::hub75LapsPerEof(tiny, 0) == 1);
}
