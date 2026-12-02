/// @module Hub75Canvas

#include "doctest.h"
#include "light/drivers/Hub75Canvas.h"

#include <vector>

using namespace mm;

// The expected positions come from the placement rule in Hub75Canvas.h, worked by hand; none is read back from the code under test.

namespace {

void checkPos(uint32_t i, uint16_t rows, uint16_t cols, uint16_t panelsPerLane, uint16_t x, uint16_t y) {
    const CanvasPos p = laneCanvasPos(i, rows, cols, panelsPerLane);
    INFO("light " << i << " rows " << rows << " cols " << cols << " panelsPerLane " << panelsPerLane);
    CHECK(p.x == x);
    CHECK(p.y == y);
}

} // namespace

TEST_CASE("Hub75Canvas: one panel's lights run along its rows") {
    checkPos(0, 64, 128, 1, 0, 0);
    checkPos(1, 64, 128, 1, 1, 0);
    checkPos(127, 64, 128, 1, 127, 0);
    checkPos(128, 64, 128, 1, 0, 1);
    checkPos(8191, 64, 128, 1, 127, 63);
}

TEST_CASE("Hub75Canvas: the second panel of a lane starts one panel to the right") {
    checkPos(8191, 64, 128, 2, 127, 63);
    checkPos(8192, 64, 128, 2, 128, 0);
    checkPos(8321, 64, 128, 2, 129, 1);
    checkPos(16383, 64, 128, 2, 255, 63);
}

TEST_CASE("Hub75Canvas: six panels as two to a lane, three lanes, fill a 256 by 192 canvas") {
    checkPos(0, 64, 128, 2, 0, 0);
    checkPos(8192, 64, 128, 2, 128, 0);
    checkPos(16384, 64, 128, 2, 0, 64);
    checkPos(40960, 64, 128, 2, 128, 128);
    checkPos(49151, 64, 128, 2, 255, 191);
}

TEST_CASE("Hub75Canvas: the same six panels as three to a lane, two lanes, make a 384 by 128 canvas") {
    checkPos(0, 64, 128, 3, 0, 0);
    checkPos(16384, 64, 128, 3, 256, 0);
    checkPos(24576, 64, 128, 3, 0, 64);
    checkPos(49151, 64, 128, 3, 383, 127);
}

TEST_CASE("Hub75Canvas: every light lands on its own cell and the cells fill the canvas exactly") {
    struct Config { uint16_t rows, cols; uint32_t panels; uint16_t panelsPerLane; };
    const Config configs[] = {{64, 128, 6, 2}, {64, 128, 6, 3}, {32, 64, 4, 2}, {16, 32, 3, 3}, {8, 16, 5, 1}, {64, 64, 6, 6}};
    for (const Config& c : configs) {
        const uint32_t width = static_cast<uint32_t>(c.cols) * c.panelsPerLane;
        const uint32_t height = static_cast<uint32_t>(c.rows) * (c.panels / c.panelsPerLane);
        std::vector<bool> seen(static_cast<size_t>(width) * height, false);
        bool inside = true, unique = true;
        const uint32_t lights = c.panels * c.rows * c.cols;
        for (uint32_t i = 0; i < lights; i++) {
            const CanvasPos p = laneCanvasPos(i, c.rows, c.cols, c.panelsPerLane);
            if (p.x >= width || p.y >= height) { inside = false; continue; }
            const size_t cell = static_cast<size_t>(p.y) * width + p.x;
            if (seen[cell]) unique = false;
            seen[cell] = true;
        }
        INFO("rows " << c.rows << " cols " << c.cols << " panels " << c.panels << " panelsPerLane " << c.panelsPerLane);
        CHECK(inside);
        CHECK(unique);
        CHECK(lights == width * height);   // as many lights as cells, so unique and inside mean every cell is filled
    }
}
