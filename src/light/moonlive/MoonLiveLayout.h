#pragma once

#include "core/moonlive/MoonLive.h"
#include "core/moonlive/MoonLiveScript.h"
#include "light/layouts/LayoutBase.h"
#include "light/moonlive/MoonLiveBuiltins_light.h"
#include <cstdio>
#include <cstring>

namespace mm {

namespace moonlive {

/// What a new layout script starts out as.
inline constexpr const char* kLayoutTemplate =
    "class NewLayout {\n"
    "  byte cols = 16;\n"
    "  byte rows = 16;\n"
    "\n"
    "  void defineControls() {\n"
    "    addControl(\"cols\", cols, 1, 64);\n"
    "    addControl(\"rows\", rows, 1, 64);\n"
    "  }\n"
    "\n"
    "  void placeLights() {\n"
    "    for (y = 0; y < rows; y = y + 1) {\n"
    "      for (x = 0; x < cols; x = x + 1) {\n"
    "        addLight(x, y, 0);\n"
    "      }\n"
    "    }\n"
    "  }\n"
    "}\n";

/// What the `script` control tells the UI: the directory, the extension and the new-file template.
inline constexpr const char* kLayoutPick[3] = {kScriptDir, kLayoutExt, kLayoutTemplate};

}  // namespace moonlive

/// Where the lights physically are, written as text on the running device.
/// @card MoonLiveLayout.gif
///
/// A layout is the one part of the pipeline that differs for every build: a ring, a spiral staircase, a costume sewn last night. A script means the person who hung the lights describes where they went, and sees it at once. Everything the script declares appears as a real control. The language is [MoonLive](https://moonmodules.org/MoonLight/moonmodules/light/moonlive.html).
///
/// positionX, positionY, positionZ, rotate and mirror are reserved for placement: a script declaring one is refused.
///
/// @guide
///
/// ## How the light count is known
///
/// The Layer sizes its buffer from the light count before it asks for any position, so the script runs twice: the first pass counts `addLight` and `addGap` calls, the second emits positions. Nothing is stored between passes, which saves 48 KB at 16,384 lights. A `random16` loop bound makes the passes disagree on the count.
///
/// ## What a layout script is given
///
/// `addLight(x, y, z)` places the next light, in call order. `t` is always 0 and `width`, `height` and `depth` read 0, since a layout is upstream of the grid. Name your own size controls, such as `cols` and `rows`. [The MoonLive guide](https://moonmodules.org/MoonLight/moonmodules/light/moonlive.html#system-variables) lists the vocabulary.
///
/// @technical
///
/// A layout script places every light itself in a loop, unlike a modifier the Layer calls per light. `addLight` binds to a counter on the sizing pass and to the sink on the walk.
class MoonLiveLayout : public LayoutBase {
public:
    /// The tags the script declares, or 📝 for one declaring none, which is all a module can say about it.
    const char* tags() const override {
        const char* t = script_.tags();
        return t ? t : "📝";
    }

    /// The axes the script declares, for the card and the picker only, since extrude reads the effect's dimensions.
    Dim dimensions() const override { return script_.dimensions(); }

    /// Publish the script name, and every control the script declares.
    void defineLayoutControls() override {
        // The script's name rather than its text, so a module costs bytes instead of a kilobyte; empty on a fresh card, it places no lights until one is named.
        controls_.addFilePath("script", script_.buffer(), script_.bufferSize(),
                              moonlive::kLayoutPick);
        // A layout receives no width: the pipeline derives the box from the coordinates placed. A script reusing a placement control's name publishes none, and says so.
        if (!clashingControl()) script_.publishDeclaredControls(controls_);
    }

    /// The script's controls appear once prepare has compiled it.
    bool declaresControlsAtPrepare() const override { return true; }

    /// Compile the script, where the lights themselves are placed by whoever asks.
    void prepare() override {
        compile();
        rebuildControls();
        if (clashingControl())
            setStatus("a script control takes a placement control's name (positionX, positionY, positionZ, rotate, mirror): rename it", Severity::Error);
    }

    /// Run the script, counting what it places: the Layer sizes its buffer from this before asking for a coordinate.
    nrOfLightsType lightCount() const override {
        compile();
        Counter c{0, false};
        if (usable()) runScript(&addToCounter, &gapToCounter, nullptr, nullptr, &c);
        hasGaps_ = c.gaps;   // set once, after the count, so the flag always holds a finished count's answer
        return c.n;
    }

    /// Whether the last count met an addGap; the Layer counts the lights before it asks, so this is the current script's answer.
    bool hasGaps() const override { return hasGaps_; }

    /// Run the script again, emitting each light, gap, and panel boundary into the consumer's sink.
    void placeLights(const CoordSink& sink) const override {
        compile();
        if (!usable()) return;
        LightEmitter e{&sink, std::numeric_limits<nrOfLightsType>::max()};
        runScript(&addToSink, &gapToSink, &panelToSink, &beginToSink, &e);
    }

    /// A changed file may be this module's script, which the next prepare then reads again.
    void onFileChanged(const char* path) override { script_.fileChanged(path); }

    /// Drop the compiled program and its memory.
    void release() override {
        script_.engine().free();
        script_.invalidate();     // forget what was compiled, so re-enabling rebuilds it
        hasGaps_ = false;
        script_.releaseReporting(*this);
        LayoutBase::release();
    }

    /// Nothing to do on a control write, since compile re-derives from the file every time.
    void onControlChanged(const char* name) override {
        // Nothing to invalidate: a content hash notices a write that lands in the name buffer.
        (void)name;
    }

    /// Point the layout at a script in the shared script directory; the next prepare() compiles it.
    void setScript(const char* name) { script_.setName(name); }

private:
    /// The first control the script declares under a placement control's name, or null: one name means one thing on every layout.
    const char* clashingControl() const {
        uint8_t n = 0;
        const moonlive::DeclaredControl* decls = script_.engine().declaredControls(n);
        for (uint8_t i = 0; i < n; i++) if (isPlacementControl(decls[i].name)) return decls[i].name;
        return nullptr;
    }
    /// Whether the script compiled and declares no placement control's name, so it places lights.
    bool usable() const { return script_.ok() && !clashingControl(); }

    /// Compile if the source has changed since the program that is loaded, called from lightCount and placeLights too, because applyState runs parent-first.
    void compile() const {
        // A content hash makes an unchanged call cost a read rather than a recompile.
        auto* self = const_cast<MoonLiveLayout*>(this);
        self->script_.sync(moonlive::layoutSysVars(), *self, moonlive::lightBuiltins());
    }

    struct Counter {
        nrOfLightsType n;
        bool gaps;
        void addSlot() {
            if (n < std::numeric_limits<nrOfLightsType>::max()) ++n;
        }
    };

    static void addToCounter(void* ctx, uint16_t, uint16_t, uint16_t) {
        static_cast<Counter*>(ctx)->addSlot();
    }
    static void gapToCounter(void* ctx, uint16_t, uint16_t, uint16_t) {
        auto* c = static_cast<Counter*>(ctx);
        c->addSlot();   // a gap is a slot the driver clocks, so it counts toward the lights
        c->gaps = true;
    }
    static void addToSink(void* ctx, uint16_t x, uint16_t y, uint16_t z) {
        static_cast<LightEmitter*>(ctx)->addLight(static_cast<lengthType>(x), static_cast<lengthType>(y),
                                                 static_cast<lengthType>(z));
    }
    static void gapToSink(void* ctx, uint16_t x, uint16_t y, uint16_t z) {
        static_cast<LightEmitter*>(ctx)->addGap(static_cast<lengthType>(x), static_cast<lengthType>(y),
                                               static_cast<lengthType>(z));
    }
    static void beginToSink(void* ctx, uint16_t cols, uint16_t rows) {
        static_cast<LightEmitter*>(ctx)->beginPanel(cols, rows);
    }
    static void panelToSink(void* ctx) {
        static_cast<LightEmitter*>(ctx)->nextPanel();   // the recorder ignores an empty run
    }

    /// Point addLight, addGap, nextPanel and beginPanel at callbacks and run the script once, given a single scratch light to satisfy run()'s precondition cleanly.
    void runScript(moonlive::AddLightFn fn, moonlive::AddLightFn gapFn, moonlive::NextPanelFn panelFn, moonlive::BeginPanelFn beginFn, void* ctx) const {
        uint8_t scratch[3] = {0, 0, 0};
        // Checked before the sink is installed, which would otherwise point at a dead frame.
        if (!script_.engine().hasEntry(moonlive::kEntryPlaceLights)) return;
        moonlive::setAddLightSink(fn, ctx, gapFn, panelFn, beginFn);
        script_.engine().run(scratch, 1, 3, 0, moonlive::kEntryPlaceLights);
        moonlive::setAddLightSink(nullptr, nullptr);
    }

    /// Which `.mll` script runs, picked from the library and edited here.
    mutable moonlive::MoonLiveScript script_;
    /// Whether the last count placed a gap, which hasGaps answers.
    mutable bool hasGaps_ = false;

};

}  // namespace mm

