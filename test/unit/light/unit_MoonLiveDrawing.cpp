/// @module MoonLive
/// @also draw, MoonLiveEffect

/// The scripted drawing vocabulary: `circle` and `line` as a script calls them, pinning the seam where unsigned ABI words become the light domain's signed lengths.

#include "doctest.h"
#include "MoonLiveEffectScene.h"
#include "../core/moonlive_script_wrap.h"

#include <algorithm>    // sort
#include <functional>   // greater

using namespace mm;

#if MM_MOONLIVE_HAS_HOST_JIT

namespace {
/// One frame of a tick() body on a 16x16 grid.
int litAfter(const char* body) {
    ScriptScene s;
    std::string src = std::string("class T { void tick() { fill(0, 0, 0); ") + body + " } }";
    s.run(src.c_str());
    s.layer.tick();
    return s.lit();
}
}  // namespace

TEST_CASE("a scripted circle draws its rim and leaves the middle dark") {
    ScriptScene s;
    s.run("class T { void tick() { fill(0, 0, 0); circle(8, 8, 5, 1, 255, 0, 0); } }");
    s.layer.tick();
    const auto* px = s.layer.buffer().data();
    const auto at = [&](int x, int y) { return px[(y * 16 + x) * 3]; };
    CHECK(at(8, 8) == 0);            // hollow: the center is not part of an outline
    CHECK(at(8, 3) > 0);             // and the rim is up at the radius
    CHECK(s.lit() > 0);
}

// A script's arguments arrive as unsigned ABI words, so a negative width is 4,294,967,293 to a `> 0` test: read signed, it is the thinnest line instead.
TEST_CASE("a scripted circle with a negative stroke width draws a thin rim, not a filled grid") {
    const int thin     = litAfter("circle(8, 8, 5, 1, 255, 0, 0);");
    const int negative = litAfter("circle(8, 8, 5, -3, 255, 0, 0);");
    REQUIRE(thin > 0);            // the control case drew, so the comparison means something
    CHECK(negative == thin);      // reads as the thinnest line
    CHECK(negative < 16 * 16);    // and emphatically does not swallow the grid
}

TEST_CASE("a scripted circle with a zero stroke width still draws") {
    // Zero would draw nothing at all, so it reads as the thinnest line a caller can mean.
    CHECK(litAfter("circle(8, 8, 5, 0, 255, 0, 0);") == litAfter("circle(8, 8, 5, 1, 255, 0, 0);"));
}

TEST_CASE("a scripted circle stroke wider than a length still draws a rim") {
    // Above 32767 the signed guard and the narrowing disagreed: 40000 reached `ring` as -25536, and 65536 as 0.
    const int thick = litAfter("circle(8, 8, 5, 3, 255, 0, 0);");
    CHECK(litAfter("circle(8, 8, 5, 40000, 255, 0, 0);") >= thick);
    CHECK(litAfter("circle(8, 8, 5, 65536, 255, 0, 0);") >= thick);
    CHECK(litAfter("circle(8, 8, 5, 65537, 255, 0, 0);") >= thick);
}

TEST_CASE("a thicker scripted circle covers more lights than a thin one") {
    CHECK(litAfter("circle(8, 8, 5, 3, 255, 0, 0);") > litAfter("circle(8, 8, 5, 1, 255, 0, 0);"));
}

TEST_CASE("a scripted circle outside the grid lights nothing") {
    // Wholly off a 16x16 grid, so the count is ZERO rather than merely bounded: `>= 0` is vacuously true of an unsigned count.
    CHECK(litAfter("circle(200, 200, 40, 2, 255, 0, 0);") == 0);
}

TEST_CASE("a script's light() is asked once for each light, its place in xPos and yPos, and its answer is that light's color") {
    ScriptScene s;
    s.run("class T { RGB light() { return RGB(xPos, yPos * 10, 7); } }");
    s.layer.tick();
    const auto* px = s.layer.buffer().data();
    const auto at = [&](int x, int y) { return px + (y * 16 + x) * 3; };
    CHECK(at(3, 5)[0] == 3);   CHECK(at(3, 5)[1] == 50);  CHECK(at(3, 5)[2] == 7);
    CHECK(at(15, 15)[0] == 15); CHECK(at(15, 15)[1] == 150);
    CHECK(s.lit() == 16 * 16);
}

TEST_CASE("a script's tick() sets a frame's values and its light() reads them") {
    ScriptScene s;
    s.run("class T { int level = 0; void tick() { level = 200; } RGB light() { return RGB(level, 0, 0); } }");
    s.layer.tick();
    CHECK(s.layer.buffer().data()[0] == 200);
}

TEST_CASE("a script's hash() is the generator's keyed draw, the same value for the same three numbers") {
    ScriptScene s;
    s.run("class T { RGB light() { return RGB(hash(xPos, yPos, 7) / 256, hash(1, 2, 3) / 256, 0); } }");
    s.layer.tick();
    const auto* px = s.layer.buffer().data();
    const auto at = [&](int x, int y) { return px + (y * 16 + x) * 3; };
    CHECK(at(3, 5)[0] == hashInt(3, 5, 7) / 256);
    CHECK(at(9, 2)[0] == hashInt(9, 2, 7) / 256);
    CHECK(at(0, 0)[1] == hashInt(1, 2, 3) / 256);
    CHECK(at(15, 15)[1] == hashInt(1, 2, 3) / 256);
}

TEST_CASE("a light's second random16 draw in light() is independent of its first: their difference spreads over every value") {
    ScriptScene s(64, 64);
    s.run("class T { RGB light() { return RGB(random16(256), random16(256), 0); } }");
    s.layer.tick();
    const auto* px = s.layer.buffer().data();
    int seen[256] = {};
    for (size_t i = 0; i < 64 * 64; i++) seen[static_cast<uint8_t>(px[i * 3 + 1] - px[i * 3])]++;
    std::sort(seen, seen + 256, std::greater<int>());
    int common = 0;
    for (int i = 0; i < 8; i++) common += seen[i];
    CHECK(common < 64 * 64 / 10);   // the 8 commonest differences hold 4% of the lights when independent; a draw's number added bare to the seed gave 35%
}

TEST_CASE("random16 inside a script's light() gives each light its own values, and each draw of a light a new one") {
    ScriptScene s;
    s.run("class T { RGB light() { return RGB(random16(256), random16(256), 0); } }");
    s.layer.tick();
    const auto* px = s.layer.buffer().data();
    size_t differs = 0, pairs = 0;
    for (size_t i = 0; i + 1 < 16 * 16; i++) {
        if (px[i * 3] != px[(i + 1) * 3]) differs++;        // a light against its neighbor
        if (px[i * 3] != px[i * 3 + 1]) pairs++;            // a light's first draw against its second
    }
    CHECK(differs > 240);
    CHECK(pairs > 240);
}

TEST_CASE("a scripted line reaches both of its endpoints") {
    ScriptScene s;
    s.run("class T { void tick() { fill(0, 0, 0); line(2, 2, 13, 13, 0, 255, 0); } }");
    s.layer.tick();
    const auto* px = s.layer.buffer().data();
    const auto at = [&](int x, int y) { return px[(y * 16 + x) * 3 + 1]; };
    CHECK(at(2, 2) > 0);
    CHECK(at(13, 13) > 0);
}

TEST_CASE("a tagged 1D script on a device alone is sized by that device, its last light the device's last") {
    ScriptScene s(4, 16);
    s.run("class T { int dimensions() { return 1; } string tags() { return \"🧩\"; } void tick() { fill(0, 0, 0); line(0, height - 1, 0, height - 1, 255, 0, 0); } }");
    s.layer.tick();
    const auto* px = s.layer.buffer().data();
    CHECK(px[(15 * 4 + 0) * 3] == 255);   // the last row, the column a 1D effect draws
    CHECK(px[0] == 0);
}

TEST_CASE("a scripted line3 runs through a cube from one corner to the opposite one, a light in every slice") {
    ScriptScene s(8, 8, 8);
    s.run("class T { int dimensions() { return 3; } void tick() { fill(0, 0, 0); line3(0, 0, 0, 7, 7, 7, 0, 0, 255); } }");
    s.layer.tick();
    const auto* px = s.layer.buffer().data();
    const auto at = [&](int x, int y, int z) { return px[((z * 8 + y) * 8 + x) * 3 + 2]; };
    for (int i = 0; i < 8; i++) CHECK(at(i, i, i) > 0);
    CHECK(s.lit() == 8);
}

TEST_CASE("a scripted line3 on a panel draws in its one plane, a depth past it clamped") {
    ScriptScene s;
    s.run("class T { void tick() { fill(0, 0, 0); line3(2, 2, 5, 13, 2, 9, 0, 255, 0); } }");
    s.layer.tick();
    CHECK(s.lit() == 12);
}

TEST_CASE("a scripted line starting before the near edge starts at that edge, on a panel and in a cube") {
    ScriptScene panel;
    panel.run("class T { void tick() { fill(0, 0, 0); line(0 - 3, 4, 2, 4, 0, 255, 0); } }");
    panel.layer.tick();
    CHECK(panel.lit() == 3);   // x 0 to 2 of row 4

    ScriptScene cube(8, 8, 8);
    cube.run("class T { int dimensions() { return 3; } void tick() { fill(0, 0, 0); line3(0 - 1, 0, 0, 1, 0, 0, 0, 0, 255); } }");
    cube.layer.tick();
    const auto* px = cube.layer.buffer().data();
    CHECK(px[2] > 0);       // the light at the near corner
    CHECK(px[3 + 2] > 0);   // and its neighbor along x
    CHECK(cube.lit() == 2);
}

// The read-modify-write calls act on what is already in the light, which is what lets a script placed after another effect mask, glow or tint it.
TEST_CASE("a script dims, adds to and mixes a light that is already lit") {
    ScriptScene s;
    s.run("class T { void tick() { fill(200, 100, 50); mulRGB(0, 128); addRGB(1, 100, 200, 0); blendRGB(2, 0, 0, 250, 255); mulRGB(9999, 0); } }");
    s.layer.tick();
    const auto* px = s.layer.buffer().data();
    CHECK(px[0] == 100); CHECK(px[1] == 50); CHECK(px[2] == 25);       // mulRGB: half of each channel
    CHECK(px[3] == 255); CHECK(px[4] == 255); CHECK(px[5] == 50);      // addRGB: saturates at 255
    CHECK(px[6] == 0); CHECK(px[7] == 0); CHECK(px[8] == 250);         // blendRGB at 255: the color itself
    CHECK(px[9] == 200);                                               // an index past the end touches nothing
}

// Reading back what is there is what lets a script build on another effect rather than paint over it.
TEST_CASE("a script reads back the color of a light") {
    ScriptScene s;
    s.run("class T { void tick() { fill(0, 0, 0); setRGB(0, 10, 20, 30); RGB c = getRGB(0); setRGB(1, c.b, c.g, c.r); setRGB(2, getRGB(9999).r, 0, 0); } }");
    s.layer.tick();
    const auto* px = s.layer.buffer().data();
    CHECK(px[3] == 30); CHECK(px[4] == 20); CHECK(px[5] == 10);   // light 0's channels, read back and swapped
    CHECK(px[6] == 0);                                            // past the end reads as 0
}

#endif  // MM_MOONLIVE_HAS_HOST_JIT
