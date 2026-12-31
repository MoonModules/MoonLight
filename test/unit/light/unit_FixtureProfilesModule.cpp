/// @module FixtureProfilesModule

/// The fixture-profile library: locked built-ins, editable custom rows, a profile resolving into a driver's Correction, and the whole set surviving persistence.

#include "doctest.h"
#include "light/drivers/FixtureProfilesModule.h"
#include "core/util/JsonSink.h"

#include <cstdint>
#include <cstring>
#include <string>

using mm::FixtureProfilesModule;
using mm::Correction;

namespace {
// The count of seeded read-only built-ins (see FixtureProfilesModule::seedBuiltins). Referenced by name so adding a built-in updates one constant, not a scatter of magic numbers across the cases.
constexpr int kBuiltinCount = 20;   // the six RGB orders, RGBW, GRBW, WRGB, three 16-bit, GRB6, RGBWYP, RGBCCT, IRGB + 4 moving heads

// Serialize the profiles List value (the persisted form) to a string.
std::string profilesJson(FixtureProfilesModule& m) {
    m.defineControls();
    // The "profiles" List is the last control added after MoonModule::defineControls().
    for (uint8_t i = 0; i < m.controls().count(); i++) {
        if (std::strcmp(m.controls()[i].name, "profiles") == 0) {
            mm::JsonSink sink;
            mm::writeControlValue(sink, m.controls()[i]);
            return std::string(sink.data());
        }
    }
    return "";
}
// Point a driver's fixture select at a profile by id, as a pick on the card does before its change event.
template <class Driver>
void pointAtProfile(const FixtureProfilesModule& lib, Driver& drv, uint32_t id) {
    for (uint8_t i = 0; i < drv.controls().count(); i++)
        if (std::strcmp(drv.controls()[i].name, "fixture") == 0)
            *static_cast<uint8_t*>(drv.controls()[i].ptr) = lib.indexOfId(id);
}
}  // namespace

TEST_CASE("FixtureProfiles seeds the curated built-ins as locked rows") {
    FixtureProfilesModule m;
    m.setup();
    CHECK(m.listRowCount() == kBuiltinCount);   // the curated built-ins (RGB, GRB, … + moving heads)
    // Each built-in resolves into a Correction; GRB derives G at 0, R at 1, B at 2. Row order is seed order, so id of row 1 (GRB) is discoverable via the default path.
    const uint32_t firstId = m.defaultId();
    CHECK(firstId != 0);
    Correction c;
    CHECK(m.deriveCorrection(firstId, 255, c));   // the first built-in (RGB) resolves
    CHECK(c.offRed == 0); CHECK(c.offGreen == 1); CHECK(c.offBlue == 2);   // RGB order
}

// The 14 role names ride once per list in optionSets, each channel select pointing at them by optionsRef; inlined, every state push would repeat them per channel.
TEST_CASE("FixtureProfiles serializes the channel-role options ONCE, rows reference by optionsRef") {
    FixtureProfilesModule m;
    m.setup();
    m.defineControls();
    // The optionSets + detail ride the metadata block (writeControlMetadata), not the value.
    std::string json;
    for (uint8_t i = 0; i < m.controls().count(); i++) {
        if (std::strcmp(m.controls()[i].name, "profiles") == 0) {
            mm::JsonSink sink;
            mm::writeControlMetadata(sink, m.controls()[i]);
            json = std::string(sink.data());
            break;
        }
    }
    // The shared set is present once, with the role names.
    CHECK(json.find("\"optionSets\":{\"channelRole\":[") != std::string::npos);
    CHECK(json.find("\"Pan\"") != std::string::npos);      // a role name appears (in the shared set)
    // Rows reference the set; they do NOT inline a per-channel options array.
    CHECK(json.find("\"optionsRef\":\"channelRole\"") != std::string::npos);
    CHECK(json.find("\"type\":\"select\",\"value\":") != std::string::npos);   // channel selects present
    // The role-name array must appear ONCE (the shared set), not once per channel: count "Rotate" (a distinctive role), it should be exactly one occurrence across the whole serialization.
    size_t count = 0, pos = 0;
    while ((pos = json.find("\"Rotate\"", pos)) != std::string::npos) { count++; pos += 8; }
    CHECK(count == 1);   // one shared set, not 13 rows × N channels of inlined options
}

TEST_CASE("FixtureProfiles add / edit / resolve a custom profile") {
    FixtureProfilesModule m;
    m.setup();
    uint32_t id = 0;
    REQUIRE(m.addListRow(id));             // append a custom profile (defaults R,G,B)
    CHECK(id != 0);
    CHECK(m.listRowCount() == kBuiltinCount + 1);

    // Edit it into a GRBW wiring: 4 channels, G,R,B,W.
    CHECK(m.setListRowField(id, "channels", "{\"value\":4}"));
    CHECK(m.setListRowField(id, "ch0", "{\"value\":2}"));   // 2 = G in kChannelRoleOptions
    CHECK(m.setListRowField(id, "ch1", "{\"value\":1}"));   // 1 = R
    CHECK(m.setListRowField(id, "ch2", "{\"value\":3}"));   // 3 = B
    CHECK(m.setListRowField(id, "ch3", "{\"value\":4}"));   // 4 = W

    Correction c;
    REQUIRE(m.deriveCorrection(id, 255, c));
    CHECK(c.outChannels == 4);
    CHECK(c.offGreen == 0);   // G at channel 0
    CHECK(c.offRed == 1);     // R at channel 1
    CHECK(c.offBlue == 2);    // B at channel 2
    CHECK(c.offWhite == 3);   // W at channel 3
}

// A malformed channel suffix is refused rather than read as channel 0, which would misroute the write: "ch3x" and an out-of-range index leave the roles unchanged.
TEST_CASE("FixtureProfiles: a malformed ch<N> field name is rejected, not coerced to 0") {
    FixtureProfilesModule m;
    m.setup();
    uint32_t id = 0;
    REQUIRE(m.addListRow(id));                                  // 3 channels, R,G,B by default
    CHECK(m.setListRowField(id, "ch0", "{\"value\":6}"));       // valid: ch0 → Yellow(6), succeeds
    CHECK_FALSE(m.setListRowField(id, "ch3x", "{\"value\":1}")); // trailing garbage → rejected
    CHECK_FALSE(m.setListRowField(id, "ch9",  "{\"value\":1}")); // out of range (only 3 channels) → rejected
    Correction c;
    REQUIRE(m.deriveCorrection(id, 255, c));
    CHECK(c.outChannels == 3);   // unchanged by the rejected writes
    // ch0 took the valid Yellow write; ch1/ch2 still G/B, the rejected "ch3x"/"ch9" wrote nothing.
    CHECK(c.offGreen == 1);
    CHECK(c.offBlue == 2);
}

// Growing a profile's channel count keeps the roles already set and gives defaults only to the new channels.
TEST_CASE("FixtureProfiles: growing channels preserves existing role picks") {
    FixtureProfilesModule m;
    m.setup();
    uint32_t id = 0;
    m.addListRow(id);                                  // 3 channels, R,G,B
    m.setListRowField(id, "ch0", "{\"value\":5}");     // 5 = Pan (a distinctive non-default pick)
    m.setListRowField(id, "ch1", "{\"value\":6}");     // 6 = Tilt

    // Grow 3 → 6. ch0/ch1/ch2 keep their picks; ch3..ch5 get defaults.
    CHECK(m.setListRowField(id, "channels", "{\"value\":6}"));
    Correction c;
    REQUIRE(m.deriveCorrection(id, 255, c));
    CHECK(c.outChannels == 6);
    // Pan(5)/Tilt(6) are non-color roles → not color offsets, but ch2 was Blue and MUST survive.
    CHECK(c.offBlue == 2);     // ch2 = B preserved across the grow (the bug lost this)
    // A second grow then a shrink keeps the head stable.
    CHECK(m.setListRowField(id, "channels", "{\"value\":4}"));   // shrink 6 → 4
    REQUIRE(m.deriveCorrection(id, 255, c));
    CHECK(c.outChannels == 4);
    CHECK(c.offBlue == 2);     // ch2 still B after shrink
}

TEST_CASE("FixtureProfiles: a built-in is protected; a missing id does not resolve") {
    FixtureProfilesModule m;
    m.setup();
    const uint32_t builtinId = m.defaultId();
    CHECK_FALSE(m.deleteListRow(builtinId));                       // locked → protected
    CHECK_FALSE(m.setListRowField(builtinId, "name", "{\"value\":\"x\"}"));  // read-only
    Correction c;
    CHECK_FALSE(m.deriveCorrection(99999, 255, c));               // no such id → false (caller falls back)
}

TEST_CASE("FixtureProfiles: delete + reorder keep ids stable") {
    FixtureProfilesModule m;
    m.setup();
    uint32_t a = 0, b = 0;
    m.addListRow(a); m.addListRow(b);      // two custom profiles after the built-ins
    CHECK(m.listRowCount() == kBuiltinCount + 2);
    // Move b to the front. It clamps to the first CUSTOM slot (the built-ins are a fixed locked block at the top), and its id is unchanged so it still resolves.
    CHECK(m.moveListRow(b, 0));
    Correction c;
    CHECK(m.deriveCorrection(b, 255, c));  // b still resolves after the reorder
    // Delete a; b survives with its id.
    CHECK(m.deleteListRow(a));
    CHECK(m.listRowCount() == kBuiltinCount + 1);
    CHECK(m.deriveCorrection(b, 255, c));  // b's id still resolves after a's deletion
    CHECK_FALSE(m.deriveCorrection(a, 255, c));   // a is gone
}

TEST_CASE("FixtureProfiles: a custom profile round-trips through persistence with its roles") {
    // Build a module with a custom 4-channel GRBW profile, serialize its profiles List, then restore into a fresh module and confirm the wiring (not just the name) survived.
    FixtureProfilesModule src;
    src.setup();
    uint32_t id = 0;
    src.addListRow(id);
    src.setListRowField(id, "name", "{\"value\":\"MovingHead\"}");
    src.setListRowField(id, "channels", "{\"value\":4}");
    // Set ALL four channels to an unambiguous GRBW wiring (G,R,B,W), each role appears once.
    src.setListRowField(id, "ch0", "{\"value\":2}");   // G
    src.setListRowField(id, "ch1", "{\"value\":1}");   // R
    src.setListRowField(id, "ch2", "{\"value\":3}");   // B
    src.setListRowField(id, "ch3", "{\"value\":4}");   // W
    const std::string rows = profilesJson(src);
    REQUIRE(!rows.empty());

    FixtureProfilesModule dst;
    // loadList takes the FULL object {key:[...]}; wrap the array under "profiles".
    const std::string wrapped = "{\"profiles\":" + rows + "}";
    CHECK(dst.loadList(wrapped.c_str(), "profiles"));
    CHECK(dst.listRowCount() == kBuiltinCount + 1);   // built-ins + the custom one, all restored

    // The custom profile resolves to the SAME wiring after the round-trip.
    Correction c;
    REQUIRE(dst.deriveCorrection(id, 255, c));   // same id, resolved from restored data
    CHECK(c.outChannels == 4);
    CHECK(c.offGreen == 0);   // G at channel 0 survived
    CHECK(c.offWhite == 3);   // W at channel 3 survived
}

// A name holding a quote or a backslash survives persistence: written raw, it would make the file unparsable and wipe every custom profile at the next boot.
TEST_CASE("FixtureProfiles: a profile name with a quote or backslash survives persistence") {
    FixtureProfilesModule src;
    src.setup();
    uint32_t id = 0;
    src.addListRow(id);
    // A name carrying both a double-quote and a backslash, exactly what breaks a raw %s emit. The field-edit path decodes JSON escapes, so this lands the literal 5 chars  A"B\C  in the name.
    src.setListRowField(id, "name", "{\"value\":\"A\\\"B\\\\C\"}");
    src.setListRowField(id, "channels", "{\"value\":3}");
    const std::string rows = profilesJson(src);
    REQUIRE(!rows.empty());

    FixtureProfilesModule dst;
    const std::string wrapped = "{\"profiles\":" + rows + "}";
    CHECK(dst.loadList(wrapped.c_str(), "profiles"));   // MUST parse: the whole point
    CHECK(dst.listRowCount() == kBuiltinCount + 1);       // the custom profile survived, not wiped
    // And the driver can still resolve it (the row is intact, not a half-parsed remnant).
    Correction c;
    CHECK(dst.deriveCorrection(id, 255, c));
}

// A persisted role byte outside the ChannelRole range clamps on restore, as a live edit does, rather than surviving as a value the Correction drops.
TEST_CASE("FixtureProfiles: an out-of-range persisted role clamps to a default on restore") {
    // Bytes past kChannelRoleCount (250) and -1, with R at channel 2: offRed == 2 proves the value came from the restored roles, not the default of 1.
    const std::string wrapped =
        "{\"profiles\":[{\"id\":900,\"name\":\"corrupt\",\"channels\":3,\"roles\":[250,-1,1]}]}";
    FixtureProfilesModule dst;
    CHECK(dst.loadList(wrapped.c_str(), "profiles"));
    CHECK(dst.listRowCount() == kBuiltinCount + 1);   // the one corrupt profile, with the built-ins the file lacks added

    // The valid role (1 = R) at channel 2 survives; the two bad ones (250, -1) become 0 (None), not 250/255. If they hadn't clamped, no channel would carry R and offRed would fall back to default.
    Correction c;
    REQUIRE(dst.deriveCorrection(900, 255, c));
    CHECK(c.outChannels == 3);
    CHECK(c.offRed == 2);      // R restored at channel 2: proves the in-range role survived the clamp
}

// A driver's `fixture` select lists the library, and picking a profile changes its Correction; the seat exists at construction, so defineControls sees it.
#include "light/drivers/NetworkSendDriver.h"
#include "platform/platform_heap.h"   // setTestAllocRefusedFrom

TEST_CASE("A driver's fixture Select is populated from the library, and picking one resolves") {
    FixtureProfilesModule lib;            // construction claims the seat + defineControls seeds built-ins
    lib.defineControls();
    REQUIRE(mm::FixtureProfilesModule::active() == &lib);   // seat held immediately, not only after prepare

    mm::NetworkSendDriver drv;         // defaults to referencing "RGB"
    drv.defineControls();              // builds the fixture Select from the library

    // The fixture Select exists and its options are the library's names, NOT the "(none)" fallback.
    const mm::ControlDescriptor* profile = nullptr;
    for (uint8_t i = 0; i < drv.controls().count(); i++)
        if (std::strcmp(drv.controls()[i].name, "fixture") == 0) profile = &drv.controls()[i];
    REQUIRE(profile != nullptr);
    REQUIRE(profile->max >= kBuiltinCount);   // option count: the built-ins at least (max carries it for a Select)
    const auto* opts = reinterpret_cast<const char* const*>(profile->aux);
    CHECK(std::strcmp(opts[0], "RGB") == 0);
    CHECK(std::strcmp(opts[1], "GRB") == 0);

    // Default reference "RGB" resolves to RGB order.
    drv.rebuildCorrection();
    CHECK(drv.correctionForTest().offRed == 0);   // RGB: R at 0
    CHECK(drv.correctionForTest().offGreen == 1);

    // Picked as Scheduler::setControl does: write, rebuild, then onControlChanged. The rebuild must honor the fresh value, or it reverts the pick to the old id.
    *static_cast<uint8_t*>(profile->ptr) = 1;       // select index 1 = GRB
    drv.rebuildControls();                          // production order: rebuild FIRST
    drv.onControlChanged("fixture");                 // then the change reaction
    CHECK(drv.correctionForTest().offGreen == 0);  // GRB: G at 0: the pick took, not reverted
    CHECK(drv.correctionForTest().offRed == 1);    // R at 1
}

// The profile names have one home, the library: every driver's selector points at the library's own list, so a deleted row shows on each driver with no copy to refresh.
TEST_CASE("Every driver's fixture Select reads the library's one name list, across a deleted row too") {
    FixtureProfilesModule lib;
    lib.defineControls();
    uint32_t a = 0, b = 0;
    lib.addListRow(a); lib.addListRow(b);
    const uint8_t rowB = lib.indexOfId(b);

    mm::NetworkSendDriver one, two;
    one.defineControls();
    two.defineControls();
    const auto optionsOf = [](mm::DriverBase& d) {
        for (uint8_t i = 0; i < d.controls().count(); i++)
            if (std::strcmp(d.controls()[i].name, "fixture") == 0) return reinterpret_cast<const char* const*>(d.controls()[i].aux);
        return static_cast<const char* const*>(nullptr);
    };
    CHECK(optionsOf(one) == lib.names());
    CHECK(optionsOf(two) == lib.names());

    const std::string nameB = lib.nameAt(rowB);
    CHECK(lib.deleteListRow(a));                       // b moves up a row
    CHECK(nameB == optionsOf(one)[lib.indexOfId(b)]);  // and each selector reads it there
    for (uint8_t i = 0; i < lib.profileCount(); i++) CHECK(lib.names()[i] == lib.nameAt(i));
}

// Editing a profile reaches every driver referencing it at once: prepareTree re-resolves each Correction, so two drivers on one profile both follow the edit.
TEST_CASE("Editing a profile flows to every driver referencing it (consistency)") {
    FixtureProfilesModule lib;
    lib.defineControls();

    // Two drivers both reference the same custom profile.
    uint32_t id = 0;
    lib.addListRow(id);
    lib.setListRowField(id, "name", "{\"value\":\"Shared\"}");
    lib.setListRowField(id, "channels", "{\"value\":3}");
    lib.setListRowField(id, "ch0", "{\"value\":1}");   // R
    lib.setListRowField(id, "ch1", "{\"value\":2}");   // G
    lib.setListRowField(id, "ch2", "{\"value\":3}");   // B  → RGB order

    mm::NetworkSendDriver a, b;
    for (auto* d : {&a, &b}) {
        d->defineControls();
        // Point each driver at "Shared" by name (the persisted reference), then resolve. (setDefaultFixtureName is protected; drive it via the Select instead.)
        for (uint8_t i = 0; i < d->controls().count(); i++)
            if (std::strcmp(d->controls()[i].name, "fixture") == 0)
                *static_cast<uint8_t*>(d->controls()[i].ptr) = lib.indexOfId(id);
        d->rebuildControls();
        d->onControlChanged("fixture");
        d->rebuildCorrection();
    }
    // Both see RGB order now.
    CHECK(a.correctionForTest().offRed == 0);
    CHECK(b.correctionForTest().offRed == 0);

    // EDIT the shared profile: swap to GRB order (G,R,B). This is the mutation the UI does.
    lib.setListRowField(id, "ch0", "{\"value\":2}");   // G
    lib.setListRowField(id, "ch1", "{\"value\":1}");   // R

    // Re-resolve each driver, as prepareTree() does after the mutation. Both must now see GRB.
    a.rebuildCorrection();
    b.rebuildCorrection();
    CHECK(a.correctionForTest().offGreen == 0);   // driver A picked up the edit
    CHECK(a.correctionForTest().offRed == 1);
    CHECK(b.correctionForTest().offGreen == 0);   // driver B too: one definition, both consistent
    CHECK(b.correctionForTest().offRed == 1);
}

// A newly added profile becomes selectable on a driver: the device rebuilds every module's controls after a list mutation, simulated here for the driver.
TEST_CASE("A newly-added profile becomes selectable on a driver") {
    FixtureProfilesModule lib;
    lib.defineControls();
    const uint8_t before = lib.profileCount();      // the seeded built-ins

    mm::NetworkSendDriver drv;
    drv.defineControls();
    auto profileOptCount = [&]() -> int {
        for (uint8_t i = 0; i < drv.controls().count(); i++)
            if (std::strcmp(drv.controls()[i].name, "fixture") == 0)
                return drv.controls()[i].max;      // Select option count rides `max`
        return -1;
    };
    CHECK(profileOptCount() == before);             // driver Select has the built-ins

    // Add a custom profile, then rebuild the driver's controls (afterListMutation does this device-side).
    uint32_t id = 0;
    REQUIRE(lib.addListRow(id));
    drv.rebuildControls();
    CHECK(profileOptCount() == before + 1);         // the new profile is now an option (was out-of-range before)

    // And it's actually selectable + resolves: pick the last index, rebuild, no out-of-range.
    pointAtProfile(lib, drv, id);
    drv.rebuildControls();
    drv.onControlChanged("fixture");
    mm::Correction c;
    CHECK(lib.deriveCorrection(id, 255, c));        // the driver now references the new profile, resolves fine
}

// Find a built-in profile id by its name (the seeded rows have stable names).
namespace {
uint32_t builtinId(FixtureProfilesModule& m, const char* name) {
    for (uint8_t i = 0; i < m.profileCount(); i++)
        if (std::strcmp(m.nameAt(i), name) == 0) return m.idAt(i);
    return 0;
}
// Point a driver's fixture select at a built-in by name, as a pick on the card does, and resolve it.
void pickProfile(FixtureProfilesModule& lib, mm::DriverBase& drv, const char* name) {
    pointAtProfile(lib, drv, builtinId(lib, name));
    drv.onControlChanged("fixture");
    drv.rebuildCorrection();
}
}  // namespace

// whiteMode shows only when the referenced profile carries a white channel, since an RGB or GRB strip has nothing to synthesise.
TEST_CASE("whiteMode is hidden for a no-white profile, shown for an RGBW one") {
    FixtureProfilesModule lib;
    lib.defineControls();                              // seeds the built-ins

    mm::NetworkSendDriver drv;
    auto whiteModeHidden = [&]() -> int {
        drv.rebuildControls();
        for (uint8_t i = 0; i < drv.controls().count(); i++)
            if (std::strcmp(drv.controls()[i].name, "whiteMode") == 0)
                return drv.controls()[i].hidden ? 1 : 0;
        return -1;
    };
    drv.defineControls();

    pickProfile(lib, drv, "GRB");         // no white
    CHECK(whiteModeHidden() == 1);       // hidden

    pickProfile(lib, drv, "RGBW");        // has white
    CHECK(whiteModeHidden() == 0);       // shown

    pickProfile(lib, drv, "RGB");         // no white again
    CHECK(whiteModeHidden() == 1);       // hidden
}

// Each white LED's temperature shows where the profile carries that LED: none on RGB, the white's on RGBW, both on RGBCCT.
TEST_CASE("A driver shows a temperature for each white LED its profile carries") {
    FixtureProfilesModule lib;
    lib.defineControls();                              // seeds the built-ins

    mm::NetworkSendDriver drv;
    auto shown = [&](const char* name) {
        drv.rebuildControls();
        for (uint8_t i = 0; i < drv.controls().count(); i++)
            if (std::strcmp(drv.controls()[i].name, name) == 0) return !drv.controls()[i].hidden;
        return false;
    };
    const auto pick = [&](const char* name) { pickProfile(lib, drv, name); };
    drv.defineControls();

    // The white mode starts on Accurate, which keeps a color as the effect drew it.
    for (uint8_t i = 0; i < drv.controls().count(); i++)
        if (std::strcmp(drv.controls()[i].name, "whiteMode") == 0)
            CHECK(*static_cast<uint8_t*>(drv.controls()[i].ptr) == static_cast<uint8_t>(mm::WhiteMode::Accurate));

    pick("GRB");
    CHECK_FALSE(shown("whiteTemperature")); CHECK_FALSE(shown("warmWhiteTemperature"));
    pick("GRBW");
    CHECK(shown("whiteTemperature")); CHECK_FALSE(shown("warmWhiteTemperature"));
    pick("RGBCCT");
    CHECK(shown("whiteTemperature")); CHECK(shown("warmWhiteTemperature"));
}

// The migrated color-order built-ins resolve to the right channel offsets. WRGB (ws2814) puts white at channel 0, so R/G/B shift up one, a distinctive layout that catches a bad migration.
TEST_CASE("Built-in WRGB resolves to W,R,G,B offsets") {
    FixtureProfilesModule m;
    m.setup();
    Correction c;
    REQUIRE(m.deriveCorrection(builtinId(m, "WRGB"), 255, c));
    CHECK(c.outChannels == 4);
    CHECK(c.offWhite == 0);   // W first (ws2814)
    CHECK(c.offRed == 1);
    CHECK(c.offGreen == 2);
    CHECK(c.offBlue == 3);
}

// RGBCCT carries a cold white (W) AND a warm white (WW). The new WarmWhite role must count as "has white" so a driver referencing it still shows whiteMode, the second white is white too.
TEST_CASE("Built-in RGBCCT has white (WarmWhite counts) and resolves 5 channels") {
    FixtureProfilesModule m;
    m.setup();
    const uint32_t id = builtinId(m, "RGBCCT");
    REQUIRE(id != 0);
    CHECK(m.profileHasSynthChannel(id));   // W at ch3 (WarmWhite at ch4 / Yellow / UV would also satisfy)
    Correction c;
    REQUIRE(m.deriveCorrection(id, 255, c));
    CHECK(c.outChannels == 5);
    CHECK(c.offRed == 0); CHECK(c.offGreen == 1); CHECK(c.offBlue == 2);
    CHECK(c.offWhite == 3);               // cold white derives as the White offset
}

// A moving-head built-in resolves at its real offsets in a wide map (BeeEyes: RGB at 10 to 12 of 15); pan, tilt and gobo carry roles, not colors.
TEST_CASE("Built-in moving head (BeeEyes-15) resolves at full width with the RGB block placed") {
    FixtureProfilesModule m;
    m.setup();
    const uint32_t id = builtinId(m, "MH BeeEyes 15");
    REQUIRE(id != 0);
    Correction c;
    REQUIRE(m.deriveCorrection(id, 255, c));   // resolves at 15 channels, no crash
    CHECK(c.outChannels == 15);
    CHECK(c.offRed == 10);                 // RGB block within the wide DMX map
    CHECK(c.offGreen == 11);
    CHECK(c.offBlue == 12);
}

// Roles are append-only: adding warm white, yellow and UV after white keeps every index, so a stored RGBW profile still resolves to R0, G1, B2, W3.
TEST_CASE("Color roles keep their indices after the vocabulary grew (append-only)") {
    FixtureProfilesModule m;
    m.setup();
    Correction c;
    REQUIRE(m.deriveCorrection(builtinId(m, "RGBW"), 255, c));
    CHECK(c.offRed == 0); CHECK(c.offGreen == 1); CHECK(c.offBlue == 2); CHECK(c.offWhite == 3);
}

// A driver whose profile is gone, deleted or no longer shipped, falls back to the first built-in rather than going dark: a deleted custom and a bogus id.
TEST_CASE("A driver referencing a missing profile falls back to the default built-in") {
    FixtureProfilesModule lib;
    lib.setup();                                   // seeds the built-ins; first is RGB (R@0,G@1,B@2)

    // Route 1: reference a custom profile, then delete it out from under the driver.
    uint32_t custom = 0;
    lib.addListRow(custom);
    lib.setListRowField(custom, "channels", "{\"value\":4}");
    lib.setListRowField(custom, "ch0", "{\"value\":4}");   // W first: distinct from the RGB default

    mm::NetworkSendDriver drv;
    drv.defineControls();
    pointAtProfile(lib, drv, custom);
    drv.rebuildControls();
    drv.onControlChanged("fixture");
    drv.rebuildCorrection();
    REQUIRE(drv.correctionForTest().outChannels == 4);     // referencing the custom

    // Delete the referenced profile, the driver's stored id now dangles.
    REQUIRE(lib.deleteListRow(custom));
    drv.rebuildCorrection();                            // re-resolve, as the device does after a mutation
    // Fell back to the default (RGB): valid 3-channel output, R@0/G@1/B@2, not blanked, not stale W-first.
    CHECK(drv.correctionForTest().outChannels == 3);
    CHECK(drv.correctionForTest().offRed == 0);
    CHECK(drv.correctionForTest().offGreen == 1);
    CHECK(drv.correctionForTest().offBlue == 2);

    // Route 2: a bogus id that was never a profile (a persisted ref to a dropped firmware fixture) still resolves to the default, never crashing.
    Correction c;
    CHECK_FALSE(lib.deriveCorrection(0xDEADBEEF, 255, c)); // the id itself doesn't resolve…
    CHECK(lib.deriveCorrection(lib.defaultId(), 255, c));  // …and the default always does
    CHECK(c.outChannels == 3);
}

// The 16-bit table costs memory only once a profile has fine roles, so a driver that only ever drove an 8-bit strip holds none.
TEST_CASE("A driver allocates the 16-bit table only for a profile with fine roles") {
    FixtureProfilesModule lib;
    lib.setup();
    mm::NetworkSendDriver drv;
    drv.defineControls();
    const auto pick = [&](const char* name) { pickProfile(lib, drv, name); };
    pick("RGB");
    CHECK(drv.correctionForTest().lut16 == nullptr);   // an 8-bit strip only: no table
    pick("RGB 16-bit");
    CHECK(drv.correctionForTest().hasFine);
    CHECK(drv.correctionForTest().outChannels == 6);
    REQUIRE(drv.correctionForTest().lut16 != nullptr);
    CHECK(drv.correctionForTest().lut16[255] == 65535);
    pick("RGB");
    CHECK_FALSE(drv.correctionForTest().hasFine);
}

// The fine roles are appended after every role a saved profile can hold, so an RGBW or moving-head profile reads back unchanged.
TEST_CASE("The fine roles come after every earlier role") {
    CHECK(static_cast<int>(mm::ChannelRole::RedFine) == static_cast<int>(mm::ChannelRole::Dimmer) + 1);
    CHECK(std::strcmp(mm::kChannelRoleOptions[static_cast<int>(mm::ChannelRole::RedFine)], "R fine") == 0);
    CHECK(std::strcmp(mm::kChannelRoleOptions[mm::kChannelRoleCount - 1], "Dimmer fine") == 0);
}

// A saved list survives an update, so a newly shipped built-in joins it after the saved built-ins, above the custom rows.
TEST_CASE("A built-in added by an update reaches a device with saved profiles") {
    FixtureProfilesModule m;
    m.defineControls();
    REQUIRE(m.loadList(R"({"profiles":[{"id":1,"name":"RGB","channels":3,"roles":[1,2,3],"locked":true},)"
                          R"({"id":40,"name":"mine","channels":4,"roles":[4,1,2,3]}]})", "profiles"));
    CHECK(m.listRowCount() == kBuiltinCount + 1);
    CHECK(std::strcmp(m.nameAt(0), "RGB") == 0);
    CHECK(m.idAt(0) == 1);                                  // the saved built-in keeps its id
    CHECK(std::strcmp(m.nameAt(9), "RGB 16-bit") == 0);     // in the shipped order, behind WRGB
    CHECK(std::strcmp(m.nameAt(kBuiltinCount), "mine") == 0);   // customs stay below the built-in block
    CHECK(m.idAt(kBuiltinCount) == 40);
    Correction c;
    REQUIRE(m.deriveCorrection(40, 255, c));
    CHECK(c.offWhite == 0);                                 // its saved wiring, W first
    REQUIRE(builtinId(m, "RGB 16-bit") != 0);
    REQUIRE(m.deriveCorrection(builtinId(m, "RGB 16-bit"), 255, c));
    CHECK(c.outChannels == 6);
    CHECK(builtinId(m, "RGB 16-bit") > 40);                 // a new id, never one the saved list used
}

// The built-in block reads in the shipped order whatever order it was saved in, so the 16-bit rows sit behind WRGB.
TEST_CASE("The built-in profiles read in the shipped order, whatever order they were saved in") {
    FixtureProfilesModule fresh;
    fresh.setup();
    CHECK(std::strcmp(fresh.nameAt(8), "WRGB") == 0);
    CHECK(std::strcmp(fresh.nameAt(9), "RGB 16-bit") == 0);
    CHECK(std::strcmp(fresh.nameAt(10), "GRB 16-bit") == 0);
    CHECK(std::strcmp(fresh.nameAt(11), "RGBW 16-bit") == 0);
    FixtureProfilesModule saved;
    saved.defineControls();
    // Saved out of order, as a build that appended new built-ins at the end of the block left them.
    REQUIRE(saved.loadList(R"({"profiles":[{"id":2,"name":"IRGB","channels":4,"roles":[13,1,2,3],"locked":true},)"
                              R"({"id":3,"name":"RGB 16-bit","channels":6,"roles":[1,14,2,15,3,16],"locked":true},)"
                              R"({"id":1,"name":"WRGB","channels":4,"roles":[4,1,2,3],"locked":true}]})", "profiles"));
    // Every missing built-in takes its shipped place around the two saved ones, so the list reads as on a fresh device.
    for (mm::ListRow i = 0; i < fresh.listRowCount(); i++) CHECK(std::strcmp(saved.nameAt(i), fresh.nameAt(i)) == 0);
    CHECK(saved.idAt(8) == 1);   // the saved WRGB keeps its id
    Correction c;
    REQUIRE(saved.deriveCorrection(3, 255, c));   // and each row its own wiring, through the reorder
    CHECK((c.offRed == 0 && c.offRedFine == 1 && c.outChannels == 6));
}

// The WS2816 sends green, red and blue, each high byte first, so its built-in carries that order.
TEST_CASE("The WS2816's built-in sends green, red and blue, each as two bytes") {
    FixtureProfilesModule m;
    m.setup();
    Correction c;
    REQUIRE(m.deriveCorrection(builtinId(m, "GRB 16-bit"), 255, c));
    CHECK(c.outChannels == 6);
    CHECK((c.offGreen == 0 && c.offGreenFine == 1 && c.offRed == 2 && c.offRedFine == 3 && c.offBlue == 4 && c.offBlueFine == 5));
}

// A device model or a document names the profile, so a longer built-in list never moves which one a driver gets.
TEST_CASE("A driver's fixture is set by the profile's name") {
    FixtureProfilesModule lib;
    lib.setup();
    mm::NetworkSendDriver drv;
    drv.defineControls();
    for (uint8_t i = 0; i < drv.controls().count(); i++)
        if (std::strcmp(drv.controls()[i].name, "fixture") == 0)
            CHECK(mm::applyControlValue(drv.controls()[i], R"({"fixture":"GRBW"})", "fixture", mm::ApplyPolicy::Strict) == mm::ApplyResult::Ok);
    drv.onControlChanged("fixture");
    drv.rebuildCorrection();
    CHECK((drv.correctionForTest().offGreen == 0 && drv.correctionForTest().offWhite == 3));
}

// A driver saves its profile by name, so a second profile of one name would let a reboot pick the wrong one.
TEST_CASE("A profile cannot take a name another profile has") {
    FixtureProfilesModule m;
    m.setup();
    uint32_t id = 0;
    REQUIRE(m.addListRow(id));
    CHECK_FALSE(m.setListRowField(id, "name", R"({"value":"GRBW"})"));   // a built-in's name
    CHECK_FALSE(m.setListRowField(id, "name", R"({"value":""})"));
    CHECK(m.setListRowField(id, "name", R"({"value":"Stage left"})"));
    CHECK(m.setListRowField(id, "name", R"({"value":"Stage left"})"));   // its own name again is no clash
}

// The encode task may read the 16-bit table while a rebuild runs, so a driver keeps it once allocated rather than freeing it under a frame.
TEST_CASE("A driver keeps its 16-bit table when its profile goes back to 8 bits") {
    FixtureProfilesModule lib;
    lib.setup();
    mm::NetworkSendDriver drv;
    drv.defineControls();
    const auto pick = [&](const char* name) { pickProfile(lib, drv, name); };
    pick("RGB 16-bit");
    const uint16_t* table = drv.correctionForTest().lut16;
    REQUIRE(table != nullptr);
    pick("RGB");
    CHECK_FALSE(drv.correctionForTest().hasFine);          // the 8-bit path never reads it
    CHECK(drv.correctionForTest().lut16 == table);         // still there for a frame in flight
}

// A profile the user saved under a name a later firmware gives a built-in keeps that name and its wiring; the built-in is not added beside it.
TEST_CASE("A built-in never shadows a saved profile of the same name") {
    FixtureProfilesModule m;
    m.defineControls();
    REQUIRE(m.loadList(R"({"profiles":[{"id":1,"name":"RGB","channels":3,"roles":[1,2,3],"locked":true},)"
                          R"({"id":40,"name":"RGB 16-bit","channels":3,"roles":[3,2,1]}]})", "profiles"));
    int named = 0;
    for (uint8_t i = 0; i < m.profileCount(); i++) named += std::strcmp(m.nameAt(i), "RGB 16-bit") == 0;
    CHECK(named == 1);
    CHECK(builtinId(m, "RGB 16-bit") == 40);   // the user's, with its own wiring
    Correction c;
    REQUIRE(m.deriveCorrection(40, 255, c));
    CHECK((c.offBlue == 0 && c.offRed == 2));
}

// A file may omit a row's id; the row gets a fresh one, since 0 is unaddressable and hid its name from the built-in check.
TEST_CASE("A saved profile without an id gets its own, and its name is not seeded twice") {
    FixtureProfilesModule m;
    m.defineControls();
    REQUIRE(m.loadList(R"({"profiles":[{"name":"GRB","channels":3,"roles":[2,1,3]},{"id":1,"name":"RGB","channels":3,"roles":[1,2,3]}]})", "profiles"));
    int grb = 0;
    for (uint8_t i = 0; i < m.profileCount(); i++) {
        CHECK(m.idAt(i) != 0);
        grb += std::strcmp(m.nameAt(i), "GRB") == 0;
    }
    CHECK(grb == 1);
    CHECK(builtinId(m, "GRB") > 1);   // not the id the next saved row holds
}

// A cast is a property of the LED type, so the gain is the profile's; an edit must survive the row being written and restored.
TEST_CASE("FixtureProfiles gain: an edited gain is kept, serialized and restored") {
    FixtureProfilesModule m;
    m.setup();
    uint32_t id = 0;
    REQUIRE(m.addListRow(id));
    REQUIRE(m.setListRowField(id, "channels", "{\"value\":4}"));
    REQUIRE(m.setListRowField(id, "ch3", "{\"value\":4}"));   // a white die, so gainWhite is offered

    CHECK(m.setListRowField(id, "gainGreen", "{\"value\":180}"));
    CHECK(m.setListRowField(id, "gainWhite", "{\"value\":150}"));

    // The correction the driver resolves carries them.
    Correction c;
    REQUIRE(m.deriveCorrection(id, 255, c));
    CHECK(c.gainGreen == 180);
    CHECK(c.gainWhite == 150);

    // The row the UI re-reads carries them, rather than snapping back to 255.
    const std::string rows = profilesJson(m);
    CHECK(rows.find("\"gains\":[255,180,255,150]") != std::string::npos);
}

// An RGB profile with green at half, set as the driver's fixture while the driver still runs its ungained default at full brightness; the caller's onControlChanged is the one rebuild a pick on the card makes.
static void selectHalfGreenProfile(FixtureProfilesModule& lib, mm::NetworkSendDriver& drv) {
    uint32_t id = 0;
    REQUIRE(lib.addListRow(id));   // R, G, B
    REQUIRE(lib.setListRowField(id, "gainGreen", "{\"value\":128}"));
    drv.defineControls();
    drv.rebuildCorrection();
    pointAtProfile(lib, drv, id);
    drv.rebuildControls();
}

// A gain is a multiply on the light a channel emits and takes no memory of its own, so a picked profile gains from its first rebuild, on a board with a full heap too.
TEST_CASE("A driver applies its profile's first gain at once, on a full heap too, with no warning") {
    FixtureProfilesModule lib;
    lib.defineControls();
    mm::NetworkSendDriver drv;
    selectHalfGreenProfile(lib, drv);
    struct Refuse { ~Refuse() { mm::platform::setTestAllocRefusedFrom(0); } } refuse;   // restored however the test ends
    mm::platform::setTestAllocRefusedFrom(256);
    drv.onControlChanged("fixture");   // one rebuild, as a pick on the card makes

    const uint8_t white[3] = {255, 255, 255};
    uint8_t out[3] = {};
    drv.correction().apply(white, out, 3);
    CHECK(out[0] == 255);
    CHECK(out[1] == 128);   // half the green, from this rebuild on
    CHECK(out[2] == 255);
    CHECK(drv.severity() != mm::MoonModule::Severity::Warning);
}
