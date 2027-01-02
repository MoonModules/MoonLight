/// @module BootloaderRequest

/// Unit tests for src/core/util/BootloaderRequest.h, the DTR and RTS sequence by which a flashing tool asks a chip that serves its own USB serial port for the bootloader.

#include "doctest.h"
#include "core/util/BootloaderRequest.h"

#include <initializer_list>
#include <utility>

using namespace mm;

// Feed line states as {dtr, rts} pairs and count how often the sequence completes.
static int requests(BootloaderRequest& r, std::initializer_list<std::pair<bool, bool>> states) {
    int n = 0;
    for (const auto& s : states) n += r.step(s.first, s.second) ? 1 : 0;
    return n;
}

TEST_CASE("esptool's classic reset asks for the bootloader once, on its last line change") {
    BootloaderRequest r;
    CHECK(requests(r, {{false, true}, {true, true}, {true, false}}) == 0);
    CHECK(r.step(false, false));
}

// esptool's UnixTightReset, its first try on macOS and Linux: both lines in one call, so RTS alone goes straight to DTR alone.
TEST_CASE("esptool's tight reset asks for the bootloader once, on its first try") {
    BootloaderRequest r;
    CHECK(requests(r, {{false, false}, {true, true}, {false, true}, {true, false}}) == 0);
    CHECK(r.step(false, false));
    CHECK_FALSE(r.step(false, false));   // the release it sends once more
}

TEST_CASE("a host that sets one line at a time repeats states, and the sequence still completes") {
    BootloaderRequest r;
    CHECK(requests(r, {{false, false}, {false, true}, {false, true}, {true, true}, {true, false}, {true, false}, {false, false}, {false, false}}) == 1);
}

TEST_CASE("a terminal opening and closing the port leaves the chip running") {
    BootloaderRequest r;
    CHECK(requests(r, {{true, true}, {false, false}}) == 0);                   // both lines together
    CHECK(requests(r, {{true, false}, {true, true}, {false, true}, {false, false}}) == 0);   // one at a time, in the other order
}

TEST_CASE("a state out of order starts the sequence over") {
    BootloaderRequest r;
    CHECK(requests(r, {{true, false}, {false, true}, {false, false}}) == 0);   // DTR first
    CHECK(requests(r, {{false, true}, {false, false}, {true, false}, {false, false}}) == 0);   // both released in between
    CHECK(requests(r, {{false, true}, {true, true}, {true, false}, {false, false}}) == 1);
}

TEST_CASE("a second flash asks again") {
    BootloaderRequest r;
    const auto classic = {std::pair{false, true}, std::pair{true, true}, std::pair{true, false}, std::pair{false, false}};
    CHECK(requests(r, classic) == 1);
    CHECK(requests(r, classic) == 1);
}
