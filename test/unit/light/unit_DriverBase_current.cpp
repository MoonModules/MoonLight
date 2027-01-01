/// @module DriverBase
/// @also Correction, HdmiDriver, DsiDriver, NdiDriver, RtspDriver, HlsDriver

/// A driver keeps its lights within the current budget on its card: the idle draw first, brightness held at the level what is left carries, no lower than a tenth of full white, and fewer lights past that, all from the settings alone.

#include "doctest.h"
#include "scoped_output.h"   // the Drivers card's record, for a test with no Drivers container
#include "core/util/ModuleFactory.h"
#include "light/drivers/DriverBase.h"
#include "module_types.h"

#include <cmath>
#include <cstdlib>
#include <cstring>
#include <string>

namespace {

// A driver whose load and idle draw a test sets, the budget and the light's current reachable as the card sets them.
struct BudgetDriver : mm::DriverBase {
    float load_ = 1.0f;
    uint16_t idle_ = 1;
    using DriverBase::showStatusLine;
    using DriverBase::setDrivingInfo;
    using DriverBase::setDefaultCurve;
    // An error a driver writes into its own buffer and shows, as an RMT driver does for a frame it cannot take.
    void failWith(const char* text) {
        std::snprintf(failBufEnsure(), kFailBufLen, "%s", text);
        setStatus(failBuf(), Severity::Error);
    }
    // Pick library row `row` as the card's fixture selector does.
    void pick(uint8_t row) {
        fixtureSel_ = row;
        onControlChanged("fixture");
    }
    // Whether the card shows control `name`.
    bool shows(const char* name) const {
        for (uint8_t i = 0; i < controls().count(); i++)
            if (std::strcmp(controls()[i].name, name) == 0) return !controls()[i].hidden;
        return false;
    }
    void setSourceBuffer(mm::Buffer*) override {}
    float load() const override { return load_; }
    uint16_t idleCurrent() const override { return idle_; }
    void setBudget(int32_t maxMilliamps, uint16_t lightMilliamps = 42) {
        maxCurrent_ = maxMilliamps;
        lightCurrent_ = lightMilliamps;
    }
    // The white mode and the white LED's temperature, as the card sets them.
    void setWhite(mm::WhiteMode mode, uint16_t kelvin) {
        whiteMode_ = static_cast<uint8_t>(mode);
        whiteTemperature_ = kelvin;
        onControlChanged("whiteTemperature");
    }
    // The current `lights` draw showing full color `rgb` at full brightness, each of a light's `dies` LEDs an equal part of its current.
    float drawAt(const uint8_t rgb[3], mm::nrOfLightsType lights, uint8_t dies) const {
        uint8_t out[8] = {};
        correction().apply(rgb, out, 3);
        float emitted = 0;
        for (uint8_t k = 0; k < dies; k++) emitted += out[k] / 255.0f;
        return static_cast<float>(lights) * idleCurrent() + static_cast<float>(lights) * lightCurrent_ * emitted / dies;
    }
    // The current all lights draw at full white and full brightness: the idle draw of every light, and the lit ones at the level the table emits.
    float drawAtFullWhite(mm::nrOfLightsType lights) const {
        const mm::nrOfLightsType lit = std::min(lights, litLights());
        const float emitted = correction().briLut[255] / 255.0f;
        return static_cast<float>(lights) * idleCurrent() + static_cast<float>(lit) * lightCurrent_ * load() * emitted;
    }
};

// A driver at full brightness with `lights` under a budget of `maxMilliamps`, its status shown as a driver's prepare shows it.
void budget(BudgetDriver& d, int32_t maxMilliamps, mm::nrOfLightsType lights) {
    d.setBudget(maxMilliamps);
    d.rebuildCorrection();
    d.applyCurrentLimit(lights);
    d.showStatusLine("driving");   // the driver's healthy line, as its tick shows it
}

// Pick the library's profile `name` on `d`, as the card's fixture selector does; false when the library holds none of that name.
bool pickNamed(BudgetDriver& d, const mm::FixtureProfilesModule& lib, const char* name) {
    for (uint8_t i = 0; i < lib.profileCount(); i++)
        if (std::strcmp(lib.nameAt(i), name) == 0) { d.pick(i); return true; }
    return false;
}

}  // namespace

TEST_CASE("the current limit is a brightness ceiling: below it the tables are as without a limit, above it they hold at the ceiling") {
    mm::Correction capped;
    capped.limit = 0.3f;
    const uint8_t ceiling = capped.brightnessCeiling();
    REQUIRE(ceiling > 0);
    REQUIRE(ceiling < 255);
    CHECK(capped.shape(ceiling) <= 255.0f * 0.3f);          // full white at the ceiling is within the limit
    CHECK(capped.shape(ceiling + 1) > 255.0f * 0.3f);       // and the next level is not: the highest such level

    mm::Correction unlimited;
    for (const uint8_t b : {uint8_t(1), uint8_t(ceiling / 2), ceiling}) {   // at or below the ceiling: every entry as an unlimited table's
        capped.rebuildBrightness(b);
        unlimited.rebuildBrightness(b);
        CHECK(std::memcmp(capped.briLut, unlimited.briLut, sizeof(capped.briLut)) == 0);
    }

    uint16_t atCeilingWide[256] = {}, fullWide[256] = {};
    mm::Correction atCeiling;
    atCeiling.wide = capped.wide = true;
    atCeiling.lut16 = atCeilingWide;
    capped.lut16 = fullWide;
    atCeiling.rebuildBrightness(ceiling);
    capped.rebuildBrightness(255);   // above the ceiling: every entry holds at the ceiling's
    CHECK(std::memcmp(capped.briLut, atCeiling.briLut, sizeof(capped.briLut)) == 0);
    CHECK(std::memcmp(fullWide, atCeilingWide, sizeof(fullWide)) == 0);
    CHECK(capped.briLut[255] <= 255 * 0.3f);

    mm::Correction one, untouched;
    one.limit = 1.0f;
    CHECK(one.brightnessCeiling() == 255);
    one.rebuildBrightness(200);
    untouched.rebuildBrightness(200);
    CHECK(std::memcmp(one.briLut, untouched.briLut, sizeof(one.briLut)) == 0);
}

TEST_CASE("a driver whose lights pass the budget holds full white at full brightness within it") {
    BudgetDriver d;
    budget(d, 2000, 100);   // 100 lights idle at 0.1 A, and 4.2 A at full white is past what is left
    CHECK(d.currentLimit() < 1.0f);
    CHECK(d.drawAtFullWhite(100) <= 2000.0f);
    CHECK(d.drawAtFullWhite(100) > 2000.0f - 100 * 42 / 255.0f);   // for these lights, within one table step of it
    CHECK(d.correction().briLut[255] == static_cast<int>(255 * d.currentLimit()));
}

TEST_CASE("a driver within its budget, or with the limit off, keeps its full tables") {
    BudgetDriver d;
    d.rebuildCorrection();
    const uint8_t full = d.correction().briLut[255];
    budget(d, 2000, 10);   // 10 lights at full white take 0.6 A
    CHECK(d.currentLimit() == 1.0f);
    CHECK(d.correction().briLut[255] == full);

    budget(d, 0, 100000);   // 0 switches the limit off, whatever the lights
    CHECK(d.currentLimit() == 1.0f);
    CHECK(d.litLights() >= 100000);
    CHECK(d.correction().briLut[255] == full);
}

TEST_CASE("under a limit the slider is unchanged up to the ceiling and stops there, so an effect keeps its contrast") {
    BudgetDriver open, capped;
    budget(capped, 2000, 100);
    const uint8_t ceiling = capped.brightnessCeiling();
    REQUIRE(ceiling < 255);
    mm::ScopedOutput output(static_cast<uint8_t>(ceiling / 2));
    open.rebuildCorrection();
    capped.rebuildCorrection();   // below the ceiling: as an unlimited table's
    CHECK(std::memcmp(capped.correction().briLut, open.correction().briLut, 256) == 0);

    output.values.level = ceiling;
    open.rebuildCorrection();
    output.values.level = 255;
    capped.rebuildCorrection();           // above it: held at the ceiling
    CHECK(std::memcmp(capped.correction().briLut, open.correction().briLut, 256) == 0);

    // The soft start rebakes the table every tick and keeps the ceiling.
    capped.rampBrightness();
    CHECK(capped.correction().briLut[255] <= static_cast<int>(255 * capped.currentLimit()));
}

TEST_CASE("a budget change rebakes the table only when the held level moves, and full white stays within the top") {
    BudgetDriver d;
    d.setBudget(2000);
    mm::ScopedOutput output(100);
    d.rebuildCorrection();
    d.applyCurrentLimit(100);   // level 100, under the ceiling of 186
    uint8_t before[256];
    std::memcpy(before, d.correction().briLut, sizeof(before));
    d.setBudget(3000);
    d.applyCurrentLimit(100);   // the ceiling rises above a level it already passed: no light changes
    CHECK(std::memcmp(d.correction().briLut, before, sizeof(before)) == 0);

    d.setBudget(400);
    d.applyCurrentLimit(100);   // the floor's ceiling, 96, falls under the level: the table holds at it
    CHECK(d.brightnessCeiling() < 100);
    CHECK(d.correction().briLut[255] < before[255]);

    for (const int32_t mA : {554, 560, 700, 1000}) {   // ceilings around the level, where rounding meets the top
        d.setBudget(mA);
        d.applyCurrentLimit(100);
        CHECK(d.correction().briLut[255] <= d.correction().limitedTop(255));
    }

    // A relaxed budget with the same ceiling lifts the top: an entry the old top clipped takes its unclipped value.
    d.setBudget(526);
    output.values.level = 97;
    d.rebuildCorrection();
    d.applyCurrentLimit(100);
    REQUIRE(d.correction().briLut[255] == 25);   // the curve gives 26, the top 25
    d.setBudget(530);
    d.applyCurrentLimit(100);
    CHECK(d.brightnessCeiling() == 97);
    CHECK(d.correction().briLut[255] == 26);
}

TEST_CASE("a curve change composes the driving line again with the ceiling it moves to") {
    BudgetDriver d;
    d.setBudget(2000);
    d.rebuildCorrection();
    d.applyCurrentLimit(100);
    d.setDrivingInfo(100, 100);   // the line an RMT or parallel driver shows once, at its build
    CHECK(std::string(d.status()) == "driving 100 of 100 lights, brightness stops at 186 for 2.0 A");
    d.setDefaultCurve(mm::Correction::Curve::Linear);
    d.rebuildCorrection();   // as a curve change does, with no prepare
    CHECK(std::string(d.status()) == "driving 100 of 100 lights, brightness stops at 115 for 2.0 A");
}

TEST_CASE("a smaller window lifts the limit") {
    BudgetDriver d;
    budget(d, 2000, 100);
    CHECK(d.currentLimit() < 1.0f);
    d.applyCurrentLimit(20);   // 20 lights take 0.02 A idle and 1.2 A at full white
    CHECK(d.currentLimit() == 1.0f);
}

TEST_CASE("a light prices as the most of its LEDs a color lights: all of an RGB strip's, three of four with white off, two of four with Accurate") {
    mm::Correction rgb;
    CHECK(rgb.worstShare() == 1.0f);

    mm::Correction rgbw;
    rgbw.offWhite = 3;
    for (const uint16_t kelvin : {uint16_t(2700), uint16_t(4000), uint16_t(6500), uint16_t(9000)}) {
        rgbw.whiteKelvin = kelvin;
        rgbw.resolveWhites();
        rgbw.whiteMode = mm::WhiteMode::None;
        CHECK(rgbw.worstShare() == 0.75f);   // white dark: red, green and blue
        rgbw.whiteMode = mm::WhiteMode::Min;
        CHECK(rgbw.worstShare() == 1.0f);    // white on top of all three
        rgbw.whiteMode = mm::WhiteMode::Accurate;
        CHECK(rgbw.worstShare() == 0.5f);    // yellow, cyan or magenta: two LEDs at most, white included
    }
    // A white warmer than 2,700 K is mostly red, so full white keeps green and blue lit beside it.
    rgbw.whiteKelvin = 1000;
    rgbw.resolveWhites();
    CHECK(rgbw.worstShare() > 0.65f);
    CHECK(rgbw.worstShare() < 0.75f);

    // The seven colors bound only a light with red, green and blue, so any other prices as every LED at full.
    mm::Correction whiteAndUv;
    whiteAndUv.offRed = whiteAndUv.offGreen = whiteAndUv.offBlue = mm::Correction::kAbsent;
    whiteAndUv.offWhite = 0;
    whiteAndUv.offUV = 1;
    whiteAndUv.resolveWhites();
    CHECK(whiteAndUv.worstShare() == 1.0f);
}

// A supply sized by a clamp meter at one white temperature browned out at the next: the budget priced a light at a fixed current while the color it lit moved.
TEST_CASE("an RGBW strip keeps every full color within its budget in each white mode and at each white temperature, repriced as either changes") {
    mm::FixtureProfilesModule lib;   // construction claims the library seat
    lib.defineControls();            // the built-in rows
    BudgetDriver d;
    d.defineControls();
    REQUIRE(pickNamed(d, lib, "RGBW"));
    d.setBudget(2500, 80);           // four LEDs of 20 mA each
    d.applyCurrentLimit(100);        // 100 lights idle at 0.1 A, and 8 A with every LED at full

    float limitOf[3] = {};
    for (const mm::WhiteMode mode : {mm::WhiteMode::None, mm::WhiteMode::Min, mm::WhiteMode::Accurate})
        for (const uint16_t kelvin : {uint16_t(1000), uint16_t(1500), uint16_t(2700), uint16_t(6500), uint16_t(10000)}) {
            d.setWhite(mode, kelvin);   // no prepare in between: the change itself reprices
            if (kelvin == 6500) limitOf[static_cast<uint8_t>(mode)] = d.currentLimit();
            // Every color of a 6 x 6 x 6 grid, the seven full ones among them.
            float worst = 0;
            for (int c = 0; c < 216; c++) {
                const uint8_t color[3] = {uint8_t(c % 6 * 51), uint8_t(c / 6 % 6 * 51), uint8_t(c / 36 * 51)};
                worst = std::max(worst, d.drawAt(color, 100, 4));
            }
            CAPTURE(static_cast<int>(mode));
            CAPTURE(kelvin);
            CHECK(worst <= 2500.0f);
        }
    CHECK(limitOf[static_cast<uint8_t>(mm::WhiteMode::Min)] == doctest::Approx(0.3f));        // 2.4 A over 8 A
    CHECK(limitOf[static_cast<uint8_t>(mm::WhiteMode::None)] == doctest::Approx(0.4f));       // over the 6 A three LEDs draw
    CHECK(limitOf[static_cast<uint8_t>(mm::WhiteMode::Accurate)] == doctest::Approx(0.6f));   // over the 4 A two LEDs draw
}

TEST_CASE("a white mode change reprices the limit with no prepare, and the driving line names the ceiling it moves to") {
    mm::FixtureProfilesModule lib;   // construction claims the library seat
    lib.defineControls();            // the built-in rows
    BudgetDriver d;
    d.defineControls();
    REQUIRE(pickNamed(d, lib, "RGBW"));
    d.setBudget(2500, 80);
    d.setWhite(mm::WhiteMode::Min, 6500);
    d.applyCurrentLimit(100);
    d.setDrivingInfo(100, 100);   // the line an RMT or parallel driver shows once, at its build
    const uint8_t underMin = d.brightnessCeiling();
    CHECK(std::string(d.status()).find("brightness stops at " + std::to_string(underMin) + " for 2.5 A") != std::string::npos);

    d.setWhite(mm::WhiteMode::Accurate, 6500);   // two LEDs at most where Min lights four
    CHECK(d.brightnessCeiling() > underMin);
    CHECK(std::string(d.status()).find("driving 100 of 100 lights") == 0);
    CHECK(std::string(d.status()).find("brightness stops at " + std::to_string(d.brightnessCeiling()) + " for 2.5 A") != std::string::npos);

    // A budget that carries Accurate whole and Min in part: the plain line gains the ceiling, and loses it again.
    d.setBudget(4200, 80);   // 0.1 A idle leaves 4.1 A: over the 4 A two LEDs draw, under the 8 A four do
    d.applyCurrentLimit(100);
    d.setDrivingInfo(100, 100);
    CHECK(std::string(d.status()) == "driving 100 of 100 lights");
    d.setWhite(mm::WhiteMode::Min, 6500);
    CHECK(std::string(d.status()).find("brightness stops at") != std::string::npos);
    d.setWhite(mm::WhiteMode::Accurate, 6500);
    CHECK(std::string(d.status()) == "driving 100 of 100 lights");

    // A budget that lights only some of the lights in Min shows its warning, and the driver's line comes back when Accurate carries them all.
    d.setBudget(520, 80);    // 0.42 A left: 52 lights at a tenth of 80 mA, and all 100 at the 40 mA two LEDs draw
    d.setWhite(mm::WhiteMode::Min, 6500);
    d.applyCurrentLimit(100);
    d.setDrivingInfo(100, 100);
    CHECK(std::string(d.status()).find("52 of 100 lights lit") == 0);
    d.setWhite(mm::WhiteMode::Accurate, 6500);
    CHECK(std::string(d.status()).find("driving 100 of 100 lights") == 0);

    // An error the driver shows from the same buffer stays through a reprice.
    d.failWith("out of memory for 100 lights");
    d.setWhite(mm::WhiteMode::Min, 6500);
    CHECK(std::string(d.status()) == "out of memory for 100 lights");
    CHECK(d.severity() == mm::MoonModule::Severity::Error);
}

TEST_CASE("a budget too small for every light at the floor lights the first ones at a tenth of full white, within the budget") {
    BudgetDriver d;
    budget(d, 2000, 1000);   // 1 A idle leaves 1 A, which carries 238 lights at a tenth of 42 mA
    CHECK(d.currentLimit() == doctest::Approx(mm::DriverBase::kLimitFloor));
    CHECK(d.litLights() == 238);
    CHECK(d.drawAtFullWhite(1000) <= 2000.0f);
    CHECK(d.severity() == mm::MoonModule::Severity::Warning);
    CHECK(std::strstr(d.status(), "238 of 1000 lights lit") != nullptr);

    // A budget that carries them lights every light again, and the driver's own line takes the status back.
    budget(d, 100000, 1000);
    CHECK(d.litLights() >= 1000);
    CHECK(std::strcmp(d.status(), "driving") == 0);
}

TEST_CASE("a budget that holds brightness under a ceiling keeps the driver's line and ends it with the ceiling, its status lines taken when the limit is applied") {
    BudgetDriver d;
    d.setBudget(2000);
    d.rebuildCorrection();
    d.applyCurrentLimit(100);   // the prepare's part: 0.1 A idle leaves 1.9 A for 4.2 A at full white, 45%
    const size_t held = d.dynamicBytes();
    CHECK(held > 0);
    d.showStatusLine("driving");   // the tick's part, formatting into the lines already held
    CHECK(d.dynamicBytes() == held);
    CHECK(d.litLights() >= 100);
    CHECK(d.severity() == mm::MoonModule::Severity::Status);
    CHECK(std::string(d.status()) == "driving, brightness stops at 186 for 2.0 A");   // where the CIE curve reaches 45% of full white
}

TEST_CASE("applying the limit leaves the status the driver shows, and the driver shows the limit's line in its own order") {
    BudgetDriver d;
    d.setStatus("pins in use", mm::MoonModule::Severity::Error);   // a configuration error the driver's prepare set
    d.setBudget(2000);
    d.applyCurrentLimit(1000);
    CHECK(std::strcmp(d.status(), "pins in use") == 0);
    d.showStatusLine("driving");
    CHECK(std::strstr(d.status(), "238 of 1000 lights lit") != nullptr);
}

TEST_CASE("the idle draw comes off the budget first, and a budget below it lights the floor count from the budget alone") {
    BudgetDriver d;
    budget(d, 2000, 1900);   // 1.9 A idle leaves 0.1 A: 23 lights at a tenth of 42 mA
    CHECK(d.litLights() == 23);
    CHECK(d.severity() == mm::MoonModule::Severity::Warning);

    budget(d, 2000, 12288);   // 12.3 A idle: the budget cannot be the supply's rating
    CHECK(d.litLights() == 476);   // 2 A at a tenth of 42 mA
    CHECK(d.severity() == mm::MoonModule::Severity::Error);
    CHECK(std::strstr(d.status(), "2000 mA is at or below the 12288 mA these lights idle at") != nullptr);

    budget(d, 300, 343);   // both round to 0.3 A, so the line names them in mA (bench, 2026-12-11)
    CHECK(std::strstr(d.status(), "300 mA is at or below the 343 mA these lights idle at") != nullptr);
}

TEST_CASE("a panel lighting one row in its scan draws as a sixteenth or a thirty-second of a strip") {
    BudgetDriver strip, scan16, scan32;
    scan16.load_ = 1.0f / 16;
    scan32.load_ = 1.0f / 32;
    strip.idle_ = scan16.idle_ = scan32.idle_ = 0;   // a panel's chips draw per chip
    budget(strip, 2000, 4096);
    budget(scan16, 2000, 4096);
    budget(scan32, 2000, 4096);
    CHECK(scan16.currentLimit() == doctest::Approx(std::max(mm::DriverBase::kLimitFloor, 2000.0f / (4096 * 42.0f / 16))));
    CHECK(scan32.currentLimit() == doctest::Approx(std::max(mm::DriverBase::kLimitFloor, 2000.0f / (4096 * 42.0f / 32))));
    CHECK(strip.litLights() < scan16.litLights());
}

// The driver's control named name, or nullptr.
static const mm::ControlDescriptor* controlNamed(mm::DriverBase& d, const char* name) {
    for (uint8_t c = 0; c < d.controls().count(); c++)
        if (std::strcmp(d.controls()[c].name, name) == 0) return &d.controls()[c];
    return nullptr;
}

// A screen or a stream draws from no LED supply, so its card carries no budget.
static bool isScreenOrStream(const char* type) {
    for (const char* s : {"HdmiDriver", "DsiDriver", "NdiDriver", "RtspDriver", "HlsDriver"})
        if (std::strcmp(type, s) == 0) return true;
    return false;
}

TEST_CASE("every LED driver's card carries the budget, 2 A on a board and none by default on a network output or panel card, 42 mA a light or a panel pixel's 24, a device model's value lands on it, and a screen or stream carries none") {
    mm::registerModuleTypes();
    int limited = 0;
    for (uint8_t i = 0; i < mm::ModuleFactory::typeCount(); i++) {
        if (mm::ModuleFactory::typeRole(i) != mm::ModuleRole::Driver || !mm::ModuleFactory::typeDocPath(i)[0]) continue;
        const char* type = mm::ModuleFactory::typeName(i);
        mm::MoonModule* m = mm::ModuleFactory::create(type);
        REQUIRE(m != nullptr);
        auto* d = static_cast<mm::DriverBase*>(m);
        d->defineControls();
        const mm::ControlDescriptor* maxCurrent = controlNamed(*d, "maxCurrent");
        CHECK_MESSAGE((maxCurrent != nullptr) == (d->limitsCurrent() && d->hasCorrectionControls()), std::string(type));
        if (isScreenOrStream(type)) CHECK_MESSAGE(maxCurrent == nullptr, std::string(type));
        if (maxCurrent) {
            // Network receivers and panels take their own supply, so their outputs start with no budget.
            const bool ownSupply = std::strcmp(type, "NetworkSendDriver") == 0 || std::strcmp(type, "PanelCardDriver") == 0;
            CHECK_MESSAGE(*static_cast<int32_t*>(maxCurrent->ptr) == (ownSupply ? 0 : 2000), std::string(type));
            const mm::ControlDescriptor* lightCurrent = controlNamed(*d, "lightCurrent");
            REQUIRE(lightCurrent != nullptr);
            // A WS2812's draw, or a panel pixel's measured peak; each panel driver's own test counts its budget at 24.
            const uint16_t perLight = *static_cast<uint16_t*>(lightCurrent->ptr);
            CHECK_MESSAGE((perLight == 42 || perLight == 24), std::string(type));
            // A budget changes which lights a frame drives, so the driver's prepare takes it, as it takes the window.
            CHECK_MESSAGE(m->affectsPrepare("maxCurrent"), std::string(type));
            CHECK_MESSAGE(m->affectsPrepare("lightCurrent"), std::string(type));
            // A device model's state names the control, as it names the driver's pins.
            CHECK(mm::applyControlValue(*maxCurrent, "{\"maxCurrent\":10000}", "maxCurrent", mm::ApplyPolicy::Clamp) == mm::ApplyResult::Ok);
            CHECK(*static_cast<int32_t*>(maxCurrent->ptr) == 10000);
            limited++;
        }
        delete m;
    }
    CHECK(limited > 0);
}

TEST_CASE("every screen and stream starts on RGB and the linear curve, since a screen applies its own gamma") {
    mm::registerModuleTypes();
    int screens = 0;
    for (uint8_t i = 0; i < mm::ModuleFactory::typeCount(); i++) {
        const char* type = mm::ModuleFactory::typeName(i);
        if (!isScreenOrStream(type)) continue;
        mm::MoonModule* m = mm::ModuleFactory::create(type);
        REQUIRE(m != nullptr);
        auto* d = static_cast<mm::DriverBase*>(m);   // every screen and stream is a driver
        d->defineControls();
        const mm::ControlDescriptor* curve = controlNamed(*d, "curve");
        REQUIRE(curve != nullptr);
        CHECK_MESSAGE(*static_cast<uint8_t*>(curve->ptr) == static_cast<uint8_t>(mm::Correction::Curve::Linear), std::string(type));
        CHECK_MESSAGE(std::string(d->defaultFixtureName() ? d->defaultFixtureName() : "") == "RGB", std::string(type));   // by name, whatever the library's order
        screens++;
        delete m;
    }
    CHECK(screens > 0);
}

TEST_CASE("with no budget the card shows only maxCurrent at 0, and a budget shows lightCurrent with it") {
    BudgetDriver d;
    d.setBudget(0);
    d.rebuildControls();
    CHECK(d.shows("maxCurrent"));
    CHECK_FALSE(d.shows("lightCurrent"));
    d.setBudget(2000);
    d.rebuildControls();   // as a control change does
    CHECK(d.shows("lightCurrent"));
}

TEST_CASE("a DMX head, with motion or a dimmer channel, carries no budget and hides it, and an LED profile takes it back live") {
    mm::FixtureProfilesModule lib;   // construction claims the library seat
    lib.defineControls();            // the built-in rows
    BudgetDriver d;
    d.defineControls();
    REQUIRE(pickNamed(d, lib, "IRGB"));   // a par with a master dimmer
    REQUIRE(d.correction().offDimmer == 0);
    budget(d, 92, 64);               // a budget that would light six lights of a strip
    CHECK(d.currentLimit() == 1.0f);
    CHECK(d.litLights() >= 64);
    d.rebuildControls();   // as a control change does
    CHECK_FALSE(d.shows("maxCurrent"));

    d.pick(lib.indexOfId(lib.defaultId()));   // an LED profile: the budget applies again, with no prepare
    CHECK(d.currentLimit() == doctest::Approx(0.1f));
    CHECK(d.litLights() == 6);
    d.rebuildControls();   // as a control change does
    CHECK(d.shows("maxCurrent"));
}
