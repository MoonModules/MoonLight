/// @module PictureService
/// @also GifDecoder

/// Animated GIF playback on PictureService's worker task and multiple named Picture services.

#include "doctest.h"
#include "unit/core/conditional_controls.h"   // controlIndex
#include "media_test_helpers.h"
#include "core/module/Scheduler.h"
#include "core/services/PictureService.h"
#include "core/services/picture/GifSource.h"
#include "core/services/picture/MediaFileList.h"
#include "platform/platform_clock.h"
#include "platform/platform_heap.h"   // setTestAllocRefusedFrom

#include <chrono>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <thread>
#include <vector>

namespace {

// Build a minimal valid uncompressed-LZW (minCodeSize=2) GIF89a with 1 or 2 solid frames and chosen disposal.
std::vector<uint8_t> makeSolidGif(uint16_t w, uint16_t h,
                                  const uint8_t c0[3], const uint8_t* c1,
                                  uint16_t delayCs = 3, uint8_t disposal = 1) {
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
    out.insert(out.end(), c0, c0 + 3);
    if (c1) out.insert(out.end(), c1, c1 + 3);
    else    out.insert(out.end(), c0, c0 + 3);
    for (int i = 0; i < 6; i++) out.push_back(0);

    if (c1) {
        out.push_back(0x21); out.push_back(0xFF); out.push_back(11);
        const char* app = "NETSCAPE2.0";
        out.insert(out.end(), app, app + 11);
        out.push_back(3); out.push_back(1); pushU16(0); out.push_back(0);
    }

    auto appendSolidFrame = [&](uint8_t colorIdx) {
        out.push_back(0x21); out.push_back(0xF9); out.push_back(4);
        out.push_back(static_cast<uint8_t>((disposal & 0x07u) << 2));
        pushU16(delayCs);
        out.push_back(0); out.push_back(0);

        out.push_back(0x2C);
        pushU16(0); pushU16(0); pushU16(w); pushU16(h);
        out.push_back(0);
        out.push_back(2);  // minCodeSize = 2

        uint32_t bitBuf = 0;
        uint8_t bitCount = 0;
        std::vector<uint8_t> packed;
        auto pushCode = [&](uint16_t code) {
            bitBuf |= static_cast<uint32_t>(code) << bitCount;
            bitCount = static_cast<uint8_t>(bitCount + 3u);
            while (bitCount >= 8) {
                packed.push_back(static_cast<uint8_t>(bitBuf & 0xFFu));
                bitBuf >>= 8;
                bitCount = static_cast<uint8_t>(bitCount - 8u);
            }
        };
        pushCode(4);
        for (size_t i = 0; i < static_cast<size_t>(w) * h; i++) {
            pushCode(colorIdx);
            if ((i + 1) % 2 == 0) pushCode(4);
        }
        pushCode(5);
        if (bitCount > 0) packed.push_back(static_cast<uint8_t>(bitBuf & 0xFFu));
        mm::test::appendGifSubBlocks(out, packed);
    };

    appendSolidFrame(0);
    if (c1) appendSolidFrame(1);
    out.push_back(0x3B);
    return out;
}

struct TempFs : mm::test::TempMediaFs {
    TempFs() : TempMediaFs("mm_gif_test") {}
    void writeGif(const char* path, const std::vector<uint8_t>& bytes) { writeBytes(path, bytes); }
};

struct FrameRgb {
    uint8_t r = 0, g = 0, b = 0;
    uint16_t w = 0, h = 0;
    bool valid = false;
};

FrameRgb readNamed(const char* name = nullptr) {
    for (int i = 0; i < 200; i++) {
        const mm::PictureService::Reader r(name);
        if (r) {
            const mm::PictureFrame& f = r.frame();
            if (!f.rgb) return {};
            return {f.rgb[0], f.rgb[1], f.rgb[2], f.width, f.height, true};
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    return {};
}

bool waitForGifFrames(const mm::GifSource* gif, uint32_t minFrames, int maxMs = 2000) {
    for (int i = 0; i < maxMs / 10; i++) {
        if (gif && gif->framesDecoded() >= minFrames) return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    return false;
}

bool waitForStatic(const mm::GifSource* gif, int maxMs = 2000) {
    for (int i = 0; i < maxMs / 10; i++) {
        if (gif && gif->isStatic()) return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    return false;
}

}  // namespace

// Windows refuses to rename over or remove a file another handle has open, so a file changing under a playing source cannot happen there.
#ifdef _WIN32
constexpr bool kOpenFilesLocked = true;
#else
constexpr bool kOpenFilesLocked = false;
#endif

TEST_CASE("GifSource decodes on the worker task, loops by clock, pauses, and ignores staleMs") {
    TempFs fs;
    const uint8_t red[3] = {220, 10, 20};
    const uint8_t green[3] = {10, 230, 30};
    fs.writeGif("/gifs/anim.gif", makeSolidGif(6, 4, red, green, /*delayCs=*/3));

    mm::PictureService svc;
    REQUIRE(svc.selectSourceByName("gif"));
    svc.defineControls();
    svc.setShownForTest(true);
    svc.staleMs = 50;
    svc.prepare();

    auto* gif = static_cast<mm::GifSource*>(svc.activeSourceForTest());
    REQUIRE(gif != nullptr);
    CHECK(gif->runsInTask());

    // Native dimensions from GIF header, frame 0 published immediately.
    const FrameRgb f0 = readNamed();
    REQUIRE(f0.valid);
    CHECK(f0.w == 6);
    CHECK(f0.h == 4);
    CHECK(f0.r == 220);

    // Width and height controls are hidden when GIF owns the canvas size.
    bool widthHidden = false;
    for (uint8_t i = 0; i < svc.controls().count(); i++)
        if (std::strcmp(svc.controls()[i].name, "width") == 0) widthHidden = svc.controls()[i].hidden;
    CHECK(widthHidden);

    // Worker task advances through frame 1 and loops back to frame 0 on its own, tick20ms() left uncalled.
    REQUIRE(waitForGifFrames(gif, 3));

    // Pause freezes decoding and recorded source is not blanked by staleMs.
    gif->setPausedForTest(true);
    svc.onControlChanged("paused");
    std::this_thread::sleep_for(std::chrono::milliseconds(80));
    svc.tick1s();
    const FrameRgb pausedFrame = readNamed();
    CHECK(pausedFrame.valid);
    CHECK((pausedFrame.r == 220 || pausedFrame.g == 230));

    svc.release();
}

namespace {

// Two GIFs, a.gif and b.gif, so a kept selection shows by being the second.
void writeTwoGifs(TempFs& fs) {
    const uint8_t red[3] = {220, 0, 0};
    fs.writeGif("/gifs/a.gif", makeSolidGif(4, 3, red, nullptr, 2));
    fs.writeGif("/gifs/b.gif", makeSolidGif(4, 3, red, nullptr, 2));
}

// The service's `file` control, or nullptr.
const mm::ControlDescriptor* fileControl(mm::PictureService& svc) {
    const int i = controlIndex(svc, "file");
    return i >= 0 ? &svc.controls()[static_cast<uint8_t>(i)] : nullptr;
}

// The service set to GIF, shown and prepared, as a layer playing it has it.
mm::GifSource* playGif(mm::PictureService& svc) {
    REQUIRE(svc.selectSourceByName("gif"));
    svc.defineControls();
    svc.setShownForTest(true);
    svc.prepare();
    auto* gif = static_cast<mm::GifSource*>(svc.activeSourceForTest());
    REQUIRE(gif != nullptr);
    return gif;
}

}  // namespace

TEST_CASE("Static GIF with disposal 2 keeps its frame, frees decoder RAM, and preserves selection on upload") {
    TempFs fs;
    const uint8_t blue[3] = {10, 20, 240};
    fs.writeGif("/gifs/still.gif", makeSolidGif(4, 3, blue, nullptr, /*delayCs=*/2, /*disposal=*/2));

    mm::PictureService svc;
    auto* gif = playGif(svc);
    CHECK(gif->scannedFileCount() == 1);

    // Worker hits EOF after delay, frees decoder workspace, and keeps the blue frame intact despite disposal=2.
    REQUIRE(waitForStatic(gif));
    CHECK(gif->decoderWorkspaceBytes() == 0);
    const FrameRgb settled = readNamed();
    REQUIRE(settled.valid);
    CHECK(settled.b == 240);

    // Uploading an alphabetically earlier GIF keeps the active selection on /gifs/still.gif. The worker task reads the list, so the scan waits for the prepare the upload asks for, which stops the task first.
    const uint8_t yellow[3] = {240, 230, 0};
    fs.writeGif("/gifs/aaa_first.gif", makeSolidGif(4, 3, yellow, nullptr, 2));
    svc.onFileChanged("/gifs/aaa_first.gif");
    CHECK(gif->scannedFileCount() == 1);   // the list the task plays from, untouched under it
    svc.prepare();                         // the frame boundary
    CHECK(gif->scannedFileCount() == 2);
    CHECK(std::strcmp(gif->scannedFile(gif->fileIndex()), "/gifs/still.gif") == 0);

    svc.release();
}

// A disabled service is released and keeps its card: the file menu names the picked file, kept past the list, so the state saves it and enabling plays it again.
TEST_CASE("a disabled GIF service's file menu holds the picked file alone, and enabling it again plays that file") {
    TempFs fs;
    writeTwoGifs(fs);
    mm::PictureService svc;
    auto* gif = playGif(svc);
    REQUIRE(gif->scannedFileCount() == 2);
    gif->setFileIndexForTest(1);
    svc.setEnabled(false);
    svc.applyState();   // a disabled module is released
    const mm::ControlDescriptor* file = fileControl(svc);
    REQUIRE(file != nullptr);
    CHECK(file->type == mm::ControlType::Text);
    CHECK(file->readonly);
    CHECK(std::strcmp(static_cast<const char*>(file->ptr), "/gifs/b.gif") == 0);   // the path the state persists
    svc.setEnabled(true);
    svc.applyState();
    REQUIRE(gif->scannedFileCount() == 2);
    CHECK(std::strcmp(gif->scannedFile(gif->fileIndex()), "/gifs/b.gif") == 0);
    svc.release();
}

// A device that boots with its GIF service disabled loads the saved file into the released list's control, and enabling plays that file.
TEST_CASE("a GIF service disabled at boot keeps its saved file, and enabling it plays that file") {
    TempFs fs;
    writeTwoGifs(fs);
    mm::PictureService svc;
    REQUIRE(svc.selectSourceByName("gif"));
    svc.setEnabled(false);
    svc.defineControls();
    const mm::ControlDescriptor* file = fileControl(svc);
    REQUIRE(file != nullptr);
    CHECK(mm::applyControlValue(*file, "{\"file\":\"/gifs/b.gif\"}", "file", mm::ApplyPolicy::Clamp) == mm::ApplyResult::Ok);
    svc.setEnabled(true);
    svc.setShownForTest(true);
    svc.applyState();
    svc.prepare();
    auto* gif = static_cast<mm::GifSource*>(svc.activeSourceForTest());
    REQUIRE(gif != nullptr);
    REQUIRE(gif->scannedFileCount() == 2);
    CHECK(std::strcmp(gif->scannedFile(gif->fileIndex()), "/gifs/b.gif") == 0);
    svc.release();
}

TEST_CASE("Two named PictureService instances play independent GIFs simultaneously") {
    TempFs fs;
    const uint8_t red[3] = {200, 0, 0};
    const uint8_t yellow[3] = {200, 200, 0};
    const uint8_t blue[3] = {0, 0, 210};
    const uint8_t cyan[3] = {0, 210, 210};
    fs.writeGif("/gifs/a.gif", makeSolidGif(4, 4, red, yellow, /*delayCs=*/3));
    fs.writeGif("/gifs/b.gif", makeSolidGif(5, 3, blue, cyan, /*delayCs=*/3));

    mm::PictureService svc1, svc2;
    svc1.setName("GifLeft");
    svc2.setName("GifRight");
    REQUIRE(svc1.selectSourceByName("gif"));
    REQUIRE(svc2.selectSourceByName("gif"));
    svc1.defineControls();
    svc2.defineControls();
    static_cast<mm::GifSource*>(svc2.activeSourceForTest())->setFileIndexForTest(1);
    svc1.setShownForTest(true);
    svc2.setShownForTest(true);
    svc1.prepare();
    svc2.prepare();

    auto* g1 = static_cast<mm::GifSource*>(svc1.activeSourceForTest());
    auto* g2 = static_cast<mm::GifSource*>(svc2.activeSourceForTest());
    REQUIRE(waitForGifFrames(g1, 2));
    REQUIRE(waitForGifFrames(g2, 2));

    const FrameRgb left = readNamed("GifLeft");
    const FrameRgb right = readNamed("GifRight");
    REQUIRE(left.valid);
    REQUIRE(right.valid);
    CHECK(left.w == 4);
    CHECK(left.h == 4);
    CHECK(left.r == 200);
    CHECK(right.w == 5);
    CHECK(right.h == 3);
    CHECK(right.b == 210);

    svc1.release();
    svc2.release();
}

// The loop control decides whether a GIF starts again, whatever loop count the file carries: nearly every animated GIF asks to loop forever, and with loop off it plays once and holds its last frame.
TEST_CASE("a GIF that asks to loop forever plays once with loop off") {
    TempFs fs;
    const uint8_t red[3] = {220, 10, 20};
    const uint8_t green[3] = {10, 230, 30};
    fs.writeGif("/gifs/anim.gif", makeSolidGif(6, 4, red, green, /*delayCs=*/3));   // carries a NETSCAPE loop count of 0, forever

    mm::PictureService svc;
    REQUIRE(svc.selectSourceByName("gif"));
    svc.defineControls();
    svc.setShownForTest(true);
    auto* gif = static_cast<mm::GifSource*>(svc.activeSourceForTest());
    REQUIRE(gif != nullptr);
    gif->setLoopForTest(false);
    svc.prepare();

    REQUIRE(waitForStatic(gif));
    CHECK(gif->framesDecoded() == 2);
    CHECK(readNamed().g == 230);   // the last frame stays
    svc.tick1s();
    REQUIRE(svc.status() != nullptr);
    CHECK(std::string(svc.status()) == "finished anim.gif (6x4)");
    svc.release();
}

// A stop cancels the worker's wait for the frame lock: with one picture and a reader holding it, a release returns and the worker ends while the lock is still held.
TEST_CASE("a release while a reader holds the one picture ends the worker without waiting on the reader") {
    TempFs fs;
    const uint8_t red[3] = {220, 10, 20};
    const uint8_t green[3] = {10, 230, 30};
    fs.writeGif("/gifs/anim.gif", makeSolidGif(8, 8, red, green, /*delayCs=*/2));
    mm::PictureService svc;
    REQUIRE(svc.selectSourceByName("gif"));
    svc.defineControls();
    svc.setShownForTest(true);
    svc.setOnePictureForTest(true);   // no room for the second picture: the writer takes the lock
    svc.prepare();
    REQUIRE_FALSE(svc.twoBuffers());
    {
        const mm::PictureService::Reader held;   // the effect's read, held while the worker wants to write
        REQUIRE(held);
        for (int i = 0; i < 200 && !svc.waitingForLockForTest(); i++) std::this_thread::sleep_for(std::chrono::milliseconds(10));
        REQUIRE(svc.waitingForLockForTest());   // the worker is in its wait for the lock
        svc.release();
        bool ended = false;
        for (int i = 0; i < 200 && !ended; i++) {
            ended = svc.workerExitedForTest();
            if (!ended) std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        CHECK(ended);   // the lock is still held here
    }
    svc.release();   // the deferred release, if the first one deferred, completes now the worker is gone
}

// A GIF's canvas is its own logical screen: one larger than the free memory, as a 320x320 file is on a classic ESP32, says so instead of staying dark (found on the bench, 2026-11-30).
TEST_CASE("a GIF too large for the free memory says so in the status") {
    TempFs fs;
    const uint8_t red[3] = {220, 10, 20};
    fs.writeGif("/gifs/big.gif", makeSolidGif(300, 300, red, nullptr));   // a 270000-byte canvas

    mm::PictureService svc;
    REQUIRE(svc.selectSourceByName("gif"));
    svc.defineControls();
    svc.setShownForTest(true);
    mm::platform::setTestAllocRefusedFrom(100000);   // room for the decoder and the file list, none for the canvas
    svc.prepare();
    mm::platform::setTestAllocRefusedFrom(0);
    CHECK(readNamed().w == 0);   // no picture
    REQUIRE(svc.status() != nullptr);
    CHECK(std::string(svc.status()) == "not enough memory for a 300x300 GIF");
    CHECK(svc.severity() == mm::MoonModule::Severity::Error);
    svc.release();
}

// Bench (2026-12-22): a GIF on a classic ESP32 that has only internal RAM took the heap down to 12 KB, and the UI stopped loading. A GIF that would eat into the network's room says so and leaves the memory where it is.
TEST_CASE("a GIF that would eat into the heap reserve says so, holds no picture, and leaves the memory to the network") {
    TempFs fs;
    const uint8_t red[3] = {220, 10, 20};
    fs.writeGif("/gifs/a.gif", makeSolidGif(32, 32, red, red));

    mm::PictureService svc;
    REQUIRE(svc.selectSourceByName("gif"));
    svc.defineControls();
    svc.setShownForTest(true);
    mm::platform::setTestMaxAllocBlock(mm::GifDecoder::workspaceNeed() - 1);   // the decoder's workspace would not fit
    svc.prepare();
    mm::platform::setTestMaxAllocBlock(0);
    CHECK(readNamed().w == 0);   // no picture
    REQUIRE(svc.status() != nullptr);
    CHECK(std::string(svc.status()) == "not enough memory for the GIF decoder");
    CHECK(svc.severity() == mm::MoonModule::Severity::Error);
    CHECK(svc.dynamicBytes() == mm::MediaFileList::kPathCap + sizeof(const char*));   // the file list alone, one file found
    svc.release();
}

namespace {
/// A GIF service showing an 8x8 red GIF, the picture published.
struct RedGifShown {
    TempFs fs;                ///< the GIF's filesystem
    mm::PictureService svc;   ///< the service showing it
    RedGifShown() {
        const uint8_t red[3] = {220, 10, 20};
        fs.writeGif("/gifs/a.gif", makeSolidGif(8, 8, red, red));
        REQUIRE(svc.selectSourceByName("gif"));
        svc.defineControls();
        svc.setShownForTest(true);
        svc.prepare();
        REQUIRE(readNamed().w == 8);
    }
};
}  // namespace

// Bench (2026-12-22): a GIF playing while the layout grew from 8x8 to 32x32 took a classic ESP32's heap to 17 KB, and the UI stopped loading. Short of memory, the service closes the GIF and says why; a change opens it again.
TEST_CASE("a GIF service short of memory closes its GIF once, says why, keeps its file menu, and opens again at the next change") {
    RedGifShown g;
    mm::PictureService& svc = g.svc;

    svc.onLowMemory();
    svc.prepare();   // the frame boundary the service asked for
    CHECK(readNamed().w == 0);   // no picture
    REQUIRE(svc.status() != nullptr);
    CHECK(std::string(svc.status()) == "stopped: the board ran short of memory; a change opens it again");
    CHECK(svc.severity() == mm::MoonModule::Severity::Error);
    CHECK(svc.dynamicBytes() == mm::MediaFileList::kPathCap + sizeof(const char*));   // the file list alone, for the card's menu

    svc.onLowMemory();   // the heap still short, 2 s later: closed already, it keeps only its file list
    svc.prepare();   // a change
    CHECK(readNamed().w == 8);
    svc.release();
}

// A low-memory request queued at the same frame boundary as a disable met a release, not a prepare: the request goes with the source, so the next enable opens the GIF.
TEST_CASE("a GIF service asked to give back memory and then disabled opens its GIF when enabled again") {
    RedGifShown g;
    mm::PictureService& svc = g.svc;

    svc.onLowMemory();
    svc.release();   // the disable reached the frame boundary first
    svc.defineControls();
    svc.prepare();   // enabled again
    CHECK(readNamed().w == 8);
    svc.release();
}

// The file list feeds the card's file menu, so an idle service keeps it: sized to the files found, where it held room for 64 paths (8448 bytes) whatever the folders held.
TEST_CASE("an idle GIF service holds its file list sized to the files found") {
    TempFs fs;
    const uint8_t red[3] = {220, 10, 20};
    fs.writeGif("/gifs/a.gif", makeSolidGif(4, 4, red, red));
    fs.writeGif("/gifs/b.gif", makeSolidGif(4, 4, red, red));
    mm::PictureService svc;
    REQUIRE(svc.selectSourceByName("gif"));
    svc.rebuildControls();
    svc.setShownForTest(false);   // no effect shows it
    svc.prepare();
    CHECK(svc.dynamicBytes() == 2 * mm::MediaFileList::kPathCap + 2 * sizeof(const char*));
    const int i = controlIndex(svc, "file");
    REQUIRE(i >= 0);
    CHECK(svc.controls()[static_cast<uint8_t>(i)].max == 2);   // both files on the menu
    svc.release();
}

// A playing file replaced by one of another size, as a copy over it from the computer's file manager does: the next loop finds the new size and asks for a prepare, which sizes the pictures for it.
TEST_CASE("a playing GIF replaced by one of another size is opened again at its new size" * doctest::skip(kOpenFilesLocked)) {
    TempFs fs;
    const uint8_t red[3] = {220, 10, 20};
    const uint8_t green[3] = {10, 230, 30};
    const uint8_t blue[3] = {10, 20, 240};
    fs.writeGif("/gifs/anim.gif", makeSolidGif(6, 4, red, green, /*delayCs=*/3));

    mm::Scheduler sched;
    mm::PictureService svc;
    REQUIRE(svc.selectSourceByName("gif"));
    svc.defineControls();
    svc.setShownForTest(true);
    sched.addModule(&svc);
    sched.setup();   // the instance the source asks for a prepare
    svc.prepare();
    REQUIRE(readNamed().w == 6);

    // Written beside it and renamed over it, so the task reads either the old file or the new one, whole.
    const std::vector<uint8_t> smaller = makeSolidGif(3, 2, blue, blue, /*delayCs=*/3);
    {
        std::ofstream out(fs.osPath("gifs/next.tmp"), std::ios::binary);
        out.write(reinterpret_cast<const char*>(smaller.data()), static_cast<std::streamsize>(smaller.size()));
    }
    std::filesystem::rename(fs.osPath("gifs/next.tmp"), fs.osPath("gifs/anim.gif"));

    FrameRgb f;
    for (int i = 0; i < 400 && f.w != 3; i++) {
        sched.tick();   // the prepare the task asked for, run where the Scheduler runs it
        f = readNamed();
        if (f.w != 3) std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    CHECK(f.w == 3);
    CHECK(f.h == 2);
    CHECK(f.b == 240);
    svc.release();
}

namespace {
struct ListOwner : mm::MoonModule {};
bool isGifName(const char* name) { return mm::MediaFileList::hasExtension(name, ".gif"); }
}  // namespace

// Only a folder or a matching file takes one of a folder's scan slots, so a folder full of other files hides none of its media.
TEST_CASE("a folder full of other files hides no media file") {
    TempFs fs;
    for (int i = 0; i < 200; i++) fs.writeBytes(("/mixed/note" + std::to_string(i) + ".txt").c_str(), {'x'});
    for (int i = 0; i < 5; i++) fs.writeBytes(("/mixed/clip" + std::to_string(i) + ".gif").c_str(), {'G'});

    ListOwner owner;
    mm::MediaFileList list(owner);
    uint8_t selected = 0;
    list.rescan(&isGifName, selected);
    CHECK(list.count() == 5);
    CHECK_FALSE(list.skipped());
    list.release(selected);
}

// A scan that runs out of memory for a folder's list has read part of the tree at most, so the list stays stale and the next open scans again.
TEST_CASE("a file scan cut short by memory stays stale, and the next scan fills the list") {
    TempFs fs;
    fs.writeBytes("/gifs/a.gif", {'G'});

    ListOwner owner;
    mm::MediaFileList list(owner);
    uint8_t selected = 0;
    mm::platform::setTestAllocRefusedFrom(1);   // no memory at all, so the subfolder to walk is lost
    list.rescan(&isGifName, selected);
    mm::platform::setTestAllocRefusedFrom(0);
    CHECK(list.count() == 0);
    CHECK(list.needsScan());

    list.rescan(&isGifName, selected);
    CHECK(list.count() == 1);
    CHECK_FALSE(list.needsScan());
    list.release(selected);
}

// A pick kept across a release survives a scan memory cut short, so the retry returns to it rather than to the file at the held index.
TEST_CASE("a file scan cut short by memory keeps the pick for the next scan") {
    TempFs fs;
    fs.writeBytes("/gifs/a.gif", {'G'});
    fs.writeBytes("/gifs/b.gif", {'G'});

    ListOwner owner;
    mm::MediaFileList list(owner);
    uint8_t selected = 0;
    std::strcpy(list.keptPath(), "/gifs/b.gif");   // as a boot load sets it, before the first scan
    mm::platform::setTestAllocRefusedFrom(1);
    list.rescan(&isGifName, selected);
    mm::platform::setTestAllocRefusedFrom(0);
    REQUIRE(list.needsScan());
    CHECK(std::strcmp(list.keptPath(), "/gifs/b.gif") == 0);

    list.rescan(&isGifName, selected);
    REQUIRE(list.count() == 2);
    CHECK(std::strcmp(list.path(selected), "/gifs/b.gif") == 0);
    list.release(selected);
}

// Bench (2026-12-22): a scan took 8.3 KB per folder level while it ran, whatever the folders held, which a classic ESP32 short of memory could not spare. It takes what the paths it finds take.
TEST_CASE("a file scan of nested folders needs no block larger than the paths it finds") {
    TempFs fs;
    fs.writeBytes("/a/b/c/deep.gif", {'G'});
    fs.writeBytes("/a/top.gif", {'G'});

    ListOwner owner;
    mm::MediaFileList list(owner);
    uint8_t selected = 0;
    mm::platform::setTestAllocRefusedFrom(1024);
    list.rescan(&isGifName, selected);
    mm::platform::setTestAllocRefusedFrom(0);
    CHECK(list.count() == 2);
    CHECK_FALSE(list.needsScan());
    CHECK(std::string(list.path(0)) == "/a/b/c/deep.gif");
    CHECK(std::string(list.path(1)) == "/a/top.gif");
    list.release(selected);
}

// At a slow speed the clock holds a fraction of a media millisecond between ticks, and the wait to the next frame counts it: 9 ms at 10% is 0.9 ms played, so 1 ms of media is 1 ms of wall time away.
TEST_CASE("the wait to the next frame counts the fraction of a millisecond already played") {
    mm::MediaClock clock;
    clock.reset(0);
    CHECK(clock.wallWaitMs(1, 10, 50) == 10);   // nothing played: 1 ms of media at 10% is 10 ms
    CHECK(clock.advance(9, 10) == 0);
    CHECK(clock.wallWaitMs(1, 10, 50) == 1);
    CHECK(clock.wallWaitMs(1, 10, 0) == 0);     // capped at the caller's longest wait
}

// A pause changes a playing or paused status only: a decode error the worker stored stays on the card.
TEST_CASE("a pause leaves a decode error standing") {
    mm::PlaybackKnobs knobs;
    knobs.stateAtom.store(mm::PlaybackKnobs::kError);
    knobs.paused = true;
    CHECK(knobs.applyControlChange("paused"));
    CHECK(knobs.stateAtom.load() == mm::PlaybackKnobs::kError);
    knobs.stateAtom.store(mm::PlaybackKnobs::kPlaying);
    CHECK(knobs.applyControlChange("paused"));
    CHECK(knobs.stateAtom.load() == mm::PlaybackKnobs::kPaused);
}

// A service no effect shows releases its file list on prepare; the file select's option strings lived there, so the controls are rebuilt and the select reads a list that exists.
TEST_CASE("an idle prepare that releases the file list leaves the file select on live options") {
    TempFs fs;
    const uint8_t red[3] = {220, 10, 20};
    fs.writeGif("/gifs/a.gif", makeSolidGif(4, 4, red, red, /*delayCs=*/3));
    mm::PictureService svc;
    REQUIRE(svc.selectSourceByName("gif"));
    svc.rebuildControls();        // as the scheduler defines them, which records their signature
    svc.setShownForTest(false);   // no effect shows it
    svc.prepare();
    const int i = controlIndex(svc, "file");
    REQUIRE(i >= 0);
    const mm::ControlDescriptor& c = svc.controls()[static_cast<uint8_t>(i)];
    const char* const* options = reinterpret_cast<const char* const*>(c.aux);
    REQUIRE(c.max == 1);
    CHECK(std::strstr(options[0], "a.gif") != nullptr);   // the rebuild rescanned: the label lives in the new list, which the sanitizer suite would catch reading the old one
}
