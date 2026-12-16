/// @module PictureService
/// @also VideoDemux

/// Local video file playback through PictureService: embedded MJPEG/AVI path and host long-lived ffmpeg path.

#include "doctest.h"
#include "media_test_helpers.h"
#include "../source_tree.h"
#include "core/services/PictureService.h"
#include "core/services/picture/VideoSource.h"
#include "platform/platform_video.h"

#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <thread>
#include <vector>

namespace {

struct TempFs : mm::test::TempMediaFs {
    TempFs() : TempMediaFs("mm_video_test") {}
};

// ffmpeg reads as missing until the guard ends, however the test case ends.
struct ForceMissingGuard {
    ForceMissingGuard() { mm::platform::setTestVideoFileMode(mm::platform::VideoFileTestMode::ForceMissing); }
    ~ForceMissingGuard() { mm::platform::setTestVideoFileMode(mm::platform::VideoFileTestMode::Off); }
};

// A board: ffmpeg missing and the JPEG decoder filling every frame with one color.
struct ForceEmbeddedGuard : ForceMissingGuard {
    ForceEmbeddedGuard(uint8_t r, uint8_t g, uint8_t b) { mm::platform::setTestJpegDecodeFill(true, r, g, b); }
    ~ForceEmbeddedGuard() { mm::platform::setTestJpegDecodeFill(false, 0, 0, 0); }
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

bool waitForFrameRgb(const char* name, FrameSample& out, int maxMs = 2500) {
    const int steps = maxMs / 10;
    for (int i = 0; i < steps; i++) {
        const mm::PictureService::Reader reader(name);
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

FrameSample awaitDecodedFrame(const mm::VideoSource* src, const char* name, uint32_t minFrames) {
    REQUIRE(waitForDecoded(src, minFrames));
    FrameSample s;
    REQUIRE(waitForFrameRgb(name, s));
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

mm::VideoSource* prepareVideoService(mm::PictureService& svc, const char* name, uint16_t w, uint16_t h,
                                     const char* matchSubstr = nullptr) {
    if (name) svc.setName(name);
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

}  // namespace

// Windows refuses to rename over or remove a file another handle has open, so a file changing under a playing source cannot happen there.
#ifdef _WIN32
constexpr bool kOpenFilesLocked = true;
#else
constexpr bool kOpenFilesLocked = false;
#endif

TEST_CASE("VideoSource plays embedded raw MJPEG and AVI, loops, ignores PPM/MP4 on boards, and preserves selection") {
    TempFs fs;
    ForceEmbeddedGuard guard(77, 188, 99);

    const std::vector<uint8_t> mjpg = {
        0xFF, 0xD8, 0xFF, 0xDA, 0x00, 0x04, 0x01, 0x00, 0x55, 0xFF, 0xD9,
        0xFF, 0xD8, 0xFF, 0xDA, 0x00, 0x04, 0x01, 0x00, 0x66, 0xFF, 0xD9
    };
    fs.writeBytes("/videos/clip.mjpg", mjpg);
    // PPM is a test fixture and MP4 is computer-only: board video scans list AVI and MJPEG alone.
    fs.writeBytes("/videos/fixture.ppm", {'P', '6', '\n', '1', ' ', '1', '\n', '2', '5', '5', '\n', 255, 0, 0});
    fs.writeBytes("/videos/h264_only.mp4", {0, 0, 0, 8, 'f', 't', 'y', 'p'});

    mm::PictureService svc;
    auto* vsrc = prepareVideoService(svc, "BoardVid", 12, 8);
    CHECK_FALSE(vsrc->usingExternalDecoder());
    CHECK(vsrc->scannedFileCount() == 1);
    CHECK(std::string(vsrc->scannedFile(0)) == "/videos/clip.mjpg");

    const FrameSample s = awaitDecodedFrame(vsrc, "BoardVid", 3);   // proves looping past 2 frames
    CHECK(s.w == 12);
    CHECK(s.h == 8);
    CHECK(s.r == 77);
    CHECK(s.g == 188);
    CHECK(s.b == 99);

    // Uploading an alphabetically earlier video keeps the active selection on /videos/clip.mjpg.
    fs.writeBytes("/videos/alpha.mjpg", mjpg);
    svc.onFileChanged("/videos/alpha.mjpg");
    svc.prepare();   // the frame boundary: the scan waits for it, since the task plays from the list
    CHECK(vsrc->scannedFileCount() == 2);
    CHECK(std::string(vsrc->scannedFile(vsrc->fileIndex())) == "/videos/clip.mjpg");

    svc.release();
    CHECK(svc.dynamicBytes() == 0);
}

namespace {
// The status once it starts with `prefix`, read as the main thread reads the worker's state each second; empty after two seconds of other text.
std::string statusStarting(mm::PictureService& svc, const char* prefix) {
    for (int i = 0; i < 400; i++) {
        svc.tick1s();
        if (svc.status() && std::string(svc.status()).rfind(prefix, 0) == 0) return svc.status();
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    return {};
}
}  // namespace

// A file that ends before its first frame shows no picture, so its status is an error, where "still" would name a picture that is absent.
TEST_CASE("a video file with no frame in it reports an error, not a still picture") {
    TempFs fs;
    ForceEmbeddedGuard guard(1, 2, 3);
    fs.writeBytes("/videos/empty.mjpg", {0x00, 0x01, 0x02});

    mm::PictureService svc;
    prepareVideoService(svc, "EmptyVid", 12, 8);
    CHECK(statusStarting(svc, "video error: ") == "video error: no frames in the file");
    CHECK(svc.severity() == mm::MoonModule::Severity::Warning);
    svc.release();
}

// A computer with no ffmpeg names ffmpeg as the fix, where a board's "no JPEG decoder" would send the user after the wrong package.
TEST_CASE("a computer with no ffmpeg says to install ffmpeg when a video is picked, MP4 or MJPEG") {
    for (const char* file : {"/videos/clip.mp4", "/videos/clip.mjpg"}) {
        CAPTURE(file);
        TempFs fs;
        ForceMissingGuard guard;
        fs.writeBytes(file, {0xFF, 0xD8, 0xFF, 0xDA, 0x00, 0x04, 0x01, 0x00, 0x55, 0xFF, 0xD9});

        mm::PictureService svc;
        prepareVideoService(svc, "NoFfmpegVid", 12, 8);
        CHECK(statusStarting(svc, "video error: ") == std::string("video error: ") + mm::platform::videoDecoderMissingHint());
        CHECK(std::string(mm::platform::videoDecoderMissingHint()).find("ffmpeg") != std::string::npos);
        CHECK(svc.severity() == mm::MoonModule::Severity::Warning);
        svc.release();
    }
}

// A looping clip whose file is gone at the restart says why it stopped, where "finished" would hide that the loop was refused.
TEST_CASE("a looping video whose file is gone at the restart reports the error" * doctest::skip(kOpenFilesLocked)) {
    TempFs fs;
    ForceEmbeddedGuard guard(77, 188, 99);
    fs.writeBytes("/videos/clip.mjpg", {
        0xFF, 0xD8, 0xFF, 0xDA, 0x00, 0x04, 0x01, 0x00, 0x55, 0xFF, 0xD9,
        0xFF, 0xD8, 0xFF, 0xDA, 0x00, 0x04, 0x01, 0x00, 0x66, 0xFF, 0xD9
    });

    mm::PictureService svc;
    auto* vsrc = prepareVideoService(svc, "GoneVid", 12, 8);
    REQUIRE(waitForDecoded(vsrc, 3));   // looping
    std::filesystem::remove(fs.osPath("videos/clip.mjpg"));
    CHECK(statusStarting(svc, "video error: ") == "video error: video file could not be opened");
    svc.release();
}

TEST_CASE("VideoSource plays shipped RIFF AVI MJPEG fixture on the embedded path") {
    if (!mm::sourceTreePresent()) return;
    TempFs fs;
    ForceEmbeddedGuard guard(32, 240, 48);

    const auto aviSrc = mm::sourceRoot() / "test" / "fixtures" / "videos" / "waveshare_hub_128x128_mjpeg.avi";
    std::ifstream in(aviSrc, std::ios::binary);
    REQUIRE(in.good());
    std::vector<uint8_t> aviBytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    fs.writeBytes("/videos/sample.avi", aviBytes);

    mm::PictureService svc;
    auto* vsrc = prepareVideoService(svc, "AviVid", 16, 16, "sample.avi");
    CHECK_FALSE(vsrc->usingExternalDecoder());
    const FrameSample s = awaitDecodedFrame(vsrc, "AviVid", 2);
    CHECK(s.w == 16);
    CHECK(s.h == 16);
    CHECK(s.r == 32);
    CHECK(s.g == 240);
    CHECK(s.b == 48);
    svc.release();
}

TEST_CASE("VideoSource decodes real MP4 (H.264) and WebM via long-lived host ffmpeg when present") {
    if (!mm::platform::videoFileDecoderAvailable()) return;

    TempFs fs;
    std::filesystem::create_directories(fs.osPath("videos"));

    const std::string mp4Path = fs.osPath("videos/test_h264.mp4");
    const std::string webmPath = fs.osPath("videos/test_vp8.webm");

    const std::string cmdMp4 = "ffmpeg -y -hide_banner -loglevel error -f lavfi -i color=c=0xFF4010:s=32x24:d=0.3:r=20 "
                               "-c:v libx264 -pix_fmt yuv420p -movflags +faststart \"" + mp4Path + "\"";
    const std::string cmdWebm = "ffmpeg -y -hide_banner -loglevel error -f lavfi -i color=c=0x10E0FF:s=32x24:d=0.3:r=20 "
                                "-c:v libvpx \"" + webmPath + "\"";

    // The fixtures need an ffmpeg built with libx264 and libvpx, which a distribution's build may leave out: without them there is nothing to play.
    if (std::system(cmdMp4.c_str()) != 0 || std::system(cmdWebm.c_str()) != 0) {
        MESSAGE("skipped: this ffmpeg encodes no libx264 or libvpx fixture");
        return;
    }

    {
        mm::PictureService svc;
        auto* vsrc = prepareVideoService(svc, "HostMp4", 16, 16, "test_h264.mp4");
        CHECK(vsrc->scannedFileCount() == 2);
        CHECK(vsrc->usingExternalDecoder());
        const FrameSample s = awaitDecodedFrame(vsrc, "HostMp4", 2);
        CHECK(s.w == 16);
        CHECK(s.h == 16);
        CHECK(s.r > 200);
        CHECK(s.g < 100);
        CHECK(s.b < 60);
        svc.release();
    }

    {
        mm::PictureService svc;
        auto* vsrc = prepareVideoService(svc, "HostWebm", 16, 16, "test_vp8.webm");
        const FrameSample s = awaitDecodedFrame(vsrc, "HostWebm", 2);
        CHECK(s.r < 60);
        CHECK(s.g > 180);
        CHECK(s.b > 200);
        svc.release();
    }
}
