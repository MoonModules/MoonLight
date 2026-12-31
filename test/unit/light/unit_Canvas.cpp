/// @module draw
/// @also EffectBase, Layer

/// draw::Canvas binds a buffer to the dimensions that address it. What matters is not that it holds three fields, but the two failure modes it removes: a caller cannot pair a buffer with extents that do not belong to it, and a 2D layer's zero depth cannot zero the z stride, the bug the private `depthDim()` helper guards against in sixteen effects, each with its own copy.

#include "doctest.h"
#include "light/powerfunctions/draw.h"
#include "light/effects/SolidEffect.h"
#include "light/layers/Layer.h"
#include "light/layers/Effects.h"
#include "light/layouts/GridLayout.h"
#include "light/layouts/Layouts.h"

using namespace mm;

namespace {
/// A standalone buffer + canvas, so the addressing rules are testable without a Layer.
struct Surface {
    Buffer buf;
    draw::Canvas cv;
    Surface(lengthType w, lengthType h, lengthType d, uint8_t cpl = 3) {
        buf.allocate(static_cast<nrOfLightsType>(w) * h * (d > 0 ? d : 1), cpl);
        buf.clear();
        cv = draw::Canvas::of(buf, w, h, d);
    }
};
}  // namespace

// The depth guard, which is the whole reason sixteen effects carry a private helper: a 2D layer reports depth 0, and an unguarded z stride of 0 collapses every z onto the same plane.
TEST_CASE("Canvas gives a 2D layer a depth of one, not zero") {
    Surface s(8, 4, 0);                       // depth 0 — what a 2D layer reports
    CHECK(s.cv.dims.z == 1);
    // With z=1 the addressing is a plain 2D grid: consecutive rows are w*cpl apart.
    CHECK(s.cv.offsetOf({0, 0, 0}) == 0);
    CHECK(s.cv.offsetOf({0, 1, 0}) == 8u * 3u);
}

// The bounds check compares unsigned, one compare an axis, so the extents are kept from going negative where the canvas is made.
TEST_CASE("Canvas reads a negative width or height as no lights, so nothing is written") {
    Buffer buf;
    buf.allocate(4, 3);
    buf.clear();
    const draw::Canvas cv = draw::Canvas::of(buf, -2, 2, 1);
    CHECK(cv.dims == Coord3D{0, 2, 1});
    draw::pixel(cv, {0, 0, 0}, RGB{9, 9, 9});
    draw::fillBox(cv, {-4, -4, 0}, {4, 4, 0}, RGB{9, 9, 9});
    for (size_t i = 0; i < buf.bytes(); i++) CHECK(buf.data()[i] == 0);
}

TEST_CASE("Canvas addresses x fastest, then y, then z") {
    Surface s(4, 3, 2);
    CHECK(s.cv.offsetOf({1, 0, 0}) == 3u);              // one light along x
    CHECK(s.cv.offsetOf({0, 1, 0}) == 4u * 3u);         // one row
    CHECK(s.cv.offsetOf({0, 0, 1}) == 4u * 3u * 3u);    // one plane
}

// Out-of-grid coordinates report the buffer size, which every draw call treats as "skip", the clipping contract, expressed once instead of at each call site.
TEST_CASE("Canvas reports out-of-grid coordinates as unwritable") {
    Surface s(4, 4, 1);
    CHECK(s.cv.offsetOf({-1, 0, 0}) == s.cv.bytes);
    CHECK(s.cv.offsetOf({0, -1, 0}) == s.cv.bytes);
    CHECK(s.cv.offsetOf({4, 0, 0}) == s.cv.bytes);      // x == width is outside
    CHECK(s.cv.offsetOf({0, 4, 0}) == s.cv.bytes);
    CHECK(s.cv.offsetOf({0, 0, 1}) == s.cv.bytes);      // z == depth on a 2D surface
}

TEST_CASE("Canvas pixel writes land where get reads them, and clip outside") {
    Surface s(6, 6, 1);
    draw::pixel(s.cv, {2, 3, 0}, RGB{10, 20, 30});
    const RGB c = draw::get(s.cv, {2, 3, 0});
    CHECK(c.r == 10);
    CHECK(c.g == 20);
    CHECK(c.b == 30);

    // A write outside the grid is silently dropped, and reading there is black, never a crash and never a stray byte in a neighboring light (the robustness rule).
    draw::pixel(s.cv, {99, 99, 0}, RGB{255, 255, 255});
    const RGB out = draw::get(s.cv, {99, 99, 0});
    CHECK(out.r == 0);
    CHECK(out.b == 0);
    // ...and the buffer's last light is untouched by that clipped write.
    const RGB last = draw::get(s.cv, {5, 5, 0});
    CHECK(last.r == 0);
}

// A 4-channel (RGBW) surface: the W channel belongs to the driver, so a pixel write leaves it alone, the same contract the (Buffer&, dims) form already has, preserved through Canvas.
TEST_CASE("Canvas leaves the white channel of an RGBW light untouched") {
    Surface s(4, 4, 1, 4);
    s.buf.data()[0 * 4 + 3] = 200;                      // a W the driver set
    draw::pixel(s.cv, {0, 0, 0}, RGB{1, 2, 3});
    CHECK(s.buf.data()[0 * 4 + 0] == 1);
    CHECK(s.buf.data()[0 * 4 + 3] == 200);              // W survives
}

// The Canvas and (Buffer&, dims) forms must address identically, or the migration would silently move pixels. This is the property the golden-frame tests depend on.
TEST_CASE("Canvas and the buffer+dims form write the same bytes") {
    Surface a(7, 5, 1), b(7, 5, 1);
    const Coord3D dims{7, 5, 1};
    for (lengthType y = 0; y < 5; y++)
        for (lengthType x = 0; x < 7; x++) {
            const RGB c{static_cast<uint8_t>(x * 3), static_cast<uint8_t>(y * 5), 7};
            draw::pixel(a.cv, {x, y, 0}, c);            // Canvas form
            draw::pixel(b.buf, dims, {x, y, 0}, c);     // legacy form
        }
    CHECK(std::memcmp(a.buf.data(), b.buf.data(), a.buf.bytes()) == 0);
}

// EffectBase::canvas() is what removes the per-effect preamble, so it must report the layer's live extents, including the depth guard, rather than anything cached.
TEST_CASE("EffectBase canvas reflects the layer it is attached to") {
    Layouts layouts; GridLayout grid; Layer layer; SolidEffect solid;
    grid.width = 9; grid.height = 5; grid.depth = 1;
    layouts.addChild(&grid);
    layer.setLayouts(&layouts);
    layer.setChannelsPerLight(3);
    layer.addChild(&solid);
    layer.applyState();
    layer.tick();

    const draw::Canvas cv = solid.canvas();
    CHECK(cv.dims.x == 9);
    CHECK(cv.dims.y == 5);
    CHECK(cv.dims.z >= 1);                              // never zero, whatever the layer reports
    CHECK(cv.cpl == 3);
    CHECK(cv.data == layer.buffer().data());
    CHECK(cv.bytes == layer.buffer().bytes());
}

// --- Positions in a wall: a draw call takes a position in the whole picture ------------------

namespace {
bool isBlack(RGB c) { return c.r == 0 && c.g == 0 && c.b == 0; }

/// A 4x4 canvas placed at (16, 32) in a 48x48 wall, its buffer cleared.
struct PlacedCanvas {
    Buffer buf;
    draw::Canvas cv;
    PlacedCanvas() {
        buf.allocate(4 * 4, 3);
        buf.clear();
        cv = draw::Canvas::of(buf, 4, 4, 1);
        cv.origin = {16, 32, 0};
        cv.whole = {48, 48, 1};
    }
    /// The light at (x, y) of the device's own grid.
    RGB at(lengthType x, lengthType y) const { return draw::get(cv, static_cast<size_t>(y) * 4 + x); }
    int lit() const {
        int n = 0;
        for (size_t i = 0; i < 16; i++) n += !isBlack(draw::get(cv, i));
        return n;
    }
};

/// A picture drawn once on a whole 8x8x2 grid and once on its two halves along x, each half a device of the wall.
struct SplitPicture {
    static constexpr lengthType kW = 8, kH = 8, kD = 2;
    Buffer wholeBuf, leftBuf, rightBuf;
    draw::Canvas whole, left, right;
    SplitPicture() {
        wholeBuf.allocate(kW * kH * kD, 3);
        leftBuf.allocate(kW / 2 * kH * kD, 3);
        rightBuf.allocate(kW / 2 * kH * kD, 3);
        wholeBuf.clear(); leftBuf.clear(); rightBuf.clear();
        whole = draw::Canvas::of(wholeBuf, kW, kH, kD);
        left = draw::Canvas::of(leftBuf, kW / 2, kH, kD);
        right = draw::Canvas::of(rightBuf, kW / 2, kH, kD);
        left.whole = right.whole = {kW, kH, kD};
        right.origin = {kW / 2, 0, 0};
    }
    /// Run one drawing on all three canvases.
    template <typename Fn> void draw(Fn fn) { fn(whole); fn(left); fn(right); }
    /// How many lights of the two halves differ from the whole picture's.
    int differing() const {
        int n = 0;
        for (lengthType z = 0; z < kD; z++)
            for (lengthType y = 0; y < kH; y++)
                for (lengthType x = 0; x < kW; x++) {
                    const draw::Canvas& half = x < kW / 2 ? left : right;
                    const RGB a = draw::get(whole, {x, y, z}), b = draw::get(half, {x, y, z});
                    n += a.r != b.r || a.g != b.g || a.b != b.b;
                }
        return n;
    }
    /// How many lights of the whole picture are lit, so an empty drawing cannot pass as equal.
    int lit() const {
        int n = 0;
        for (size_t i = 0; i < static_cast<size_t>(kW) * kH * kD; i++) n += !isBlack(draw::get(whole, i));
        return n;
    }
};
}  // namespace

TEST_CASE("a position in the whole picture lands on the device holding it, and one elsewhere clips") {
    PlacedCanvas pc;
    draw::pixel(pc.cv, {17, 33, 0}, RGB{9, 8, 7});   // the wall's (17, 33) is this device's (1, 1)
    CHECK(pc.at(1, 1).r == 9);
    CHECK(draw::get(pc.cv, {17, 33, 0}).g == 8);     // a read takes the same position
    draw::pixel(pc.cv, {1, 1, 0}, RGB{9, 8, 7});     // the wall's corner, on another device
    draw::pixel(pc.cv, {20, 33, 0}, RGB{9, 8, 7});   // one past this device's right edge
    CHECK(pc.lit() == 1);
    CHECK(isBlack(draw::get(pc.cv, {1, 1, 0})));     // no light of this device there
}

TEST_CASE("a line across the wall draws only the part crossing this device") {
    PlacedCanvas pc;
    draw::line(pc.cv, {0, 34, 0}, {47, 34, 0}, RGB{5, 5, 5});
    CHECK(pc.lit() == 4);
    for (lengthType x = 0; x < 4; x++) CHECK(pc.at(x, 2).r == 5);
}

TEST_CASE("a filled circle straddling a device's edge lights only its own part") {
    PlacedCanvas pc;
    draw::fillCircle(pc.cv, 15, 33, 2, RGB{3, 3, 3});   // centered one light left of this device
    CHECK_FALSE(isBlack(pc.at(0, 1)));
    CHECK(isBlack(pc.at(3, 1)));
}

TEST_CASE("a device's part of the picture runs from its place in the wall to one past its last light") {
    PlacedCanvas pc;
    CHECK(pc.cv.from() == Coord3D{16, 32, 0});
    CHECK(pc.cv.to() == Coord3D{20, 36, 1});
    Buffer buf;
    buf.allocate(4, 3);
    const draw::Canvas alone = draw::Canvas::of(buf, 2, 2, 1);   // a device alone is the whole picture
    CHECK(alone.from() == Coord3D{0, 0, 0});
    CHECK(alone.to() == Coord3D{2, 2, 1});
}

TEST_CASE("a call by index counts this device's own lights, wherever the device sits in the wall") {
    PlacedCanvas pc;
    draw::pixel(pc.cv, static_cast<size_t>(5), RGB{4, 4, 4});   // the sixth light of the buffer: (1, 1) of the device
    CHECK(pc.at(1, 1).r == 4);
    CHECK(pc.lit() == 1);
}

TEST_CASE("fillBox fills a box between two corners in either order, and clips it to this device's part") {
    PlacedCanvas pc;
    draw::fillBox(pc.cv, {47, 33, 0}, {0, 33, 0}, RGB{6, 6, 6});   // a row across the whole wall, its corners swapped
    CHECK(pc.lit() == 4);
    for (lengthType x = 0; x < 4; x++) CHECK(pc.at(x, 1).r == 6);
    draw::fillBox(pc.cv, {0, 0, 0}, {15, 47, 0}, RGB{6, 6, 6});    // a slab ending one light left of this device
    draw::fillBox(pc.cv, {18, 40, 0}, {19, 47, 0}, RGB{6, 6, 6});  // a box below it
    CHECK(pc.lit() == 4);
    draw::fillBox(pc.cv, {18, 34, 0}, {30, 47, 0}, RGB{7, 7, 7});  // a box over its lower right corner
    CHECK(pc.at(2, 2).r == 7);
    CHECK(pc.at(3, 3).r == 7);
    CHECK(isBlack(pc.at(1, 2)));
    CHECK(pc.lit() == 8);
}

TEST_CASE("fillBox on an empty canvas writes nothing") {
    Buffer buf;
    const draw::Canvas cv = draw::Canvas::of(buf, 0, 0, 0);
    draw::fillBox(cv, {0, 0, 0}, {5, 5, 5}, RGB{1, 1, 1});   // must return, with no buffer to write
    CHECK(cv.bytes == 0);
}

// Each primitive drawn once on a whole grid and once on its two halves, the halves holding their place in the wall: the same lights, light for light.
TEST_CASE("a shape drawn across two devices of a wall is the shape drawn on the whole picture") {
    const RGB c{200, 100, 50};
    const auto same = [](auto fn) {
        SplitPicture sp;
        sp.draw(fn);
        CHECK(sp.lit() > 0);
        return sp.differing();
    };
    using draw::Canvas;
    CHECK(same([&](const Canvas& cv) { draw::line(cv, {1, 1, 0}, {6, 5, 1}, c); }) == 0);
    CHECK(same([&](const Canvas& cv) { draw::lineAA(cv, {0, 6, 0}, {7, 2, 0}, c); }) == 0);
    CHECK(same([&](const Canvas& cv) { draw::bar(cv, 2, 3, 5, draw::Grow::Right, c); }) == 0);
    CHECK(same([&](const Canvas& cv) { draw::fillRect(cv, 2, 1, 5, 4, c); }) == 0);
    CHECK(same([&](const Canvas& cv) { draw::rect(cv, 1, 1, 6, 6, c); }) == 0);
    CHECK(same([&](const Canvas& cv) { draw::circle(cv, 4, 4, 3, c); }) == 0);
    CHECK(same([&](const Canvas& cv) { draw::fillCircle(cv, 3, 4, 3, c); }) == 0);
    CHECK(same([&](const Canvas& cv) { draw::fillBox(cv, {3, 0, 0}, {4, 7, 1}, c); }) == 0);
    CHECK(same([&](const Canvas& cv) { draw::glyph(cv, fonts::kFont4x6, 'M', 2, 1, c); }) == 0);
    CHECK(same([&](const Canvas& cv) { draw::splat(cv, draw::toSub(3) + 200, draw::toSub(4) + 90, draw::toSub(0) + 128, c); }) == 0);
    CHECK(same([&](const Canvas& cv) { draw::disc(cv, draw::toSub(4), draw::toSub(4), draw::toSub(3), c); }) == 0);
    CHECK(same([&](const Canvas& cv) { draw::ring(cv, draw::toSub(4), draw::toSub(4), draw::toSub(3), draw::toSub(1), c); }) == 0);
    CHECK(same([&](const Canvas& cv) { draw::strokeLine(cv, draw::toSub(1), draw::toSub(1), draw::toSub(6), draw::toSub(6), draw::toSub(2), c); }) == 0);
    CHECK(same([&](const Canvas& cv) { draw::sphere(cv, draw::toSub(4), draw::toSub(4), draw::toSub(1), draw::toSub(3), c); }) == 0);
}

// A point between two lights along x, on a device one light wide in a wider wall: its share for the neighbor belongs to the next device, so it is clipped here.
TEST_CASE("a splat between two devices of a wall lights each with its own share") {
    Buffer buf;
    buf.allocate(1, 3);
    buf.clear();
    draw::Canvas cv = draw::Canvas::of(buf, 1, 1, 1);
    cv.origin = {3, 0, 0};
    cv.whole = {8, 1, 1};
    draw::splat(cv, draw::toSub(3) + 128, 0, RGB{200, 200, 200});   // halfway to the wall's fourth light
    CHECK(draw::get(cv, static_cast<size_t>(0)).r == 100);          // this light's half, the other half on the next device
}

// The samplers read the device's own lights: a wall position maps to its light, and the edge they wrap or hold at is the device's.
TEST_CASE("a sample at a wall position reads this device's light there, wrapping and holding at the device's own edge") {
    PlacedCanvas pc;
    draw::pixel(pc.cv, {16, 32, 0}, RGB{100, 0, 0});   // the device's first light
    draw::pixel(pc.cv, {19, 32, 0}, RGB{0, 100, 0});   // the last of its first row
    CHECK(draw::sampleClamp(pc.cv, draw::toSub(16), draw::toSub(32)).r == 100);
    CHECK(draw::sampleClamp(pc.cv, draw::toSub(10), draw::toSub(32)).r == 100);   // left of the device: its edge held
    CHECK(draw::sampleWrap(pc.cv, draw::toSub(20), draw::toSub(32)).r == 100);    // one past its right edge: back at its first
    CHECK(draw::sampleWrap(pc.cv, draw::toSub(15), draw::toSub(32)).g == 100);    // one before its left edge: its last
}

TEST_CASE("advect hands the rule each light's place in the wall, and moves this device's own lights") {
    PlacedCanvas src, dst;
    draw::pixel(src.cv, {17, 33, 0}, RGB{90, 0, 0});
    lengthType firstX = -1, firstY = -1;
    draw::advect(dst.cv, src.cv, [&](lengthType x, lengthType y, lengthType, draw::pos_t& vx, draw::pos_t& vy) {
        if (firstX < 0) { firstX = x; firstY = y; }
        vx = draw::toSub(1);   // one light a step along x
        vy = 0;
    }, draw::Edge::Clamp);
    CHECK(firstX == 16);
    CHECK(firstY == 32);
    CHECK(dst.at(2, 1).r == 90);   // the light moved one to the right, within the device
    CHECK(isBlack(dst.at(1, 1)));
}
