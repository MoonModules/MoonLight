/// @module DriverBase
/// @also HdmiDriver, DsiDriver, HlsDriver, NdiDriver, RtspDriver, PanelCardDriver

/// Every output of 3-byte pixels, a screen, a video stream, a HUB75 panel or a Colorlight card, takes a light's first three channels as its profile lays them out: the profile passes through as the user set it, so picking the output's own order is the user's.

#include "doctest.h"
#include "light/drivers/DriverBase.h"
#include "correction_presets.h"

#include <array>

namespace {

// A bare driver, its correction set by the test, correcting through the helpers every pixel output calls.
class PixelDriver : public mm::DriverBase {
public:
    void setSourceBuffer(mm::Buffer*) override {}
    void tick() MM_NONBLOCKING override {}
    std::array<uint8_t, 3> pixel(uint8_t r, uint8_t g, uint8_t b) {
        const uint8_t src[3] = {r, g, b};
        std::array<uint8_t, 3> px = {9, 9, 9};   // the frame's last value, which a pixel overwrites whole
        correctToPixel(src, 3, px.data(), straightToPixel());
        return px;
    }
    using mm::DriverBase::correctFrameToPixels;
    using mm::DriverBase::straightToPixel;
};

std::array<uint8_t, 3> through(const mm::ChannelRole* roles, uint8_t n) {
    PixelDriver d;
    d.correctionForTest().curve = mm::Correction::Curve::Linear;
    d.correctionForTest().rebuild(255, roles, n);
    return d.pixel(200, 100, 50);
}

using R = mm::ChannelRole;

}  // namespace

TEST_CASE("a pixel output takes a 3-channel profile in its own order: RGB as red, green, blue, BGR as blue, green, red") {
    const R rgb[3] = {R::Red, R::Green, R::Blue};
    const R bgr[3] = {R::Blue, R::Green, R::Red};
    CHECK(through(rgb, 3) == std::array<uint8_t, 3>{200, 100, 50});
    CHECK(through(bgr, 3) == std::array<uint8_t, 3>{50, 100, 200});
}

TEST_CASE("a pixel output takes a wider profile's first three channels: a white-first one its white, red and green, a moving head whatever it puts first") {
    const R wrgb[4] = {R::White, R::Red, R::Green, R::Blue};
    mm::Correction c;
    c.curve = mm::Correction::Curve::Linear;
    c.rebuild(255, wrgb, 4);
    CHECK(through(wrgb, 4) == mm::firstThree(c, 200, 100, 50));   // its white, red and green
    R head[32] = {};   // a 32-channel head: its green third, its red and blue past the first three
    head[2] = R::Green;
    head[9] = R::Red;
    head[11] = R::Blue;
    CHECK(through(head, 32) == std::array<uint8_t, 3>{0, 0, 100});
}

TEST_CASE("a pixel output sends 0 on a channel the profile gives no role, whatever the frame held there") {
    const R redGreen[3] = {R::Red, R::Green, R::None};
    CHECK(through(redGreen, 3) == std::array<uint8_t, 3>{200, 100, 0});
    const R rgbw[4] = {R::Red, R::Green, R::Blue, R::White};
    (void)through(rgbw, 4);   // leaves a lit third channel in the stack light the next pixel reuses
    const R two[2] = {R::Green, R::Red};
    CHECK(through(two, 2) == std::array<uint8_t, 3>{100, 200, 0});   // a profile narrower than a pixel still sends 0 past its end
}

TEST_CASE("a profile of red, green and blue in any order corrects straight into the pixel, any other through a light of its own") {
    PixelDriver d;
    const R grb[3] = {R::Green, R::Red, R::Blue};
    d.correctionForTest().rebuild(255, grb, 3);
    CHECK(d.straightToPixel());
    const R rgbw[4] = {R::Red, R::Green, R::Blue, R::White};
    d.correctionForTest().rebuild(255, rgbw, 4);
    CHECK_FALSE(d.straightToPixel());
    const R redGreen[3] = {R::Red, R::Green, R::None};
    d.correctionForTest().rebuild(255, redGreen, 3);
    CHECK_FALSE(d.straightToPixel());
}

TEST_CASE("a frame of pixels takes every light the same way, three bytes apiece") {
    PixelDriver d;
    d.correctionForTest().curve = mm::Correction::Curve::Linear;
    const R bgr[3] = {R::Blue, R::Green, R::Red};
    d.correctionForTest().rebuild(255, bgr, 3);
    const uint8_t src[6] = {1, 2, 3, 4, 5, 6};
    uint8_t dst[6] = {};
    d.correctFrameToPixels(src, 3, dst, 2);
    CHECK(dst[0] == 3); CHECK(dst[1] == 2); CHECK(dst[2] == 1);
    CHECK(dst[3] == 6); CHECK(dst[4] == 5); CHECK(dst[5] == 4);
}
