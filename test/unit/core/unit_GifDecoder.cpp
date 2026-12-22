/// @module GifDecoder

/// The in-core streaming GIF87a/GIF89a decoder: headers, palettes, LZW, transparency, disposal methods, interlacing and error paths.

#include "doctest.h"
#include "media_test_helpers.h"
#include "core/module/MoonModule.h"
#include "core/util/GifDecoder.h"
#include "platform/platform_heap.h"   // setTestAllocRefusedFrom

#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace {

// Minimal LZW encoder for test fixtures, matching W3C GIF89a LSB-first packing with 255-byte sub-blocks.
void appendLzw(std::vector<uint8_t>& out, const std::vector<uint8_t>& pixels, uint8_t minCodeSize) {
    out.push_back(minCodeSize);
    const uint16_t clearCode = static_cast<uint16_t>(1u << minCodeSize);
    const uint16_t eoiCode = static_cast<uint16_t>(clearCode + 1u);

    std::vector<uint8_t> packed;
    uint32_t bitBuf = 0;
    uint8_t bitCount = 0;
    uint8_t codeSize = static_cast<uint8_t>(minCodeSize + 1u);
    auto emit = [&](uint16_t code) {
        bitBuf |= static_cast<uint32_t>(code) << bitCount;
        bitCount = static_cast<uint8_t>(bitCount + codeSize);
        while (bitCount >= 8) {
            packed.push_back(static_cast<uint8_t>(bitBuf & 0xFFu));
            bitBuf >>= 8;
            bitCount = static_cast<uint8_t>(bitCount - 8u);
        }
    };

    // Simple dictionary: map (prefix << 8 | ch) -> code, reset at 4096.
    std::vector<int> nextTable(4096 * 256, -1);
    uint16_t nextCode = static_cast<uint16_t>(eoiCode + 1u);
    auto resetDict = [&] {
        std::fill(nextTable.begin(), nextTable.end(), -1);
        codeSize = static_cast<uint8_t>(minCodeSize + 1u);
        nextCode = static_cast<uint16_t>(eoiCode + 1u);
    };

    emit(clearCode);
    if (!pixels.empty()) {
        uint16_t prefix = pixels[0];
        for (size_t i = 1; i < pixels.size(); i++) {
            const uint8_t ch = pixels[i];
            const int found = nextTable[static_cast<size_t>(prefix) * 256u + ch];
            if (found >= 0) {
                prefix = static_cast<uint16_t>(found);
            } else {
                emit(prefix);
                if (nextCode < 4096) {
                    nextTable[static_cast<size_t>(prefix) * 256u + ch] = nextCode;
                    if (nextCode == static_cast<uint16_t>(1u << codeSize) && codeSize < 12) codeSize++;
                    nextCode++;
                } else {
                    emit(clearCode);
                    resetDict();
                }
                prefix = ch;
            }
        }
        emit(prefix);
    }
    emit(eoiCode);
    if (bitCount > 0) packed.push_back(static_cast<uint8_t>(bitBuf & 0xFFu));
    mm::test::appendGifSubBlocks(out, packed);
}

void pushU16(std::vector<uint8_t>& out, uint16_t v) {
    out.push_back(static_cast<uint8_t>(v & 0xFFu));
    out.push_back(static_cast<uint8_t>((v >> 8) & 0xFFu));
}

struct GifBuilder {
    std::vector<uint8_t> bytes;

    void header(const char* sig, uint16_t w, uint16_t h, const std::vector<uint8_t>& gctRgb, uint8_t bgIdx = 0) {
        bytes.insert(bytes.end(), sig, sig + 6);
        pushU16(bytes, w);
        pushU16(bytes, h);
        if (gctRgb.empty()) {
            bytes.push_back(0x00);
        } else {
            const size_t colors = gctRgb.size() / 3;
            uint8_t sizeBits = 0;
            while ((size_t{1} << (sizeBits + 1u)) < colors && sizeBits < 7) sizeBits++;
            bytes.push_back(static_cast<uint8_t>(0x80u | sizeBits));
        }
        bytes.push_back(bgIdx);
        bytes.push_back(0);
        if (!gctRgb.empty()) {
            const size_t colors = gctRgb.size() / 3;
            uint8_t sizeBits = 0;
            while ((size_t{1} << (sizeBits + 1u)) < colors && sizeBits < 7) sizeBits++;
            const size_t tableEntries = size_t{1} << (sizeBits + 1u);
            bytes.insert(bytes.end(), gctRgb.begin(), gctRgb.end());
            for (size_t i = colors; i < tableEntries; i++) {
                bytes.push_back(0); bytes.push_back(0); bytes.push_back(0);
            }
        }
    }

    void netscapeLoop(uint16_t loops) {
        bytes.push_back(0x21);
        bytes.push_back(0xFF);
        bytes.push_back(11);
        const char* app = "NETSCAPE2.0";
        bytes.insert(bytes.end(), app, app + 11);
        bytes.push_back(3);
        bytes.push_back(1);
        pushU16(bytes, loops);
        bytes.push_back(0);
    }

    void gce(uint8_t disposal, uint16_t delayCs, bool hasTrans = false, uint8_t transIdx = 0) {
        bytes.push_back(0x21);
        bytes.push_back(0xF9);
        bytes.push_back(4);
        bytes.push_back(static_cast<uint8_t>(((disposal & 0x07u) << 2) | (hasTrans ? 1u : 0u)));
        pushU16(bytes, delayCs);
        bytes.push_back(transIdx);
        bytes.push_back(0);
    }

    void frame(uint16_t left, uint16_t top, uint16_t w, uint16_t h,
               const std::vector<uint8_t>& indices, uint8_t minCodeSize = 2,
               bool interlaced = false, const std::vector<uint8_t>& lctRgb = {}) {
        bytes.push_back(0x2C);
        pushU16(bytes, left);
        pushU16(bytes, top);
        pushU16(bytes, w);
        pushU16(bytes, h);
        uint8_t flags = interlaced ? 0x40u : 0x00u;
        size_t tableEntries = 0;
        if (!lctRgb.empty()) {
            const size_t colors = lctRgb.size() / 3;
            uint8_t sizeBits = 0;
            while ((size_t{1} << (sizeBits + 1u)) < colors && sizeBits < 7) sizeBits++;
            flags = static_cast<uint8_t>(flags | 0x80u | sizeBits);
            tableEntries = size_t{1} << (sizeBits + 1u);
        }
        bytes.push_back(flags);
        if (!lctRgb.empty()) {
            bytes.insert(bytes.end(), lctRgb.begin(), lctRgb.end());
            for (size_t i = lctRgb.size() / 3; i < tableEntries; i++) {
                bytes.push_back(0); bytes.push_back(0); bytes.push_back(0);
            }
        }
        appendLzw(bytes, indices, minCodeSize);
    }

    void trailer() { bytes.push_back(0x3B); }
};

struct MemReader {
    const uint8_t* data = nullptr;
    size_t len = 0;
    size_t pos = 0;
    size_t maxChunk = 512;
    bool failAtEnd = false;   // a read error where the bytes run out, as a card pulled mid-file gives

    static int read(void* ctx, uint8_t* dst, size_t maxLen) {
        auto* m = static_cast<MemReader*>(ctx);
        if (m->pos >= m->len) return m->failAtEnd ? -1 : 0;
        size_t n = m->len - m->pos;
        if (n > maxLen) n = maxLen;
        if (n > m->maxChunk) n = m->maxChunk;
        std::memcpy(dst, m->data + m->pos, n);
        m->pos += n;
        return static_cast<int>(n);
    }

    mm::GifDecoder::ByteSource source() { return {&read, this}; }
};

struct DummyOwner : mm::MoonModule {};

const uint8_t* pxAt(const std::vector<uint8_t>& rgb, uint16_t w, uint16_t x, uint16_t y) {
    return rgb.data() + (static_cast<size_t>(y) * w + x) * 3u;
}

struct GifHarness {
    DummyOwner owner;
    mm::GifDecoder dec{owner};
    MemReader reader;
    std::vector<uint8_t> canvas;
    mm::GifDecoder::FrameInfo info{};

    GifHarness(const GifBuilder& g, uint16_t w, uint16_t h)
        : reader{g.bytes.data(), g.bytes.size()}, canvas(static_cast<size_t>(w) * h * 3u, 0) {
        REQUIRE(dec.open(reader.source(), 64, 64));
    }
    mm::GifDecoder::FrameStatus next(uint16_t w, uint16_t h) {
        return dec.decodeNextFrame(canvas.data(), w, h, info);
    }
};

}  // namespace

TEST_CASE("GifDecoder decodes a static GIF87a with global color table") {
    GifBuilder g;
    g.header("GIF87a", 2, 2, {255, 0, 0,  0, 255, 0,  0, 0, 255,  255, 255, 0});
    g.frame(0, 0, 2, 2, {0, 1, 2, 3});
    g.trailer();

    GifHarness h(g, 2, 2);
    CHECK(h.dec.width() == 2);
    CHECK(h.dec.height() == 2);
    CHECK(h.dec.workspaceBytes() > 0);

    REQUIRE(h.next(2, 2) == mm::GifDecoder::FrameStatus::Ok);
    CHECK(h.dec.frameCount() == 1);
    CHECK(pxAt(h.canvas, 2, 0, 0)[0] == 255);
    CHECK(pxAt(h.canvas, 2, 1, 0)[1] == 255);
    CHECK(pxAt(h.canvas, 2, 0, 1)[2] == 255);
    CHECK(pxAt(h.canvas, 2, 1, 1)[0] == 255);
    CHECK(pxAt(h.canvas, 2, 1, 1)[1] == 255);

    CHECK(h.next(2, 2) == mm::GifDecoder::FrameStatus::EndOfFile);
    h.dec.close();
    CHECK(h.dec.workspaceBytes() == 0);
}

// Bench (2026-12-22): a looping GIF freed and allocated its 18 KB workspace on every loop, which left a classic ESP32's heap in pieces too small for the network.
TEST_CASE("GifDecoder opened again, as a loop does, keeps its workspace instead of allocating a new one") {
    GifBuilder g;
    g.header("GIF89a", 2, 2, {255, 0, 0,  0, 255, 0});
    g.frame(0, 0, 2, 2, {0, 1, 1, 0});
    g.trailer();
    GifHarness h(g, 2, 2);
    REQUIRE(h.next(2, 2) == mm::GifDecoder::FrameStatus::Ok);
    REQUIRE(h.next(2, 2) == mm::GifDecoder::FrameStatus::EndOfFile);

    struct Refuse { Refuse() { mm::platform::setTestAllocRefusedFrom(1024); } ~Refuse() { mm::platform::setTestAllocRefusedFrom(0); } } refuse;   // a new workspace would be refused
    h.reader.pos = 0;
    REQUIRE(h.dec.open(h.reader.source(), 64, 64));
    CHECK(h.next(2, 2) == mm::GifDecoder::FrameStatus::Ok);
    CHECK(pxAt(h.canvas, 2, 0, 0)[0] == 255);
}

TEST_CASE("GifDecoder parses NETSCAPE2.0 loop count, delays, transparency and sub-frames") {
    GifBuilder g;
    g.header("GIF89a", 4, 4, {0, 0, 0,  200, 10, 20,  10, 220, 30,  30, 40, 240});
    g.netscapeLoop(3);
    g.gce(1, 5);   // 50 ms, keep
    g.frame(0, 0, 4, 4, std::vector<uint8_t>(16, 1));
    g.gce(1, 12, /*hasTrans=*/true, /*transIdx=*/0);   // 120 ms, index 0 transparent
    g.frame(1, 1, 2, 2, {0, 2, 2, 0});
    g.trailer();

    GifHarness h(g, 4, 4);
    REQUIRE(h.next(4, 4) == mm::GifDecoder::FrameStatus::Ok);
    CHECK(h.dec.hasLoopExtension());
    CHECK(h.dec.loopCount() == 3);
    CHECK(h.info.delayMs == 50);
    CHECK(pxAt(h.canvas, 4, 2, 1)[0] == 200);

    REQUIRE(h.next(4, 4) == mm::GifDecoder::FrameStatus::Ok);
    CHECK(h.info.delayMs == 120);
    CHECK(pxAt(h.canvas, 4, 1, 1)[0] == 200);   // transparent: kept frame 1's red
    CHECK(pxAt(h.canvas, 4, 2, 1)[1] == 220);   // opaque: drew frame 2's green
    CHECK(pxAt(h.canvas, 4, 1, 2)[1] == 220);
    CHECK(pxAt(h.canvas, 4, 2, 2)[0] == 200);   // transparent: kept red
}

TEST_CASE("GifDecoder handles local color tables and disposal methods 2 and 3") {
    GifBuilder g;
    // GCT: 0=bg(5,6,7), 1=red(255,0,0), 2=green(0,255,0), 3=blue(0,0,255)
    g.header("GIF89a", 3, 3, {5, 6, 7,  255, 0, 0,  0, 255, 0,  0, 0, 255}, /*bgIdx=*/0);
    // Frame 1: fill red, keep (disposal=1)
    g.gce(1, 4);
    g.frame(0, 0, 3, 3, std::vector<uint8_t>(9, 1));
    // Frame 2: center pixel yellow from LCT, disposal=3 (restore previous)
    g.gce(3, 4);
    g.frame(1, 1, 1, 1, {1}, 2, false, {0, 0, 0,  250, 240, 10});
    // Frame 3: top-left pixel blue, disposal=2 (restore background)
    g.gce(2, 4);
    g.frame(0, 0, 1, 1, {3});
    // Frame 4: bottom-right pixel green, after frame 3's disposal=2 clears (0,0) to bg(5,6,7)
    g.gce(1, 4);
    g.frame(2, 2, 1, 1, {2});
    g.trailer();

    GifHarness h(g, 3, 3);
    auto& dec = h.dec;
    auto& canvas = h.canvas;
    auto& info = h.info;

    const size_t baseMem = dec.workspaceBytes();
    REQUIRE(dec.decodeNextFrame(canvas.data(), 3, 3, info) == mm::GifDecoder::FrameStatus::Ok);
    CHECK(dec.workspaceBytes() == baseMem);   // no disposal-3 buffer allocated yet

    REQUIRE(dec.decodeNextFrame(canvas.data(), 3, 3, info) == mm::GifDecoder::FrameStatus::Ok);
    CHECK(dec.workspaceBytes() > baseMem);    // disposal-3 snapshot allocated on demand
    CHECK(pxAt(canvas, 3, 1, 1)[0] == 250);   // LCT yellow
    CHECK(pxAt(canvas, 3, 1, 1)[1] == 240);

    REQUIRE(dec.decodeNextFrame(canvas.data(), 3, 3, info) == mm::GifDecoder::FrameStatus::Ok);
    CHECK(pxAt(canvas, 3, 1, 1)[0] == 255);   // restored to frame 1's red
    CHECK(pxAt(canvas, 3, 1, 1)[1] == 0);
    CHECK(pxAt(canvas, 3, 0, 0)[2] == 255);   // blue drawn at (0,0)

    REQUIRE(dec.decodeNextFrame(canvas.data(), 3, 3, info) == mm::GifDecoder::FrameStatus::Ok);
    CHECK(pxAt(canvas, 3, 0, 0)[0] == 5);     // disposal=2 cleared (0,0) to bg
    CHECK(pxAt(canvas, 3, 0, 0)[1] == 6);
    CHECK(pxAt(canvas, 3, 0, 0)[2] == 7);
    CHECK(pxAt(canvas, 3, 2, 2)[1] == 255);   // green at (2,2)
}

TEST_CASE("GifDecoder keeps the last frame intact at EOF even when its disposal is 2") {
    auto verifyRetainedAtEof = [](bool twoFrames) {
        GifBuilder g;
        g.header("GIF89a", 2, 2, {0, 0, 0,  255, 0, 0,  0, 255, 0,  0, 0, 255}, /*bgIdx=*/0);
        g.gce(2, 5);
        g.frame(0, 0, 2, 2, {1, 1, 1, 1});
        if (twoFrames) {
            g.gce(2, 5);
            g.frame(0, 0, 2, 2, {2, 2, 2, 2});
        }
        g.trailer();

        GifHarness h(g, 2, 2);
        REQUIRE(h.next(2, 2) == mm::GifDecoder::FrameStatus::Ok);
        CHECK(pxAt(h.canvas, 2, 0, 0)[0] == 255);
        if (twoFrames) {
            REQUIRE(h.next(2, 2) == mm::GifDecoder::FrameStatus::Ok);
            CHECK(pxAt(h.canvas, 2, 0, 0)[1] == 255);
        }
        CHECK(h.next(2, 2) == mm::GifDecoder::FrameStatus::EndOfFile);
        CHECK(pxAt(h.canvas, 2, 0, 0)[twoFrames ? 1 : 0] == 255);
    };
    verifyRetainedAtEof(/*twoFrames=*/false);
    verifyRetainedAtEof(/*twoFrames=*/true);
}

TEST_CASE("GifDecoder decodes interlaced images and multi-bit LZW across 1-byte reads") {
    constexpr uint16_t kW = 16, kH = 10;
    std::vector<uint8_t> pal(256 * 3, 0);
    for (int i = 0; i < 64; i++) {
        pal[static_cast<size_t>(i) * 3u + 0] = static_cast<uint8_t>(i * 4);
        pal[static_cast<size_t>(i) * 3u + 1] = static_cast<uint8_t>(255 - i * 4);
        pal[static_cast<size_t>(i) * 3u + 2] = static_cast<uint8_t>((i * 7) & 0xFF);
    }

    // Build pixel values per row, then emit in GIF 4-pass interlace order.
    static constexpr uint8_t kPassStart[4] = {0, 4, 2, 1};
    static constexpr uint8_t kPassStep[4]  = {8, 8, 4, 2};
    std::vector<uint8_t> interlacedIndices;
    for (int p = 0; p < 4; p++) {
        for (uint16_t y = kPassStart[p]; y < kH; y = static_cast<uint16_t>(y + kPassStep[p])) {
            for (uint16_t x = 0; x < kW; x++) {
                interlacedIndices.push_back(static_cast<uint8_t>((y * 5 + x) % 64));
            }
        }
    }

    GifBuilder g;
    g.header("GIF89a", kW, kH, pal);
    g.frame(0, 0, kW, kH, interlacedIndices, /*minCodeSize=*/6, /*interlaced=*/true);
    g.trailer();

    DummyOwner owner;
    mm::GifDecoder dec(owner);
    MemReader r{g.bytes.data(), g.bytes.size(), 0, /*maxChunk=*/1};   // 1 byte per read
    REQUIRE(dec.open(r.source(), 64, 64));

    std::vector<uint8_t> canvas(static_cast<size_t>(kW) * kH * 3u, 0);
    mm::GifDecoder::FrameInfo info{};
    REQUIRE(dec.decodeNextFrame(canvas.data(), kW, kH, info) == mm::GifDecoder::FrameStatus::Ok);
    for (uint16_t y = 0; y < kH; y++) {
        for (uint16_t x = 0; x < kW; x++) {
            const uint8_t idx = static_cast<uint8_t>((y * 5 + x) % 64);
            const uint8_t* p = pxAt(canvas, kW, x, y);
            CHECK(p[0] == static_cast<uint8_t>(idx * 4));
            CHECK(p[1] == static_cast<uint8_t>(255 - idx * 4));
            CHECK(p[2] == static_cast<uint8_t>((idx * 7) & 0xFF));
        }
    }
}

TEST_CASE("GifDecoder rejects invalid, oversized, and truncated streams cleanly") {
    DummyOwner owner;
    mm::GifDecoder dec(owner);

    // Bad magic
    const uint8_t badMagic[13] = {'P', 'N', 'G', '8', '9', 'a', 4, 0, 4, 0, 0, 0, 0};
    MemReader r1{badMagic, sizeof(badMagic)};
    CHECK_FALSE(dec.open(r1.source(), 64, 64));
    CHECK(dec.workspaceBytes() == 0);
    REQUIRE(dec.error() != nullptr);

    // Oversized
    GifBuilder big;
    big.header("GIF89a", 600, 100, {0, 0, 0, 255, 255, 255});
    MemReader r2{big.bytes.data(), big.bytes.size()};
    CHECK_FALSE(dec.open(r2.source(), 512, 512));
    CHECK(dec.workspaceBytes() == 0);

    // Truncated mid-LZW
    GifBuilder trunc;
    trunc.header("GIF89a", 4, 4, {0, 0, 0, 255, 0, 0});
    trunc.frame(0, 0, 4, 4, std::vector<uint8_t>(16, 1));
    trunc.bytes.resize(trunc.bytes.size() - 3);   // chop off sub-block terminator and trailer
    MemReader r3{trunc.bytes.data(), trunc.bytes.size()};
    REQUIRE(dec.open(r3.source(), 64, 64));
    std::vector<uint8_t> canvas(4u * 4u * 3u, 0);
    mm::GifDecoder::FrameInfo info{};
    CHECK(dec.decodeNextFrame(canvas.data(), 4, 4, info) == mm::GifDecoder::FrameStatus::Error);
    dec.close();
    CHECK(dec.workspaceBytes() == 0);
}

// A Graphic Control Extension applies to the next graphic, and a Plain Text block is one: the image after it is drawn opaque, as a decoder that left the control pending would not.
TEST_CASE("GifDecoder gives a Plain Text block its control extension, and the next image none") {
    GifBuilder g;
    g.header("GIF89a", 2, 2, {0, 0, 0,  200, 10, 20});
    g.gce(1, 5, /*hasTrans=*/true, /*transIdx=*/1);   // index 1 transparent, for the text
    g.bytes.insert(g.bytes.end(), {0x21, 0x01, 12, 0, 0, 0, 0, 2, 0, 2, 0, 1, 1, 1, 0, 1, 'A', 0});
    g.frame(0, 0, 2, 2, {1, 1, 1, 1});
    g.trailer();

    GifHarness h(g, 2, 2);
    REQUIRE(h.next(2, 2) == mm::GifDecoder::FrameStatus::Ok);
    CHECK(h.info.hasDelay == false);              // the delay went with the text too
    CHECK(pxAt(h.canvas, 2, 0, 0)[0] == 200);     // index 1 drawn, not skipped as transparent
    CHECK(pxAt(h.canvas, 2, 1, 1)[0] == 200);
}

// A frame placed wholly beside the canvas and disposed to background leaves the canvas as it is, and the frames after it decode as usual.
TEST_CASE("GifDecoder disposes a frame placed outside the canvas and decodes on") {
    GifBuilder g;
    g.header("GIF89a", 3, 1, {0, 0, 0,  10, 220, 30});
    g.gce(2, 1);
    g.frame(600, 0, 1, 1, {1});   // left of 600 on a canvas 3 wide
    g.gce(1, 1);
    g.frame(0, 0, 3, 1, {1, 1, 1});
    g.trailer();

    GifHarness h(g, 3, 1);
    CHECK(h.next(3, 1) == mm::GifDecoder::FrameStatus::Ok);
    CHECK(h.next(3, 1) == mm::GifDecoder::FrameStatus::Ok);
    for (uint16_t x = 0; x < 3; x++) CHECK(pxAt(h.canvas, 3, x, 0)[1] == 220);
}

// A stream that ends after a frame is the end of the animation; a read that fails there is an error, so a source reports it instead of a still picture.
TEST_CASE("GifDecoder reports a failed read after a frame as an error, and the end of the bytes as the end") {
    GifBuilder g;
    g.header("GIF89a", 2, 2, {0, 0, 0,  200, 10, 20});
    g.frame(0, 0, 2, 2, {1, 1, 1, 1});   // no trailer: the bytes end at the frame

    GifHarness ends(g, 2, 2);
    REQUIRE(ends.next(2, 2) == mm::GifDecoder::FrameStatus::Ok);
    CHECK(ends.next(2, 2) == mm::GifDecoder::FrameStatus::EndOfFile);

    GifHarness fails(g, 2, 2);
    fails.reader.failAtEnd = true;
    REQUIRE(fails.next(2, 2) == mm::GifDecoder::FrameStatus::Ok);
    CHECK(fails.next(2, 2) == mm::GifDecoder::FrameStatus::Error);
    REQUIRE(fails.dec.error() != nullptr);
    CHECK(std::string(fails.dec.error()) == "GIF read failed");
}
