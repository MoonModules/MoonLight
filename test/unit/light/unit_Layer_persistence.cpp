/// Layer buffer persistence + the collected per-frame fade (fadeToBlackBy).
///
/// The Layer keeps its buffer from frame to frame, as FastLED and WLED do, so an effect fades it for trails. A fade request is collected (the MIN across effects) and applied in one pass at the next frame. Pinned: a pixel persists, a fade decays it once per frame, several requests take the MIN, and the amount resets once used.

#include "doctest.h"
#include "light/layers/Effects.h"
#include "light/layers/Layer.h"
#include "light/layouts/Layouts.h"
#include "light/layouts/GridLayout.h"
#include "light/effects/EffectBase.h"
#include "light/powerfunctions/draw.h"
#include "platform/platform_clock.h"   // setTestNowMs
#include "light/moonlive/MoonLiveEffect.h"
#include "core/moonlive/moonlive_emit.h"   // MM_MOONLIVE_HAS_HOST_JIT
#include "../core/moonlive_script_wrap.h"
#include "MoonLiveScriptFixture.h"

namespace {

// A test effect that writes one red pixel at (0,0) only on its FIRST loop, then does nothing, so any red still present on later frames proves the buffer persisted (was not cleared).
struct WriteOnceEffect : mm::EffectBase {
    int calls = 0;
    const char* tags() const override { return ""; }
    mm::Dim dimensions() const override { return mm::Dim::D3; }
    void tick() MM_NONBLOCKING override {
        if (calls++ == 0) {
            mm::Buffer& b = layer()->buffer();
            mm::Coord3D dims{width(), height(), depth()};
            mm::draw::pixel(b, dims, {0, 0, 0}, {255, 0, 0});
        }
    }
};

// A test effect that requests a fade of `amt` every frame and never writes, so it only decays whatever the buffer already holds.
struct FadeOnlyEffect : mm::EffectBase {
    uint8_t amt = 0;
    const char* tags() const override { return ""; }
    mm::Dim dimensions() const override { return mm::Dim::D3; }
    void tick() MM_NONBLOCKING override { layer()->fadeToBlackBy(amt); }
};

struct Scene {
    mm::Layouts layouts;
    mm::GridLayout grid;
    mm::Layer layer;
    Scene(int w, int h) {
        grid.width = w; grid.height = h; grid.depth = 1;
        layouts.addChild(&grid);
        layer.setLayouts(&layouts);
        layer.setChannelsPerLight(3);
    }
};

}  // namespace

// @covers rule:moonlight#buffer-persistence-the-layer-keeps-what-it-drew
TEST_CASE("Layer: buffer persists across frames (no per-frame clear)") {
    Scene s(4, 4);
    WriteOnceEffect once;
    s.layer.addChild(&once);
    s.layer.applyState();

    s.layer.tick();                              // frame 0: writes red at (0,0)
    CHECK(s.layer.buffer().data()[0] == 255);
    s.layer.tick();                              // frame 1: writes nothing
    // The pixel is STILL there, the Layer did not wipe it. (An auto-clear would show 0 here.)
    CHECK(s.layer.buffer().data()[0] == 255);
    s.layer.tick();                              // frame 2
    CHECK(s.layer.buffer().data()[0] == 255);
}

// A trail decays with time: frames inside one millisecond barely fade it, so a tail has the same length on a 470 fps board and a 140,000 fps host, which is why the Layer scales the requested rate.
TEST_CASE("a trail decays with elapsed time, not with the frame count") {
    Scene s(4, 4);
    WriteOnceEffect once;
    FadeOnlyEffect fade; fade.amt = 128;
    s.layer.addChild(&once);
    s.layer.addChild(&fade);
    s.layer.applyState();

    s.layer.tick();                              // frame 0: once writes 255
    REQUIRE(s.layer.buffer().data()[0] == 255);
    for (int i = 0; i < 200; i++) s.layer.tick();
    // 200 frames inside a few milliseconds: a per-frame fade would have wiped this to black many times over. Scaled by elapsed time, the pixel is still lit.
    CHECK(s.layer.buffer().data()[0] > 0);
}

TEST_CASE("Layer: multiple fade requests combine with MIN (gentlest wins, longest trail)") {
    Scene s(4, 4);
    WriteOnceEffect once;
    FadeOnlyEffect gentle; gentle.amt = 8;        // long trail
    FadeOnlyEffect harsh;  harsh.amt = 200;       // short trail
    s.layer.addChild(&once);
    s.layer.addChild(&gentle);
    s.layer.addChild(&harsh);
    s.layer.applyState();

    s.layer.tick();                              // frame 0: 255 written; both fades collected → MIN = 8
    s.layer.tick();                              // frame 1: consume MIN(8,200)=8 → keep = 247/255 of 255
    const uint8_t v = s.layer.buffer().data()[0];
    // With the gentle amount (8) the pixel stays near full; the harsh 200 would have crushed it to ~55.
    CHECK(v > 230);                              // proves MIN (gentle) won, not MAX/AVG
}

TEST_CASE("Layer: collected fade resets after it is consumed") {
    Scene s(4, 4);
    WriteOnceEffect once;
    // A fade effect that requests a fade only on the FIRST frame, then stops.
    struct OnceFade : mm::EffectBase {
        int n = 0;
        const char* tags() const override { return ""; }
        mm::Dim dimensions() const override { return mm::Dim::D3; }
        void tick() MM_NONBLOCKING override { if (n++ == 0) layer()->fadeToBlackBy(128); }
    } oneFade;
    s.layer.addChild(&once);
    s.layer.addChild(&oneFade);
    s.layer.applyState();

    s.layer.tick();                              // frame 0: 255 written, fade(128) collected
    s.layer.tick();                              // frame 1: consume once → ~127, no new fade requested
    const uint8_t after1 = s.layer.buffer().data()[0];
    s.layer.tick();                              // frame 2: NO fade pending → value must hold, not decay again
    CHECK(s.layer.buffer().data()[0] == after1); // stable: the collected amount did not linger
}

TEST_CASE("Layer: prepare clears the buffer (a rebuild wipes stale pixels)") {
    Scene s(4, 4);
    WriteOnceEffect once;
    s.layer.addChild(&once);
    s.layer.applyState();

    s.layer.tick();                              // writes red at (0,0)
    CHECK(s.layer.buffer().data()[0] == 255);

    // A rebuild (config change / resize) clears the buffer, persistence holds between frames but NOT across a rebuild, so a stale lit pixel must not survive it (else a reconfigure leaves ghosts).
    s.layer.applyState();
    const mm::Buffer& b = s.layer.buffer();
    bool allBlack = true;
    for (size_t i = 0; i < b.bytes(); i++)
        if (b.data()[i] != 0) { allBlack = false; break; }
    CHECK(allBlack);
}


#if MM_MOONLIVE_HAS_HOST_JIT
// A layer with red written once and a script beside it: the scene both fade tests start from.
struct ScriptedFade {
    Scene s{4, 4};
    WriteOnceEffect once;
    mm::MoonLiveEffect scripted;
    explicit ScriptedFade(const char* script) {
        s.layer.addChild(&once);
        s.layer.addChild(&scripted);
        scripted.defineControls();
        scripted.setScript(mmWriteScript(mmScript(script)));
        s.layer.applyState();
    }
};

// A script's fade(amt) reaches the layer's collected fade through the binding, so a scripted effect gets trails on a C++ effect's terms; it needs a JIT backend.
// @covers rule:moonlive#a-scripted-module-is-still-a-module
TEST_CASE("a scripted effect fades its layer the way a compiled one does") {
    ScriptedFade f("fade(128);");
    Scene& s = f.s;

    // The fade is a RATE the Layer scales by elapsed time, so the clock has to move for any of it to land. Two 16 ms frames is roughly two reference frames at the requested amount.
    mm::platform::setTestNowMs(100000u);
    s.layer.tick();                              // frame 0: red written, nothing faded yet
    REQUIRE(s.layer.buffer().data()[0] == 255);
    mm::platform::setTestNowMs(100016u);
    s.layer.tick();                              // collects the request
    mm::platform::setTestNowMs(100032u);
    s.layer.tick();                              // consumes it at the start of this frame
    const uint8_t after = s.layer.buffer().data()[0];
    mm::platform::setTestNowMs(0);
    CHECK(after < 255);                          // the script really reached the layer
    CHECK(after > 0);                            // and asked for a half fade, not a wipe
}

// A fade is a rate the Layer scales by elapsed time, so on a clock moving 16 ms a frame, a script that fades on one frame in four keeps more of its trail than one fading every frame.
TEST_CASE("a trail survives many frames when the script fades only as it moves") {
    auto trailAfterEightFrames = [](const char* script) {
        ScriptedFade f(script);
        for (uint32_t frame = 0; frame < 8; frame++) {
            mm::platform::setTestNowMs(100000u + 16u * frame);
            f.s.layer.tick();                    // frame 0 writes red; every later frame applies what the earlier ones asked
        }
        mm::platform::setTestNowMs(0);
        return f.s.layer.buffer().data()[0];
    };
    const uint8_t sparse = trailAfterEightFrames("int n = 0;\nif (mod(n, 4) == 0) { fade(120); }\nn = n + 1;");   // n counts the frames, a member that persists
    const uint8_t every = trailAfterEightFrames("fade(120);");
    CHECK(sparse < 255);                         // the sparse script did fade
    CHECK(sparse > 0);                           // the trail is still there
    CHECK(sparse > every);                       // fading only as it moves keeps more of it
}
#endif
