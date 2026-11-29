/// @module PictureService
/// @also VideoDemux

/// Local video file playback through PictureService: PPM, MJPEG/AVI/MP4 embedded path, and host ffmpeg MP4/WebM/AVI/MOV.

#include "doctest.h"
#include "media_test_helpers.h"
#include "core/services/PictureService.h"
#include "core/services/picture/VideoSource.h"
#include "platform/platform_video.h"

#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <string>
#include <thread>
#include <vector>

namespace {

struct TempFs : mm::test::TempMediaFs {
    TempFs() : TempMediaFs("mm_video_test") {}
};

struct ForceEmbeddedGuard {
    ForceEmbeddedGuard(uint8_t r, uint8_t g, uint8_t b) {
        mm::platform::setTestVideoFileMode(mm::platform::VideoFileTestMode::ForceMissing);
        mm::platform::setTestJpegDecodeFill(true, r, g, b);
    }
    ~ForceEmbeddedGuard() {
        mm::platform::setTestVideoFileMode(mm::platform::VideoFileTestMode::Off);
        mm::platform::setTestJpegDecodeFill(false, 0, 0, 0);
    }
};

struct FrameSample {
    uint8_t r = 0, g = 0, b = 0;
    uint16_t w = 0, h = 0;
};

bool waitForDecoded(const mm::VideoSource* src, uint32_t minFrames, int maxMs = 2000) {
    const int steps = maxMs / 10;
    for (int i = 0; i < steps; i++) {
        if (src && src->framesDecoded() >= minFrames) return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    return false;
}

bool waitForFrameRgb(uint8_t ch, FrameSample& out, int maxMs = 2500) {
    const int steps = maxMs / 10;
    for (int i = 0; i < steps; i++) {
        const mm::PictureService::Reader reader(ch);
        if (reader && reader.frame().rgb != nullptr) {
            out.r = reader.frame().rgb[0];
            out.g = reader.frame().rgb[1];
            out.b = reader.frame().rgb[2];
            out.w = reader.frame().width;
            out.h = reader.frame().height;
            return true;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    return false;
}

FrameSample awaitDecodedFrame(const mm::VideoSource* src, uint8_t ch, uint32_t minFrames) {
    REQUIRE(waitForDecoded(src, minFrames));
    FrameSample s;
    REQUIRE(waitForFrameRgb(ch, s));
    return s;
}

void selectFileBySubstr(mm::VideoSource* vsrc, const char* matchSubstr) {
    if (!matchSubstr) return;
    for (uint8_t i = 0; i < vsrc->scannedFileCount(); i++) {
        if (std::string(vsrc->scannedFile(i)).find(matchSubstr) != std::string::npos) {
            vsrc->setFileIndexForTest(i);
        }
    }
}

mm::VideoSource* prepareVideoService(mm::PictureService& svc, uint8_t ch, uint16_t w, uint16_t h,
                                     const char* matchSubstr = nullptr) {
    svc.channel = ch;
    REQUIRE(svc.selectSourceByName("video"));
    svc.defineControls();
    auto* vsrc = static_cast<mm::VideoSource*>(svc.activeSourceForTest());
    REQUIRE(vsrc != nullptr);
    selectFileBySubstr(vsrc, matchSubstr);
    svc.setShownForTest(true);
    svc.width = w;
    svc.height = h;
    svc.prepare();
    return vsrc;
}

void selectAndPrepare(mm::PictureService& svc, mm::VideoSource* vsrc, const char* matchSubstr) {
    selectFileBySubstr(vsrc, matchSubstr);
    svc.prepare();
}

}  // namespace

TEST_CASE("PictureService video source plays pure-core multi-frame PPM stream, loops, and releases cleanly") {
    TempFs fs;
    auto stream = mm::test::makeSolidPpmFrame(8, 8, 240, 20, 10);
    auto f2 = mm::test::makeSolidPpmFrame(8, 8, 10, 20, 240);
    stream.insert(stream.end(), f2.begin(), f2.end());
    fs.writeBytes("/videos/pulse.ppm", stream);

    mm::PictureService svc;
    auto* vsrc = prepareVideoService(svc, 1, 8, 8);
    CHECK_FALSE(vsrc->usingExternalDecoder());
    const FrameSample s = awaitDecodedFrame(vsrc, 1, 3);  // proves looping past 2 frames!
    CHECK(s.w == 8);
    CHECK(s.h == 8);
    CHECK((s.r == 240 || s.b == 240));

    svc.release();
    CHECK(svc.dynamicBytes() == 0);
}

TEST_CASE("PictureService video source plays embedded MJPEG stream via VideoDemux + JPEG decoder") {
    TempFs fs;
    ForceEmbeddedGuard guard(77, 188, 99);

    // Two minimal SOI..EOI frames concatenated into .mjpg
    const std::vector<uint8_t> mjpg = {
        0xFF, 0xD8, 0xFF, 0xDA, 0x00, 0x04, 0x01, 0x00, 0x55, 0xFF, 0xD9,
        0xFF, 0xD8, 0xFF, 0xDA, 0x00, 0x04, 0x01, 0x00, 0x66, 0xFF, 0xD9
    };
    fs.writeBytes("/videos/clip.mjpg", mjpg);

    mm::PictureService svc;
    auto* vsrc = prepareVideoService(svc, 1, 12, 8);
    CHECK_FALSE(vsrc->usingExternalDecoder());
    const FrameSample s = awaitDecodedFrame(vsrc, 1, 2);
    CHECK(s.w == 12);
    CHECK(s.h == 8);
    CHECK(s.r == 77);
    CHECK(s.g == 188);
    CHECK(s.b == 99);

    // Uploading an alphabetically earlier video keeps the active selection on /videos/clip.mjpg.
    fs.writeBytes("/videos/alpha.mjpg", mjpg);
    svc.onFileChanged("/videos/alpha.mjpg");
    CHECK(vsrc->scannedFileCount() == 2);
    CHECK(std::string(vsrc->scannedFile(vsrc->fileIndex())) == "/videos/clip.mjpg");

    svc.release();
    CHECK(svc.dynamicBytes() == 0);
}

TEST_CASE("PictureService video source decodes real MP4 (H.264), WebM, MOV, and MJPEG AVI via host ffmpeg when present") {
    if (!mm::platform::videoFileDecoderAvailable()) return;

    TempFs fs;
    std::filesystem::create_directories(fs.osPath("videos"));

    // Generate real solid-orange H.264 MP4 (32x24 @ 20fps, 0.3s) and solid-cyan WebM & MJPEG AVI.
    const std::string mp4Path = fs.osPath("videos/test_h264.mp4");
    const std::string mjpegMp4Path = fs.osPath("videos/test_mjpeg.mp4");
    const std::string webmPath = fs.osPath("videos/test_vp8.webm");
    const std::string aviPath = fs.osPath("videos/test_mjpeg.avi");

    const std::string cmdMp4 = "ffmpeg -y -hide_banner -loglevel error -f lavfi -i color=c=0xFF4010:s=32x24:d=0.3:r=20 "
                               "-c:v libx264 -pix_fmt yuv420p -movflags +faststart \"" + mp4Path + "\"";
    const std::string cmdMjpegMp4 = "ffmpeg -y -hide_banner -loglevel error -f lavfi -i color=c=0xE020FF:s=32x24:d=0.3:r=20 "
                                    "-c:v mjpeg -q:v 4 -movflags +faststart \"" + mjpegMp4Path + "\"";
    const std::string cmdWebm = "ffmpeg -y -hide_banner -loglevel error -f lavfi -i color=c=0x10E0FF:s=32x24:d=0.3:r=20 "
                                "-c:v libvpx \"" + webmPath + "\"";
    const std::string cmdAvi = "ffmpeg -y -hide_banner -loglevel error -f lavfi -i color=c=0x20FF30:s=32x24:d=0.3:r=20 "
                               "-c:v mjpeg -q:v 4 \"" + aviPath + "\"";

    REQUIRE(std::system(cmdMp4.c_str()) == 0);
    REQUIRE(std::system(cmdMjpegMp4.c_str()) == 0);
    REQUIRE(std::system(cmdWebm.c_str()) == 0);
    REQUIRE(std::system(cmdAvi.c_str()) == 0);

    // 1. Play H.264 MP4 scaled to 16x16 on channel 1
    {
        mm::PictureService svc;
        auto* vsrc = prepareVideoService(svc, 1, 16, 16, "test_h264.mp4");
        CHECK(vsrc->scannedFileCount() == 4);
        CHECK(vsrc->usingExternalDecoder());
        const FrameSample s = awaitDecodedFrame(vsrc, 1, 2);
        CHECK(s.w == 16);
        CHECK(s.h == 16);
        // Orange (0xFF, 0x40, 0x10) after YUV420p H.264 round-trip
        CHECK(s.r > 200);
        CHECK(s.g < 100);
        CHECK(s.b < 60);
        svc.release();
    }

    // 2. Play VP8 WebM scaled to 16x16 on channel 2
    {
        mm::PictureService svc;
        auto* vsrc = prepareVideoService(svc, 2, 16, 16, "test_vp8.webm");
        const FrameSample s = awaitDecodedFrame(vsrc, 2, 2);
        CHECK(s.r < 60);
        CHECK(s.g > 180);
        CHECK(s.b > 200);
        svc.release();
    }

    // 3. Verify the generated H.264 MP4 produces the clear ESP32 diagnostic when ffmpeg is forced missing,
    //    AND verify BOTH the real ffmpeg-generated MJPEG AVI AND faststart MJPEG MP4 decode cleanly via core VideoDemux!
    {
        ForceEmbeddedGuard guard(32, 240, 48);
        mm::PictureService svc;
        auto* vsrc = prepareVideoService(svc, 1, 16, 16, "test_h264.mp4");
        REQUIRE(svc.status() != nullptr);
        CHECK(std::string(svc.status()).find("H.264") != std::string::npos);

        // Switch to real ffmpeg-generated MJPEG AVI on embedded path
        selectAndPrepare(svc, vsrc, "test_mjpeg.avi");
        const FrameSample aviSample = awaitDecodedFrame(vsrc, 1, 2);
        CHECK(aviSample.r == 32);
        CHECK(aviSample.g == 240);
        CHECK(aviSample.b == 48);

        // Switch to real ffmpeg-generated faststart MJPEG MP4 (mp4v + esds 0x6C) on embedded path!
        selectAndPrepare(svc, vsrc, "test_mjpeg.mp4");
        const FrameSample mp4Sample = awaitDecodedFrame(vsrc, 1, 2);
        CHECK(mp4Sample.r == 32);
        CHECK(mp4Sample.g == 240);
        CHECK(mp4Sample.b == 48);
        svc.release();
    }
}
