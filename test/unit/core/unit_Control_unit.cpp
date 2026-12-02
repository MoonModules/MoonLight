/// @module Control

/// What a control tells the UI about drawing it, beyond its value: the unit after a number and the longest text a field takes.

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
