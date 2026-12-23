/// @module FseqPlayerEffect
/// @also FseqFile

/// Pins the FSEQ player: the transport state machine against injected state, and the scan/decode/blit path against real `.fseq` bytes under a test filesystem root, mounted or plain flash alike.

#include "doctest.h"

#include "light/effects/FseqPlayerEffect.h"
#include "light/layouts/GridLayout.h"
#include "platform/platform_fs.h"   // fsSetRoot, SdPinConfig, sdMount

#include <filesystem>
#include <string>
#include <vector>

using namespace mm;

namespace {

fseq::FseqHeader makeHeader(uint32_t channelCount, uint32_t frameCount, uint8_t stepTimeMs = 25) {
    fseq::FseqHeader h;
    h.channelDataOffset = 32;
    h.channelCount = channelCount;
    h.frameCount = frameCount;
    h.stepTimeMs = stepTimeMs;
    return h;
}

// A one-frame v1 FSEQ file whose light k's red byte is k + 1, matching a real exporter's wiring order; a test can tell which position a byte reached.
std::vector<uint8_t> makeFseqV1BytesNumbered(uint16_t lights) {
    const uint32_t channelCount = static_cast<uint32_t>(lights) * 3;
    std::vector<uint8_t> b(32 + channelCount, 0);
    std::memcpy(b.data(), "PSEQ", 4);
    b[4] = 32; b[5] = 0;
    b[6] = 0; b[7] = 1;
    for (int i = 0; i < 4; i++) b[10 + i] = static_cast<uint8_t>(channelCount >> (8 * i));
    b[14] = 1;   // frameCount = 1
    b[18] = 25;
    for (uint16_t k = 0; k < lights; k++) b[32 + static_cast<size_t>(k) * 3] = static_cast<uint8_t>(k + 1);
    return b;
}

// A real v1 FSEQ file's bytes: frame i's channels all hold the byte value i, so a test can tell which frame decoded.
std::vector<uint8_t> makeFseqV1Bytes(uint32_t channelCount, uint32_t frameCount, uint8_t stepTimeMs = 25) {
    std::vector<uint8_t> b(32 + static_cast<size_t>(channelCount) * frameCount, 0);
    std::memcpy(b.data(), "PSEQ", 4);
    b[4] = 32; b[5] = 0;       // channelDataOffset = 32
    b[6] = 0; b[7] = 1;        // minor=0, major=1
    for (int i = 0; i < 4; i++) b[10 + i] = static_cast<uint8_t>(channelCount >> (8 * i));
    for (int i = 0; i < 4; i++) b[14 + i] = static_cast<uint8_t>(frameCount >> (8 * i));
    b[18] = stepTimeMs;
    for (uint32_t f = 0; f < frameCount; f++)
        std::memset(b.data() + 32 + static_cast<size_t>(f) * channelCount, static_cast<int>(f), channelCount);
    return b;
}

// A fresh temp dir as the flash root for one test (the unit_HttpServerModule_sdcard.cpp shape), mounting a card by default; pass false for flash-root-only.
struct SdFixture {
    char root[256];
    bool mounted;
    explicit SdFixture(bool mountSd = true) : mounted(mountSd) {
        static unsigned counter = 0;
        std::snprintf(root, sizeof(root), "%s/mm_fseq_test_%u",
                      std::filesystem::temp_directory_path().string().c_str(), counter++);
        std::filesystem::remove_all(root);
        std::filesystem::create_directories(root);
        platform::fsSetRoot(root);
        if (mounted) {
            platform::SdPinConfig pins{};
            pins.clk = 43; pins.cmd = 44; pins.d0 = 39;
            REQUIRE(platform::sdMount(pins));
        }
    }
    // NOLINTNEXTLINE(bugprone-exception-escape)
    ~SdFixture() noexcept {
        if (mounted) platform::sdUnmount();
        platform::fsSetRoot("");
        std::error_code ec;
        std::filesystem::remove_all(root, ec);
    }
    void writeFseq(const char* path, const std::vector<uint8_t>& bytes) {
        REQUIRE(platform::fsWriteAtomic(path, reinterpret_cast<const char*>(bytes.data()), bytes.size()));
    }
};

// A real 4x4 Layer the effect is parented to, the same fixture shape unit_DemoReelEffect.cpp uses so elapsed()/buffer() resolve through the parent.
struct Scene {
    Layouts layouts;
    GridLayout grid;
    Layer layer;
    FseqPlayerEffect effect;
    Scene() {
        grid.width = 4; grid.height = 4; grid.depth = 1;
        layouts.addChild(&grid);
        layer.setLayouts(&layouts);
        layer.setChannelsPerLight(3);
        layer.addChild(&effect);
    }
};

// A v1 file whose channelDataOffset is pushed past the header's own 32 fixed bytes, the way a real export's variable-length metadata block would; the padding is arbitrary (zero).
std::vector<uint8_t> makeFseqV1BytesWithOffset(uint16_t channelDataOffset, uint32_t channelCount, uint32_t frameCount) {
    std::vector<uint8_t> b(static_cast<size_t>(channelDataOffset) + static_cast<size_t>(channelCount) * frameCount, 0);
    std::memcpy(b.data(), "PSEQ", 4);
    b[4] = static_cast<uint8_t>(channelDataOffset & 0xFF);
    b[5] = static_cast<uint8_t>(channelDataOffset >> 8);
    b[6] = 0; b[7] = 1;
    for (int i = 0; i < 4; i++) b[10 + i] = static_cast<uint8_t>(channelCount >> (8 * i));
    for (int i = 0; i < 4; i++) b[14 + i] = static_cast<uint8_t>(frameCount >> (8 * i));
    b[18] = 25;
    for (uint32_t f = 0; f < frameCount; f++)
        std::memset(b.data() + channelDataOffset + static_cast<size_t>(f) * channelCount, static_cast<int>(f), channelCount);
    return b;
}

// A v2 file declaring zlib compression, with `blockCount` (empty) entries in its compression block table.
std::vector<uint8_t> makeFseqV2ZlibBytes(uint32_t channelCount, uint32_t frameCount, uint8_t blockCount) {
    const size_t channelDataOffset = 32 + static_cast<size_t>(blockCount) * 8;
    std::vector<uint8_t> b(channelDataOffset + static_cast<size_t>(channelCount) * frameCount, 0);
    std::memcpy(b.data(), "PSEQ", 4);
    b[4] = static_cast<uint8_t>(channelDataOffset & 0xFF);
    b[5] = static_cast<uint8_t>(channelDataOffset >> 8);
    b[6] = 0; b[7] = 2;   // minor=0, major=2
    for (int i = 0; i < 4; i++) b[10 + i] = static_cast<uint8_t>(channelCount >> (8 * i));
    for (int i = 0; i < 4; i++) b[14 + i] = static_cast<uint8_t>(frameCount >> (8 * i));
    b[18] = 25;
    b[20] = 2;   // compressionType = zlib
    b[21] = blockCount;
    b[22] = 0;   // sparseRangeCount
    return b;
}

// Scans the fixture and presses play on its first file.
void playFirstScannedFile(FseqPlayerEffect& e) {
    e.setup();
    e.onControlChanged("play");
    REQUIRE(e.stateForTest() == FseqPlayerEffect::PlayState::Playing);
}

} // namespace

// A flash-only board scans exactly like one with a card: no SD-specific check or status, ever.
TEST_CASE("setup scans silently, with no SD-specific check or status") {
    Scene s;
    auto& e = s.effect;
    e.setup();
    CHECK(e.status() == nullptr);
}

TEST_CASE("rescan finds a real .fseq file at the flash root, with no SD mount at all") {
    SdFixture flash(/*mountSd=*/false);
    flash.writeFseq("/show.fseq", makeFseqV1Bytes(9, 3));
    Scene s;
    auto& e = s.effect;
    e.setup();
    REQUIRE(e.fileCountForTest() == 1);
    CHECK(std::string(e.filePathForTest(0)) == "/show.fseq");
}

TEST_CASE("playing a flash-found file decodes and blits its frames, same as an SD one") {
    SdFixture flash(/*mountSd=*/false);
    flash.writeFseq("/show.fseq", makeFseqV1Bytes(/*channelCount=*/48, /*frameCount=*/3));   // 48 = 4x4x1x3
    Scene s;
    auto& e = s.effect;
    playFirstScannedFile(e);
    REQUIRE(e.status() != nullptr);
    CHECK(std::string(e.status()).rfind("playing", 0) == 0);

    const uint8_t* buf = s.layer.buffer().data();
    const size_t bytes = s.layer.buffer().count() * 3;

    e.decodeOneFrameForTest();   // primes the one-tick-ahead pipeline: decodes frame 0, renders nothing yet
    e.tick();

    e.decodeOneFrameForTest();   // frame 0: every byte is 0
    e.tick();
    for (size_t i = 0; i < bytes; i++) CHECK(buf[i] == 0);

    e.decodeOneFrameForTest();   // frame 1: every byte is 1
    e.tick();
    for (size_t i = 0; i < bytes; i++) CHECK(buf[i] == 1);
}

TEST_CASE("setup with a mounted but empty card scans cleanly to an empty file list") {
    SdFixture sd;
    Scene s;
    auto& e = s.effect;
    e.setup();
    CHECK(e.fileCountForTest() == 0);
}

TEST_CASE("rescan finds a real .fseq file, case-insensitively, in a nested folder, skipping dotfiles") {
    SdFixture sd;
    sd.writeFseq("/sd/show.FSEQ", makeFseqV1Bytes(9, 3));
    sd.writeFseq("/sd/shows/nested.fseq", makeFseqV1Bytes(9, 3));
    sd.writeFseq("/sd/.hidden.fseq", makeFseqV1Bytes(9, 3));
    sd.writeFseq("/sd/notes.txt", {1, 2, 3});
    Scene s;
    auto& e = s.effect;
    e.setup();   // rescans once on its own

    REQUIRE(e.fileCountForTest() == 2);   // the dotfile and the .txt left out
    CHECK(std::string(e.filePathForTest(0)) == "/sd/show.FSEQ");
    CHECK(std::string(e.filePathForTest(1)) == "/sd/shows/nested.fseq");
}

TEST_CASE("onFileChanged rescans only for a .fseq path, skipping an unrelated upload") {
    SdFixture sd;
    Scene s;
    auto& e = s.effect;
    e.setup();   // scans the still-empty card

    sd.writeFseq("/sd/new.fseq", makeFseqV1Bytes(9, 3));
    // An unrelated file changed (and names no real file either): no crash, and no whole-tree rescan, so new.fseq stays unseen.
    e.onFileChanged("/.config/SomeModule.json");
    CHECK(e.fileCountForTest() == 0);

    e.onFileChanged("/sd/new.fseq");   // the show's own path: this one does rescan
    CHECK(e.fileCountForTest() == 1);
}

TEST_CASE("prepare() starts playing on its own once there is a file to play") {
    SdFixture sd;
    Scene s;
    auto& e = s.effect;
    // No file: nothing to start, and no crash from trying anyway.
    e.prepare();
    CHECK(e.stateForTest() == FseqPlayerEffect::PlayState::Stopped);

    sd.writeFseq("/sd/show.fseq", makeFseqV1Bytes(9, 3));
    e.onFileChanged("/sd/show.fseq");
    e.prepare();
    CHECK(e.stateForTest() == FseqPlayerEffect::PlayState::Playing);
}

TEST_CASE("playing a real file decodes and blits its frames in order") {
    SdFixture sd;
    sd.writeFseq("/sd/show.fseq", makeFseqV1Bytes(/*channelCount=*/48, /*frameCount=*/3));   // 48 = 4x4x1x3
    Scene s;
    auto& e = s.effect;
    e.setup();
    e.prepare();   // sizes the sink and starts playing on its own
    REQUIRE(e.stateForTest() == FseqPlayerEffect::PlayState::Playing);
    // Pins a real bug: loadTrack's own refreshStatus() must see the state this call transitions to, not the one it leaves, or a successful play reports "stopped".
    REQUIRE(e.status() != nullptr);
    CHECK(std::string(e.status()).rfind("playing", 0) == 0);
    REQUIRE(e.deliversWiringOrder());   // an FSEQ frame is already in wiring order, and this effect is alone on its layer

    const size_t bytes = static_cast<size_t>(s.layer.physicalLightCount()) * 3;
    std::vector<uint8_t> buf(bytes);

    e.decodeOneFrameForTest();   // primes the one-tick-ahead pipeline: decodes frame 0, renders nothing yet
    e.tick();

    e.decodeOneFrameForTest();   // frame 0: every byte is 0
    e.tick();
    e.copyWiringFrame(buf.data(), buf.size(), /*force=*/true);
    for (size_t i = 0; i < bytes; i++) CHECK(buf[i] == 0);

    e.decodeOneFrameForTest();   // frame 1: every byte is 1
    e.tick();
    e.copyWiringFrame(buf.data(), buf.size(), /*force=*/true);
    for (size_t i = 0; i < bytes; i++) CHECK(buf[i] == 1);

    e.decodeOneFrameForTest();   // frame 2, the last one
    e.tick();
    e.copyWiringFrame(buf.data(), buf.size(), /*force=*/true);
    for (size_t i = 0; i < bytes; i++) CHECK(buf[i] == 2);

    // Frame 3 does not exist: the call above rendered frame 2, ran handleEndOfFile (loop on by default: reloads the file) and read frame 0 in the same step.
    CHECK(e.frameIndexForTest() == 1);

    // Pause updates the status line too, not just the state.
    e.onControlChanged("pause");
    REQUIRE(e.status() != nullptr);
    CHECK(std::string(e.status()).rfind("paused", 0) == 0);
}

namespace {

// A three-frame show whose frame f fills every byte with 60 f (0, 60, 120), wide enough for a blend's ramp to show in each value.
std::vector<uint8_t> makeRampFseq() {
    std::vector<uint8_t> b = makeFseqV1Bytes(/*channelCount=*/48, /*frameCount=*/3);
    for (size_t i = 32; i < b.size(); i++) b[i] = static_cast<uint8_t>(b[i] * 60);
    return b;
}

// Play the ramp show, looped or not.
void playRamp(Scene& s, bool loop) {
    auto& e = s.effect;
    e.setLoopForTest(loop);
    e.setup();
    e.prepare();
    REQUIRE(e.stateForTest() == FseqPlayerEffect::PlayState::Playing);
}

// The first byte of each of `steps` frames the player shows, after priming its one-step-ahead read.
std::vector<int> showFrames(Scene& s, int steps) {
    auto& e = s.effect;
    const size_t bytes = static_cast<size_t>(s.layer.physicalLightCount()) * 3;
    std::vector<uint8_t> buf(bytes);
    std::vector<int> shown;
    e.decodeOneFrameForTest();
    for (int step = 0; step < steps; step++) {
        e.decodeOneFrameForTest();
        e.tick();
        e.copyWiringFrame(buf.data(), buf.size(), /*force=*/true);
        shown.push_back(buf[0]);
    }
    return shown;
}

}  // namespace

// A loop shows each frame for one step, the seam too: the step after the last frame shows the first, or the last holds for two and the loop jerks (Macho_roller, 2026-12-02).
TEST_CASE("a looping file shows its first frame on the step after its last, holding none twice") {
    SdFixture sd;
    sd.writeFseq("/sd/ramp.fseq", makeRampFseq());
    Scene s;
    playRamp(s, /*loop=*/true);
    CHECK(showFrames(s, 7) == std::vector<int>{0, 60, 120, 0, 60, 120, 0});
}

// A file of fewer channels than the one before writes only its own: the old file's extra lights go dark rather than holding their last color.
TEST_CASE("a file picked while playing plays at once, and darkens the last file's extra lights") {
    SdFixture sd;
    std::vector<uint8_t> wide = makeFseqV1Bytes(/*channelCount=*/48, /*frameCount=*/2);
    std::vector<uint8_t> narrow = makeFseqV1Bytes(/*channelCount=*/12, /*frameCount=*/2);
    std::fill(wide.begin() + 32, wide.end(), 200);
    std::fill(narrow.begin() + 32, narrow.end(), 50);
    sd.writeFseq("/sd/a.fseq", wide);
    sd.writeFseq("/sd/b.fseq", narrow);
    Scene s;
    auto& e = s.effect;
    e.setup();
    e.prepare();   // plays a.fseq, the first by name
    std::vector<uint8_t> buf(static_cast<size_t>(s.layer.physicalLightCount()) * 3);
    REQUIRE(buf.size() == 48);
    const auto showNext = [&]() {
        e.decodeOneFrameForTest();
        e.tick();
        e.copyWiringFrame(buf.data(), buf.size(), /*force=*/true);
    };
    e.decodeOneFrameForTest();   // primes a's first frame
    showNext();
    CHECK(buf[47] == 200);   // a lights every channel

    e.setFileIndexForTest(1);
    e.onControlChanged("file");
    REQUIRE(e.stateForTest() == FseqPlayerEffect::PlayState::Playing);
    e.decodeOneFrameForTest();   // primes b's first frame
    showNext();
    CHECK(buf[0] == 50);
    CHECK(buf[11] == 50);
    CHECK(buf[12] == 0);   // past b's channels: dark, not a's 200
    CHECK(buf[47] == 0);
}

// An unlooped file keeps its last frame for its own step, then goes dark, and a play starts it again from its first frame.
TEST_CASE("an unlooped file stops dark after its last frame's step, and plays again from its start") {
    SdFixture sd;
    sd.writeFseq("/sd/ramp.fseq", makeRampFseq());
    Scene s;
    playRamp(s, /*loop=*/false);
    CHECK(showFrames(s, 4) == std::vector<int>{0, 60, 120, 0});
    REQUIRE(s.effect.stateForTest() == FseqPlayerEffect::PlayState::Stopped);
    CHECK(s.effect.ends() == 1);
    s.effect.onControlChanged("play");
    CHECK(showFrames(s, 2) == std::vector<int>{0, 60});
}

// A real exporter already writes wiring order; alone on a serpentine layout the frame must reach the output unmapped, not mapped a second time.
TEST_CASE("playing on a serpentine layout keeps the frame in wiring order") {
    SdFixture sd;
    sd.writeFseq("/sd/wiring.fseq", makeFseqV1BytesNumbered(16));

    Layouts layouts;
    GridLayout grid;
    grid.width = 4; grid.height = 4; grid.depth = 1;
    grid.serpentine = true;   // the mapping a second application would scramble
    layouts.addChild(&grid);
    Layer layer;
    layer.setLayouts(&layouts);
    layer.setChannelsPerLight(3);
    FseqPlayerEffect e;
    layer.addChild(&e);

    e.setup();
    e.defineControls();
    layer.applyState();   // builds the serpentine LUT too, not just this effect's own prepare()
    e.onControlChanged("play");
    REQUIRE(e.deliversWiringOrder());
    REQUIRE(layer.lut().hasLUT());         // serpentine: the mapping is not the identity
    REQUIRE(layer.wiringSource() == &e);   // alone on its layer, sender-mapped: straight to the output, no layer remap

    e.decodeOneFrameForTest();   // primes the one-tick-ahead pipeline: decodes frame 0, renders nothing yet
    e.tick();

    e.decodeOneFrameForTest();
    e.tick();

    std::vector<uint8_t> out(16 * 3, 0);
    e.copyWiringFrame(out.data(), out.size(), /*force=*/true);
    for (uint8_t k = 0; k < 16; k++) CHECK(out[k * 3] == k + 1);   // light k shows what was authored for k, not the serpentine's remap
}

TEST_CASE("release() forces a clean stop, so a later re-enable never resumes into freed buffers") {
    Scene s;
    auto& e = s.effect;
    e.setStateForTest(FseqPlayerEffect::PlayState::Playing);
    e.release();
    CHECK(e.stateForTest() == FseqPlayerEffect::PlayState::Stopped);
}

TEST_CASE("a stopped player owns its background (clears to black), but a paused one re-blits the same frame") {
    Scene s;
    auto& e = s.effect;
    uint8_t* buf = const_cast<uint8_t*>(s.layer.buffer().data());
    const size_t bytes = s.layer.buffer().count() * 3;
    constexpr uint8_t kStale = 0xA7;   // a value no real frame would coincidentally produce

    std::memset(buf, kStale, bytes);
    REQUIRE(e.stateForTest() == FseqPlayerEffect::PlayState::Stopped);   // the default, no file
    e.tick();
    for (size_t i = 0; i < bytes; i++) CHECK(buf[i] == 0);   // owns its background: goes black

    std::memset(buf, kStale, bytes);
    e.setStateForTest(FseqPlayerEffect::PlayState::Paused);
    e.tick();
    // No frame has ever decoded, so a paused transport has nothing to show: the sink stays as it was, no crash.
    for (size_t i = 0; i < bytes; i++) CHECK(buf[i] == kStale);
}

TEST_CASE("play with no .fseq file does nothing") {
    Scene s;
    auto& e = s.effect;
    e.onControlChanged("play");
    CHECK(e.stateForTest() == FseqPlayerEffect::PlayState::Stopped);
}

TEST_CASE("play of a file gone from disk fails gracefully rather than pretending to start, and counts as an end a playlist moves on at") {
    SdFixture sd;
    sd.writeFseq("/sd/a.fseq", makeFseqV1Bytes(10, 2));
    Scene s;
    auto& e = s.effect;
    e.setup();
    REQUIRE(e.fileCountForTest() == 1);
    std::filesystem::remove(std::string(sd.root) + "/sd/a.fseq");   // gone, with no rescan to say so
    e.onControlChanged("play");
    // loadTrack's open fails, so playback never actually starts.
    CHECK(e.stateForTest() == FseqPlayerEffect::PlayState::Stopped);
    REQUIRE(e.status() != nullptr);
    CHECK(e.severity() == MoonModule::Severity::Error);
    CHECK(e.ends() == 0);   // counted at the next tick, after a playlist applying this look took its count
    e.tick20ms();
    CHECK(e.ends() == 1);
}

// A playlist item of 0 seconds waits for its look's end; a player with no show to play ends at once rather than holding the playlist.
TEST_CASE("a player with no .fseq file to play counts an end at its first tick") {
    SdFixture sd;
    Scene s;
    auto& e = s.effect;
    e.setup();
    REQUIRE(e.fileCountForTest() == 0);
    e.prepare();
    CHECK(e.ends() == 0);
    e.tick20ms();
    CHECK(e.ends() == 1);
}

// An end owed when the player was switched off is not counted after it is switched on again.
TEST_CASE("a released player counts no end it owed before the release") {
    SdFixture sd;
    Scene s;
    auto& e = s.effect;
    e.setup();
    e.prepare();   // no file to play: an end is owed at the next tick
    e.release();
    e.tick20ms();
    CHECK(e.ends() == 0);
}

// The file select's options live in the list a release frees, so a state save after a disable reads the kept path, not freed options.
TEST_CASE("a released player shows its file as the kept path") {
    SdFixture sd;
    sd.writeFseq("/sd/a.fseq", makeFseqV1Bytes(10, 2));
    Scene s;
    auto& e = s.effect;
    e.setup();
    const auto fileType = [&e]() {
        for (uint8_t i = 0; i < e.controls().count(); i++)
            if (std::strcmp(e.controls()[i].name, "file") == 0) return e.controls()[i].type;
        FAIL("no file control");
        return ControlType::Bool;
    };
    REQUIRE(fileType() == ControlType::Select);
    e.release();
    CHECK(fileType() == ControlType::Text);
}

TEST_CASE("pause only takes effect while playing") {
    Scene s;
    auto& e = s.effect;
    e.setStateForTest(FseqPlayerEffect::PlayState::Stopped);
    e.onControlChanged("pause");
    CHECK(e.stateForTest() == FseqPlayerEffect::PlayState::Stopped);

    e.setStateForTest(FseqPlayerEffect::PlayState::Playing);
    e.onControlChanged("pause");
    CHECK(e.stateForTest() == FseqPlayerEffect::PlayState::Paused);

    e.onControlChanged("pause");   // already paused: no further change
    CHECK(e.stateForTest() == FseqPlayerEffect::PlayState::Paused);
}

TEST_CASE("stop resets the frame position and only applies while playing or paused") {
    Scene s;
    auto& e = s.effect;
    e.onControlChanged("stop");   // Stopped -> Stopped: a no-op, not a crash
    CHECK(e.stateForTest() == FseqPlayerEffect::PlayState::Stopped);

    e.setStateForTest(FseqPlayerEffect::PlayState::Playing);
    e.setHeaderForTest(makeHeader(10, 100));
    e.onControlChanged("stop");
    CHECK(e.stateForTest() == FseqPlayerEffect::PlayState::Stopped);
    CHECK(e.frameIndexForTest() == 0);
}

// Plays `bytes` as the only file and checks loadTrack refuses it: transport stopped, `status` named, severity Error.
static void expectRefused(const char* path, const std::vector<uint8_t>& bytes, const char* status) {
    SdFixture sd;
    sd.writeFseq(path, bytes);
    Scene s;
    auto& e = s.effect;
    e.setup();

    e.onControlChanged("play");
    CHECK(e.stateForTest() == FseqPlayerEffect::PlayState::Stopped);
    REQUIRE(e.status() != nullptr);
    CHECK(std::string(e.status()) == status);
    CHECK(e.severity() == MoonModule::Severity::Error);
}

TEST_CASE("a header with 0 channels or 0 frames fails to load with its own status, not out of memory") {
    expectRefused("/sd/empty.fseq", makeFseqV1Bytes(/*channelCount=*/10, /*frameCount=*/0), "empty show: 0 channels or frames");
}

TEST_CASE("a zlib file fails to load on host with its own status, not a generic read failure") {
    expectRefused("/sd/z.fseq", makeFseqV2ZlibBytes(/*channelCount=*/10, /*frameCount=*/5, /*blockCount=*/2), "zlib plays on ESP32 only");
}

TEST_CASE("a zlib file declaring no compression blocks is refused by name, before the platform check") {
    expectRefused("/sd/z0.fseq", makeFseqV2ZlibBytes(/*channelCount=*/10, /*frameCount=*/5, /*blockCount=*/0), "zlib file declares no compression blocks");
}

TEST_CASE("a scanned path past kPathCap is skipped, not truncated into a different file, with a named warning") {
    SdFixture sd;
    sd.writeFseq("/sd/good.fseq", makeFseqV1Bytes(10, 2));
    const std::string longName(119, 'x');   // "/sd/" + name + ".fseq" is 128 characters, which with its NUL is one past MediaFileList::kPathCap (128)
    sd.writeFseq(("/sd/" + longName + ".fseq").c_str(), makeFseqV1Bytes(10, 2));

    Scene s;
    auto& e = s.effect;
    e.setup();   // rescans once on its own

    CHECK(e.fileCountForTest() == 1);   // the oversized path was skipped; the short one still scanned
    REQUIRE(e.status() != nullptr);
    CHECK(e.severity() == MoonModule::Severity::Warning);
    CHECK(std::string(e.status()).find("left out") != std::string::npos);
}

TEST_CASE("fpsSource=manual: the fps slider sets the playback rate directly, ignoring the file's own step time") {
    Scene s;
    auto& e = s.effect;
    e.setFpsSourceForTest(FseqPlayerEffect::kFpsManual);
    // The file's stepTimeMs (25ms, i.e. 40fps) deliberately differs from every fps set below, to prove the slider wins.
    e.setHeaderForTest(makeHeader(10, 50, /*stepTimeMs=*/25));
    e.setFpsForTest(30);
    CHECK(e.effectiveStepMsForTest() == 33);   // 1000/30, rounded down

    e.setFpsForTest(20);
    CHECK(e.effectiveStepMsForTest() == 50);   // 1000/20
    e.setFpsForTest(1);
    CHECK(e.effectiveStepMsForTest() == 1000);
    e.setFpsForTest(50);
    CHECK(e.effectiveStepMsForTest() == 20);   // the ceiling the `fps` control allows: tick20ms's own cadence
}

TEST_CASE("choosing fpsSource=manual shows the fps slider, and choosing file hides it again") {
    Scene s;
    auto& e = s.effect;
    e.defineControls();
    const auto fpsHidden = [&e]() {
        for (uint8_t i = 0; i < e.controls().count(); i++)
            if (std::strcmp(e.controls()[i].name, "fps") == 0) return e.controls()[i].hidden;
        FAIL("no fps control");
        return false;
    };
    CHECK(fpsHidden());   // the file's own rate is the default, so the slider has nothing to say

    e.setFpsSourceForTest(FseqPlayerEffect::kFpsManual);
    e.onControlChanged("fpsSource");
    CHECK_FALSE(fpsHidden());

    e.setFpsSourceForTest(FseqPlayerEffect::kFpsFromFile);
    e.onControlChanged("fpsSource");
    CHECK(fpsHidden());
}

TEST_CASE("fpsSource=file is the default, and reads the track's own stepTimeMs directly") {
    Scene s;
    auto& e = s.effect;
    // Reading the file's rate without ever touching setFpsSourceForTest proves kFpsFromFile is the real default.
    e.setHeaderForTest(makeHeader(10, 50, /*stepTimeMs=*/25));
    CHECK(e.effectiveStepMsForTest() == 25);   // the file's own rate, not the fps_ default of 30 (33ms)

    e.setHeaderForTest(makeHeader(10, 50, /*stepTimeMs=*/100));
    CHECK(e.effectiveStepMsForTest() == 100);   // 10fps, well under the cap
}

TEST_CASE("fpsSource=file caps a rate faster than 50fps rather than honoring it") {
    Scene s;
    auto& e = s.effect;
    e.setHeaderForTest(makeHeader(10, 50, /*stepTimeMs=*/10));   // 100fps authored, double the cap
    CHECK(e.effectiveStepMsForTest() == 20);   // clamped to 1000/50, tick20ms's own cadence

    e.setHeaderForTest(makeHeader(10, 50, /*stepTimeMs=*/0));   // an unauthored rate: default to the cap, not a /0
    CHECK(e.effectiveStepMsForTest() == 20);
}

TEST_CASE("loading a file-sourced track faster than 50fps warns, naming the rate it asked for") {
    SdFixture sd;
    // stepTimeMs=10 is 100fps, double the cap this rate source can honor.
    sd.writeFseq("/sd/fast.fseq", makeFseqV1Bytes(10, 3, /*stepTimeMs=*/10));
    Scene s;
    auto& e = s.effect;
    playFirstScannedFile(e);
    REQUIRE(e.status() != nullptr);
    CHECK(e.severity() == MoonModule::Severity::Warning);
    CHECK(std::string(e.status()).find("100") != std::string::npos);
    CHECK(std::string(e.status()).find("50") != std::string::npos);
}

TEST_CASE("a manual-mode load never warns about the file's own rate, however fast it is authored") {
    SdFixture sd;
    sd.writeFseq("/sd/fast.fseq", makeFseqV1Bytes(10, 3, /*stepTimeMs=*/10));
    Scene s;
    auto& e = s.effect;
    e.setup();
    e.setFpsSourceForTest(FseqPlayerEffect::kFpsManual);

    e.onControlChanged("play");
    REQUIRE(e.stateForTest() == FseqPlayerEffect::PlayState::Playing);
    REQUIRE(e.status() != nullptr);
    CHECK(e.severity() != MoonModule::Severity::Warning);
}

// Each end counts, looped or not: a playlist item of duration 0 moves on at the next one.
TEST_CASE("a looped file starts again at frame 0 at its end, and counts the end") {
    SdFixture sd;
    sd.writeFseq("/sd/show.fseq", makeFseqV1Bytes(10, 3));
    Scene s;
    auto& e = s.effect;
    playFirstScannedFile(e);
    REQUIRE(e.ends() == 0);

    e.handleEndOfFileForTest();
    CHECK(e.frameIndexForTest() == 0);
    CHECK(e.stateForTest() == FseqPlayerEffect::PlayState::Playing);
    CHECK(e.ends() == 1);
    e.handleEndOfFileForTest();
    CHECK(e.ends() == 2);
}

TEST_CASE("an unlooped file stops at its end with no further read, and counts the end") {
    Scene s;
    auto& e = s.effect;
    e.setStateForTest(FseqPlayerEffect::PlayState::Playing);
    e.setLoopForTest(false);
    e.setHeaderForTest(makeHeader(10, 50));

    e.handleEndOfFileForTest();   // returns before ever touching loadTrack or the card
    CHECK(e.stateForTest() == FseqPlayerEffect::PlayState::Stopped);
    CHECK(e.frameIndexForTest() == 0);
    CHECK(e.ends() == 1);
}

TEST_CASE("a channelDataOffset past the buffered header region is skipped, landing frame data correctly") {
    SdFixture sd;
    // channelDataOffset (5000) exceeds the 4096-byte buffered header region: skipHeaderGap must consume the gap from the live stream so frame 0 still starts at the right byte.
    sd.writeFseq("/sd/gap.fseq", makeFseqV1BytesWithOffset(5000, /*channelCount=*/48, /*frameCount=*/3));
    Scene s;
    auto& e = s.effect;
    playFirstScannedFile(e);

    const uint8_t* buf = s.layer.buffer().data();
    const size_t bytes = s.layer.buffer().count() * 3;
    e.decodeOneFrameForTest();   // primes the one-tick-ahead pipeline: decodes frame 0, renders nothing yet
    e.tick();
    e.decodeOneFrameForTest();   // frame 0: every byte is 0, same as the no-gap decode test
    e.tick();
    for (size_t i = 0; i < bytes; i++) CHECK(buf[i] == 0);
    e.decodeOneFrameForTest();   // frame 1: every byte is 1
    e.tick();
    for (size_t i = 0; i < bytes; i++) CHECK(buf[i] == 1);
}

// A show cue names its file: the pick follows it through a rescan, and when that file is away the cue fails visibly rather than another show playing in its place.
TEST_CASE("the picked file stays the pick as files leave the disk") {
    SdFixture sd;
    sd.writeFseq("/sd/a.fseq", makeFseqV1Bytes(10, 2));
    sd.writeFseq("/sd/b.fseq", makeFseqV1Bytes(10, 2));
    Scene s;
    auto& e = s.effect;
    e.setup();
    e.setFileIndexForTest(1);   // b.fseq

    SUBCASE("another file leaves: the pick moves up a place with its file") {
        std::filesystem::remove(std::string(sd.root) + "/sd/a.fseq");
        e.onFileChanged("/sd/a.fseq");
        REQUIRE(e.fileCountForTest() == 1);
        CHECK(e.fileIndexForTest() == 0);
    }
    SUBCASE("the picked file leaves: it stays listed and fails to read, rather than another file playing") {
        std::filesystem::remove(std::string(sd.root) + "/sd/b.fseq");
        e.onFileChanged("/sd/b.fseq");
        REQUIRE(e.fileCountForTest() == 2);
        CHECK(std::strcmp(e.filePathForTest(e.fileIndexForTest()), "/sd/b.fseq") == 0);
        e.onControlChanged("play");
        CHECK(e.stateForTest() == FseqPlayerEffect::PlayState::Stopped);
        CHECK(e.severity() == MoonModule::Severity::Error);
    }
}

TEST_CASE("a saved file no option names becomes the listed pick, rather than another file") {
    SdFixture sd;
    sd.writeFseq("/sd/a.fseq", makeFseqV1Bytes(10, 2));
    Scene s;
    auto& e = s.effect;
    e.setup();
    e.onUnlistedLabel("file", "/sd/gone.fseq");
    REQUIRE(e.fileCountForTest() == 2);
    CHECK(std::strcmp(e.filePathForTest(e.fileIndexForTest()), "/sd/gone.fseq") == 0);
}

TEST_CASE("a released player holds no buffers, keeps its picked file, and scans again when enabled") {
    SdFixture sd;
    sd.writeFseq("/sd/a.fseq", makeFseqV1Bytes(10, 3));
    sd.writeFseq("/sd/b.fseq", makeFseqV1Bytes(10, 3));
    Scene s;
    auto& e = s.effect;
    e.setup();
    e.setFileIndexForTest(1);
    e.onControlChanged("play");
    REQUIRE(e.stateForTest() == FseqPlayerEffect::PlayState::Playing);
    CHECK(e.scratchBytesForTest() > 0);

    e.release();
    CHECK(e.scratchBytesForTest() == 0);
    CHECK(e.fileCountForTest() == 0);   // the list is freed, its picked path kept

    e.prepare();   // enabled again: the list comes back and the stopped player starts on its own, on the file it had
    CHECK(e.scratchBytesForTest() > 0);
    CHECK(e.stateForTest() == FseqPlayerEffect::PlayState::Playing);
    REQUIRE(e.status() != nullptr);
    CHECK(std::string(e.status()) == "playing: /sd/b.fseq");
}

TEST_CASE("the file picker lists the files sorted by name, whatever order the filesystem gives") {
    SdFixture sd;
    sd.writeFseq("/sd/b.fseq", makeFseqV1Bytes(10, 2));   // written second-name first
    sd.writeFseq("/sd/a.fseq", makeFseqV1Bytes(10, 2));
    Scene s;
    auto& e = s.effect;
    e.setup();
    REQUIRE(e.fileCountForTest() == 2);
    CHECK(std::string(e.filePathForTest(0)) == "/sd/a.fseq");
    CHECK(std::string(e.filePathForTest(1)) == "/sd/b.fseq");
}

// An effect built as a probe, as the type list builds one of each type, has no layer: preparing it sizes zero lights rather than reading a missing layer. GCC 16 in Release found the path.
TEST_CASE("an FSEQ player with no layer prepares to zero lights") {
    FseqPlayerEffect e;
    e.prepare();                              // crashed through channelsPerLight() before the guard
    CHECK_FALSE(e.deliversWiringOrder());     // a frame with no layer is placed nowhere, so it is not in wiring order
}
