/// @module Hub75Driver
/// @also DriverBase

/// How Hub75Driver applies latch blanking: a complete update checked against the fitted pass, the duty and current budget it moves, and the next frame carrying it with the peripheral left open. Then how the budget prices the first lit step and the last affordable brightness.

#include "doctest.h"
#include "../core/conditional_controls.h"   // mm::controlIndex
#include "core/module/Control.h"
#include "hub75_port.h"
#include "hub75_driver_fixture.h"   // mm::WiredDriver, mm::kHub75HealthyStatus, mm::hub75SetBlanking
#include "light/drivers/Hub75Driver.h"
#include "platform/platform_leds.h"   // Hub75TestPort, hub75TestPort, hub75TestFrame
#include "wall_fixture.h"

#include <memory>
#include <string>
#include <vector>

using mm::WiredDriver;

TEST_CASE("LCD_CAM blanking validates a complete update against the fitted pass") {
    mm::PortGuard guard;
    auto w = std::make_unique<WiredDriver>();
    auto& d = w->driver;
    d.blankBefore = 12;
    d.blankAfter = 2;
    d.prepare();
    const int before = mm::controlIndex(d, "blankBefore");
    const int after = mm::controlIndex(d, "blankAfter");
    REQUIRE(before >= 0);
    REQUIRE(after >= 0);
    const char* patch = R"({"blankAfter":6,"blankBefore":8})";
    CHECK(mm::applyControlValue(d.controls()[after], patch, "blankAfter") == mm::ApplyResult::Ok);
    CHECK(mm::applyControlValue(d.controls()[before], patch, "blankBefore") == mm::ApplyResult::Ok);
    d.prepare();
    CHECK(d.blankBefore == 8);
    CHECK(d.blankAfter == 6);
    CHECK(d.severity() == mm::MoonModule::Severity::Warning);
    CHECK(std::string(d.status()).find("merges gray") != std::string::npos);

    const char* saved = R"({"blankBefore":17})";
    CHECK(mm::applyControlValue(d.controls()[before], saved, "blankBefore") != mm::ApplyResult::Ok);
    CHECK(mm::applyControlValue(d.controls()[before], saved, "blankBefore", mm::ApplyPolicy::Clamp) == mm::ApplyResult::Ok);
    d.prepare();
    CHECK(d.blankBefore == 16);
    CHECK(std::string(d.status()).find("Reduce blanking") != std::string::npos);
    mm::Wall wider(128, 64);
    d.setLayer(&wider.layer);
    d.prepare();
    CHECK(d.blankBefore == 16);
    CHECK(d.severity() == mm::MoonModule::Severity::Status);
    d.setLayer(&w->wall.layer);
}

TEST_CASE("LCD_CAM blanking updates both reported duty and current budget") {
    mm::PortGuard guard;
    auto w = std::make_unique<WiredDriver>();
    auto& d = w->driver;
    const auto& out = *d.outputForTest();
    const uint64_t plainPulse = out.budgetPulse(255), plainPeriod = out.budgetPeriod();
    d.blankBefore = 8;
    d.blankAfter = 2;
    d.prepare();
    CHECK(std::string(d.outputForTest()->describe()) == "16x32, 1/16 scan, 6-bit, 11,160 Hz, 18% duty (LCD_CAM)");
    CHECK(out.budgetPulse(255) * plainPeriod < plainPulse * out.budgetPeriod());   // fewer lit clocks in the address
    CHECK(out.budgetPulse(255) * 112 == 20 * out.budgetPeriod());   // 20 lit clocks in 112 per address

    d.blankBefore = 16;
    d.prepare();
    CHECK(std::string(d.status()).find("Reduce blanking") != std::string::npos);
}

TEST_CASE("LCD_CAM blanking applies on the next frame with no reopen, and its status, warning and budget follow at once") {
    mm::PortGuard guard;
    auto w = std::make_unique<WiredDriver>();
    auto& d = w->driver;
    std::memset(w->source.data(), 255, w->source.bytes());
    d.tick();
    size_t bytes = 0;
    std::vector<uint8_t> before(mm::platform::hub75TestFrame(&bytes), mm::platform::hub75TestFrame(&bytes) + bytes);
    const auto deinits = mm::platform::hub75TestPort().deinits;
    const auto& out = *d.outputForTest();
    const auto [plainPulse, plainPeriod] = mm::hub75SetBlanking(d, 8, 2);
    CHECK(std::string(d.outputForTest()->describe()) == "16x32, 1/16 scan, 6-bit, 11,160 Hz, 18% duty (LCD_CAM)");
    CHECK(out.budgetPulse(255) * plainPeriod < plainPulse * out.budgetPeriod());
    d.tick();
    CHECK(mm::platform::hub75TestPort().deinits == deinits);   // the peripheral stays open
    std::vector<uint8_t> after(mm::platform::hub75TestFrame(&bytes), mm::platform::hub75TestFrame(&bytes) + bytes);
    CHECK(after != before);   // the next frame carries the dark clocks
    d.blankBefore = d.blankAfter = 16;
    d.onControlChanged("blankAfter");
    CHECK(d.severity() == mm::MoonModule::Severity::Warning);
    CHECK(std::string(d.status()).find("No lit clocks left") != std::string::npos);
    d.tick();   // a pair with no lit clock encodes a dark frame and does not crash
    d.blankBefore = d.blankAfter = 0;
    d.onControlChanged("blankBefore");
    CHECK(std::string(d.status()) == mm::kHub75HealthyStatus);
    CHECK(out.budgetPulse(255) * plainPeriod == plainPulse * out.budgetPeriod());
}

TEST_CASE("A live blanking change moves the current budget to what a reopen with that pair gives") {
    mm::PortGuard guard;
    auto w = std::make_unique<WiredDriver>();
    auto& d = w->driver;
    d.setMaxCurrentForTest(10);
    d.prepare();
    const uint8_t plainCeiling = d.brightnessCeiling();
    const mm::nrOfLightsType plainLit = d.litLights();
    d.blankBefore = 8;
    d.blankAfter = 2;
    d.onControlChanged("blankBefore");
    const uint8_t liveCeiling = d.brightnessCeiling();
    const mm::nrOfLightsType liveLit = d.litLights();
    CHECK((liveCeiling != plainCeiling || liveLit != plainLit));   // fewer lit clocks cost less current

    d.prepare();   // the same pair through a reopen
    CHECK(d.brightnessCeiling() == liveCeiling);
    CHECK(d.litLights() == liveLit);
}

TEST_CASE("HUB75 prices the first lit step and the last affordable brightness on a short repeated window") {
    mm::PortGuard guard;
    auto w = std::make_unique<WiredDriver>(32, 32);
    auto& d = w->driver;
    d.minRefresh = 60;
    d.blankBefore = 14;
    d.blankAfter = 13;
    d.setMaxCurrentForTest(24);
    d.prepare();
    REQUIRE(mm::platform::hub75TestPort().transitionBit == 1);
    REQUIRE(d.outputForTest()->budgetPulse(255) * 32 == 4 * d.outputForTest()->budgetPeriod());   // 4 lit clocks in 32 per address
    auto& output = *d.outputForTest();
    auto share = [&](uint8_t level) { return static_cast<double>(output.budgetPulse(level)) / static_cast<double>(output.budgetPeriod()); };
    CHECK(output.budgetPulse(31) == 0);
    CHECK(share(32) == doctest::Approx(1.0 / 32));
    CHECK(d.brightnessCeiling() == 95);   // 32 through 95 all light one clock
    CHECK(d.litLights() == 512);
    CHECK(std::string(d.status()).find("at 25%") != std::string::npos);
    d.setMaxCurrentForTest(98);
    d.prepare();
    d.rampBrightness(255);
    CHECK(d.effectiveBrightness() == 159);
    CHECK(share(159) * 24 * 1024 / 16 <= 98);
    CHECK(share(160) * 24 * 1024 / 16 > 98);
    d.setMaxCurrentForTest(0);
    d.prepare();
    CHECK(d.brightnessCeiling() == 255);
}

TEST_CASE("HUB75 accepts the last affordable level at exact pulse costs") {
    mm::PortGuard guard;
    auto w = std::make_unique<WiredDriver>(64, 32);
    auto& d = w->driver;
    auto ceiling = [&](int budget) {
        d.setMaxCurrentForTest(budget);
        d.prepare();
        d.rampBrightness(255);
        return d.effectiveBrightness();
    };
    d.bitDepth = 5;
    d.minRefresh = 1500;
    d.blankBefore = d.blankAfter = 6;
    CHECK(ceiling(79) == 20);
    CHECK(ceiling(80) == 26);
    CHECK(ceiling(81) == 26);
    d.bitDepth = 6;
    d.minRefresh = 60;
    d.blankBefore = d.blankAfter = 4;
    for (int budget : {335, 336, 337}) {
        const auto level = ceiling(budget);
        const auto& out = *d.outputForTest();
        CHECK(static_cast<double>(out.budgetPulse(level)) / static_cast<double>(out.budgetPeriod()) * 1536 == doctest::Approx(budget < 336 ? 288 : 336));
    }
}

TEST_CASE("HUB75 counts lights at the quantized floor and keeps both warnings visible") {
    mm::PortGuard guard;
    auto w = std::make_unique<WiredDriver>(64, 32);
    auto& d = w->driver;
    d.bitDepth = 6;
    d.minRefresh = 60;
    d.blankBefore = d.blankAfter = 6;
    d.setMaxCurrentForTest(80);
    d.prepare();
    CHECK(d.brightnessCeiling() == 20);
    CHECK(d.currentLimit() == doctest::Approx(1.0 / 19));
    CHECK(d.litLights() >= 2048);
    CHECK(std::string(d.status()).find("lights lit") == std::string::npos);
    d.minRefresh = 2000;
    d.blankBefore = d.blankAfter = 8;
    d.setMaxCurrentForTest(12);
    d.prepare();
    for (int tick = 0; tick < 2; ++tick) {
        CHECK(d.litLights() == 1024);
        CHECK(d.severity() == mm::MoonModule::Severity::Warning);
        CHECK(std::string(d.status()).find("1024 of 2048 lights lit") != std::string::npos);
        CHECK(std::string(d.status()).find("merges gray levels at full brightness. Reduce blanking or bit depth.") != std::string::npos);
        d.tick1s();
    }
    d.setMaxCurrentForTest(0);
    d.prepare();
    CHECK(std::string(d.status()).find("lights lit") == std::string::npos);
    CHECK(std::string(d.status()).find("merges gray") != std::string::npos);
}
