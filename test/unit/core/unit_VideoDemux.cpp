/// @module VideoDemux

/// Pure-core streaming container demuxer tests: PPM P6 fixture, raw MJPEG, and RIFF AVI (MJPEG).

#include "doctest.h"
#include "media_test_helpers.h"
#include "../source_tree.h"
#include "core/module/MoonModule.h"
#include "core/util/VideoDemux.h"

#include <cstdint>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>

namespace {

struct DummyModule final : mm::MoonModule {
    mm::ModuleRole role() const MM_NONBLOCKING override { return mm::ModuleRole::Service; }
    void defineControls() override {}
};

struct MemReader {
    const uint8_t* data = nullptr;
    size_t len = 0;
    size_t pos = 0;
    size_t maxChunk = 64;
    static int read(void* ctx, uint8_t* dst, size_t maxLen) {
        auto* r = static_cast<MemReader*>(ctx);
        if (r->pos >= r->len) return 0;
        size_t take = r->len - r->pos;
        if (take > maxLen) take = maxLen;
        if (take > r->maxChunk) take = r->maxChunk;
        std::memcpy(dst, r->data + r->pos, take);
        r->pos += take;
        return static_cast<int>(take);
    }
    mm::VideoDemux::ByteSource source() { return {&read, this}; }
};

void pushU32Le(std::vector<uint8_t>& v, uint32_t x) {
    v.push_back(static_cast<uint8_t>(x & 0xFFu));
    v.push_back(static_cast<uint8_t>((x >> 8) & 0xFFu));
    v.push_back(static_cast<uint8_t>((x >> 16) & 0xFFu));
    v.push_back(static_cast<uint8_t>((x >> 24) & 0xFFu));
}

void pushFourcc(std::vector<uint8_t>& v, const char s[4]) {
    v.insert(v.end(), s, s + 4);
}

std::vector<uint8_t> makePpmFrame(uint16_t w, uint16_t h, uint8_t r, uint8_t g, uint8_t b, bool withComment = false) {
    return mm::test::makeSolidPpmFrame(w, h, r, g, b, withComment);
}

// Synthetic JPEG byte sequence (SOI + APP0 containing an embedded FF D9 decoy + SOS + EOI).
std::vector<uint8_t> makeFakeJpeg(uint8_t tag, bool withDecoyEoi = false) {
    std::vector<uint8_t> j = {0xFF, 0xD8};
    if (withDecoyEoi) {
        // APP0 length = 6 (2 len + 4 payload containing FF D9 decoy)
        j.insert(j.end(), {0xFF, 0xE0, 0x00, 0x06, 0xFF, 0xD9, 0x11, 0x22});
    }
    // SOS length = 4 (2 len + 2 payload), entropy byte `tag`, EOI
    j.insert(j.end(), {0xFF, 0xDA, 0x00, 0x04, 0x01, 0x00, tag, 0xFF, 0xD9});
    return j;
}

std::vector<uint8_t> makeAvi(const char codec[4], uint32_t usPerFrame,
                             const std::vector<std::vector<uint8_t>>& frames) {
    // avih (56 bytes)
    std::vector<uint8_t> avih(56, 0);
    avih[0] = static_cast<uint8_t>(usPerFrame & 0xFFu);
    avih[1] = static_cast<uint8_t>((usPerFrame >> 8) & 0xFFu);
    avih[2] = static_cast<uint8_t>((usPerFrame >> 16) & 0xFFu);
    avih[3] = static_cast<uint8_t>((usPerFrame >> 24) & 0xFFu);
    avih[32] = 16;   // width
    avih[36] = 12;   // height

    // strh (56 bytes)
    std::vector<uint8_t> strh(56, 0);
    std::memcpy(strh.data(), "vids", 4);
    std::memcpy(strh.data() + 4, codec, 4);

    // LIST strl
    std::vector<uint8_t> strl;
    pushFourcc(strl, "strl");
    pushFourcc(strl, "strh");
    pushU32Le(strl, static_cast<uint32_t>(strh.size()));
    strl.insert(strl.end(), strh.begin(), strh.end());

    // LIST hdrl
    std::vector<uint8_t> hdrl;
    pushFourcc(hdrl, "hdrl");
    pushFourcc(hdrl, "avih");
    pushU32Le(hdrl, static_cast<uint32_t>(avih.size()));
    hdrl.insert(hdrl.end(), avih.begin(), avih.end());
    pushFourcc(hdrl, "LIST");
    pushU32Le(hdrl, static_cast<uint32_t>(strl.size()));
    hdrl.insert(hdrl.end(), strl.begin(), strl.end());

    // LIST movi (interleave an audio chunk to verify it is skipped)
    std::vector<uint8_t> movi;
    pushFourcc(movi, "movi");
    pushFourcc(movi, "01wb");
    pushU32Le(movi, 3);
    movi.insert(movi.end(), {1, 2, 3, 0});   // odd size + pad
    for (const auto& f : frames) {
        pushFourcc(movi, "00dc");
        pushU32Le(movi, static_cast<uint32_t>(f.size()));
        movi.insert(movi.end(), f.begin(), f.end());
        if (f.size() & 1u) movi.push_back(0);
    }

    std::vector<uint8_t> body;
    pushFourcc(body, "AVI ");
    pushFourcc(body, "LIST");
    pushU32Le(body, static_cast<uint32_t>(hdrl.size()));
    body.insert(body.end(), hdrl.begin(), hdrl.end());
    pushFourcc(body, "LIST");
    pushU32Le(body, static_cast<uint32_t>(movi.size()));
    body.insert(body.end(), movi.begin(), movi.end());

    std::vector<uint8_t> riff;
    pushFourcc(riff, "RIFF");
    pushU32Le(riff, static_cast<uint32_t>(body.size()));
    riff.insert(riff.end(), body.begin(), body.end());
    return riff;
}

}  // namespace

TEST_CASE("VideoDemux infers container format from extension case-insensitively") {
    CHECK(mm::VideoDemux::formatFromPath("/v/clip.ppm") == mm::VideoDemux::Format::Ppm);
    CHECK(mm::VideoDemux::formatFromPath("/v/CLIP.MJPEG") == mm::VideoDemux::Format::Mjpeg);
    CHECK(mm::VideoDemux::formatFromPath("/v/clip.mjpg") == mm::VideoDemux::Format::Mjpeg);
    CHECK(mm::VideoDemux::formatFromPath("/v/clip.AVI") == mm::VideoDemux::Format::Avi);
    CHECK(mm::VideoDemux::formatFromPath("/v/clip.mp4") == mm::VideoDemux::Format::Unknown);
    CHECK(mm::VideoDemux::formatFromPath("/v/clip.M4V") == mm::VideoDemux::Format::Unknown);
    CHECK(mm::VideoDemux::formatFromPath("/v/clip.webm") == mm::VideoDemux::Format::Unknown);
}

TEST_CASE("VideoDemux decodes multi-frame binary P6 PPM with comments and downscaling") {
    DummyModule owner;
    auto stream = makePpmFrame(8, 6, 200, 30, 40, true);
    auto f2 = makePpmFrame(8, 6, 10, 210, 50, false);
    stream.insert(stream.end(), f2.begin(), f2.end());

    MemReader reader{stream.data(), stream.size(), 0, 17};
    mm::VideoDemux demux(owner);
    REQUIRE(demux.open(reader.source(), mm::VideoDemux::Format::Ppm));

    uint8_t rgb[4 * 3 * 3] = {};
    mm::VideoDemux::Frame info{};
    REQUIRE(demux.readNextFrame(rgb, 4, 3, info) == mm::VideoDemux::FrameStatus::Ok);
    CHECK(info.payload == mm::VideoDemux::FramePayload::RgbReady);
    CHECK(info.width == 4);
    CHECK(info.height == 3);
    CHECK(rgb[0] == 200);
    CHECK(rgb[1] == 30);
    CHECK(rgb[2] == 40);

    REQUIRE(demux.readNextFrame(rgb, 4, 3, info) == mm::VideoDemux::FrameStatus::Ok);
    CHECK(rgb[0] == 10);
    CHECK(rgb[1] == 210);
    CHECK(rgb[2] == 50);

    CHECK(demux.readNextFrame(rgb, 4, 3, info) == mm::VideoDemux::FrameStatus::EndOfFile);
    CHECK(demux.frameCount() == 2);

    demux.close();
    CHECK(demux.workspaceBytes() == 0);
}

namespace {

void expectJpegPair(mm::VideoDemux& demux, const std::vector<uint8_t>& j1, const std::vector<uint8_t>& j2) {
    mm::VideoDemux::Frame f{};
    REQUIRE(demux.readNextFrame(nullptr, 0, 0, f) == mm::VideoDemux::FrameStatus::Ok);
    REQUIRE(f.payload == mm::VideoDemux::FramePayload::JpegBytes);
    REQUIRE(f.jpegLen == j1.size());
    CHECK(std::memcmp(f.jpeg, j1.data(), j1.size()) == 0);

    REQUIRE(demux.readNextFrame(nullptr, 0, 0, f) == mm::VideoDemux::FrameStatus::Ok);
    REQUIRE(f.jpegLen == j2.size());
    CHECK(std::memcmp(f.jpeg, j2.data(), j2.size()) == 0);

    CHECK(demux.readNextFrame(nullptr, 0, 0, f) == mm::VideoDemux::FrameStatus::EndOfFile);
}

}  // namespace

TEST_CASE("VideoDemux scans concatenated MJPEG frames while skipping decoy EOI inside APP0") {
    DummyModule owner;
    auto j1 = makeFakeJpeg(0xAA, /*withDecoyEoi=*/true);
    auto j2 = makeFakeJpeg(0xBB, /*withDecoyEoi=*/false);
    std::vector<uint8_t> stream = j1;
    stream.insert(stream.end(), j2.begin(), j2.end());

    MemReader reader{stream.data(), stream.size(), 0, 7};
    mm::VideoDemux demux(owner);
    REQUIRE(demux.open(reader.source(), mm::VideoDemux::Format::Mjpeg));
    expectJpegPair(demux, j1, j2);
    demux.close();
    CHECK(demux.workspaceBytes() == 0);
}

TEST_CASE("VideoDemux preserves leading bytes when raw MJPEG frame grows past 8 KB") {
    DummyModule owner;
    std::vector<uint8_t> big = {0xFF, 0xD8, 0xFF, 0xE0, 0x00, 0x06, 0x12, 0x34, 0x56, 0x78,
                                0xFF, 0xDA, 0x00, 0x04, 0x01, 0x00};
    big.insert(big.end(), 10000u, 0x5A);
    big.push_back(0xFF);
    big.push_back(0xD9);

    MemReader reader{big.data(), big.size(), 0, 512};
    mm::VideoDemux demux(owner);
    REQUIRE(demux.open(reader.source(), mm::VideoDemux::Format::Mjpeg));

    mm::VideoDemux::Frame f{};
    REQUIRE(demux.readNextFrame(nullptr, 0, 0, f) == mm::VideoDemux::FrameStatus::Ok);
    REQUIRE(f.payload == mm::VideoDemux::FramePayload::JpegBytes);
    REQUIRE(f.jpegLen == big.size());
    CHECK(f.jpeg[0] == 0xFF);
    CHECK(f.jpeg[1] == 0xD8);
    CHECK(std::memcmp(f.jpeg, big.data(), big.size()) == 0);
    CHECK(demux.readNextFrame(nullptr, 0, 0, f) == mm::VideoDemux::FrameStatus::EndOfFile);
    demux.close();
}

TEST_CASE("VideoDemux parses RIFF AVI MJPEG stream, reads FPS, skips audio, and rejects non-MJPEG AVI") {
    DummyModule owner;
    auto j1 = makeFakeJpeg(0x11);
    auto j2 = makeFakeJpeg(0x22);
    auto avi = makeAvi("MJPG", 33333, {j1, j2});

    MemReader reader{avi.data(), avi.size(), 0, 29};
    mm::VideoDemux demux(owner);
    REQUIRE(demux.open(reader.source(), mm::VideoDemux::Format::Avi));
    CHECK(demux.nativeFps() == 30);
    CHECK(demux.width() == 16);
    CHECK(demux.height() == 12);
    expectJpegPair(demux, j1, j2);

    auto badAvi = makeAvi("H264", 40000, {j1});
    MemReader badReader{badAvi.data(), badAvi.size(), 0, 64};
    CHECK_FALSE(demux.open(badReader.source(), mm::VideoDemux::Format::Avi));
    REQUIRE(demux.error() != nullptr);
    CHECK(std::string(demux.error()).find("MJPEG") != std::string::npos);
}

TEST_CASE("VideoDemux verifies shipped Waveshare AVI MJPEG sample video") {
    if (!mm::sourceTreePresent()) return;

    const auto path = mm::sourceRoot() / "test" / "fixtures" / "videos" / "waveshare_hub_128x128_mjpeg.avi";
    std::ifstream f(path, std::ios::binary);
    REQUIRE(f.good());
    std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    CHECK(bytes.size() < 256u * 1024u);

    DummyModule owner;
    mm::VideoDemux demux(owner);
    MemReader reader{bytes.data(), bytes.size(), 0, 512};
    REQUIRE(demux.open(reader.source(), mm::VideoDemux::Format::Avi));
    CHECK(demux.width() == 128);
    CHECK(demux.height() == 128);
    CHECK(demux.nativeFps() == 20);

    uint32_t count = 0;
    mm::VideoDemux::Frame frame{};
    while (demux.readNextFrame(nullptr, 0, 0, frame) == mm::VideoDemux::FrameStatus::Ok) {
        REQUIRE(frame.payload == mm::VideoDemux::FramePayload::JpegBytes);
        REQUIRE(frame.jpegLen >= 4);
        CHECK(frame.jpeg[0] == 0xFF);
        CHECK(frame.jpeg[1] == 0xD8);
        count++;
    }
    CHECK(count == 40);
    demux.close();
    CHECK(demux.workspaceBytes() == 0);
}
