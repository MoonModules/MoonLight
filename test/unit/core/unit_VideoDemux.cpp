/// @module VideoDemux

/// Pure-core streaming container demuxer tests: PPM P6, raw MJPEG, RIFF AVI (MJPEG), and faststart ISO-BMFF MP4.

#include "doctest.h"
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

void pushU32Be(std::vector<uint8_t>& v, uint32_t x) {
    v.push_back(static_cast<uint8_t>((x >> 24) & 0xFFu));
    v.push_back(static_cast<uint8_t>((x >> 16) & 0xFFu));
    v.push_back(static_cast<uint8_t>((x >> 8) & 0xFFu));
    v.push_back(static_cast<uint8_t>(x & 0xFFu));
}

void pushU32Le(std::vector<uint8_t>& v, uint32_t x) {
    v.push_back(static_cast<uint8_t>(x & 0xFFu));
    v.push_back(static_cast<uint8_t>((x >> 8) & 0xFFu));
    v.push_back(static_cast<uint8_t>((x >> 16) & 0xFFu));
    v.push_back(static_cast<uint8_t>((x >> 24) & 0xFFu));
}

void pushFourcc(std::vector<uint8_t>& v, const char s[4]) {
    v.insert(v.end(), s, s + 4);
}

std::vector<uint8_t> makeBox(const char type[4], const std::vector<uint8_t>& body) {
    std::vector<uint8_t> out;
    pushU32Be(out, static_cast<uint32_t>(8 + body.size()));
    pushFourcc(out, type);
    out.insert(out.end(), body.begin(), body.end());
    return out;
}

std::vector<uint8_t> makePpmFrame(uint16_t w, uint16_t h, uint8_t r, uint8_t g, uint8_t b, bool withComment = false) {
    std::string hdr = "P6\n";
    if (withComment) hdr += "# test frame\n";
    hdr += std::to_string(w) + " " + std::to_string(h) + "\n255\n";
    std::vector<uint8_t> out(hdr.begin(), hdr.end());
    for (size_t i = 0; i < static_cast<size_t>(w) * h; i++) {
        out.push_back(r);
        out.push_back(g);
        out.push_back(b);
    }
    return out;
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

std::vector<uint8_t> makeFaststartMp4(const char codec[4], uint32_t timescale, uint32_t delta,
                                      const std::vector<std::vector<uint8_t>>& frames) {
    // ftyp
    std::vector<uint8_t> ftypBody;
    pushFourcc(ftypBody, "isom");
    pushU32Be(ftypBody, 0);
    auto ftyp = makeBox("ftyp", ftypBody);

    // mdhd v0
    std::vector<uint8_t> mdhdBody(20, 0);
    mdhdBody[12] = static_cast<uint8_t>((timescale >> 24) & 0xFFu);
    mdhdBody[13] = static_cast<uint8_t>((timescale >> 16) & 0xFFu);
    mdhdBody[14] = static_cast<uint8_t>((timescale >> 8) & 0xFFu);
    mdhdBody[15] = static_cast<uint8_t>(timescale & 0xFFu);
    auto mdhd = makeBox("mdhd", mdhdBody);

    // hdlr (vide)
    std::vector<uint8_t> hdlrBody(24, 0);
    std::memcpy(hdlrBody.data() + 8, "vide", 4);
    auto hdlr = makeBox("hdlr", hdlrBody);

    // stsd
    std::vector<uint8_t> stsdBody;
    pushU32Be(stsdBody, 0);   // ver/flags
    pushU32Be(stsdBody, 1);   // entry_count
    std::vector<uint8_t> entry(36, 0);
    entry[3] = 36;
    std::memcpy(entry.data() + 4, codec, 4);
    entry[32] = 0; entry[33] = 32;   // width = 32
    entry[34] = 0; entry[35] = 24;   // height = 24
    stsdBody.insert(stsdBody.end(), entry.begin(), entry.end());
    auto stsd = makeBox("stsd", stsdBody);

    // stts
    std::vector<uint8_t> sttsBody;
    pushU32Be(sttsBody, 0);
    pushU32Be(sttsBody, 1);
    pushU32Be(sttsBody, static_cast<uint32_t>(frames.size()));
    pushU32Be(sttsBody, delta);
    auto stts = makeBox("stts", sttsBody);

    // stsz
    std::vector<uint8_t> stszBody;
    pushU32Be(stszBody, 0);
    pushU32Be(stszBody, 0);
    pushU32Be(stszBody, static_cast<uint32_t>(frames.size()));
    for (const auto& f : frames) pushU32Be(stszBody, static_cast<uint32_t>(f.size()));
    auto stsz = makeBox("stsz", stszBody);

    // stsc: 1 chunk holding all samples
    std::vector<uint8_t> stscBody;
    pushU32Be(stscBody, 0);
    pushU32Be(stscBody, 1);
    pushU32Be(stscBody, 1);
    pushU32Be(stscBody, static_cast<uint32_t>(frames.size()));
    pushU32Be(stscBody, 1);
    auto stsc = makeBox("stsc", stscBody);

    auto buildWithOffset = [&](uint32_t mdatPayloadOffset) {
        std::vector<uint8_t> stcoBody;
        pushU32Be(stcoBody, 0);
        pushU32Be(stcoBody, 1);
        pushU32Be(stcoBody, mdatPayloadOffset);
        auto stco = makeBox("stco", stcoBody);

        std::vector<uint8_t> stblBody;
        for (const auto* b : {&stsd, &stts, &stsz, &stsc, &stco}) {
            stblBody.insert(stblBody.end(), b->begin(), b->end());
        }
        auto minf = makeBox("minf", makeBox("stbl", stblBody));
        std::vector<uint8_t> mdiaBody;
        mdiaBody.insert(mdiaBody.end(), mdhd.begin(), mdhd.end());
        mdiaBody.insert(mdiaBody.end(), hdlr.begin(), hdlr.end());
        mdiaBody.insert(mdiaBody.end(), minf.begin(), minf.end());
        auto moov = makeBox("moov", makeBox("trak", makeBox("mdia", mdiaBody)));
        return moov;
    };

    auto moovDraft = buildWithOffset(0);
    const uint32_t mdatPayloadOffset = static_cast<uint32_t>(ftyp.size() + moovDraft.size() + 8u);
    auto moov = buildWithOffset(mdatPayloadOffset);

    std::vector<uint8_t> mdatBody;
    for (const auto& f : frames) mdatBody.insert(mdatBody.end(), f.begin(), f.end());
    auto mdat = makeBox("mdat", mdatBody);

    std::vector<uint8_t> out;
    out.insert(out.end(), ftyp.begin(), ftyp.end());
    out.insert(out.end(), moov.begin(), moov.end());
    out.insert(out.end(), mdat.begin(), mdat.end());
    return out;
}

}  // namespace

TEST_CASE("VideoDemux infers container format from extension case-insensitively") {
    CHECK(mm::VideoDemux::formatFromPath("/v/clip.ppm") == mm::VideoDemux::Format::Ppm);
    CHECK(mm::VideoDemux::formatFromPath("/v/CLIP.MJPEG") == mm::VideoDemux::Format::Mjpeg);
    CHECK(mm::VideoDemux::formatFromPath("/v/clip.mjpg") == mm::VideoDemux::Format::Mjpeg);
    CHECK(mm::VideoDemux::formatFromPath("/v/clip.AVI") == mm::VideoDemux::Format::Avi);
    CHECK(mm::VideoDemux::formatFromPath("/v/clip.mp4") == mm::VideoDemux::Format::Mp4);
    CHECK(mm::VideoDemux::formatFromPath("/v/clip.M4V") == mm::VideoDemux::Format::Mp4);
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

TEST_CASE("VideoDemux scans concatenated MJPEG frames while skipping decoy EOI inside APP0") {
    DummyModule owner;
    auto j1 = makeFakeJpeg(0xAA, /*withDecoyEoi=*/true);
    auto j2 = makeFakeJpeg(0xBB, /*withDecoyEoi=*/false);
    std::vector<uint8_t> stream = j1;
    stream.insert(stream.end(), j2.begin(), j2.end());

    MemReader reader{stream.data(), stream.size(), 0, 7};
    mm::VideoDemux demux(owner);
    REQUIRE(demux.open(reader.source(), mm::VideoDemux::Format::Mjpeg));

    mm::VideoDemux::Frame f{};
    REQUIRE(demux.readNextFrame(nullptr, 0, 0, f) == mm::VideoDemux::FrameStatus::Ok);
    REQUIRE(f.payload == mm::VideoDemux::FramePayload::JpegBytes);
    REQUIRE(f.jpegLen == j1.size());
    CHECK(std::memcmp(f.jpeg, j1.data(), j1.size()) == 0);

    REQUIRE(demux.readNextFrame(nullptr, 0, 0, f) == mm::VideoDemux::FrameStatus::Ok);
    REQUIRE(f.jpegLen == j2.size());
    CHECK(std::memcmp(f.jpeg, j2.data(), j2.size()) == 0);

    CHECK(demux.readNextFrame(nullptr, 0, 0, f) == mm::VideoDemux::FrameStatus::EndOfFile);
    demux.close();
    CHECK(demux.workspaceBytes() == 0);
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

    mm::VideoDemux::Frame f{};
    REQUIRE(demux.readNextFrame(nullptr, 0, 0, f) == mm::VideoDemux::FrameStatus::Ok);
    REQUIRE(f.jpegLen == j1.size());
    CHECK(std::memcmp(f.jpeg, j1.data(), j1.size()) == 0);

    REQUIRE(demux.readNextFrame(nullptr, 0, 0, f) == mm::VideoDemux::FrameStatus::Ok);
    REQUIRE(f.jpegLen == j2.size());
    CHECK(std::memcmp(f.jpeg, j2.data(), j2.size()) == 0);

    CHECK(demux.readNextFrame(nullptr, 0, 0, f) == mm::VideoDemux::FrameStatus::EndOfFile);

    auto badAvi = makeAvi("H264", 40000, {j1});
    MemReader badReader{badAvi.data(), badAvi.size(), 0, 64};
    CHECK_FALSE(demux.open(badReader.source(), mm::VideoDemux::Format::Avi));
    REQUIRE(demux.error() != nullptr);
    CHECK(std::string(demux.error()).find("MJPEG") != std::string::npos);
}

TEST_CASE("VideoDemux plays faststart MJPEG MP4 and gives clear diagnostics for H.264/HEVC/non-faststart MP4") {
    DummyModule owner;
    auto j1 = makeFakeJpeg(0x41);
    auto j2 = makeFakeJpeg(0x42);
    auto mp4 = makeFaststartMp4("jpeg", 30000, 1001, {j1, j2});

    MemReader reader{mp4.data(), mp4.size(), 0, 31};
    mm::VideoDemux demux(owner);
    REQUIRE(demux.open(reader.source(), mm::VideoDemux::Format::Mp4));
    CHECK(demux.nativeFps() == 30);
    CHECK(demux.width() == 32);
    CHECK(demux.height() == 24);

    mm::VideoDemux::Frame f{};
    REQUIRE(demux.readNextFrame(nullptr, 0, 0, f) == mm::VideoDemux::FrameStatus::Ok);
    REQUIRE(f.jpegLen == j1.size());
    CHECK(std::memcmp(f.jpeg, j1.data(), j1.size()) == 0);

    REQUIRE(demux.readNextFrame(nullptr, 0, 0, f) == mm::VideoDemux::FrameStatus::Ok);
    REQUIRE(f.jpegLen == j2.size());
    CHECK(std::memcmp(f.jpeg, j2.data(), j2.size()) == 0);

    CHECK(demux.readNextFrame(nullptr, 0, 0, f) == mm::VideoDemux::FrameStatus::EndOfFile);
    demux.close();
    CHECK(demux.workspaceBytes() == 0);

    // H.264 MP4 diagnostic
    auto h264 = makeFaststartMp4("avc1", 30000, 1001, {j1});
    MemReader rH264{h264.data(), h264.size(), 0, 64};
    CHECK_FALSE(demux.open(rH264.source(), mm::VideoDemux::Format::Mp4));
    REQUIRE(demux.error() != nullptr);
    CHECK(std::string(demux.error()).find("H.264") != std::string::npos);

    // HEVC MP4 diagnostic
    auto hevc = makeFaststartMp4("hvc1", 30000, 1001, {j1});
    MemReader rHevc{hevc.data(), hevc.size(), 0, 64};
    CHECK_FALSE(demux.open(rHevc.source(), mm::VideoDemux::Format::Mp4));
    REQUIRE(demux.error() != nullptr);
    CHECK(std::string(demux.error()).find("HEVC") != std::string::npos);

    // Non-faststart MP4 (mdat before moov)
    std::vector<uint8_t> nonFast;
    auto ftyp = makeBox("ftyp", {'i', 's', 'o', 'm', 0, 0, 0, 0});
    auto mdat = makeBox("mdat", {1, 2, 3, 4});
    nonFast.insert(nonFast.end(), ftyp.begin(), ftyp.end());
    nonFast.insert(nonFast.end(), mdat.begin(), mdat.end());
    MemReader rNonFast{nonFast.data(), nonFast.size(), 0, 64};
    CHECK_FALSE(demux.open(rNonFast.source(), mm::VideoDemux::Format::Mp4));
    REQUIRE(demux.error() != nullptr);
    CHECK(std::string(demux.error()).find("faststart") != std::string::npos);
}

TEST_CASE("VideoDemux verifies shipped ESP32-S3, MatrixPortal S3, and Waveshare sample videos") {
    if (!mm::sourceTreePresent()) return;

    const auto dir = mm::sourceRoot() / "test" / "fixtures" / "videos";
    auto readFile = [&](const char* name) {
        std::ifstream f(dir / name, std::ios::binary);
        REQUIRE_MESSAGE(f.good(), name);
        std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
        CHECK(bytes.size() < 256u * 1024u);  // fits LittleFS upload cap
        return bytes;
    };

    DummyModule owner;
    mm::VideoDemux demux(owner);

    struct Expect {
        const char* file;
        mm::VideoDemux::Format fmt;
        uint16_t width;
        uint16_t height;
        uint16_t fps;
        uint32_t frames;
    };
    const Expect playable[] = {
        {"esp32s3_plasma_64x64_mjpeg.mp4", mm::VideoDemux::Format::Mp4, 64, 64, 15, 36},
        {"matrixportal_s3_128x128_mjpeg.mp4", mm::VideoDemux::Format::Mp4, 128, 128, 15, 36},
        {"waveshare_hub_128x128_mjpeg.mp4", mm::VideoDemux::Format::Mp4, 128, 128, 20, 40},
        {"waveshare_hub_128x128_mjpeg.avi", mm::VideoDemux::Format::Avi, 128, 128, 20, 40},
    };
    for (const auto& e : playable) {
        const auto bytes = readFile(e.file);
        MemReader reader{bytes.data(), bytes.size(), 0, 512};
        REQUIRE_MESSAGE(demux.open(reader.source(), e.fmt), e.file);
        CHECK(demux.width() == e.width);
        CHECK(demux.height() == e.height);
        CHECK(demux.nativeFps() == e.fps);

        uint32_t count = 0;
        mm::VideoDemux::Frame frame{};
        while (demux.readNextFrame(nullptr, 0, 0, frame) == mm::VideoDemux::FrameStatus::Ok) {
            REQUIRE(frame.payload == mm::VideoDemux::FramePayload::JpegBytes);
            REQUIRE(frame.jpegLen >= 4);
            CHECK(frame.jpeg[0] == 0xFF);
            CHECK(frame.jpeg[1] == 0xD8);
            count++;
        }
        CHECK(count == e.frames);
        demux.close();
        CHECK(demux.workspaceBytes() == 0);
    }

    // H.264 sample is rejected cleanly by the embedded demuxer with an actionable hint
    const auto h264Bytes = readFile("host_h264_128x128.mp4");
    MemReader h264Reader{h264Bytes.data(), h264Bytes.size(), 0, 512};
    CHECK_FALSE(demux.open(h264Reader.source(), mm::VideoDemux::Format::Mp4));
    REQUIRE(demux.error() != nullptr);
    CHECK(std::string(demux.error()).find("H.264") != std::string::npos);
}
