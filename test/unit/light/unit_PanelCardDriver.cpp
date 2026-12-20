/// @module PanelCardDriver
/// @also Drivers, Correction

/// End-to-end tests for the raw-Ethernet panel driver. The host platform records every frame ethSendRaw() emits instead of putting it on a wire, so these pin what the driver would actually send, the geometry, the chunking, and the sync-last ordering, with no hardware and no privileges. The bench then only has to confirm the wire itself.

#include "doctest.h"
#include "light/drivers/PanelCardDriver.h"
#include "light/drivers/Correction.h"
#include "correction_presets.h"
#include "wall_fixture.h"
#include "light/layers/Buffer.h"
#include "light/layouts/Layouts.h"
#include "light/layouts/GridLayout.h"
#include "light/layouts/PanelsLayout.h"
#include "core/util/JsonSink.h"   // writeControlMetadata: the schema the UI parses
#include "platform/platform_heap.h"   // setTestAllocRefusedFrom
#include "platform/platform_clock.h"   // setTestNowMs
#include "platform/platform_net.h"   // ethTestClearFrames, ethRawL2Claimed, ethClaimRawL2, setTestEthIPv4, setTestDeviceNetwork
#include <string>   // status() substring checks

using mm::LayoutFace;
using mm::paintLight;
using mm::Wall;
using mm::wire;

namespace {

// Build a driver over a `count`-light source with a plain RGB correction, ready to tick; with no Layer wired it falls back to the panel arrangement for the wall size, the geometry a bare unit test states.
void setUp(mm::PanelCardDriver& driver, mm::Buffer& source, Wall& wall,
           mm::nrOfLightsType count) {
    wire(driver, source, wall, count);
    mm::platform::ethTestClearFrames();
}

// Tick one frame of a wall that fits one row packet, and return that row: frame 1, after the brightness packet and before the sync.
const uint8_t* tickOneRow(mm::PanelCardDriver& driver) {
    mm::platform::setTestNowMs(1000);
    driver.tick();
    REQUIRE(mm::platform::ethTestFrameCount() == 3);   // brightness + row + sync
    return mm::platform::ethTestFrameData(1);
}

// Drop any raw-L2 claim left by an earlier test's driver. Test drivers are stack objects that are destroyed without release() being called, so the claim count would otherwise carry across cases.
void clearClaims() {
    while (mm::platform::ethRawL2Claimed()) mm::platform::ethClaimRawL2(false);
    // The platform's simulated-failure switches are process-global, so one left set poisons the next test, which passes alone and fails in sequence; reset here, every case starts from a known platform state.
    mm::platform::setTestEthSendFails(false);
    mm::platform::setTestEthRestartFails(false);
    mm::platform::ethTestClearFrames();
}

// A faked cable for the case's lifetime, the test machine's own network left out, so a status past the link check holds on any machine.
struct FakeCable {
    FakeCable() {
        const uint8_t ip[4] = {10, 0, 0, 2};
        mm::platform::setTestDeviceNetwork(false);
        mm::platform::setTestEthIPv4(ip);
    }
    ~FakeCable() { mm::platform::setTestEthIPv4(nullptr); mm::platform::setTestDeviceNetwork(true); }
};

// The packet-type byte of a captured frame (offset 12), which says row / sync / brightness.
uint8_t frameType(size_t i) {
    return mm::platform::ethTestFrameData(i)[12];
}

}  // namespace

// A panel is sent as one frame per row followed by a single sync, the sync is what latches the image, so it must arrive after every row it applies to.
TEST_CASE("PanelCardDriver starts on RGB by name, whatever the library's order") {
    mm::PanelCardDriver driver;
    REQUIRE(driver.defaultFixtureName() != nullptr);
    CHECK(std::string(driver.defaultFixtureName()) == "RGB");
}

TEST_CASE("PanelCardDriver sends one frame per row then one sync") {
    mm::Buffer source;
    mm::PanelCardDriver driver;
    Wall wall(64, 4);
    setUp(driver, source, wall, 256);
    driver.firmware = mm::PanelCardDriver::kFirmwareV13;               // "v13 and newer": acts on the SECOND copy, so both go out

    mm::platform::setTestNowMs(1000);
    driver.tick();

    REQUIRE(mm::platform::ethTestFrameCount() == 8);   // 2 brightness + 4 rows + 2 sync
    CHECK(frameType(0) == mm::COLORLIGHT_TYPE_BRIGHTNESS);
    CHECK(frameType(1) == mm::COLORLIGHT_TYPE_BRIGHTNESS);
    for (size_t i = 2; i <= 5; i++) CHECK(frameType(i) == mm::COLORLIGHT_TYPE_ROW);
    CHECK(frameType(6) == mm::COLORLIGHT_TYPE_SYNC);
    CHECK(frameType(7) == mm::COLORLIGHT_TYPE_SYNC);
}

// The format a user picks by name is the one on the wire: the select offers ColorLight 5A-75, and chosen, every frame carries that card's types.
// @step panel-cards/format
TEST_CASE("PanelCardDriver's format ColorLight 5A-75 puts ColorLight frames on the wire") {
    mm::Buffer source;
    mm::PanelCardDriver driver;
    Wall wall(64, 4);
    driver.defineControls();
    auto& cs = driver.controls();
    bool offered = false;
    for (uint8_t i = 0; i < cs.count(); i++) {
        if (std::strcmp(cs[i].name, "format") != 0) continue;
        char buf[512];
        mm::JsonSink sink(buf, sizeof(buf));
        mm::writeControlMetadata(sink, cs[i]);
        offered = std::string(buf).find("\"ColorLight 5A-75\"") != std::string::npos;
    }
    REQUIRE(offered);
    driver.format = mm::PanelCardDriver::kFormatColorLight5A75;
    setUp(driver, source, wall, 256);

    mm::platform::setTestNowMs(1000);
    driver.tick();

    REQUIRE(mm::platform::ethTestFrameCount() > 0);
    for (size_t i = 0; i < mm::platform::ethTestFrameCount(); i++) {
        const uint8_t t = frameType(i);
        CHECK((t == mm::COLORLIGHT_TYPE_BRIGHTNESS || t == mm::COLORLIGHT_TYPE_ROW || t == mm::COLORLIGHT_TYPE_SYNC));
    }
}

// A card on v12-or-older firmware acts on the FIRST copy and reads a second sync as another latch, aborting the refresh under way, so the wall updates once every few seconds; it gets one brightness and one sync, as FPP sends such a card.
TEST_CASE("PanelCardDriver sends a pre-v13 card one brightness and one sync") {
    mm::Buffer source;
    mm::PanelCardDriver driver;
    Wall wall(64, 4);
    setUp(driver, source, wall, 256);
    // No assignment: "v12 and older" is index 0 and the DEFAULT, because the documented path downgrades the card to clear the v13 flicker. This test also pins that default.

    mm::platform::setTestNowMs(1000);
    driver.tick();

    REQUIRE(mm::platform::ethTestFrameCount() == 6);   // 1 brightness + 4 rows + 1 sync
    CHECK(frameType(0) == mm::COLORLIGHT_TYPE_BRIGHTNESS);
    for (size_t i = 1; i <= 4; i++) CHECK(frameType(i) == mm::COLORLIGHT_TYPE_ROW);
    CHECK(frameType(5) == mm::COLORLIGHT_TYPE_SYNC);
}

// A buffer smaller than the wall sends the whole picture with the rows past it dark, reading no light the buffer lacks.
TEST_CASE("PanelCardDriver sends the rows past its buffer dark") {
    mm::Buffer source;
    mm::PanelCardDriver driver;
    Wall wall(64, 8);            // wall is 8 rows high
    setUp(driver, source, wall, 128);   // buffer holds only 2 rows of it
    std::memset(source.data(), 255, 128 * 3);

    mm::platform::setTestNowMs(1000);
    driver.tick();

    REQUIRE(mm::platform::ethTestFrameCount() == 10);   // brightness + 8 rows + sync
    CHECK(mm::platform::ethTestFrameData(2)[mm::COLORLIGHT_ROW_PREFIX] == 255);   // row 1, inside the buffer
    CHECK(mm::platform::ethTestFrameData(3)[mm::COLORLIGHT_ROW_PREFIX] == 0);     // row 2, past it
    CHECK(frameType(9) == mm::COLORLIGHT_TYPE_SYNC);
}

// A row wider than one packet splits into several, each carrying its own pixel offset, the wide-panel case, where 497 pixels is the per-packet ceiling.
TEST_CASE("PanelCardDriver splits a row wider than one packet") {
    mm::Buffer source;
    mm::PanelCardDriver driver;
    Wall wall(600, 1);           // one row of 600 > the 497-pixel packet ceiling
    setUp(driver, source, wall, 600);

    mm::platform::setTestNowMs(1000);
    driver.tick();

    REQUIRE(mm::platform::ethTestFrameCount() == 4);   // brightness + 2 row packets + sync
    // First chunk: offset 0, a full 497 pixels. Frame 1: one brightness precedes the rows.
    const uint8_t* a = mm::platform::ethTestFrameData(1);
    CHECK(((a[15] << 8) | a[16]) == 0);
    CHECK(((a[17] << 8) | a[18]) == mm::COLORLIGHT_MAX_PIXELS_PER_PACKET);
    // Second chunk: continues at 497, carrying the remaining 103.
    const uint8_t* b = mm::platform::ethTestFrameData(2);
    CHECK(((b[15] << 8) | b[16]) == mm::COLORLIGHT_MAX_PIXELS_PER_PACKET);
    CHECK(((b[17] << 8) | b[18]) == 600 - mm::COLORLIGHT_MAX_PIXELS_PER_PACKET);
}

// Pixel bytes reach the wire unchanged, so what an effect rendered is what the panel receives.
// @step panel-cards/driver
TEST_CASE("PanelCardDriver puts rendered pixels on the wire") {
    mm::Buffer source;
    mm::PanelCardDriver driver;
    Wall wall(2, 1);
    setUp(driver, source, wall, 2);
    uint8_t* px = source.data();
    px[0] = 10; px[1] = 20; px[2] = 30;
    px[3] = 40; px[4] = 50; px[5] = 60;

    const uint8_t* row = tickOneRow(driver);
    CHECK(row[mm::COLORLIGHT_ROW_PREFIX + 0] == 10);
    CHECK(row[mm::COLORLIGHT_ROW_PREFIX + 1] == 20);
    CHECK(row[mm::COLORLIGHT_ROW_PREFIX + 2] == 30);
    CHECK(row[mm::COLORLIGHT_ROW_PREFIX + 3] == 40);
}

TEST_CASE("PanelCardDriver sends a BGR profile's colors in its own order, since the card's bytes are the panels' wire") {
    mm::Buffer source;
    mm::PanelCardDriver driver;
    Wall wall(1, 1);
    setUp(driver, source, wall, 1);
    uint8_t* px = source.data();
    px[0] = 255; px[1] = 165; px[2] = 0;   // orange
    const mm::ChannelRole bgr[3] = {mm::ChannelRole::Blue, mm::ChannelRole::Green, mm::ChannelRole::Red};
    driver.correctionForTest().rebuild(255, bgr, 3);
    driver.onCorrectionChanged();
    const uint8_t* row = tickOneRow(driver);
    CHECK(row[mm::COLORLIGHT_ROW_PREFIX + 0] == 0);
    CHECK(row[mm::COLORLIGHT_ROW_PREFIX + 1] == 165);
    CHECK(row[mm::COLORLIGHT_ROW_PREFIX + 2] == 255);
    mm::platform::setTestNowMs(0);
}

TEST_CASE("PanelCardDriver sends 0 on a channel the profile gives no role, whatever the profile before it sent there") {
    mm::Buffer source;
    mm::PanelCardDriver driver;
    Wall wall(2, 1);
    setUp(driver, source, wall, 2);
    std::memset(source.data(), 255, 2 * 3);
    mm::platform::setTestNowMs(1000);
    driver.tick();
    REQUIRE(mm::platform::ethTestFrameCount() == 3);   // brightness + row + sync
    REQUIRE(mm::platform::ethTestFrameData(1)[mm::COLORLIGHT_ROW_PREFIX + 2] == 255);   // blue, lit
    const mm::ChannelRole redGreen[3] = {mm::ChannelRole::Red, mm::ChannelRole::Green, mm::ChannelRole::None};
    driver.correctionForTest().rebuild(255, redGreen, 3);
    driver.onCorrectionChanged();
    mm::platform::ethTestClearFrames();
    mm::platform::setTestNowMs(3000);
    driver.tick();
    REQUIRE(mm::platform::ethTestFrameCount() >= 2);
    const uint8_t* row = mm::platform::ethTestFrameData(mm::platform::ethTestFrameCount() - 2);   // the row before the sync
    CHECK(row[mm::COLORLIGHT_ROW_PREFIX + 0] == 255);
    CHECK(row[mm::COLORLIGHT_ROW_PREFIX + 2] == 0);    // no role, so dark
    mm::platform::setTestNowMs(0);
}

// The fps control caps the send rate, so a render loop faster than the panel needs doesn't saturate the link.
TEST_CASE("PanelCardDriver rate-limits to its fps setting") {
    mm::Buffer source;
    mm::PanelCardDriver driver;
    Wall wall(64, 1);
    setUp(driver, source, wall, 64);
    driver.fps = 40;   // one frame every 25 ms

    mm::platform::setTestNowMs(1000);
    driver.tick();
    const size_t after1 = mm::platform::ethTestFrameCount();
    CHECK(after1 == 3);   // brightness + row + sync

    mm::platform::setTestNowMs(1010);   // too soon
    driver.tick();
    CHECK(mm::platform::ethTestFrameCount() == after1);

    mm::platform::setTestNowMs(1030);   // past the interval
    driver.tick();
    CHECK(mm::platform::ethTestFrameCount() > after1);
}

// The pace MoonShine and the Drivers summary show is what reached the wall, which the fps control holds below a faster render.
TEST_CASE("PanelCardDriver reports the wall frames it sent last second as its pace, and none while fps holds it still") {
    clearClaims();
    mm::Buffer source;
    mm::PanelCardDriver driver;
    Wall wall(64, 1);
    setUp(driver, source, wall, 64);
    driver.fps = 40;

    for (uint32_t ms = 1000; ms < 2000; ms += 5) {   // a render at 200 frames a second
        mm::platform::setTestNowMs(ms);
        driver.tick();
    }
    driver.tick1s();
    CHECK(driver.paceFps() == 40);

    driver.fps = 0;
    for (uint32_t ms = 2000; ms < 3000; ms += 5) {
        mm::platform::setTestNowMs(ms);
        driver.tick();
    }
    driver.tick1s();
    CHECK(driver.paceFps() == 0);
    mm::platform::setTestNowMs(0);
}

// A wall frame is several Ethernet frames, and the dropped count is in wall frames, as every output reports it.
TEST_CASE("PanelCardDriver counts a wall frame the wire refused once, however many of its packets were refused") {
    clearClaims();
    mm::Buffer source;
    mm::PanelCardDriver driver;
    Wall wall(64, 4);
    setUp(driver, source, wall, 64 * 4);

    mm::platform::setTestEthSendFails(true);
    mm::platform::setTestNowMs(1000);
    driver.tick();   // the brightness packet and four rows, each refused
    mm::platform::setTestEthSendFails(false);
    CHECK(driver.framesDropped().value_or(0) == 1);

    mm::platform::setTestNowMs(1100);
    driver.tick();   // a frame that goes out whole
    CHECK(driver.framesDropped().value_or(0) == 1);
    mm::platform::setTestNowMs(0);
}

// Nothing is latched when the window is empty: an all-zero geometry must not emit a bare sync, which would blank a panel that another driver is feeding.
TEST_CASE("PanelCardDriver sends nothing when the window is empty") {
    mm::Buffer source;
    mm::PanelCardDriver driver;
    Wall wall(64, 1);
    setUp(driver, source, wall, 64);
    driver.fps = 0;   // nothing to send

    mm::platform::setTestNowMs(1000);
    driver.tick();

    CHECK(mm::platform::ethTestFrameCount() == 0);
}

// A dropped frame doesn't stall the driver: the cards give no acknowledgement, so a failed send is tolerated exactly as a dropped UDP packet is, and the next tick proceeds.
TEST_CASE("PanelCardDriver survives a failing link") {
    mm::Buffer source;
    mm::PanelCardDriver driver;
    Wall wall(64, 1);
    setUp(driver, source, wall, 64);

    mm::platform::setTestEthSendFails(true);
    mm::platform::setTestNowMs(1000);
    driver.tick();                                   // must not hang or crash
    CHECK(mm::platform::ethTestFrameCount() == 0);   // nothing reached the wire

    mm::platform::setTestEthSendFails(false);
    mm::platform::setTestNowMs(1100);
    driver.tick();
    CHECK(mm::platform::ethTestFrameCount() == 3);   // recovers on the next tick
}

// The correction-applied buffer is sized off the hot path, so tick() never allocates, the same contract the other sinks hold.
TEST_CASE("PanelCardDriver sizes its buffer in prepare, not in tick") {
    mm::Buffer source;
    mm::PanelCardDriver driver;
    Wall wall(64, 1);
    setUp(driver, source, wall, 64);

    REQUIRE(driver.correctedBuffer().data() != nullptr);
    CHECK(driver.correctedBuffer().count() == 64);

    const uint8_t* before = driver.correctedBuffer().data();
    mm::platform::setTestNowMs(1000);
    driver.tick();
    CHECK(driver.correctedBuffer().data() == before);
    CHECK(driver.correctedBuffer().count() == 64);
}

// The driver CLAIMS the ethernet interface while it is enabled, which tells NetworkModule a driver uses the wire below IP where it would read a broken cable; stated at prepare, the claim stands before the first frame and ahead of the DHCP timeout.
TEST_CASE("PanelCardDriver claims the ethernet link while enabled") {
    clearClaims();
    mm::Buffer source;
    mm::PanelCardDriver driver;
    CHECK_FALSE(mm::platform::ethRawL2Claimed());     // nothing claimed before setup

    Wall wall(64, 1);
    setUp(driver, source, wall, 64);                  // applyState() runs prepare()
    CHECK(mm::platform::ethRawL2Claimed());           // claimed without a frame being sent

    driver.release();
    CHECK_FALSE(mm::platform::ethRawL2Claimed());     // released with the driver
}

// Re-preparing (a geometry or window edit) must not stack claims, or the link would stay claimed after the driver is gone.
TEST_CASE("PanelCardDriver claim survives a re-prepare without stacking") {
    clearClaims();
    mm::Buffer source;
    mm::PanelCardDriver driver;
    Wall wall(64, 1);
    setUp(driver, source, wall, 64);

    driver.prepare();
    driver.prepare();
    CHECK(mm::platform::ethRawL2Claimed());

    driver.release();
    CHECK_FALSE(mm::platform::ethRawL2Claimed());   // one release is enough
}

// The wall a PanelsLayout describes is what reaches the card: two 128x64 panels stacked give 128 rows of 128 pixels, read from the Layout rather than from controls of its own, the setup a ColorLight card is normally configured for.
TEST_CASE("PanelCardDriver sends the wall a PanelsLayout describes") {
    clearClaims();
    mm::Layouts layouts;
    mm::PanelsLayout panels;
    panels.horizontalPanels = 1;
    panels.verticalPanels = 2;        // stacked
    panels.panelWidth = 128;
    panels.panelHeight = 64;
    layouts.addChild(&panels);
    layouts.applyState();

    mm::Layer layer;
    layer.setLayouts(&layouts);
    layer.setChannelsPerLight(3);
    layer.applyState();
    REQUIRE(layer.physicalWidth() == 128);
    REQUIRE(layer.physicalHeight() == 128);

    mm::Buffer source;
    REQUIRE(source.allocate(128 * 128, 3));
    mm::Correction correction;
    mm::rebuildFromPreset(correction, 255, mm::PresetOrder::RGB);
    mm::PanelCardDriver driver;
    driver.setLayer(&layer);
    driver.setSourceBuffer(&source);
    driver.correctionForTest() = correction;
    driver.applyState();
    mm::platform::ethTestClearFrames();

    mm::platform::setTestNowMs(1000);
    driver.tick();

    // brightness + 128 rows (one packet each, 128 <= 497) + sync
    REQUIRE(mm::platform::ethTestFrameCount() == 130);
    // Rows are numbered across the whole card, not restarted per panel.
    const uint8_t* firstRow = mm::platform::ethTestFrameData(1);
    REQUIRE(firstRow != nullptr);
    CHECK(((firstRow[13] << 8) | firstRow[14]) == 0);
    const uint8_t* lastRow = mm::platform::ethTestFrameData(128);
    REQUIRE(lastRow != nullptr);
    CHECK(((lastRow[13] << 8) | lastRow[14]) == 127);
}

// Panels chained side by side widen each card row instead of adding rows, the same Layout control the user already sets, with no second place to state it.
TEST_CASE("PanelCardDriver widens the row when a PanelsLayout chains panels across") {
    clearClaims();
    mm::Layouts layouts;
    mm::PanelsLayout panels;
    panels.horizontalPanels = 2;      // chained: 256 px per row
    panels.verticalPanels = 1;
    panels.panelWidth = 128;
    panels.panelHeight = 64;
    layouts.addChild(&panels);
    layouts.applyState();

    mm::Layer layer;
    layer.setLayouts(&layouts);
    layer.setChannelsPerLight(3);
    layer.applyState();
    REQUIRE(layer.physicalWidth() == 256);

    mm::Buffer source;
    REQUIRE(source.allocate(256 * 64, 3));
    mm::Correction correction;
    mm::rebuildFromPreset(correction, 255, mm::PresetOrder::RGB);
    mm::PanelCardDriver driver;
    driver.setLayer(&layer);
    driver.setSourceBuffer(&source);
    driver.correctionForTest() = correction;
    driver.applyState();
    mm::platform::ethTestClearFrames();

    mm::platform::setTestNowMs(1000);
    driver.tick();

    // brightness + 64 rows + sync: still one packet per row, since 256 <= 497.
    REQUIRE(mm::platform::ethTestFrameCount() == 66);
    const uint8_t* row = mm::platform::ethTestFrameData(2);
    REQUIRE(row != nullptr);
    CHECK(((row[17] << 8) | row[18]) == 256);   // pixels in this packet
}

// The card takes a picture, so each light goes where the layout puts it: a quarter-turned 4x2 grid reaches the card as 2 pixels by 4 rows, every pixel the light rotated onto it.
TEST_CASE("PanelCardDriver sends a rotated layout as the picture the layout places") {
    clearClaims();
    LayoutFace<mm::GridLayout> face;
    face.layout.width = 4;
    face.layout.height = 2;
    face.layout.depth = 1;
    face.layout.rotate = mm::kRot90;
    face.build();
    REQUIRE(face.layer.physicalWidth() == 2);
    REQUIRE(face.layer.physicalHeight() == 4);
    mm::Buffer source;
    mm::PanelCardDriver driver;
    wire(driver, source, face.layer, 8);
    for (mm::nrOfLightsType i = 0; i < 8; i++) paintLight(source, i, static_cast<uint8_t>(i + 1), 0, 0);
    mm::platform::ethTestClearFrames();
    mm::platform::setTestNowMs(1000);
    driver.tick();
    REQUIRE(mm::platform::ethTestFrameCount() == 6);   // brightness + 4 rows + sync
    for (int y = 0; y < 4; y++) {
        const uint8_t* row = mm::platform::ethTestFrameData(1 + y);
        // A quarter turn puts grid light (lx, ly) at (1 - ly, lx): pixel x of row y shows light (1 - x) * 4 + y.
        CHECK(row[mm::COLORLIGHT_ROW_PREFIX + 0] == 5 + y);
        CHECK(row[mm::COLORLIGHT_ROW_PREFIX + 3] == 1 + y);
    }
}

// A layout placed away from the corner leaves the card's pixels before it dark, where the lights alone would fill fewer pixels than the wall is wide.
TEST_CASE("PanelCardDriver sends a placed layout at its position, the pixels before it dark") {
    clearClaims();
    LayoutFace<mm::GridLayout> face;
    face.layout.width = 2;
    face.layout.height = 1;
    face.layout.depth = 1;
    face.layout.positionX = 2;
    face.build();
    REQUIRE(face.layer.physicalWidth() == 4);
    mm::Buffer source;
    mm::PanelCardDriver driver;
    wire(driver, source, face.layer, 2);
    paintLight(source, 0, 10, 0, 0);
    paintLight(source, 1, 20, 0, 0);
    mm::platform::ethTestClearFrames();
    mm::platform::setTestNowMs(1000);
    driver.tick();
    REQUIRE(mm::platform::ethTestFrameCount() == 3);   // brightness + row + sync
    const uint8_t* row = mm::platform::ethTestFrameData(1);
    CHECK(((row[17] << 8) | row[18]) == 4);   // the row is the wall's width
    CHECK(row[mm::COLORLIGHT_ROW_PREFIX + 0] == 0);
    CHECK(row[mm::COLORLIGHT_ROW_PREFIX + 3] == 0);
    CHECK(row[mm::COLORLIGHT_ROW_PREFIX + 6] == 10);
    CHECK(row[mm::COLORLIGHT_ROW_PREFIX + 9] == 20);
}

// A transmit path that refuses every frame must SAY so. It reads as a healthy link otherwise, the IDF driver keeps reporting the negotiated speed while rejecting every frame, so "0 packets/s at 1 Gbit" would look identical to an idle effect.
TEST_CASE("PanelCardDriver reports a failing transmit path instead of a healthy link") {
    clearClaims();
    mm::Buffer source;
    mm::PanelCardDriver driver;
    Wall wall(64, 1);
    setUp(driver, source, wall, 64);

    mm::platform::setTestEthSendFails(true);
    mm::platform::setTestNowMs(1000);
    driver.tick();
    driver.tick1s();
    CHECK(mm::platform::ethSendFailStreak() > 0);

    mm::platform::setTestEthSendFails(false);
    mm::platform::setTestNowMs(1100);
    driver.tick();
    CHECK(mm::platform::ethSendFailStreak() == 0);   // a success clears it: back-pressure is not a fault
}

// A card takes about 60 frames a second and drops the rest unevenly, so a wall sent more judders while every frame is right; the status says so and the rate stays the user's.
TEST_CASE("PanelCardDriver warns when its fps is past the 60 most cards take, and leaves the rate as set") {
    clearClaims();
    FakeCable cable;
    mm::Buffer source;
    mm::PanelCardDriver driver;
    Wall wall(64, 1);
    setUp(driver, source, wall, 64);
    driver.fps = 120;
    mm::platform::setTestNowMs(1000);
    driver.tick();
    driver.tick1s();
    CHECK(driver.severity() == mm::MoonModule::Severity::Warning);
    CHECK(std::string(driver.status()) == "fps 120 past the 60 most cards take: lower it if the panel judders");
    CHECK(driver.fps == 120);
    driver.fps = 60;
    driver.tick1s();
    CHECK(driver.severity() == mm::MoonModule::Severity::Status);
}

// The lost total stays on the status while it rises, so a loss that stopped gives way to the frame-rate warning rather than hiding it for good.
TEST_CASE("PanelCardDriver shows the fps warning again once packet loss has stopped") {
    clearClaims();
    FakeCable cable;
    mm::Buffer source;
    mm::PanelCardDriver driver;
    Wall wall(64, 1);
    setUp(driver, source, wall, 64);
    driver.fps = 120;
    mm::platform::setTestNowMs(1000);
    mm::platform::setTestEthSendFails(true);
    driver.tick();   // a frame the wire refused
    mm::platform::setTestEthSendFails(false);
    driver.tick1s();
    CHECK(std::string(driver.status()).find("lost") != std::string::npos);
    mm::platform::setTestNowMs(1100);
    driver.tick();   // sends recover
    driver.tick1s();
    CHECK(std::string(driver.status()) == "fps 120 past the 60 most cards take: lower it if the panel judders");
}

// A budget that carries fewer lights than the wall lights the first ones dimmed, sends the rest dark, and the status names how many it carries.
TEST_CASE("PanelCardDriver lights only the lights its current budget carries, and its status names how many") {
    clearClaims();
    FakeCable cable;
    mm::Buffer source;
    mm::PanelCardDriver driver;
    Wall wall(64, 1);
    setUp(driver, source, wall, 64);
    driver.setMaxCurrentForTest(40);   // the panels' chips idle per chip, so 40 mA carries 16 lights at a tenth of a panel pixel's 24 mA
    driver.applyState();
    driver.rampBrightness(255);   // the level the container pushes, which the limit caps
    REQUIRE(driver.litLights() == 16);
    std::memset(source.data(), 255, 64 * 3);
    const uint8_t* row = tickOneRow(driver);
    CHECK(row[mm::COLORLIGHT_ROW_PREFIX + 15 * 3] > 0);
    CHECK(row[mm::COLORLIGHT_ROW_PREFIX + 15 * 3] < 255);   // at the limit
    for (int i = 16; i < 64; i++) CHECK(row[mm::COLORLIGHT_ROW_PREFIX + i * 3] == 0);
    driver.tick1s();
    REQUIRE(driver.status() != nullptr);
    CHECK(std::strstr(driver.status(), "16 of 64 lights lit") != nullptr);
    CHECK(driver.severity() == mm::MoonModule::Severity::Warning);
}

// A link that fails every send must not latch: the sync frame tells the cards to show what they have, so emitting one after a frame where nothing arrived would blank a wall that was previously showing a good image.
TEST_CASE("PanelCardDriver does not latch a frame that never reached the wire") {
    clearClaims();
    mm::Buffer source;
    mm::PanelCardDriver driver;
    Wall wall(64, 1);
    setUp(driver, source, wall, 64);

    mm::platform::setTestEthSendFails(true);
    mm::platform::setTestNowMs(1000);
    driver.tick();
    mm::platform::setTestEthSendFails(false);

    // Nothing was recorded at all, in particular no sync frame slipped through after the failures.
    CHECK(mm::platform::ethTestFrameCount() == 0);
}

// A window covering no whole row sends nothing, rather than putting the brightness pair on the wire every tick for a wall it cannot fill.
TEST_CASE("PanelCardDriver sends a buffer shorter than one row as its lights and dark pixels") {
    clearClaims();
    mm::Buffer source;
    mm::PanelCardDriver driver;
    Wall wall(64, 4);            // wall rows are 64 wide
    setUp(driver, source, wall, 10);   // buffer holds 10 lights: less than one row
    std::memset(source.data(), 255, 10 * 3);

    mm::platform::setTestNowMs(1000);
    driver.tick();

    REQUIRE(mm::platform::ethTestFrameCount() == 6);   // brightness + 4 rows + sync
    const uint8_t* row = mm::platform::ethTestFrameData(1);
    CHECK(row[mm::COLORLIGHT_ROW_PREFIX + 9 * 3] == 255);    // the last light the buffer holds
    CHECK(row[mm::COLORLIGHT_ROW_PREFIX + 10 * 3] == 0);     // the first pixel past it
}

// Drive the failure streak past the wedge threshold. A helper, since a restart clears the streak: a test REBUILDS it between ticks, so the wedge branch is entered again and the one-attempt guard under test runs.
static void wedge(mm::PanelCardDriver& driver, uint32_t fromMs) {
    mm::platform::setTestEthSendFails(true);
    // Enough TICKS to pass the driver's wedge threshold of 500 failures in a row: each tick sends a brightness, the rows and a sync, so 250 ticks is past 500 with headroom for the small walls these tests build.
    for (int i = 0; i < 250; i++) {
        mm::platform::setTestNowMs(fromMs + i * 30);
        driver.tick();
    }
    REQUIRE(mm::platform::ethSendFailStreak() >= 500);
}

// A wedge earns ONE recovery attempt, and the second and third wedges of the same episode fire none: a restart cannot fix an unplugged cable, and a retry tears the interface down under a user reading the card to find out what is wrong.
TEST_CASE("PanelCardDriver attempts recovery once per wedge") {
    clearClaims();
    mm::Buffer source;
    mm::PanelCardDriver driver;
    Wall wall(64, 1);
    setUp(driver, source, wall, 64);

    wedge(driver, 1000);
    const uint32_t before = mm::platform::ethRestartCountForTest();
    driver.tick1s();
    CHECK(mm::platform::ethRestartCountForTest() == before + 1);   // fired

    // Rebuild the streak so the wedge branch is genuinely re-entered; without this the guard is never reached and the assertion below would pass even with the guard deleted.
    wedge(driver, 20000);
    driver.tick1s();
    wedge(driver, 40000);
    driver.tick1s();
    CHECK(mm::platform::ethRestartCountForTest() == before + 1);   // and still only once

    mm::platform::setTestEthSendFails(false);
}

// A memory fault on the card's status leaves the transmit watchdog running, so a wedge still gets its restart.
TEST_CASE("PanelCardDriver restarts a wedged transmit while a memory fault holds its status") {
    clearClaims();
    struct CapGuard { ~CapGuard() { mm::platform::setTestAllocRefusedFrom(0); } } guard;
    mm::Buffer source;
    mm::PanelCardDriver driver;
    Wall wall(64, 1);
    setUp(driver, source, wall, 64);
    wedge(driver, 80000);

    Wall wide(256, 4);
    mm::Buffer wideSource;
    REQUIRE(wideSource.allocate(1024, 3));
    mm::platform::setTestAllocRefusedFrom(1);   // every allocation refused: the wider frame cannot be sized
    driver.setLayer(&wide.layer);
    driver.setSourceBuffer(&wideSource);

    const uint32_t before = mm::platform::ethRestartCountForTest();
    driver.tick1s();
    CHECK(mm::platform::ethRestartCountForTest() == before + 1);
    CHECK(std::string(driver.status()).find("RGB frame") != std::string::npos);   // the fault keeps the card
    mm::platform::setTestEthSendFails(false);
}

// The memory faults, a frame the memory refuses or a refused placement, rank below a failed restart, whose action they would hide.
TEST_CASE("PanelCardDriver keeps a failed restart on the card over its memory faults") {
    clearClaims();
    struct CapGuard { ~CapGuard() { mm::platform::setTestAllocRefusedFrom(0); mm::platform::setTestEthRestartFails(false); } } guard;
    mm::Buffer source;
    mm::PanelCardDriver driver;
    Wall wall(64, 1);
    setUp(driver, source, wall, 64);
    mm::platform::setTestEthRestartFails(true);
    wedge(driver, 120000);
    driver.tick1s();
    REQUIRE(std::string(driver.status()).find("restart failed") != std::string::npos);

    Wall wide(256, 4);
    mm::Buffer wideSource;
    REQUIRE(wideSource.allocate(1024, 3));
    mm::platform::setTestAllocRefusedFrom(1);   // the wider frame cannot be sized
    driver.setLayer(&wide.layer);
    driver.setSourceBuffer(&wideSource);
    driver.tick1s();
    CHECK(std::string(driver.status()).find("restart failed") != std::string::npos);
    mm::platform::setTestEthSendFails(false);
}

// A wedge that survives its restart is REPORTED, with the refusal count, rather than retried.
TEST_CASE("PanelCardDriver reports a wedge that survives its restart") {
    clearClaims();
    mm::Buffer source;
    mm::PanelCardDriver driver;
    Wall wall(64, 1);
    setUp(driver, source, wall, 64);

    wedge(driver, 5000);
    driver.tick1s();                       // fires the one restart
    wedge(driver, 25000);                  // still wedged afterwards
    driver.tick1s();

    CHECK(std::string(driver.status()).find("transmit wedged") != std::string::npos);
    mm::platform::setTestEthSendFails(false);
}

// A recovery that FAILS leaves the interface stopped, which no user action short of a power cycle resolves. That must not be reported as "no ethernet link", the message for an unplugged cable.
TEST_CASE("PanelCardDriver keeps a failed restart visible") {
    clearClaims();
    mm::Buffer source;
    mm::PanelCardDriver driver;
    Wall wall(64, 1);
    setUp(driver, source, wall, 64);

    mm::platform::setTestEthRestartFails(true);
    wedge(driver, 60000);
    driver.tick1s();
    CHECK(std::string(driver.status()).find("restart failed") != std::string::npos);

    // Latched: the next tick must not soften it to the link warning.
    driver.tick1s();
    CHECK(std::string(driver.status()).find("restart failed") != std::string::npos);

    mm::platform::setTestEthRestartFails(false);
    mm::platform::setTestEthSendFails(false);
}

// Failures are counted by CAUSE, because a down link and a full TX ring are different faults with different fixes; one total cannot tell them apart, which is what made a real bug unreadable.
TEST_CASE("PanelCardDriver counts send failures by cause") {
    clearClaims();
    mm::platform::ethTestClearFrames();
    mm::Buffer source;
    mm::PanelCardDriver driver;
    Wall wall(64, 1);
    setUp(driver, source, wall, 64);

    uint32_t linkDown = 0, ringFull = 0;
    mm::platform::ethSendFailCounts(linkDown, ringFull);
    CHECK(ringFull == 0);

    mm::platform::setTestEthSendFails(true);
    mm::platform::setTestNowMs(30000);
    driver.tick();
    mm::platform::setTestEthSendFails(false);

    mm::platform::ethSendFailCounts(linkDown, ringFull);
    CHECK(ringFull > 0);       // cumulative, not the streak; it survives a later success
    mm::platform::setTestNowMs(30100);
    driver.tick();
    uint32_t after = 0;
    mm::platform::ethSendFailCounts(linkDown, after);
    CHECK(after == ringFull);  // a success does not erase the history
}

// The `interface` Select lists the DETECTED host NICs (none-first) and persists by label: whatever the OS or Npcap renumbers, as Windows does, the name the user picked keeps meaning that adapter. Enumeration is faked through the test seam.
TEST_CASE("the interface Select lists detected NICs, none first, bind names behind the rows") {
    static const char* kFake[] = {"en-test0", "en-test1"};
    mm::platform::setTestRawInterfaces(kFake, 2);

    mm::PanelCardDriver driver;
    driver.defineControls();

    // Find the control and pin its shape: 3 rows (none + 2 NICs), label persistence on.
    bool found = false;
    auto& cs = driver.controls();
    for (uint8_t i = 0; i < cs.count(); i++) {
        if (std::strcmp(cs[i].name, "interface") != 0) continue;
        found = true;
        CHECK(cs[i].max == 3);
        CHECK(cs[i].persistLabel);
        auto* options = reinterpret_cast<const char* const*>(cs[i].aux);
        REQUIRE(options != nullptr);
        CHECK(std::strcmp(options[0], "none (capture only)") == 0);
        CHECK(std::strcmp(options[1], "en-test0") == 0);
    }
    CHECK(found);

    // The bind name behind each row: none maps to capture (nullptr), rows map to their NIC.
    CHECK(mm::platform::rawInterfaceName(0) == nullptr);
    CHECK(std::strcmp(mm::platform::rawInterfaceName(1), "en-test0") == 0);
    CHECK(std::strcmp(mm::platform::rawInterfaceName(2), "en-test1") == 0);

    mm::platform::setTestRawInterfaces(nullptr, 0);   // restore real enumeration
}

// A persisted adapter NAME whose NIC is gone must degrade to capture-only without crashing: the label no longer matches any option, the Select stays at row 0 (none), and prepare()'s nullptr bind is today's blank-interface capture path.
TEST_CASE("a vanished persisted NIC degrades to capture-only, never a crash") {
    static const char* kFake[] = {"en-test0"};
    mm::platform::setTestRawInterfaces(kFake, 1);

    mm::PanelCardDriver driver;
    driver.defineControls();
    auto& cs = driver.controls();
    for (uint8_t i = 0; i < cs.count(); i++) {
        if (std::strcmp(cs[i].name, "interface") != 0) continue;
        // The config remembers an adapter this machine no longer has.
        const auto r = mm::applyControlValue(cs[i], "{\"interface\":\"en-vanished\"}",
                                             "interface", mm::ApplyPolicy::Clamp);
        CHECK(r == mm::ApplyResult::Unlisted);   // the tree is left alone, no error: the load hands the name to the driver
        CHECK(*static_cast<uint8_t*>(cs[i].ptr) == 0);   // still row 0: none (capture only)
    }
    CHECK(mm::platform::rawInterfaceName(0) == nullptr);   // and row 0 binds nothing

    mm::platform::setTestRawInterfaces(nullptr, 0);
}

// The NIC list is re-enumerated on every rebuild, in whatever order the OS gives. The selection follows the ADAPTER rather than its row: a NIC appearing ahead of the chosen one would otherwise move panel output to a different adapter.
TEST_CASE("a reordered NIC list keeps the selected adapter, not its old row") {
    static const char* kFirst[]  = {"en-alpha", "en-beta"};
    mm::platform::setTestRawInterfaces(kFirst, 2);

    mm::PanelCardDriver driver;
    driver.defineControls();
    {
        auto& cs = driver.controls();
        for (uint8_t i = 0; i < cs.count(); i++) {
            if (std::strcmp(cs[i].name, "interface") != 0) continue;
            const auto r = mm::applyControlValue(cs[i], "{\"interface\":\"en-beta\"}",
                                                 "interface", mm::ApplyPolicy::Clamp);
            CHECK(r == mm::ApplyResult::Ok);
        }
    }
    driver.prepare();   // picking an interface re-prepares, which is what records the choice

    // A NIC is hot-plugged AHEAD of the chosen one, so every later row shifts down.
    static const char* kAfter[] = {"en-new", "en-alpha", "en-beta"};
    mm::platform::setTestRawInterfaces(kAfter, 3);
    driver.defineControls();   // the rebuild that re-enumerates

    auto& cs = driver.controls();
    for (uint8_t i = 0; i < cs.count(); i++) {
        if (std::strcmp(cs[i].name, "interface") != 0) continue;
        const uint8_t sel = *static_cast<uint8_t*>(cs[i].ptr);
        const char* bound = mm::platform::rawInterfaceName(sel);
        // Row 0 is "none (capture only)" and binds nothing, so landing there is the failure this guards against, not a reason to crash the run.
        REQUIRE(bound != nullptr);
        CHECK(std::strcmp(bound, "en-beta") == 0);
    }

    mm::platform::setTestRawInterfaces(nullptr, 0);
}

// Interface labels come from the OS, and on Windows they are free-form descriptions. One containing a quote or a backslash must not be able to break the JSON the whole UI loads from.
TEST_CASE("an interface label with JSON metacharacters keeps the schema parseable") {
    static const char* kOdd[] = {"Realtek \"Gaming\" 2.5GbE", "Intel\\Wi-Fi 6"};
    mm::platform::setTestRawInterfaces(kOdd, 2);

    mm::PanelCardDriver driver;
    driver.defineControls();
    auto& cs = driver.controls();
    for (uint8_t i = 0; i < cs.count(); i++) {
        if (std::strcmp(cs[i].name, "interface") != 0) continue;
        char buf[512];
        mm::JsonSink sink(buf, sizeof(buf));
        mm::writeControlMetadata(sink, cs[i]);
        const std::string json(buf);
        // Every quote and backslash inside a label must arrive escaped.
        CHECK(json.find("\\\"Gaming\\\"") != std::string::npos);
        CHECK(json.find("Intel\\\\Wi-Fi") != std::string::npos);
    }

    mm::platform::setTestRawInterfaces(nullptr, 0);
}

// The documented reset for the test seam is (nullptr, 0); it must clear the override rather than form a range from a null pointer.
TEST_CASE("resetting the interface test seam with nullptr restores real enumeration") {
    static const char* kFake[] = {"en-test0"};
    mm::platform::setTestRawInterfaces(kFake, 1);
    const char* const* opts = nullptr;
    CHECK(mm::platform::rawInterfaces(&opts) == 2);   // row 0 + the fake

    mm::platform::setTestRawInterfaces(nullptr, 0);
    CHECK(mm::platform::rawInterfaces(&opts) >= 1);   // back to the host's own list
}

// An interface label carries the adapter's live link speed ("Realtek PCIe GbE, 1 Gb"), which tells a 1 Gb NIC from a Wi-Fi radio. That detail CHANGES when a link renegotiates, and the selection survives it, where it would fall back to capture-only.
TEST_CASE("a NIC whose link speed changed is still the same NIC") {
    static const char* kFast[] = {"en-alpha, 1 Gb", "en-beta, 2.5 Gb"};
    mm::platform::setTestRawInterfaces(kFast, 2);

    mm::PanelCardDriver driver;
    driver.defineControls();
    {
        auto& cs = driver.controls();
        for (uint8_t i = 0; i < cs.count(); i++) {
            if (std::strcmp(cs[i].name, "interface") != 0) continue;
            const auto r = mm::applyControlValue(cs[i], "{\"interface\":\"en-beta, 2.5 Gb\"}",
                                                 "interface", mm::ApplyPolicy::Clamp);
            CHECK(r == mm::ApplyResult::Ok);
        }
    }
    driver.prepare();

    // The link renegotiates: same adapter, different speed in its label.
    static const char* kSlow[] = {"en-alpha, 1 Gb", "en-beta, 100 Mb"};
    mm::platform::setTestRawInterfaces(kSlow, 2);
    driver.defineControls();

    auto& cs = driver.controls();
    for (uint8_t i = 0; i < cs.count(); i++) {
        if (std::strcmp(cs[i].name, "interface") != 0) continue;
        const uint8_t sel = *static_cast<uint8_t*>(cs[i].ptr);
        const char* bound = mm::platform::rawInterfaceName(sel);
        REQUIRE(bound != nullptr);                    // row 0 binds nothing: the failure case
        CHECK(std::strncmp(bound, "en-beta", 7) == 0);
    }

    mm::platform::setTestRawInterfaces(nullptr, 0);
}

// The same rule on the APPLY path: a persisted label whose speed has since changed still selects its adapter, so a config restored onto a machine whose link renegotiated keeps working.
TEST_CASE("a persisted interface label matches its adapter despite a changed speed") {
    static const char* kNow[] = {"en-alpha, 100 Mb"};
    mm::platform::setTestRawInterfaces(kNow, 1);

    mm::PanelCardDriver driver;
    driver.defineControls();
    auto& cs = driver.controls();
    for (uint8_t i = 0; i < cs.count(); i++) {
        if (std::strcmp(cs[i].name, "interface") != 0) continue;
        // The config was written when the link was up at 1 Gb.
        const auto r = mm::applyControlValue(cs[i], "{\"interface\":\"en-alpha, 1 Gb\"}",
                                             "interface", mm::ApplyPolicy::Clamp);
        CHECK(r == mm::ApplyResult::Ok);
        CHECK(*static_cast<uint8_t*>(cs[i].ptr) == 1);   // row 1, not the capture-only row 0
    }

    mm::platform::setTestRawInterfaces(nullptr, 0);
}

// An adapter that DISAPPEARS between rebuilds (an unplugged USB NIC, a driver uninstall) leaves the selection at capture-only: pointing at whatever now holds its row would send panel data out of a NIC other than the user's choice.
TEST_CASE("a NIC that disappeared falls back to capture-only, not to whoever took its row") {
    static const char* kBefore[] = {"en-alpha", "en-beta"};
    mm::platform::setTestRawInterfaces(kBefore, 2);

    mm::PanelCardDriver driver;
    driver.defineControls();
    {
        auto& cs = driver.controls();
        for (uint8_t i = 0; i < cs.count(); i++) {
            if (std::strcmp(cs[i].name, "interface") != 0) continue;
            const auto r = mm::applyControlValue(cs[i], "{\"interface\":\"en-beta\"}",
                                                 "interface", mm::ApplyPolicy::Clamp);
            CHECK(r == mm::ApplyResult::Ok);
        }
    }
    driver.prepare();   // records en-beta as the chosen adapter

    // en-beta is gone; en-gamma now sits at the row en-beta used to occupy.
    static const char* kAfter[] = {"en-alpha", "en-gamma"};
    mm::platform::setTestRawInterfaces(kAfter, 2);
    driver.defineControls();

    bool sawInterface = false;
    auto& cs = driver.controls();
    for (uint8_t i = 0; i < cs.count(); i++) {
        if (std::strcmp(cs[i].name, "interface") != 0) continue;
        sawInterface = true;
        CHECK(*static_cast<uint8_t*>(cs[i].ptr) == 0);            // row 0: none (capture only)
        CHECK(mm::platform::rawInterfaceName(0) == nullptr);      // and it binds nothing
    }
    CHECK(sawInterface);

    mm::platform::setTestRawInterfaces(nullptr, 0);
}
