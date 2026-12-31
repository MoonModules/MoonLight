/// @module MoonLive
/// @also MoonLiveEffect

/// A script aims moving heads: setPan and setTilt.
///
/// Motion is not a color byte at a fixed offset: WHERE pan lives inside a light's bytes comes from the layer's fixture channel map, so these builtins are host calls routed through the binding rather than the inline stores setRGB compiles to.
///
/// That routing is what these pin: a script reaches the same channels a compiled effect writes, and does nothing on a light with no motion channels, so one script runs on a moving head and on a plain strip.

#include "doctest.h"
#include "scoped_output.h"   // the Drivers card's record, for a test with no Drivers container
#include "unit/source_tree.h"
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <vector>
#include "MoonLiveScriptFixture.h"
#include "../core/moonlive_script_wrap.h"
#include "light/moonlive/MoonLiveEffect.h"
#include "core/moonlive/moonlive_emit.h"   // MM_MOONLIVE_HAS_HOST_JIT
#include "light/layouts/GridLayout.h"
#include "light/layouts/Layouts.h"
#include "light/layers/Layer.h"
#include "platform/platform_clock.h"   // setTestNowMs
#include "platform/platform_fs.h"   // fsMkdir, fsWriteAtomic

using namespace mm;

#if MM_MOONLIVE_HAS_HOST_JIT

namespace {
/// Put a SHIPPED script on the test filesystem under its own name and return that name, read from `moonlive/` rather than pasted, since a pasted copy stops being what ships once the real one is edited.
const char* shipScript(const char* name) {
    // Found by name in any subfolder, since a script's name is unique and its folder only groups it.
    const std::filesystem::path effects =
        mm::sourceRoot()
        / "moonlive" / "effects";
    std::filesystem::path src = effects / name;
    for (const auto& e : std::filesystem::recursive_directory_iterator(effects))
        if (e.path().filename() == name) src = e.path();
    std::ifstream f(src);
    REQUIRE_MESSAGE(f.good(), "missing shipped script: ", src.string());
    std::ostringstream ss; ss << f.rdbuf();
    const std::string text = ss.str();

    platform::fsMkdir(mm::moonlive::kScriptDir);
    char path[128];
    std::snprintf(path, sizeof(path), "%s/%s", mm::moonlive::kScriptDir, name);
    REQUIRE(platform::fsWriteAtomic(path, text.c_str(), text.size()));
    return name;
}

/// Every byte of the layer is still the black a fill wrote.
void checkAllBlack(const Layer& layer) {
    const auto& b = layer.buffer();
    for (size_t i = 0; i < static_cast<size_t>(b.count()) * b.channelsPerLight(); i++)
        CHECK(b.data()[i] == 0);
}

/// A rig of moving heads: a 1xN chain with pan and tilt channels, the shape a real head chain has. A 1D layout is width 1 by height N, because extrude duplicates the x=0 column.
struct HeadRig {
    Layouts layouts;
    GridLayout grid;
    Layer layer;
    MoonLiveEffect effect;
    FixtureChannels fc;
    ScopedOutput output;   ///< the Drivers card's record, where the layer reads its fixture slots

    explicit HeadRig(bool withMotion = true, int heads = 4) {
        grid.width = 1; grid.height = heads; grid.depth = 1;
        layouts.addChild(&grid);
        layer.setLayouts(&layouts);
        if (withMotion) {
            layer.setChannelsPerLight(6);                  // RGBW + pan + tilt
            fc.pan  = FixtureChannels::kMotionBase;
            fc.tilt = FixtureChannels::kMotionBase + 1;
            output.values.fixture = fc;
        } else {
            layer.setChannelsPerLight(3);                  // a plain RGB strip: no motion at all
        }
        layer.addChild(&effect);
        effect.defineControls();
    }

    void run(const char* script) {
        effect.setScript(mmWriteScript(script));
        layouts.applyState();
        layer.applyState();
        platform::setTestNowMs(1);
        layer.tick();
    }

    uint8_t channel(nrOfLightsType light, uint8_t offset) const {
        const auto& b = layer.buffer();
        return b.data()[static_cast<size_t>(light) * b.channelsPerLight() + offset];
    }
};
}  // namespace

// The point of the feature. A script can aim each head independently, and the value lands in the channel the fixture map names rather than at some offset the engine guessed.
TEST_CASE("a script aims each head with setPan and setTilt") {
    HeadRig rig;
    rig.run("class Aim {"
            "  void tick() {"
            "    for (int i = 0; i < height; i = i + 1) {"
            "      setPan(i, 10 + i * 20);"
            "      setTilt(i, 200 - i * 20);"
            "    }"
            "  }"
            "}");

    for (nrOfLightsType i = 0; i < 4; i++) {
        CHECK(rig.channel(i, rig.fc.pan)  == static_cast<uint8_t>(10 + i * 20));
        CHECK(rig.channel(i, rig.fc.tilt) == static_cast<uint8_t>(200 - i * 20));
    }
}

// A strip has no pan channel, so the same script must run and write nothing rather than corrupting a color byte. This is what lets one script be used on both kinds of rig.
TEST_CASE("setPan on a light with no motion channel writes nothing") {
    HeadRig strip(/*withMotion=*/false);
    strip.run("class Aim {"
              "  void tick() {"
              "    fill(0, 0, 0);"
              "    for (int i = 0; i < height; i = i + 1) { setPan(i, 255); setTilt(i, 255); }"
              "  }"
              "}");

    // Every byte is still the black the fill wrote: nothing leaked into the color channels.
    checkAllBlack(strip.layer);
}

// Motion is not color: dimming a rig must not swing its heads toward 0/0, so the brightness scaling that applies to color must not touch these channels.
TEST_CASE("a head's aim is not scaled by brightness") {
    HeadRig rig;
    rig.run("class Aim { void tick() { fill(255, 255, 255); setPan(0, 200); setTilt(0, 100); } }");

    const uint8_t pan = rig.channel(0, rig.fc.pan);
    const uint8_t tilt = rig.channel(0, rig.fc.tilt);
    CHECK(pan == 200);
    CHECK(tilt == 100);
}

// An index past the end is a script bug, not a crash: the same bounds guard setRGB has. Writing through it would corrupt whatever follows the buffer.
TEST_CASE("setPan past the last light is ignored") {
    HeadRig rig;
    rig.run("class Aim { void tick() { setPan(0, 42); setPan(9999, 200); setTilt(9999, 200); } }");

    CHECK(rig.channel(0, rig.fc.pan) == 42);   // the in-range write still happened
}

// The two SHIPPED motion scripts, run on a real head rig: the reference a user reads to learn setPan/setTilt, so "it compiles" is not enough. Mh-aim.mle puts every head where its sliders say; mh-sweep.mle moves them and differs between formations.
TEST_CASE("mh-aim.mle points every head where its sliders say" * doctest::skip(!mm::sourceTreePresent())) {
    HeadRig rig;
    rig.effect.setScript(shipScript("mh-aim.mle"));
    rig.layouts.applyState();
    rig.layer.applyState();
    platform::setTestNowMs(1);
    rig.layer.tick();

    // Defaults: pan and tilt centered, spread 0, so every head lands on the same aim and stays.
    for (nrOfLightsType i = 0; i < 4; i++) {
        CHECK(rig.channel(i, rig.fc.pan) == 128);
        CHECK(rig.channel(i, rig.fc.tilt) == 128);
    }
    // And it HOLDS: nothing in this script moves on its own, which is what makes it the one to focus a rig with.
    platform::setTestNowMs(5000);
    rig.layer.tick();
    CHECK(rig.channel(0, rig.fc.pan) == 128);
}

TEST_CASE("mh-sweep.mle moves the rig and its formations differ" * doctest::skip(!mm::sourceTreePresent())) {
    auto aimsFor = [](uint8_t formation) {
        HeadRig rig;
        rig.effect.setScript(shipScript("mh-sweep.mle"));
        rig.layouts.applyState();
        rig.layer.applyState();
        // A scripted control is set by name, the same path the UI takes.
        for (uint8_t k = 0; k < rig.effect.controls().count(); k++)
            if (std::strcmp(rig.effect.controls()[k].name, "formation") == 0)
                *static_cast<uint8_t*>(rig.effect.controls()[k].ptr) = formation;
        std::vector<uint8_t> pans;
        // The clock has to MOVE. A beat phase reads its first advance as the time base, so a single tick leaves every head at the same point of the sweep whatever the formation.
        for (int f = 1; f <= 12; f++) { platform::setTestNowMs(f * 400u); rig.layer.tick(); }
        for (nrOfLightsType i = 0; i < 4; i++) pans.push_back(rig.channel(i, rig.fc.pan));
        return pans;
    };

    const auto unison = aimsFor(4);
    const auto chase  = aimsFor(2);
    const auto cross  = aimsFor(3);

    // Unison is the reference: one aim for the whole rig.
    for (size_t i = 1; i < unison.size(); i++) CHECK(unison[i] == unison[0]);
    // Chase delays each head along the sweep, so neighbors differ.
    CHECK(chase != unison);
    // Cross opposes alternate heads, so it differs from both.
    CHECK(cross != unison);
    CHECK(cross != chase);
}

// The audio vocabulary: a script written for a rig with a microphone runs on one without, rendering nothing rather than failing. AudioService::latestFrame returns a silent frame, not null, and this pins it, as a crash would only show on hardware.
TEST_CASE("an audio script runs on a device with no audio, and paints nothing") {
    HeadRig rig(/*withMotion=*/false);
    rig.run("class A {"
            "  void tick() {"
            "    fill(0, 0, 0);"
            "    for (int i = 0; i < height; i = i + 1) {"
            "      setRGB(i, audioLevel(), audioBand(i), audioBeat() * 255);"
            "    }"
            "  }"
            "}");

    // Every audio reading is 0 in silence, so every pixel is black: the script ran and decided to paint nothing, which is different from the script failing to run.
    checkAllBlack(rig.layer);
}

// A band index outside the 16 the spectrum has reads 0 rather than wrapping. A script asking for band 20 has a bug, and wrapping would answer it with a plausible number from the wrong end.
TEST_CASE("an out-of-range audio band reads zero") {
    HeadRig rig(/*withMotion=*/false);
    rig.run("class A { void tick() { fill(0,0,0); setRGB(0, audioBand(99), 0, 0); } }");
    CHECK(rig.channel(0, 0) == 0);
}

// Step 5 of the audio plan: a script reads one band's hit and one key's start, as the drum-kit and the per-key flash do; a key's start is a note the core keeps, not every attack.
TEST_CASE("a script reads a third-octave band's hit and a piano key's start, out of range reading zero") {
    static AudioService audio;   // the frame the builtins read
    audio.defineControls();
    audio.setup();
    audio.tick();   // claims the seat latestFrame reads; the frame below is written straight into it
    AudioFrame& f = audio.frameForTest();
    f.thirdsHits[7 >> 3] = static_cast<uint8_t>(1u << (7 & 7));    // band 7, 100 Hz: a floor tom
    f.notesKeptHits[43 >> 3] = static_cast<uint8_t>(1u << (43 & 7));  // key 43, E4, a note the core keeps
    f.notesHits[42 >> 3] = static_cast<uint8_t>(1u << (42 & 7));      // key 42 an attack the core does not keep: no note
    HeadRig rig(/*withMotion=*/false);
    rig.run("class A { void tick() { fill(0,0,0);"
            "  setRGB(0, audioBandOnset(7) * 255, audioBandOnset(8) * 255, audioBandOnset(99) * 255);"
            "  setRGB(1, audioNoteOnset(43) * 255, audioNoteOnset(42) * 255, audioNoteOnset(200) * 255); } }");
    CHECK(rig.channel(0, 0) == 255);
    CHECK(rig.channel(0, 1) == 0);
    CHECK(rig.channel(0, 2) == 0);
    CHECK(rig.channel(1, 0) == 255);
    CHECK(rig.channel(1, 1) == 0);
    CHECK(rig.channel(1, 2) == 0);
    f = AudioFrame{};
    audio.release();
}

// The names are `audio*` on purpose: a builtin RESERVES its name, so a bare `level` would stop every script that declares one from compiling. This is the regression test for that.
TEST_CASE("a script may still declare a member called level") {
    HeadRig rig(/*withMotion=*/false);
    rig.run("class A {"
            "  byte level = 200;"
            "  void defineControls() { addControl(\"level\", level, 0, 255); }"
            "  void tick() { fill(level, 0, 0); }"
            "}");
    CHECK(rig.channel(0, 0) == 200);   // it compiled, and the member is what painted
}


// A script says WHAT IT IS and the module answers with it, by running `Dim dimensions()` and `const char* tags()`: a scripted effect is indistinguishable from a compiled one in the picker, read once per compile, never per frame.
TEST_CASE("a script declares its dimensions and its tags") {
    HeadRig rig(/*withMotion=*/false);
    rig.run("class S {"
            "  int dimensions() { return 1; }"
            "  string tags() { return \"AB\"; }"
            "  void tick() { fill(1, 2, 3); }"
            "}");
    CHECK(rig.effect.dimensions() == Dim::D1);
    REQUIRE(rig.effect.tags() != nullptr);
    CHECK(std::strncmp(rig.effect.tags(), "AB", 2) == 0);
}

// A disabled effect on the StadBeest showed garbage tags: released twice, its engine freed the pool its tags pointed into.
TEST_CASE("a script's tags outlive the release of its engine") {
    HeadRig rig(/*withMotion=*/false);
    rig.run("class S {"
            "  string tags() { return \"🔥🎵\"; }"
            "  void tick() { fill(1, 2, 3); }"
            "}");
    rig.effect.release();
    rig.effect.release();
    CHECK(std::strcmp(rig.effect.tags(), "🔥🎵") == 0);
}

// The buffer held 24 bytes, one short of the six four-byte emoji the declaration promises, so the sixth was cut.
TEST_CASE("a script keeps six emoji tags whole, and leaves out a seventh") {
    HeadRig rig(/*withMotion=*/false);
    rig.run("class S {"
            "  string tags() { return \"🔥🎵🗼🎶🎯💡🌈\"; }"
            "  void tick() { fill(1, 2, 3); }"
            "}");
    CHECK(std::strcmp(rig.effect.tags(), "🔥🎵🗼🎶🎯💡") == 0);
}

// A lead byte promising four bytes and followed by plain ASCII was copied whole as one character, and a lead at the string's end read past its terminator.
TEST_CASE("a tag cut short or malformed ends the tags before it") {
    HeadRig rig(/*withMotion=*/false);
    rig.run("class S {"
            "  string tags() { return \"🔥\xF0" "ABC\"; }"
            "  void tick() { fill(1, 2, 3); }"
            "}");
    CHECK(std::strcmp(rig.effect.tags(), "🔥") == 0);
}

// A script that says nothing keeps the defaults, so every script written before scripts could declare anything behaves exactly as it did. D2, and the notepad that marks it as scripted.
TEST_CASE("a script that declares neither keeps the scripted defaults") {
    HeadRig rig(/*withMotion=*/false);
    rig.run("class S { void tick() { fill(1, 2, 3); } }");
    CHECK(rig.effect.dimensions() == Dim::D2);
    CHECK(std::strcmp(rig.effect.tags(), "📝") == 0);
}

// A `void dimensions()` is not an answer: reading a value from it would hand back whatever sat in the return register. The declared type is what makes that checkable rather than conventional.
TEST_CASE("a dimensions() declared void is ignored rather than read") {
    HeadRig rig(/*withMotion=*/false);
    rig.run("class S {"
            "  void dimensions() { fill(0, 0, 0); }"
            "  void tick() { fill(1, 2, 3); }"
            "}");
    CHECK(rig.effect.dimensions() == Dim::D2);   // the fallback, not the register's contents
}

// An out-of-range dimension cannot make the layer extrude along an axis that does not exist.
TEST_CASE("a dimensions() outside 1..3 falls back") {
    HeadRig rig(/*withMotion=*/false);
    rig.run("class S {"
            "  int dimensions() { return 9; }"
            "  void tick() { fill(1, 2, 3); }"
            "}");
    CHECK(rig.effect.dimensions() == Dim::D2);
}

// A script declaring D1 is extruded by the LAYER: it paints the x=0 column down y and the framework fans it across the width, so one script fills a wall it never indexed; without that it paints one column and leaves the rest dark.
TEST_CASE("a script that declares D1 is extruded across the width") {
    Layouts layouts;
    GridLayout grid;
    Layer layer;
    MoonLiveEffect effect;
    grid.width = 4; grid.height = 3; grid.depth = 1;
    layouts.addChild(&grid);
    layer.setLayouts(&layouts);
    layer.setChannelsPerLight(3);
    layer.addChild(&effect);
    effect.defineControls();

    // Paints ONLY the x=0 column, by indexing y alone: the shape a D1 script has.
    effect.setScript(mmWriteScript(
        "class S {"
        "  int dimensions() { return 1; }"
        "  void tick() {"
        "    fill(0, 0, 0);"
        "    for (int y = 0; y < height; y = y + 1) { setRGB(y * width, 200, 0, 0); }"
        "  }"
        "}"));
    layouts.applyState();
    layer.applyState();
    platform::setTestNowMs(1);
    layer.tick();

    // Every column carries the copy, not only the one the script wrote.
    const auto& b = layer.buffer();
    for (nrOfLightsType y = 0; y < 3; y++)
        for (nrOfLightsType x = 0; x < 4; x++) {
            const size_t i = (static_cast<size_t>(y) * 4 + x) * 3;
            INFO("x=", x, " y=", y);
            CHECK(b.data()[i] == 200);
        }
}

// The type REGISTRY stores the pointer tags() returns, once, from a probe instance with no script loaded, so it answers with the static "📝"; a scripted tags() points into the string pool freed on the next compile and would dangle for the device's life.
TEST_CASE("a freshly constructed MoonLive effect reports static tags") {
    MoonLiveEffect probe;
    REQUIRE(probe.tags() != nullptr);
    CHECK(std::strcmp(probe.tags(), "📝") == 0);
    // Twice, from two instances: the registry keeps ONE pointer for the type, so every instance must agree on it before any script is loaded.
    MoonLiveEffect other;
    CHECK(probe.tags() == other.tags());   // the same static storage, not two buffers
}

#endif  // MM_MOONLIVE_HAS_HOST_JIT
