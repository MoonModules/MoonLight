/// @module Control

/// What a control tells the UI about drawing it, beyond its value: the unit after a number or a dropdown and the longest text a field takes.

#include "doctest.h"
#include "core/module/Control.h"
#include "core/util/JsonSink.h"

#include <cstdint>
#include <cstring>

namespace {

// The metadata the UI receives for control `i`.
const char* metadataOf(const mm::ControlList& controls, uint8_t i, char* buf, size_t cap) {
    mm::JsonSink sink(buf, cap);
    mm::writeControlMetadata(sink, controls[i]);
    return buf;
}

}  // namespace

TEST_CASE("a numeric with a unit tells the UI the unit to draw after its field") {
    mm::ControlList controls;
    uint8_t debounce = 30;
    int32_t span = 0;
    controls.addControl("debounce", debounce, 1, 200);
    controls.setUnit(controls.count() - 1, "ms");
    controls.addControl("span", span, -1000, 1000);
    controls.setUnit(controls.count() - 1, "µs");

    char buf[128];
    CHECK(std::strstr(metadataOf(controls, 0, buf, sizeof(buf)), "\"unit\":\"ms\"") != nullptr);
    CHECK(std::strstr(metadataOf(controls, 1, buf, sizeof(buf)), "\"unit\":\"µs\"") != nullptr);
}

TEST_CASE("a numeric without a unit, and a pin given one, send none") {
    mm::ControlList controls;
    uint8_t count = 3;
    int8_t pin = -1;
    controls.addControl("count", count);
    controls.addPin("pin", pin);
    controls.setUnit(controls.count() - 1, "ms");   // a GPIO number has no unit: the setter leaves it alone

    char buf[128];
    CHECK(std::strstr(metadataOf(controls, 0, buf, sizeof(buf)), "unit") == nullptr);
    CHECK(std::strstr(metadataOf(controls, 1, buf, sizeof(buf)), "unit") == nullptr);
}

TEST_CASE("a dropdown's unit rides after its last option, and the options carry the numbers alone") {
    mm::ControlList controls;
    uint8_t turn = 0, plain = 0;
    static constexpr const char* kTurns[] = {"0", "90", "180", "270", "°"};
    controls.addSelect("rotate", turn, kTurns, 4, /*optionsUnit=*/true);
    controls.addSelect("plain", plain, kTurns, 4);   // the same array, its unit left unmarked

    char buf[128];
    const char* meta = metadataOf(controls, 0, buf, sizeof(buf));
    CHECK(std::strstr(meta, "\"options\":[\"0\",\"90\",\"180\",\"270\"]") != nullptr);
    CHECK(std::strstr(meta, "\"unit\":\"°\"") != nullptr);
    CHECK(std::strstr(metadataOf(controls, 1, buf, sizeof(buf)), "unit") == nullptr);

    // The streamed state writes a select a piece at a time: the unit rides there too.
    char whole[128];
    mm::JsonSink sink(whole, sizeof(whole));
    mm::ControlCursor at{};
    while (mm::writeControlPiece(sink, controls[0], at)) {}
    CHECK(std::strstr(whole, "\"unit\":\"°\"") != nullptr);
}

TEST_CASE("a dropdown that finds no room leaves its unit off the dropdown before it, whose options hold no unit entry") {
    mm::ControlList controls;
    static uint8_t vars[255] = {};
    static constexpr const char* kTwo[] = {"a", "b"};   // no entry past the last option
    static constexpr const char* kTurns[] = {"0", "90", "°"};
    for (int i = 0; i < 254; i++) controls.addControl("n", vars[i]);
    controls.addSelect("last", vars[254], kTwo, 2);
    REQUIRE(controls.count() == 255);   // full: the next add finds no room
    controls.addSelect("rotate", vars[0], kTurns, 2, /*optionsUnit=*/true);
    CHECK(controls.count() == 255);
    CHECK_FALSE(controls[254].optionsUnit);
    controls.setUnit(254, "°");   // a dropdown takes no unit from the setter, so a stale index cannot mark one either
    CHECK_FALSE(controls[254].optionsUnit);
}

TEST_CASE("a text and a password tell the UI the longest value their buffer holds") {
    mm::ControlList controls;
    char name[16] = "";
    char secret[32] = "";
    controls.addText("name", name, sizeof(name));
    controls.addPassword("secret", secret, sizeof(secret));

    char buf[128];
    CHECK(std::strstr(metadataOf(controls, 0, buf, sizeof(buf)), "\"maxLength\":15") != nullptr);
    CHECK(std::strstr(metadataOf(controls, 1, buf, sizeof(buf)), "\"maxLength\":31") != nullptr);
}
