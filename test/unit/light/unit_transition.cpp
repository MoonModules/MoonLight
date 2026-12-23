/// @module powerfunctions
/// @also Drivers

/// Pins the positional transitions: where each style's light switches, from its key, and how far it has come in at each point of the fade.

#include "doctest.h"
#include "light/powerfunctions/transition.h"

namespace {

using mm::LookTransition;
using mm::Transition;
namespace tr = mm::transition;

/// A box of 10 by 10 lights, (0,0) to (9,9).
const tr::Box kBox{{0, 0, 0}, {9, 9, 0}};

uint8_t key(Transition style, int x, int y, uint16_t angle = 0, bool in = false, const tr::Box& box = kBox) {
    return tr::keyOf(tr::sweepOf(LookTransition{style, 1000, angle, in}, box), 0, static_cast<mm::lengthType>(x), static_cast<mm::lengthType>(y), 0);
}

}  // namespace

TEST_CASE("Every light shows the outgoing look at a fade's start and the incoming one at its end, whatever its key") {
    for (int k = 0; k <= 255; k += 51) {
        CHECK(tr::levelOf(static_cast<uint8_t>(k), 0) == 0);
        CHECK(tr::levelOf(static_cast<uint8_t>(k), 255) == 255);
    }
    // Halfway the edge has passed the first lights and not reached the last.
    CHECK(tr::levelOf(0, 128) == 255);
    CHECK(tr::levelOf(255, 128) == 0);
}

TEST_CASE("A wipe moves along its angle: 0 from low x to high x, 180 back, 90 along y, and in runs it back") {
    CHECK(key(Transition::Wipe, 0, 5) == 0);
    CHECK(key(Transition::Wipe, 9, 5) == 255);
    CHECK(key(Transition::Wipe, 0, 5, 180) == 255);
    CHECK(key(Transition::Wipe, 5, 0, 90) == 0);
    CHECK(key(Transition::Wipe, 5, 9, 90) == 255);
    CHECK(key(Transition::Wipe, 0, 5, 0, true) == 255);
}

TEST_CASE("A wipe on a strip laid out as a column sweeps along it at every angle, forward at 0 and back at 180") {
    const tr::Box column{{0, 0, 0}, {0, 59, 0}};
    CHECK(key(Transition::Wipe, 0, 0, 0, false, column) == 0);
    CHECK(key(Transition::Wipe, 0, 59, 0, false, column) == 255);
    CHECK(key(Transition::Wipe, 0, 0, 180, false, column) == 255);
    CHECK(key(Transition::Wipe, 0, 59, 180, false, column) == 0);
    CHECK(key(Transition::BarnDoor, 0, 0, 0, false, column) == 255);   // the doors open from the strip's middle
    const tr::Box row{{0, 0, 0}, {59, 0, 0}};
    CHECK(key(Transition::Wipe, 0, 0, 270, false, row) == 255);   // a row at 270 sweeps back along x
    CHECK(key(Transition::Wipe, 59, 0, 270, false, row) == 0);
}

TEST_CASE("An iris opens from the middle out to the corners, and in closes it from the corners") {
    CHECK(key(Transition::Iris, 0, 0) == 255);
    CHECK(key(Transition::Iris, 9, 9) == 255);
    CHECK(key(Transition::Iris, 4, 4) < 40);   // the box's middle is (4.5, 4.5), so the nearest light is half a light off it
    CHECK(key(Transition::Iris, 4, 4, 0, true) > 215);
}

TEST_CASE("A barn door opens from the middle line to both edges along its angle") {
    CHECK(key(Transition::BarnDoor, 0, 5) == 255);
    CHECK(key(Transition::BarnDoor, 9, 5) == 255);
    CHECK(key(Transition::BarnDoor, 4, 5) < 30);
    CHECK(key(Transition::BarnDoor, 5, 0, 90) == key(Transition::BarnDoor, 0, 5));   // 90 opens along y
    CHECK(key(Transition::BarnDoor, 0, 5, 0, true) == 0);   // in: the doors close from the edges
}

TEST_CASE("A dissolve keys each light by its index, the same every fade and spread over the whole range") {
    const tr::Sweep t = tr::sweepOf({Transition::Dissolve, 1000}, kBox);
    int low = 0, high = 0;
    for (mm::nrOfLightsType i = 0; i < 256; i++) {
        const uint8_t k = tr::keyOf(t, i, 0, 0, 0);
        CHECK(k == tr::keyOf(t, i, 3, 3, 0));   // the position plays no part
        low += k < 128;
        high += k >= 128;
    }
    CHECK(low > 96);
    CHECK(high > 96);
}

TEST_CASE("A keyed mix shows each light at its own level, a dip to black passes through black halfway, and both mix color alone") {
    mm::Buffer out, in;
    REQUIRE(out.allocate(2, 6));   // a moving head: three colors, then motion
    REQUIRE(in.allocate(2, 6));
    for (size_t b = 0; b < 12; b++) { out.data()[b] = 200; in.data()[b] = 0; }
    in.data()[3] = in.data()[9] = 77;   // the incoming aim
    const uint8_t keys[2] = {0, 255};
    tr::mixKeyed(out, in, keys, 2, 6, 3, 128);
    CHECK(in.data()[0] == 0);     // light 0 has switched to the incoming black
    CHECK(in.data()[6] == 200);   // light 1 still shows the outgoing look
    CHECK(in.data()[9] == 77);    // and aims where the incoming look aims

    auto reset = [&] { for (size_t b = 0; b < 12; b++) in.data()[b] = b % 6 < 3 ? 100 : 77; };
    reset();
    tr::dipToBlack(out, in, 6, 3, 0);
    CHECK(in.data()[0] == 200);
    reset();
    tr::dipToBlack(out, in, 6, 3, 127);
    CHECK(in.data()[0] < 5);
    CHECK(in.data()[3] == 77);    // black, aimed where the incoming look aims
    reset();
    tr::dipToBlack(out, in, 6, 3, 255);
    CHECK(in.data()[0] == 100);
}

TEST_CASE("A random transition draws a style other than the cut, an angle in steps of 45 degrees, and a side; any other style stays as asked") {
    mm::Random8 rng(7);
    bool seen[static_cast<size_t>(Transition::Count)] = {};
    for (int i = 0; i < 200; i++) {
        const LookTransition t = mm::drawn({Transition::Random, 2000}, rng);
        CHECK(t.style != Transition::Cut);
        CHECK(t.style != Transition::Random);
        CHECK(t.fadeMs == 2000);
        CHECK(t.angle % 45 == 0);
        CHECK(t.angle < 360);
        seen[static_cast<size_t>(t.style)] = true;
    }
    for (auto s = static_cast<size_t>(Transition::Crossfade); s < static_cast<size_t>(Transition::Random); s++) CHECK(seen[s]);
    const LookTransition wipe{Transition::Wipe, 1000, 90, true};
    const LookTransition kept = mm::drawn(wipe, rng);
    CHECK(kept.style == Transition::Wipe);
    CHECK(kept.angle == 90);
}
