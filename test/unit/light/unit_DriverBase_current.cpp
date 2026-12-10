/// @module DriverBase
/// @also Correction, HdmiDriver, DsiDriver, NdiDriver, RtspDriver, HlsDriver

/// A driver keeps its lights within the current budget on its card: the idle draw first, full white scaled into what is left, no lower than a tenth of full white, and fewer lights past that, all from the settings alone.

#include "doctest.h"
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
    void setBudget(int32_t maxMilliamps, uint16_t lightMilliamps = 60) {
        maxCurrent_ = maxMilliamps;
        lightCurrent_ = lightMilliamps;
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
    d.rebuildCorrection(255);
    d.applyCurrentLimit(lights);
    d.showStatusLine("driving");   // the driver's healthy line, as its tick shows it
}

}  // namespace

TEST_CASE("the current limit scales every table entry after the curve, and a limit of 1 leaves the tables as they are") {
    uint16_t baseWide[256] = {}, cappedWide[256] = {};
    mm::Correction base, capped;
    base.wide = capped.wide = true;
    base.lut16 = baseWide;
    capped.lut16 = cappedWide;
    capped.limit = 0.3f;
    base.rebuildBrightness(255);
    capped.rebuildBrightness(255);
    for (int v = 1; v < 256; v++) {
        CHECK(std::abs(capped.briLut[v] - base.briLut[v] * 0.3f) <= 1.0f);
        CHECK(std::abs(cappedWide[v] - baseWide[v] * 0.3f) <= 1.0f);
    }

    mm::Correction one, untouched;
    one.limit = 1.0f;
    one.rebuildBrightness(200);
    untouched.rebuildBrightness(200);
    CHECK(std::memcmp(one.briLut, untouched.briLut, sizeof(one.briLut)) == 0);
}

TEST_CASE("a driver whose lights pass the budget sends full white at full brightness at the budget, the last step rounded down") {
    BudgetDriver d;
    budget(d, 2000, 100);   // 100 lights idle at 0.1 A, and 6 A at full white is past what is left
    CHECK(d.currentLimit() < 1.0f);
    CHECK(d.drawAtFullWhite(100) <= 2000.0f);
    CHECK(d.drawAtFullWhite(100) > 2000.0f - 100 * 60 / 255.0f);   // within one table step of it
    CHECK(d.correction().briLut[255] == static_cast<int>(255 * d.currentLimit()));
}

TEST_CASE("a driver within its budget, or with the limit off, sends what it sends today") {
    BudgetDriver d;
    d.rebuildCorrection(255);
    const uint8_t full = d.correction().briLut[255];
    budget(d, 2000, 10);   // 10 lights at full white take 0.6 A
    CHECK(d.currentLimit() == 1.0f);
    CHECK(d.correction().briLut[255] == full);

    budget(d, 0, 100000);   // 0 switches the limit off, whatever the lights
    CHECK(d.currentLimit() == 1.0f);
    CHECK(d.litLights() >= 100000);
    CHECK(d.correction().briLut[255] == full);
}

TEST_CASE("under a limit every slider position scales within it, so the whole travel stays usable") {
    BudgetDriver open, capped;
    open.rebuildCorrection(128);
    budget(capped, 2000, 100);
    capped.rebuildCorrection(128);
    for (int v = 1; v < 256; v++) CHECK(std::abs(capped.correction().briLut[v] - open.correction().briLut[v] * capped.currentLimit()) <= 1.0f);

    // The soft start rebakes the table every tick and keeps the cap.
    capped.rampBrightness(255);
    CHECK(capped.correction().briLut[255] == static_cast<int>(255 * capped.currentLimit()));
}

TEST_CASE("a smaller window lifts the limit") {
    BudgetDriver d;
    budget(d, 2000, 100);
    CHECK(d.currentLimit() < 1.0f);
    d.applyCurrentLimit(20);   // 20 lights take 0.02 A idle and 1.2 A at full white
    CHECK(d.currentLimit() == 1.0f);
}

TEST_CASE("a budget too small for every light at the floor lights the first ones at a tenth of full white, within the budget") {
    BudgetDriver d;
    budget(d, 2000, 1000);   // 1 A idle leaves 1 A, which carries 166 lights at a tenth of 60 mA
    CHECK(d.currentLimit() == doctest::Approx(mm::DriverBase::kLimitFloor));
    CHECK(d.litLights() == 166);
    CHECK(d.drawAtFullWhite(1000) <= 2000.0f);
    CHECK(d.severity() == mm::MoonModule::Severity::Warning);
    CHECK(std::strstr(d.status(), "166 of 1000 lights lit") != nullptr);

    // A budget that carries them lights every light again, and the driver's own line takes the status back.
    budget(d, 100000, 1000);
    CHECK(d.litLights() >= 1000);
    CHECK(std::strcmp(d.status(), "driving") == 0);
}

TEST_CASE("a budget that dims every light keeps the driver's line and ends it with the cap, its status lines taken when the limit is applied") {
    BudgetDriver d;
    d.setBudget(2000);
    d.rebuildCorrection(255);
    d.applyCurrentLimit(100);   // the prepare's part: 0.1 A idle leaves 1.9 A for 6 A at full white, 32%
    const size_t held = d.dynamicBytes();
    CHECK(held > 0);
    d.showStatusLine("driving");   // the tick's part, formatting into the lines already held
    CHECK(d.dynamicBytes() == held);
    CHECK(d.litLights() >= 100);
    CHECK(d.severity() == mm::MoonModule::Severity::Status);
    CHECK(std::strcmp(d.status(), "driving, white capped at 32% for 2.0 A") == 0);
}

TEST_CASE("applying the limit leaves the status the driver shows, and the driver shows the limit's line in its own order") {
    BudgetDriver d;
    d.setStatus("pins in use", mm::MoonModule::Severity::Error);   // a configuration error the driver's prepare set
    d.setBudget(2000);
    d.applyCurrentLimit(1000);
    CHECK(std::strcmp(d.status(), "pins in use") == 0);
    d.showStatusLine("driving");
    CHECK(std::strstr(d.status(), "166 of 1000 lights lit") != nullptr);
}

TEST_CASE("the idle draw comes off the budget first, and a budget below it lights the floor count from the budget alone") {
    BudgetDriver d;
    budget(d, 2000, 1900);   // 1.9 A idle leaves 0.1 A: 16 lights at a tenth of 60 mA
    CHECK(d.litLights() == 16);
    CHECK(d.severity() == mm::MoonModule::Severity::Warning);

    budget(d, 2000, 12288);   // 12.3 A idle: the budget cannot be the supply's rating
    CHECK(d.litLights() == 333);   // 2 A at a tenth of 60 mA
    CHECK(d.severity() == mm::MoonModule::Severity::Error);
    CHECK(std::strstr(d.status(), "12.3 A these lights idle at") != nullptr);
}

TEST_CASE("a panel lighting one row in its scan draws as a sixteenth or a thirty-second of a strip") {
    BudgetDriver strip, scan16, scan32;
    scan16.load_ = 1.0f / 16;
    scan32.load_ = 1.0f / 32;
    strip.idle_ = scan16.idle_ = scan32.idle_ = 0;   // a panel's chips draw per chip
    budget(strip, 2000, 4096);
    budget(scan16, 2000, 4096);
    budget(scan32, 2000, 4096);
    CHECK(scan16.currentLimit() == doctest::Approx(std::max(mm::DriverBase::kLimitFloor, 2000.0f / (4096 * 60.0f / 16))));
    CHECK(scan32.currentLimit() == doctest::Approx(std::max(mm::DriverBase::kLimitFloor, 2000.0f / (4096 * 60.0f / 32))));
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

TEST_CASE("every LED driver's card carries the budget, a device model's value lands on it, and a screen or stream carries none") {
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

TEST_CASE("a DMX head, with motion or a dimmer channel, carries no budget and hides it, and an LED profile takes it back live") {
    mm::FixtureProfilesModule lib;   // construction claims the library seat
    lib.defineControls();            // the built-in rows
    BudgetDriver d;
    d.defineControls();
    uint8_t par = lib.profileCount();
    for (uint8_t i = 0; i < lib.profileCount(); i++)
        if (std::strcmp(lib.nameAt(i), "IRGB") == 0) par = i;   // a par with a master dimmer
    REQUIRE(par < lib.profileCount());
    d.pick(par);
    REQUIRE(d.correction().offDimmer == 0);
    budget(d, 100, 64);              // a budget that would light six lights of a strip
    CHECK(d.currentLimit() == 1.0f);
    CHECK(d.litLights() >= 64);
    d.rebuildControls();   // as a control change does
    CHECK_FALSE(d.shows("maxCurrent"));
    CHECK_FALSE(d.shows("maxWhite"));

    d.pick(lib.indexOfId(lib.defaultId()));   // an LED profile: the budget applies again, with no prepare
    CHECK(d.currentLimit() == doctest::Approx(0.1f));
    CHECK(d.litLights() == 6);
    d.rebuildControls();   // as a control change does
    CHECK(d.shows("maxCurrent"));
}
