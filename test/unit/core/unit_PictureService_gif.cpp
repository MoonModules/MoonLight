/// @module PictureService
/// @also GifDecoder

/// Animated GIF playback through PictureService's source registry and multi-channel demand gating.

#include "doctest.h"
#include "core/module/Scheduler.h"
#include "core/services/PictureService.h"
#include "core/services/picture/GifSource.h"
#include "platform/platform_clock.h"   // setTestNowMs
#include "platform/platform_fs.h"      // fsSetRoot, fsMount, fsWriteAtomic
#include "unit/system_temp_dir.h"

#include <cstdint>
#include <cstring>
#include <filesystem>
#include <string>
#include <vector>

namespace {

// Build a minimal valid uncompressed-LZW (clear+indices+eoi, minCodeSize=2) GIF89a with 1 or 2 solid frames.
std::vector<uint8_t> makeSolidGif(uint16_t w, uint16_t h,
                                  const uint8_t c0[3], const uint8_t* c1, uint16_t delayCs = 5) {
    std::vector<uint8_t> out;
    auto pushU16 = [&](uint16_t v) {
        out.push_back(static_cast<uint8_t>(v & 0xFFu));
        out.push_back(static_cast<uint8_t>((v >> 8) & 0xFFu));
    };
    const char* sig = "GIF89a";
    out.insert(out.end(), sig, sig + 6);
    pushU16(w);
    pushU16(h);
    out.push_back(0x81);   // GCT present, 4 entries
    out.push_back(0);
    out.push_back(0);
    // Palette: [0]=c0, [1]=c1 or c0, [2]=black, [3]=white
    out.insert(out.end(), c0, c0 + 3);
    if (c1) out.insert(out.end(), c1, c1 + 3);
    else    out.insert(out.end(), c0, c0 + 3);
    for (int i = 0; i < 6; i++) out.push_back(0);

    if (c1) {
        // NETSCAPE2.0 infinite loop
        out.push_back(0x21); out.push_back(0xFF); out.push_back(11);
        const char* app = "NETSCAPE2.0";
        out.insert(out.end(), app, app + 11);
        out.push_back(3); out.push_back(1); pushU16(0); out.push_back(0);
    }

    auto appendSolidFrame = [&](uint8_t colorIdx) {
        out.push_back(0x21); out.push_back(0xF9); out.push_back(4);
        out.push_back(0x04);   // disposal=1 (keep)
        pushU16(delayCs);
        out.push_back(0); out.push_back(0);

        out.push_back(0x2C);
        pushU16(0); pushU16(0); pushU16(w); pushU16(h);
        out.push_back(0);      // no LCT, not interlaced
        out.push_back(2);      // minCodeSize=2 (clear=4, eoi=5, 3-bit codes)

        // Emit Clear before every pixel so 3-bit codeSize never grows and works for any w*h.
        std::vector<uint8_t> packed;
        uint32_t bitBuf = 0;
        uint8_t bitCount = 0;
        auto emit3 = [&](uint8_t code) {
            bitBuf |= static_cast<uint32_t>(code) << bitCount;
            bitCount = static_cast<uint8_t>(bitCount + 3u);
            while (bitCount >= 8) {
                packed.push_back(static_cast<uint8_t>(bitBuf & 0xFFu));
                bitBuf >>= 8;
                bitCount = static_cast<uint8_t>(bitCount - 8u);
            }
        };
        const size_t n = static_cast<size_t>(w) * h;
        for (size_t i = 0; i < n; i++) {
            emit3(4);          // clear
            emit3(colorIdx);   // literal pixel
        }
        emit3(5);              // eoi
        if (bitCount > 0) packed.push_back(static_cast<uint8_t>(bitBuf & 0xFFu));
        for (size_t off = 0; off < packed.size(); off += 255) {
            const size_t chunk = (packed.size() - off) < 255 ? (packed.size() - off) : 255;
            out.push_back(static_cast<uint8_t>(chunk));
            out.insert(out.end(), packed.begin() + static_cast<ptrdiff_t>(off),
                       packed.begin() + static_cast<ptrdiff_t>(off + chunk));
        }
        out.push_back(0);
    };

    appendSolidFrame(0);
    if (c1) appendSolidFrame(1);
    out.push_back(0x3B);
    return out;
}

struct TempFs {
    std::string dir;
    TempFs() : dir(mm::uniqueTempDir("mm_gif_test")) {
        std::filesystem::create_directories(dir);
        mm::platform::fsUnmount();
        mm::platform::fsSetRoot(dir.c_str());
        REQUIRE(mm::platform::fsMount());
    }
    ~TempFs() {
        mm::platform::fsUnmount();
        std::error_code ec;
        std::filesystem::remove_all(dir, ec);
    }
    void writeGif(const char* path, const std::vector<uint8_t>& bytes) {
        REQUIRE(mm::platform::fsWriteAtomic(path, reinterpret_cast<const char*>(bytes.data()), bytes.size()));
    }
};

struct TestClock {
    uint32_t now = 1000;
    TestClock() { mm::platform::setTestNowMs(now); }
    ~TestClock() { mm::platform::setTestNowMs(0); }
    void advance(uint32_t ms) { now += ms; mm::platform::setTestNowMs(now); }
};

mm::PictureFrame readChannel(uint8_t ch) {
    const mm::PictureService::Reader r(ch);
    REQUIRE(bool(r));
    return r.frame();
}

}  // namespace

TEST_CASE("PictureService GIF source plays animated frames at native size, loops, pauses, and ignores staleMs") {
    TempFs fs;
    TestClock clk;
    const uint8_t red[3] = {220, 10, 20};
    const uint8_t green[3] = {10, 230, 30};
    fs.writeGif("/gifs/anim.gif", makeSolidGif(6, 4, red, green, /*delayCs=*/5));   // 50 ms per frame

    mm::PictureService svc;
    REQUIRE(svc.selectSourceByName("gif"));
    svc.defineControls();
    svc.setShownForTest(true);
    svc.staleMs = 100;
    svc.prepare();

    // Native dimensions from GIF header, frame 0 published immediately.
    mm::PictureFrame f = readChannel(1);
    REQUIRE(f.rgb != nullptr);
    CHECK(f.width == 6);
    CHECK(f.height == 4);
    CHECK(f.rgb[0] == 220);
    CHECK(f.rgb[1] == 10);

    // Width and height controls are hidden when GIF owns the canvas size.
    bool widthHidden = false;
    for (uint8_t i = 0; i < svc.controls().count(); i++)
        if (std::strcmp(svc.controls()[i].name, "width") == 0) widthHidden = svc.controls()[i].hidden;
    CHECK(widthHidden);

    // Before 50 ms elapses, frame 0 remains.
    clk.advance(30);
    svc.tick20ms();
    CHECK(readChannel(1).rgb[0] == 220);

    // At 50 ms, frame 1 (green) decodes and publishes.
    clk.advance(25);
    svc.tick20ms();
    f = readChannel(1);
    CHECK(f.rgb[0] == 10);
    CHECK(f.rgb[1] == 230);

    // Recorded source is NOT blanked by staleMs even after a long pause.
    auto* gif = static_cast<mm::GifSource*>(svc.activeSourceForTest());
    REQUIRE(gif != nullptr);
    gif->setPausedForTest(true);
    clk.advance(5000);
    svc.tick1s();
    CHECK(readChannel(1).rgb != nullptr);
    CHECK(readChannel(1).rgb[1] == 230);

    // Resuming and advancing past frame delay loops seamlessly back to frame 0 (red).
    gif->setPausedForTest(false);
    svc.onControlChanged("paused");
    clk.advance(60);
    svc.tick20ms();
    CHECK(readChannel(1).rgb[0] == 220);

    svc.release();
}

TEST_CASE("PictureService static GIF frees decoder workspace after frame 0 and live-rescans on upload") {
    TempFs fs;
    TestClock clk;
    const uint8_t blue[3] = {10, 20, 240};
    fs.writeGif("/gifs/still.gif", makeSolidGif(4, 3, blue, nullptr, 5));

    mm::PictureService svc;
    REQUIRE(svc.selectSourceByName("gif"));
    svc.defineControls();
    svc.setShownForTest(true);
    svc.prepare();

    CHECK(readChannel(1).rgb[2] == 240);
    auto* gif = static_cast<mm::GifSource*>(svc.activeSourceForTest());
    REQUIRE(gif != nullptr);
    CHECK(gif->scannedFileCount() == 1);

    // Advancing past delay hits EOF after 1 frame, marks still, and frees all decoder RAM while keeping the picture.
    clk.advance(120);
    svc.tick20ms();
    CHECK(gif->isStatic());
    CHECK(gif->decoderWorkspaceBytes() == 0);
    CHECK(readChannel(1).rgb != nullptr);
    CHECK(readChannel(1).rgb[2] == 240);

    // Uploading a GIF that sorts alphabetically earlier adds it to the picker without hijacking the active selection.
    const uint8_t yellow[3] = {240, 230, 0};
    fs.writeGif("/gifs/aaa_first.gif", makeSolidGif(4, 3, yellow, nullptr, 5));
    svc.onFileChanged("/gifs/aaa_first.gif");
    CHECK(gif->scannedFileCount() == 2);
    CHECK(std::strcmp(gif->scannedFile(gif->fileIndex()), "/gifs/still.gif") == 0);

    svc.release();
}

TEST_CASE("two PictureService channels play independent GIFs simultaneously with per-channel demand") {
    TempFs fs;
    TestClock clk;
    const uint8_t red[3] = {200, 0, 0};
    const uint8_t yellow[3] = {200, 200, 0};
    const uint8_t blue[3] = {0, 0, 210};
    const uint8_t cyan[3] = {0, 210, 210};
    fs.writeGif("/gifs/a.gif", makeSolidGif(4, 4, red, yellow, 5));
    fs.writeGif("/gifs/b.gif", makeSolidGif(5, 3, blue, cyan, 5));

    mm::Scheduler sched;
    auto* svc1 = new mm::PictureService();
    svc1->setTypeName("PictureService");
    svc1->setName("Picture1");
    svc1->channel = 1;
    REQUIRE(svc1->selectSourceByName("gif"));
    svc1->defineControls();

    auto* svc2 = new mm::PictureService();
    svc2->setTypeName("PictureService");
    svc2->setName("Picture2");
    svc2->channel = 2;
    REQUIRE(svc2->selectSourceByName("gif"));
    svc2->defineControls();
    static_cast<mm::GifSource*>(svc2->activeSourceForTest())->setFileIndexForTest(1);   // /gifs/b.gif

    struct ChannelViewer : mm::MoonModule {
        mm::PictureDemand demand;
        bool on = false;
        ChannelViewer(const char* n, uint8_t ch) : demand(*this, ch) {
            setTypeName("TestChannelViewer");
            setName(n);
        }
        void prepare() override { demand.set(on); }
    };
    auto* v1 = new ChannelViewer("V1", 1);
    auto* v2 = new ChannelViewer("V2", 2);
    sched.addModule(svc1);
    sched.addModule(svc2);
    sched.addModule(v1);
    sched.addModule(v2);
    sched.setup();
    svc1->prepare();
    svc2->prepare();

    // Neither channel demanded: both idle.
    CHECK(readChannel(1).rgb == nullptr);
    CHECK(readChannel(2).rgb == nullptr);

    // Demand channel 1 only: svc1 decodes a.gif (4x4 red) while svc2 stays idle (0 bytes).
    v1->on = true;
    v1->applyState();
    sched.preparePending();
    REQUIRE(readChannel(1).rgb != nullptr);
    CHECK(readChannel(1).width == 4);
    CHECK(readChannel(1).rgb[0] == 200);
    CHECK(readChannel(2).rgb == nullptr);
    CHECK(static_cast<mm::GifSource*>(svc2->activeSourceForTest())->decoderWorkspaceBytes() == 0);

    // Demand channel 2 as well: both GIFs play independently at their own sizes.
    v2->on = true;
    v2->applyState();
    sched.preparePending();
    REQUIRE(readChannel(2).rgb != nullptr);
    CHECK(readChannel(2).width == 5);
    CHECK(readChannel(2).height == 3);
    CHECK(readChannel(2).rgb[2] == 210);

    // Advancing 60 ms advances BOTH GIFs simultaneously (a.gif -> yellow, b.gif -> cyan).
    clk.advance(60);
    svc1->tick20ms();
    svc2->tick20ms();
    CHECK(readChannel(1).rgb[0] == 200);
    CHECK(readChannel(1).rgb[1] == 200);
    CHECK(readChannel(2).rgb[1] == 210);
    CHECK(readChannel(2).rgb[2] == 210);

    sched.release();
}
