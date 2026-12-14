/// @module SystemModule
/// @also NetworkModule

/// Pins mm::sanitizeHostname (core/Control.h), the RFC 1123 coercion that keeps deviceName a valid hostname, since the mDNS name, the SoftAP SSID and the DHCP hostname derive from it. It keeps [A-Za-z0-9-], collapses other runs to one '-', trims '-' at both ends, leaves a valid name as it is, and an empty one empty.

#include "doctest.h"
#include "core/module/Control.h"

#include <cstring>
#include <string>

namespace {
// Sanitize a copy and return it, so the cases read as input → expected.
std::string sane(const char* in) {
    char buf[64];
    std::strncpy(buf, in, sizeof(buf) - 1);
    buf[sizeof(buf) - 1] = 0;
    mm::sanitizeHostname(buf);
    return std::string(buf);
}
} // namespace

// @covers rule:mooncore#device-name-one-identity-every-network-name-derives-from-it
TEST_CASE("sanitizeHostname leaves a valid hostname unchanged (idempotent)") {
    CHECK(sane("MM-A1B2") == "MM-A1B2");
    CHECK(sane("living-room-1") == "living-room-1");
    CHECK(sane("ESP32") == "ESP32");
}

TEST_CASE("sanitizeHostname replaces spaces with a single dash") {
    CHECK(sane("My Living Room") == "My-Living-Room");
    CHECK(sane("a  b") == "a-b");        // a run of spaces collapses to ONE dash
}

TEST_CASE("sanitizeHostname strips punctuation and other invalid chars") {
    CHECK(sane("My Room!") == "My-Room");
    CHECK(sane("a.b.c") == "a-b-c");      // dots are not valid in a single label
    CHECK(sane("café") == "caf");         // non-ASCII dropped (UTF-8 bytes → one dash run, then trimmed)
    CHECK(sane("foo_bar") == "foo-bar");  // underscore is not a legal hostname char
}

TEST_CASE("sanitizeHostname trims leading and trailing dashes / invalid runs") {
    CHECK(sane(" leading") == "leading");
    CHECK(sane("trailing ") == "trailing");
    CHECK(sane("-keep-") == "keep");
    CHECK(sane("!!mid!!") == "mid");
    CHECK(sane("name--") == "name");      // multiple literal trailing hyphens all trimmed
    CHECK(sane("---name") == "name");     // multiple leading hyphens all dropped
    CHECK(sane("a-b-c") == "a-b-c");      // interior hyphens preserved
}

TEST_CASE("sanitizeHostname yields empty for all-invalid input (caller falls back)") {
    CHECK(sane("") == "");
    CHECK(sane("   ") == "");
    CHECK(sane("!@#$") == "");
}
