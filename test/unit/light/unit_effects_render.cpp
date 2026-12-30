/// @module SpiralEffect
/// @also RingsEffect, RipplesEffect

#include "doctest.h"
#include "light/layouts/Layouts.h"
#include "light/effects/SpiralEffect.h"
#include "light/effects/MetaballsEffect.h"
#include "light/effects/RingsEffect.h"
#include "light/effects/RipplesEffect.h"
#include "light/layouts/GridLayout.h"
#include "platform/platform_clock.h"   // setTestNowMs
#include "golden_frame.h"   // cornersDiffer, the suite's one corner check

namespace {

struct Ctx {
    mm::Layouts layouts;
    mm::GridLayout grid;
    mm::Layer layer;

    Ctx(int w, int h) {
        grid.width = static_cast<mm::lengthType>(w);
        grid.height = static_cast<mm::lengthType>(h);
        grid.depth = 1;
        layouts.addChild(&grid);
        layer.setLayouts(&layouts);
        layer.setChannelsPerLight(3);
    }

    bool hasNonZero() {
        auto& buf = layer.buffer();
        for (size_t i = 0; i < buf.bytes(); i++) {
            if (buf.data()[i] != 0) return true;
        }
        return false;
    }

    bool cornersDiffer() {
        auto& buf = layer.buffer();
        return mm::golden::cornersDiffer(std::vector<uint8_t>(buf.data(), buf.data() + buf.bytes()));
    }

    // For effects with localized features (e.g. ripples): scan all pixels for at least two distinct RGB triplets.
    bool hasTwoDistinctColors() {
        auto* data = layer.buffer().data();
        size_t pixels = static_cast<size_t>(grid.width) * grid.height;
        for (size_t i = 1; i < pixels; i++) {
            size_t a = (i - 1) * 3;
            size_t b = i * 3;
            if (data[a] != data[b] || data[a + 1] != data[b + 1] || data[a + 2] != data[b + 2]) {
                return true;
            }
        }
        return false;
    }
};

} // namespace

#define STATELESS_EFFECT_TEST(EFFECT) \
    TEST_CASE(#EFFECT " writes non-zero RGB") { \
        Ctx ctx(16, 16); \
        mm::EFFECT effect; \
        ctx.layer.addChild(&effect); \
        ctx.layer.applyState(); \
        ctx.layer.tick(); \
        CHECK(ctx.hasNonZero()); \
    } \
    TEST_CASE(#EFFECT " spatial variation") { \
        Ctx ctx(32, 32); \
        mm::EFFECT effect; \
        ctx.layer.addChild(&effect); \
        ctx.layer.applyState(); \
        ctx.layer.tick(); \
        CHECK(ctx.cornersDiffer()); \
    }

// SpiralEffect renders non-zero pixels and shows spatial variation (corners differ).
STATELESS_EFFECT_TEST(SpiralEffect)

// Metaballs' `intensity` is the field's gain: at its lowest the same frame of balls holds a fraction of the light.
TEST_CASE("MetaballsEffect at its lowest intensity lights the same frame far less") {
    auto light = [](uint8_t intensity) {
        Ctx ctx(16, 16);
        mm::MetaballsEffect effect;
        effect.intensity = intensity;
        ctx.layer.addChild(&effect);
        ctx.layer.applyState();
        mm::platform::setTestNowMs(1000);
        ctx.layer.tick();
        uint32_t sum = 0;
        auto& buf = ctx.layer.buffer();
        for (size_t i = 0; i < buf.bytes(); i++) sum += buf.data()[i];
        return sum;
    };
    const uint32_t full = light(255);
    const uint32_t least = light(1);
    mm::platform::setTestNowMs(0);
    CHECK(full > 0);
    CHECK(least < full / 4);   // the gain scales the field before it colors a light, so merged balls stay below full
}

// Eight balls merged on one light at the largest radius give a field whose product with the gain passes 32 bits; the light stays saturated, where the wrapped product turned it nearly dark.
TEST_CASE("MetaballsEffect keeps a light saturated when many large balls merge on it, at every gain") {
    CHECK(mm::MetaballsEffect::gained(19884114u, 216u) > 255u);   // the reported light: 8 balls, radius 247, intensity 215
    const uint32_t most = 8u * 255u * 255u * 64u;                 // every ball centered on the light at the largest radius
    for (uint32_t field : {1000u, 65536u, 0xFFFFFFu, 0x1000000u, 19884114u, most}) {
        for (uint32_t gain = 2; gain <= 256; gain++) {
            const uint64_t exact = (static_cast<uint64_t>(field) * gain) >> 8;
            const uint32_t level = mm::MetaballsEffect::gained(field, gain);
            CHECK((level > 255u ? 255u : level) == (exact > 255u ? 255u : static_cast<uint32_t>(exact)));
        }
    }
}

// The lava lamp's blobs cluster at some moments into a near-uniform saturated frame, so the corner-pair check is too strict: at bpm 60 one of 10 frames holds two distinct colors, on the test clock.
TEST_CASE("MetaballsEffect in lava mode lights the buffer and its blobs move apart") {
    Ctx ctx(32, 32);
    mm::MetaballsEffect effect;
    effect.mode = mm::MetaballsEffect::kLava;
    effect.bpm = 60;
    ctx.layer.addChild(&effect);
    ctx.layer.applyState();
    uint32_t virtualNow = 1000;
    bool varied = false;
    for (int i = 0; i < 10 && !varied; i++) {
        mm::platform::setTestNowMs(virtualNow);
        ctx.layer.tick();
        CHECK(ctx.hasNonZero());
        if (ctx.hasTwoDistinctColors()) varied = true;
        virtualNow += 50;
    }
    mm::platform::setTestNowMs(0);
    CHECK(varied);
}

// RingsEffect has localized features (thin rings); corner-pair check is too strict, so we scan for any two distinct pixels instead. Rings paints at least one non-zero byte (the effect renders).
TEST_CASE("RingsEffect writes non-zero RGB") {
    Ctx ctx(16, 16);
    mm::RingsEffect effect;
    ctx.layer.addChild(&effect);
    ctx.layer.applyState();
    ctx.layer.tick();
    CHECK(ctx.hasNonZero());
}

// At least two distinct pixels exist somewhere in the buffer (rings are localized, so corner-pair would be too strict).
TEST_CASE("RingsEffect spatial variation") {
    Ctx ctx(32, 32);
    mm::RingsEffect effect;
    ctx.layer.addChild(&effect);
    ctx.layer.applyState();
    ctx.layer.tick();
    CHECK(ctx.hasTwoDistinctColors());
}

// RipplesEffect (MoonLight sine-wave water surface) lights one pixel per column at a sine-driven height. On a flat 2D layer it still paints a visible wavefront, assert it renders something and varies across the surface.
TEST_CASE("RipplesEffect writes non-zero RGB") {
    Ctx ctx(16, 16);
    mm::RipplesEffect effect;
    ctx.layer.addChild(&effect);
    ctx.layer.applyState();
    ctx.layer.tick();
    CHECK(ctx.hasNonZero());
}

TEST_CASE("Ripples still moves from one frame to the next after 46 days of fleet time") {
    constexpr uint32_t kDays46 = 4000000000u;   // a float holds this many milliseconds to the nearest 256
    mm::golden::ScopedTestClock clock(kDays46);
    mm::RipplesEffect effect;
    mm::golden::LayerFixture fx(16, 16, 16);
    fx.add(effect);
    fx.tickAt(kDays46);
    const std::vector<uint8_t> first = fx.frame();
    fx.tickAt(kDays46 + 40);   // inside one 50 ms hue step, so only the wave moves
    const std::vector<uint8_t> next = fx.frame();
    fx.layer.removeChild(&effect);
    CHECK(mm::golden::litLights(first) > 0);
    CHECK(first != next);
}

// Ripples lights one pixel per column at a sine-driven height, so the surface holds at least two distinct colors (wavefront vs background), scan the whole buffer, corner-pair would be too strict.
TEST_CASE("RipplesEffect spatial variation") {
    Ctx ctx(32, 32);
    mm::RipplesEffect effect;
    ctx.layer.addChild(&effect);
    ctx.layer.applyState();
    ctx.layer.tick();
    CHECK(ctx.hasTwoDistinctColors());
}
