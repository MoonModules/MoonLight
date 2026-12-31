/// @module Hub75Driver
/// @also Correction

/// Hub75Driver's tick, pinned down to the bit planes. The host's HUB75 port, opened by the test (`setTestHub75` in platform.h) in place of a panel, hands the driver one frame as the ESP32 port does, and each case compares it with what the encoder makes of the colors the panel should show.

#include "doctest.h"
#include "scoped_output.h"   // the Drivers card's record, for a test with no Drivers container
#include "light/drivers/Hub75Driver.h"
#include "hub75_port.h"
#include "platform/Hub75Encode.h"
#include "light/drivers/Correction.h"
#include "correction_presets.h"
#include "light/layers/Buffer.h"
#include "light/layers/Layer.h"
#include "light/layouts/GridLayout.h"
#include "light/layouts/Layouts.h"
#include "platform/platform_leds.h"   // hub75TestFrame, Hub75Handle, Hub75Pins

#include <cstring>
#include <memory>
#include <string>
#include <vector>

namespace {

// The default box, kWidth by kHeight (16 wide, 32 high): the smallest that pairs into rows at the driver's default 1/16 scan; the depth is its default, 6-bit.
constexpr uint16_t kWidth = 16;
constexpr uint16_t kHeight = 32;

// A driver on a layout `kWidth` wide and `height` high, its source holding one light per pixel, wired as production wires it, on the heap since a driver and a layer outgrow a test's stack frame.
struct Rig {
    mm::Layouts layouts;
    mm::GridLayout grid;
    mm::Layer layer;
    mm::Buffer source;
    mm::Hub75Driver driver;

    explicit Rig(uint16_t height) {
        driver.setMaxCurrentForTest(0);   // a rig reads exact frames, not the current limit
        grid.width = kWidth;
        grid.height = height;
        grid.depth = 1;
        layouts.addChild(&grid);
        layouts.applyState();
        layer.setLayouts(&layouts);
        layer.setChannelsPerLight(3);
        layer.applyState();
        REQUIRE(source.allocate(static_cast<mm::nrOfLightsType>(kWidth) * height, 3));
        driver.setLayer(&layer);
        driver.setSourceBuffer(&source);
    }
    // The owner releases a driver before destroying it, which frees what open() allocated.
    ~Rig() { driver.release(); }

    // Open the port with a linear, full-brightness correction, so a frame's values read straight; `scanLabel` is the status the scan the driver is set to opens with.
    void open(const char* scanLabel = "1/16 scan") {
        mm::Correction correction;
        mm::rebuildFromPreset(correction, 255, mm::PresetOrder::RGB);
        driver.correctionForTest() = correction;
        driver.applyState();
        driver.prepare();
        REQUIRE(std::string(driver.status() ? driver.status() : "").find(scanLabel) != std::string::npos);
    }

    void paint(mm::nrOfLightsType i, uint8_t r, uint8_t g, uint8_t b) {
        uint8_t* p = source.data() + static_cast<size_t>(i) * 3;
        p[0] = r; p[1] = g; p[2] = b;
    }
};

std::unique_ptr<Rig> rig(uint16_t height = kHeight) {
    return std::make_unique<Rig>(height);
}

// An RGB image of kWidth by kHeight pixels, dark but for the one pixel at (x, y); firstDifference reads its height from its size.
std::vector<uint8_t> onePixel(uint16_t x, uint16_t y, uint8_t r, uint8_t g, uint8_t b) {
    std::vector<uint8_t> rgb(static_cast<size_t>(kWidth) * kHeight * 3, 0);
    uint8_t* p = rgb.data() + (static_cast<size_t>(y) * kWidth + x) * 3;
    p[0] = r; p[1] = g; p[2] = b;
    return rgb;
}

// Where the frame the driver packed first differs from the encoder's frame for `rgb`, a `kWidth`-wide image, at the scan, depth and brightness given, or -1 where they match; transition bit 0 is the default drive's.
long firstDifference(const std::vector<uint8_t>& rgb, uint8_t scanRate = 16, uint8_t bitDepth = 6, uint8_t brightness = 255, uint8_t transitionBit = 0) {
    size_t bytes = 0;
    const uint8_t* frame = mm::platform::hub75TestFrame(&bytes);
    if (!frame) return -2;
    mm::Hub75Geometry geo;
    geo.width = kWidth;
    geo.height = static_cast<uint16_t>(rgb.size() / (static_cast<size_t>(kWidth) * 3));
    geo.scanRate = scanRate;
    geo.bitDepth = bitDepth;
    geo.brightness = brightness;
    geo.transitionBit = transitionBit ? transitionBit : mm::hub75TransitionFor(geo, mm::kHub75PclkHz, mm::kHub75MinRefreshMax);
    std::vector<uint8_t> want(geo.frameBytes(), 0);
    if (bytes != want.size()) return -3;
    mm::hub75Encode(rgb.data(), want.data(), geo);
    for (size_t i = 0; i < bytes; i++)
        if (frame[i] != want[i]) return static_cast<long>(i);
    return -1;
}

// Paint light `i` one color, tick once, and answer where the packed frame first differs from that color alone at (x, y): -1 when it shows there and nowhere else.
long paintAndShow(Rig& r, mm::nrOfLightsType i, uint16_t x, uint16_t y) {
    r.paint(i, 200, 100, 50);
    r.driver.tick();
    return firstDifference(onePixel(x, y, 200, 100, 50));
}

// Wire the fixture with `count` channels in these roles, and tell the driver as the container does when the wiring changes.
void rewire(Rig& r, const mm::ChannelRole* roles, uint8_t count) {
    r.driver.correctionForTest().rebuild(255, roles, count);
    r.driver.onCorrectionChanged();
}

}  // namespace

TEST_CASE("Hub75Driver starts on RGB by name, whatever the library's order") {
    mm::Hub75Driver driver;
    REQUIRE(driver.defaultFixtureName() != nullptr);
    CHECK(std::string(driver.defaultFixtureName()) == "RGB");
}

TEST_CASE("Hub75Driver on a host refuses with the cause, as on a chip without the silicon") {
    auto r = rig();
    r->driver.applyState();
    r->driver.prepare();
    CHECK(std::string(r->driver.status() ? r->driver.status() : "").find("ESP32") != std::string::npos);
    CHECK(mm::platform::hub75TestFrame(nullptr) == nullptr);
}

TEST_CASE("The HUB75 port opens LCD_CAM at 8 bit planes, which repeat, and Parlio at 6 and refuses 7") {
    // Each backend holds to its own maximum depth, `hub75MaxBitDepth`: LCD_CAM repeats planes and reaches the encoder's 8, Parlio cannot and keeps 6.
    mm::PortGuard guard(/*parlio=*/true);
    using mm::platform::Hub75Backend;
    mm::platform::Hub75Handle handle;
    mm::platform::Hub75Pins pins;
    CHECK(mm::platform::hub75MaxBitDepth(Hub75Backend::LcdCam) == 8);
    CHECK(mm::platform::hub75MaxBitDepth(Hub75Backend::Parlio) == 6);
    mm::Hub75Geometry geo;
    geo.width = 64; geo.height = 64; geo.scanRate = 32;
    geo.bitDepth = 8;
    CHECK(mm::platform::hub75Init(handle, Hub75Backend::LcdCam, pins, geo));
    geo.bitDepth = 6;
    CHECK(mm::platform::hub75Init(handle, Hub75Backend::Parlio, pins, geo));
    geo.bitDepth = 7;
    CHECK_FALSE(mm::platform::hub75Init(handle, Hub75Backend::Parlio, pins, geo));
    // A refused re-init leaves the port closed, its buffer and its scan released, where the port had held the earlier frame.
    CHECK(mm::platform::hub75Buffer(handle) == nullptr);
    CHECK_FALSE(mm::platform::hub75Start(handle));
    mm::platform::hub75Deinit(handle);
}

TEST_CASE("Hub75Driver packs an RGB light into the panel's bit planes") {
    mm::PortGuard guard;
    auto r = rig();
    r->open();
    CHECK(paintAndShow(*r, 0, 0, 0) == -1);
}

TEST_CASE("Hub75Driver shows a wide profile's first three channels on the panel's lines") {
    // A 32-channel moving head, blue and red first and green at 10: correcting one light writes all 32 channels, and the panel shows the first three.
    mm::PortGuard guard;
    auto r = rig();
    r->open();
    mm::ChannelRole roles[32] = {};
    roles[0] = mm::ChannelRole::Blue;
    roles[1] = mm::ChannelRole::Red;
    roles[10] = mm::ChannelRole::Green;
    rewire(*r, roles, 32);
    r->paint(0, 200, 100, 50);
    r->driver.tick();
    CHECK(firstDifference(onePixel(0, 0, 50, 200, 0)) == -1);
}

TEST_CASE("Hub75Driver puts a BGR panel's colors on the lines its profile names") {
    // The panel is the light: its blue LEDs sit on the red line, so the profile's order is the order on the wires.
    mm::PortGuard guard;
    auto r = rig();
    r->open();
    const mm::ChannelRole bgr[3] = {mm::ChannelRole::Blue, mm::ChannelRole::Green, mm::ChannelRole::Red};
    rewire(*r, bgr, 3);
    r->paint(0, 200, 100, 50);
    r->driver.tick();
    CHECK(firstDifference(onePixel(0, 0, 50, 100, 200)) == -1);
}

TEST_CASE("Hub75Driver leaves a line dark when the profile gives it no color, whatever the profile before it lit") {
    mm::PortGuard guard;
    auto r = rig();
    r->open();
    for (mm::nrOfLightsType i = 0; i < static_cast<mm::nrOfLightsType>(kWidth) * kHeight; i++) r->paint(i, 255, 255, 255);
    r->driver.tick();   // a full white frame on RGB, so every slot of the kept frame holds light
    const mm::ChannelRole redGreen[3] = {mm::ChannelRole::Red, mm::ChannelRole::Green, mm::ChannelRole::None};
    rewire(*r, redGreen, 3);
    std::memset(r->source.data(), 0, static_cast<size_t>(kWidth) * kHeight * 3);
    r->paint(0, 200, 100, 50);
    r->driver.tick();
    CHECK(firstDifference(onePixel(0, 0, 200, 100, 0)) == -1);
}

TEST_CASE("Hub75Driver shows a white-first profile's first three channels, the profile passed through as set") {
    mm::PortGuard guard;
    auto r = rig();
    r->open();
    const mm::ChannelRole wrgb[4] = {mm::ChannelRole::White, mm::ChannelRole::Red, mm::ChannelRole::Green, mm::ChannelRole::Blue};
    rewire(*r, wrgb, 4);
    r->paint(0, 200, 100, 50);
    r->driver.tick();
    const auto want = mm::firstThree(r->driver.correction(), 200, 100, 50);
    CHECK(firstDifference(onePixel(0, 0, want[0], want[1], want[2])) == -1);
}

TEST_CASE("Hub75Driver lights a layout with fewer lights than its box, the rest of the panel dark") {
    mm::PortGuard guard;
    auto r = rig();
    r->open();
    // A full frame first, so the correction scratch holds light where the short layout leaves none.
    for (mm::nrOfLightsType i = 0; i < static_cast<mm::nrOfLightsType>(kWidth) * kHeight; i++) r->paint(i, 255, 255, 255);
    r->driver.tick();
    REQUIRE(r->source.allocate(20, 3));   // a ring or any shape short of its box
    std::memset(r->source.data(), 0, static_cast<size_t>(20) * 3);
    CHECK(paintAndShow(*r, 19, 3, 1) == -1);   // (3, 1), the last light
}

namespace {
// A container that counts each park of its worker, as Drivers parks core 1.
struct Parking : mm::MoonModule {
    uint32_t parks = 0;
    void quiesce() override { parks++; }
};
}  // namespace

TEST_CASE("Hub75Driver keeps its frame through a wider wiring, so its container's worker stays running") {
    mm::PortGuard guard;
    Parking owner;   // outlives the rig, whose driver points at it
    auto r = rig();
    owner.addChild(&r->driver);
    r->open();
    const mm::ChannelRole wrgb[4] = {mm::ChannelRole::White, mm::ChannelRole::Red, mm::ChannelRole::Green, mm::ChannelRole::Blue};
    const uint32_t before = owner.parks;
    rewire(*r, wrgb, 4);
    CHECK(owner.parks == before);   // three bytes a light whatever the wiring, so the frame stays where it is
    owner.removeChild(&r->driver);
}

TEST_CASE("Hub75Driver packs the frame the encoder makes at 1/4, 1/8, 1/16 and 1/32 scan, at every depth, and at full, dim and lowest brightness") {
    // The bytes on the panel's wire are the encoder's, byte for byte.
    mm::PortGuard guard;
    // The layout's height pairs into rows at each scan: 16 rows at 1/4, 32 rows at 1/8 and 1/16, 64 at 1/32.
    struct Pass { uint8_t scanSel; uint8_t scanRate; uint16_t height; const char* status; };
    const Pass passes[] = {
        {mm::Hub75Driver::kScan4, 4, 16, "1/4 scan"},
        {mm::Hub75Driver::kScan8, 8, 32, "1/8 scan"},
        {mm::Hub75Driver::kScan16, 16, 32, "1/16 scan"},
        {mm::Hub75Driver::kScan32, 32, 64, "1/32 scan"},
    };
    const uint8_t brightnesses[] = {255, 100, 1};
    for (const Pass& pass : passes) {
        for (uint8_t depth = 2; depth <= mm::platform::hub75MaxBitDepth(mm::platform::Hub75Backend::LcdCam); depth++) {
            for (uint8_t brightness : brightnesses) {
                CAPTURE(pass.scanRate);
                CAPTURE(depth);
                CAPTURE(brightness);
                auto r = rig(pass.height);
                r->driver.scanSel = pass.scanSel;
                r->driver.bitDepth = depth;
                r->open(pass.status);
                mm::ScopedOutput output(brightness);
                r->driver.rampBrightness();
                const mm::nrOfLightsType last = static_cast<mm::nrOfLightsType>(kWidth) * pass.height - 1;
                r->paint(0, 200, 100, 50);
                r->paint(37, 10, 250, 90);
                r->paint(last, 255, 255, 255);
                r->driver.tick();
                std::vector<uint8_t> rgb(static_cast<size_t>(kWidth) * pass.height * 3, 0);   // light order, one pixel per light
                const uint8_t painted[3][3] = {{200, 100, 50}, {10, 250, 90}, {255, 255, 255}};
                const size_t lights[3] = {0, 37, last};
                for (size_t k = 0; k < 3; k++) std::memcpy(rgb.data() + lights[k] * 3, painted[k], 3);
                CHECK(firstDifference(rgb, pass.scanRate, depth, brightness) == -1);
            }
        }
    }
}

TEST_CASE("Hub75Driver hands the port the transition bit its minimum refresh picks, and packs the frame the encoder makes at it") {
    mm::PortGuard guard;
    const mm::platform::Hub75TestPort& port = mm::platform::hub75TestPort();
    auto r = rig();
    r->open();
    CHECK(port.bitDepth == 6);
    mm::Hub75Geometry plain;
    plain.width = kWidth; plain.height = kHeight; plain.scanRate = 16; plain.bitDepth = 6;
    CHECK(port.transitionBit == mm::hub75TransitionFor(plain, mm::kHub75PclkHz, mm::kHub75MinRefreshMax));   // the default, the top, is the fastest drive
    // A setting that picks another drive applies on the next prepare, as every HUB75 control does.
    r->driver.minRefresh = 600;
    CHECK(r->driver.affectsPrepare("minRefresh"));
    r->driver.prepare();
    mm::Hub75Geometry geo;
    geo.width = kWidth; geo.height = kHeight; geo.scanRate = 16; geo.bitDepth = 6;
    const uint8_t t = mm::hub75TransitionFor(geo, mm::kHub75PclkHz, 600);
    REQUIRE(t < 6);
    CHECK(port.bitDepth == 6);
    CHECK(port.transitionBit == t);
    r->paint(0, 200, 100, 50);
    r->driver.tick();
    CHECK(firstDifference(onePixel(0, 0, 200, 100, 50), 16, 6, 255, t) == -1);
    geo.transitionBit = t;
    CHECK(geo.refreshHz(mm::kHub75PclkHz) >= 600);
    CHECK(std::string(r->driver.status()) == "16x32, 1/16 scan, 6-bit, 1,240 Hz, 94% duty (LCD_CAM)");   // the refresh and duty the drive reaches, the thousands comma in place
}

TEST_CASE("Hub75Driver's status separates the thousands of the refresh and shows the duty, and a panel on Parlio runs the plain drive whatever minRefresh says") {
    mm::PortGuard guard(/*parlio=*/true);
    const mm::platform::Hub75TestPort& port = mm::platform::hub75TestPort();
    auto r = rig();
    r->driver.minRefresh = 60;
    r->driver.applyState();
    r->driver.defineControls();
    r->open();
    CHECK(port.transitionBit < 6);   // LCD_CAM repeats planes down to the setting
    const std::string lcd = r->driver.status();
    CHECK(lcd.find(" Hz, ") != std::string::npos);
    CHECK(lcd.find("% duty (LCD_CAM)") != std::string::npos);
    r->driver.peripheralSel_ = static_cast<uint8_t>(mm::optionIndex(r->driver, "peripheral", "Parlio"));
    r->driver.prepare();
    CHECK(port.backend == mm::platform::Hub75Backend::Parlio);
    CHECK(port.bitDepth == 6);
    CHECK(port.transitionBit == 6);
    CHECK(std::string(r->driver.status()) == "16x32, 1/16 scan, 6-bit, 6,313 Hz, 32% duty (Parlio)");
}

// A HUB75 panel's lines carry red, green and blue in that order unless its profile says otherwise, so a new driver starts there.
TEST_CASE("A HUB75 driver starts on the RGB profile") {
    mm::Hub75Driver drv;
    REQUIRE(drv.defaultFixtureName() != nullptr);
    CHECK(std::string(drv.defaultFixtureName()) == "RGB");
}

TEST_CASE("Hub75Driver counts one row in its scan for its duty, draws no idle current, and lights only the lights its budget carries, at the limit in its lit time") {
    mm::PortGuard guard;
    // The default drive's lit clocks and address period, read from a panel with no budget.
    uint64_t pulse = 0, period = 0;
    {
        auto probe = rig();
        probe->open();
        pulse = probe->driver.outputForTest()->budgetPulse(255);
        period = probe->driver.outputForTest()->budgetPeriod();
    }
    REQUIRE(pulse > 0);
    REQUIRE(pulse < period);   // the duty counts: a row is lit only part of its time
    // The 10% target selects four lit clocks in 112 per address. At 24 mA and 1/16 scan, 10 mA carries 186 pixels.
    constexpr mm::nrOfLightsType lit = 186;
    auto r = rig();
    r->driver.setMaxCurrentForTest(10);
    r->open((std::to_string(lit) + " of 512 lights lit").c_str());
    CHECK(r->driver.idleCurrent() == 0);
    CHECK(r->driver.litLights() == lit);
    r->driver.rampBrightness();
    CHECK(r->driver.effectiveBrightness() == 25);
    CHECK(r->driver.currentLimit() == doctest::Approx(4.0 / 60));
    CHECK(r->driver.correction().briLut[255] == 255);   // the table keeps every level

    r->paint(lit, 200, 100, 50);   // past the budget: dark
    r->driver.tick();
    CHECK(firstDifference(std::vector<uint8_t>(static_cast<size_t>(kWidth) * kHeight * 3, 0), 16, 6, 25) == -1);
    r->paint(lit - 1, 200, 100, 50);   // the last light the budget carries
    r->driver.tick();
    CHECK(firstDifference(onePixel((lit - 1) % kWidth, (lit - 1) / kWidth, 200, 100, 50), 16, 6, 25) == -1);
}

TEST_CASE("a HUB75 panel's current budget counts one row in its scan for the duty the drive lights, as its status shows it") {
    mm::PortGuard guard;
    auto r = rig();
    r->open();
    const std::string status = r->driver.status() ? r->driver.status() : "";
    const size_t at = status.find("% duty");
    REQUIRE(at != std::string::npos);
    const size_t from = status.rfind(' ', at) + 1;
    const int duty = std::stoi(status.substr(from, at - from));
    CHECK(duty > 0);
    CHECK(duty < 100);   // a plain 6-bit drive lights about a third
    const auto& out = *r->driver.outputForTest();
    CHECK(out.budgetPulse(255) * 112 == 60 * out.budgetPeriod());   // 60 lit clocks in 112 per address
}
