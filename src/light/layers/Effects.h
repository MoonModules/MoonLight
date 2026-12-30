#pragma once

#include "core/module/MoonModule.h"
#include "core/system/LookTransition.h"   // how the incoming look comes in
#include "core/module/Scheduler.h"   // topOfType: the Layouts it finds by type, when unset
#include "core/services/AudioService.h"   // the beat and the level the tempo and the density follow
#include "core/util/ActiveInstance.h"   // the LookPlayer seat core reaches the look through
#include "core/util/format.h"   // formatTo: the following line, nonblocking
#include "core/util/WorkerPool.h"    // the layers rendered side by side
#include "light/moonlive/MoonLivePalette.h"   // the scripted palette, run before the layers
#include "light/layers/Layer.h"
#include "light/layouts/Layouts.h"
#include "platform/platform_clock.h"   // millis, micros
#include "platform/platform_system.h"   // cpuCores

namespace mm {

/// The container holding every rendering layer, which `Drivers` composites into one output.
/// @card Effects.png
///
/// Each layer renders independently into its own buffer, over the physical topology the shared `Layouts` describes.
///
/// @technical
///
/// **Why a container.** Multi-layer composition needs one place that walks every layer in order. With a single child this is a pass-through, matching the one-layer pipeline exactly.
///
/// **It owns no buffer.** Each layer owns its buffer and `Drivers` owns the composited output. Three queries serve the compositor: the active layer, the enabled count, and a walk in order.
///
/// ## A crossfade
///
/// An A/B mix, as a video mixer's two buses. Before a look applies, the layers playing step aside into a holder this container hosts, outside its children. The incoming look takes their names and a replace leaves them alone.
///
/// A walk over the tree still reaches the held layers, so a feature they read, such as the audio analysis, keeps running. They render beside the incoming layers, and `Drivers` mixes the two composites by the level this container keeps, `(1−t)·A + t·B`. At the end of the fade they are deleted at the frame boundary.
///
/// Both looks render during a fade, so render time and layer memory double, plus one output-sized frame. A fade starts only when the free heap holds about the look once more and that frame; otherwise the step is a cut, said on this card.
///
/// ## Following the audio
///
/// The card's `tempo` and `density` are what the user set, and the effects read the two in force, a copy this container seats. With `followAudio` off the copy is the card's, taken each frame.
///
/// With it on, a running beat sets the tempo and a sounding block sets the density to its setting scaled by the smoothed level; with no beat, or in silence, each holds its last value (a sample and hold).
///
/// The controls are left as set: a group shares the switch and each member follows its own audio, and no value is written or sent at the audio's rate.
class Effects : public MoonModule, public LookPlayer, public EffectsCommon {
public:
    /// The outgoing layers go with the container.
    ~Effects() override { endFade(); }
    /// A change of its layers rebuilds this container alone: Drivers, which composites them, re-prepares itself in onTreePrepared.
    PrepareScope prepareScope() const MM_NONBLOCKING override { return PrepareScope::Self; }

    /// The audio sets the tempo and scales the density, on this device from its own audio.
    bool followAudio = false;

    /// Publish the tempo and the density every effect follows, `EffectsCommon`'s two, as the device's own state, and whether the audio drives them.
    void defineControls() override {
        /// The effects' tempo in beats a minute, one value for every effect.
        /// @guide Each effect that follows it says what a beat moves: a twinkle, a lap of a curve, a turn of the palette. 0 holds them still. It is the device's own, so a preset leaves it as it is.
        controls_.addControl("tempo", tempo, 0, 255);
        controls_.setUnit(controls_.count() - 1, "BPM");
        controls_.setDeviceState(controls_.count() - 1);
        /// The share of its lights an effect lights, one value for every effect.
        /// @guide Low is a sparse picture, 100% every light an effect can light. Each effect that follows it maps it onto its own amount. It is the device's own, so a preset leaves it as it is.
        controls_.addControl("density", density, 0, 100);
        controls_.setUnit(controls_.count() - 1, "%");
        controls_.setDeviceState(controls_.count() - 1);
        /// The audio sets the tempo and scales the density.
        /// @guide The tempo becomes the beat's while a beat runs, and the density its setting scaled by the level while sound is heard; each keeps its last value in between. `following` shows both.
        controls_.addControl("followAudio", followAudio);
        controls_.setDeviceState(controls_.count() - 1);
        /// The tempo and the density the effects follow now.
        controls_.addReadOnly("following", following_, sizeof(following_));
        controls_.setHidden(controls_.count() - 1, !followAudio);
        MoonModule::defineControls();   // the layers' own controls
    }

    /// A tempo or density set by hand is in force at once, until the audio speaks again.
    void onControlChanged(const char* name) override {
        if (std::strcmp(name, "tempo") == 0) inForce_.tempo = tempo;
        else if (std::strcmp(name, "density") == 0) inForce_.density = density;
        MoonModule::onControlChanged(name);
    }

    /// Show the tempo and the density in force, while they follow the audio.
    void tick1s() MM_NONBLOCKING override {
        if (followAudio) formatTo(following_, sizeof(following_), "%u BPM, %u%%", unsigned{inForce_.tempo}, unsigned{inForce_.density});
        MoonModule::tick1s();
    }

    /// The child role this container accepts, which is layers alone.
    const char* acceptsChildRoles() const override { return "layer"; }

    /// Wire the shared `Layouts` into every child layer, so each can size its buffer; idempotent, so adding a layer child is followed by calling it again.
    void setLayouts(Layouts* l) {
        layouts_ = l;
        for (uint8_t i = 0; i < childCount(); i++) {
            MoonModule* c = child(i);
            if (!c || c->role() != ModuleRole::Layer) continue;
            static_cast<Layer*>(c)->setLayouts(layouts_);
        }
    }

    /// The shared `Layouts` this container hands to its children.
    Layouts* layouts() const { return layouts_; }

    /// Re-wire the children before they build, so a layer added through the API is wired too, and take the seat back after a release.
    void prepare() override {
        seat_.claim();   // idempotent: a no-op while this Effects holds the seat
        common_.claim();
        // Found by type when unset, so a tree built from a document wires itself.
        if (!layouts_)
            if (Scheduler* s = Scheduler::instance()) layouts_ = static_cast<Layouts*>(s->topOfType("Layouts"));
        setLayouts(layouts_);
    }

    /// Let the outgoing layers go with the layers, so a switched-off container holds no look, and give up the look player's seat.
    void release() override {
        endFade();
        seat_.vacate();
        common_.vacate();
        MoonModule::release();
    }

    /// Step the layers playing aside to go out by `t`, before a look replaces them: @xref{a-crossfade}. False, the step being a cut, when no layer plays or the fade does not fit.
    bool holdOutgoing(const LookTransition& t) override;
    /// Put the layers stepped aside back, when the look that was to replace them did not apply.
    void restoreOutgoing() override;
    /// One effect alone on one layer, at its defaults: the shape of the tree is this container's to know.
    bool writeEffectLook(char* out, size_t cap, const char* name, const char* typeName) const override {
        const int n = formatTo(out, cap, "{\"$patch\":\"replace\",\"enabled\":true,\"Layer\":{\"type\":\"Layer\",\"$patch\":\"replace\",\"enabled\":true,\"%s\":{\"type\":\"%s\"}}}", name, typeName);
        return n > 0 && static_cast<size_t>(n) < cap;
    }
    /// Delete the outgoing layers, which ends the fade.
    void endFade();
    /// Whether a crossfade is under way.
    bool fading() const MM_NONBLOCKING { return outgoing_.childCount() > 0; }
    /// How far the fade has run this frame, 0 the outgoing look alone and 255 the incoming one.
    uint8_t fadeLevel() const MM_NONBLOCKING { return fadeLevel_; }
    /// The transition the fade under way runs.
    const LookTransition& transition() const MM_NONBLOCKING { return transition_; }
    /// Walk the outgoing layers that are on, bottom to top, as forEachEnabledLayer walks the playing ones.
    template <typename Fn>
    void forEachOutgoingLayer(Fn cb) const {
        bool first = true;
        for (uint8_t i = 0; i < outgoing_.childCount(); i++) {
            MoonModule* c = outgoing_.child(i);
            if (!c->enabled()) continue;
            cb(static_cast<Layer*>(c), first);
            first = false;
        }
    }
    /// Short of memory, a fade under way becomes a cut: the outgoing look goes at the next frame boundary.
    void onLowMemory() MM_NONBLOCKING override {
        if (fading()) askFadeEnd();
        MoonModule::onLowMemory();
    }
    /// The outgoing layers' holder, so a walk over the tree reaches them while they fade.
    const MoonModule* hosted() const override { return fading() ? &outgoing_ : nullptr; }

    /// Start the render workers: one thread a core, the render loop among them.
    void setup() override {
        MoonModule::setup();
        seat_.claim();   // the first Effects is the look player core reaches
        common_.claim();   // and the one whose tempo and density every effect reads
        // The stack and core a FreeRTOS worker would take, on the second core; no board starts one yet (renderThreads 1).
        pool_.start(static_cast<uint8_t>(platform::cpuCores() - 1), 12288, platform::TaskPriority::RenderWorker, 1);
    }

    /// How many times the effects of the look playing reached their own end; the layers fading out are the look before it.
    uint32_t lookEnds() const MM_NONBLOCKING override {
        uint32_t n = 0;
        for (uint8_t i = 0; i < childCount(); i++) {
            const MoonModule* l = child(i);
            if (!isOnLayer(l)) continue;
            for (uint8_t j = 0; j < l->childCount(); j++) {
                const MoonModule* c = l->child(j);
                if (c->enabled() && c->role() == ModuleRole::Effect) n += static_cast<const EffectBase*>(c)->ends();
            }
        }
        return n;
    }

    /// How many render workers run beside the render loop: a computer's cores less one, none on a device.
    uint8_t renderWorkers() const { return pool_.workers(); }

    /// The layers' time per frame over the last second, by lane: on the render loop, on a render worker (averaged over the workers), and the render loop waiting for the last worker.
    struct LayerLoad {
        uint32_t hereUs = 0;     ///< layers the render loop ran itself
        uint32_t workerUs = 0;   ///< layers per render worker
        uint32_t joinUs = 0;     ///< the render loop waiting for the workers
    };
    /// The layer load the last second averaged.
    LayerLoad layerLoad() const { return load_; }
    /// Average the pool's load with the module times, over the same frames.
    void publishTiming(uint32_t frameCount) MM_NONBLOCKING override {
        MoonModule::publishTiming(frameCount);
        const WorkerPool::Load l = pool_.takeLoad();
        const uint32_t frames = frameCount ? frameCount : 1, workers = pool_.workers() ? pool_.workers() : 1;
        load_ = {l.callerUs / frames, l.workersUs / frames / workers, l.joinUs / frames};
    }

    /// Tick every enabled layer child, side by side on the render workers; role-filtered, since a stray child ticked here would run at the wrong depth.
    void tick() MM_NONBLOCKING override {
        follow();
        // First, so every layer this frame samples the same entries: Drivers ticks too late for it.
        Palettes::applyRequest();
        MoonLivePalette::tickActive(platform::millis());
        // A rebuild a modifier asked for, and an effect's own structural work, run here, one layer at a time, before the layers render side by side: the playing layers and the ones fading out.
        applyPendingOfLayers();
        composited_ = enabledLayerCount() > 1;
        if (fading()) stepFade();
        // The outgoing layers after the playing ones, in the same pool.
        pool_.run(static_cast<uint8_t>(childCount() + outgoing_.childCount()), &tickChild, this);   // returns once every layer has rendered, so the composite reads finished buffers
    }

    /// The first enabled layer, which `Drivers` reads for the physical dimensions; falls back to a disabled layer so the drivers keep a layer to bind while everything is off; its box is empty.
    Layer* activeLayer() const {
        MoonModule* fallback = nullptr;
        for (uint8_t i = 0; i < childCount(); i++) {
            MoonModule* c = child(i);
            if (!c || c->role() != ModuleRole::Layer) continue;
            if (!fallback) fallback = c;
            if (c->enabled()) return static_cast<Layer*>(c);
        }
        return static_cast<Layer*>(fallback);  // nullptr if no Layer children
    }

    /// The first enabled layer, or null when none is enabled; output selection uses this one, since only an enabled layer holds pixels.
    Layer* firstEnabledLayer() const {
        for (uint8_t i = 0; i < childCount(); i++)
            if (MoonModule* c = child(i); isOnLayer(c)) return static_cast<Layer*>(c);
        return nullptr;
    }

    /// How many layer children are enabled, which chooses the fast or the composite path.
    uint8_t enabledLayerCount() const {
        uint8_t n = 0;
        for (uint8_t i = 0; i < childCount(); i++)
            if (isOnLayer(child(i))) n++;
        return n;
    }

    /// Walk the enabled layers in composition order, bottom to top; the callback's second argument marks the bottom layer, which clears the buffer.
    template <typename Fn>
    void forEachEnabledLayer(Fn cb) const {
        bool first = true;
        for (uint8_t i = 0; i < childCount(); i++) {
            MoonModule* c = child(i);
            if (!isOnLayer(c)) continue;
            cb(static_cast<Layer*>(c), first);
            first = false;
        }
    }

private:
    /// A layer child that is on, under an Effects that is on: a switched-off Effects frees its layers' pixels, so none of them is a source.
    bool isOnLayer(const MoonModule* c) const { return enabled() && c && c->role() == ModuleRole::Layer && c->enabled(); }

    /// Settle the tempo and the density in force this frame: @xref{following-the-audio}.
    void follow() MM_NONBLOCKING {
        if (!followAudio || !followed_) inForce_ = static_cast<const EffectsCommon&>(*this);   // the card's, which following starts from, after a boot too
        followed_ = followAudio;
        if (!followAudio) return;
        if (const BeatNow& b = AudioService::beatNow(); b.live()) inForce_.tempo = static_cast<uint8_t>(std::min<uint16_t>(b.bpm(), 255));
        const AudioFrame* f = AudioService::latestFrame();
        if (f->level) inForce_.density = static_cast<uint8_t>(density * std::min<uint32_t>(f->levelSmoothed, 255) / 255u);
    }

    /// Name the transition under way on the card, its angle and side where the style has them.
    void showTransition();
    /// Run the pending work of every layer, the playing ones and the ones fading out, one at a time.
    void applyPendingOfLayers() {
        for (const MoonModule* holder : {static_cast<const MoonModule*>(this), static_cast<const MoonModule*>(&outgoing_)})
            for (uint8_t i = 0; i < holder->childCount(); i++)
                if (MoonModule* c = holder->child(i); c && c->role() == ModuleRole::Layer) static_cast<Layer*>(c)->applyPending();
    }

    /// Move the fade on by the time since its first frame, and ask the frame boundary to end it once it has run.
    void stepFade() MM_NONBLOCKING {
        const uint32_t now = platform::millis();
        if (!fadeStarted_) { fadeStartMs_ = now; fadeStarted_ = true; }   // from the first frame the incoming look renders, after its apply
        const uint32_t in = now - fadeStartMs_;
        const uint32_t ms = transition_.fadeMs;
        fadeLevel_ = in >= ms ? 255 : static_cast<uint8_t>(static_cast<uint64_t>(in) * 255u / ms);
        if (in >= ms) askFadeEnd();
    }
    /// Ask the frame boundary to end the fade, once.
    void askFadeEnd() MM_NONBLOCKING {
        if (fadeEndAsked_) return;
        if (Scheduler* s = Scheduler::instance(); s && s->callAtFrameBoundary(*this, &endFadeAtBoundary)) fadeEndAsked_ = true;
    }
    /// The boundary's call, where deleting the outgoing layers may block; a fade started since it was asked clears the ask, so the call is spent.
    static void endFadeAtBoundary(MoonModule& m) {
        auto& e = static_cast<Effects&>(m);
        if (e.fadeEndAsked_) e.endFade();
    }

    /// Render layer `i`, the playing ones first and then the outgoing ones, when it is due this frame, timing it; `worker` says which lane its time is booked to.
    static void tickChild(void* ctx, uint8_t i, bool worker) MM_NONBLOCKING {
        auto& self = *static_cast<Effects*>(ctx);
        const bool playing = i < self.childCount();
        MoonModule* c = playing ? self.child(i) : self.outgoing_.child(static_cast<uint8_t>(i - self.childCount()));
        if (!c || c->role() != ModuleRole::Layer) return;
        if (c->respectsEnabled() && !c->enabled()) return;
        // An invisible layer of a composite is skipped; a lone layer is read as it is, so it always renders.
        if (playing && self.composited_ && !static_cast<Layer*>(c)->contributes()) return;
        const uint32_t start = platform::micros();
        c->tick();
        const uint32_t us = platform::micros() - start;
        // A layer the render loop ran is Effects' children's time; one a worker ran is on another thread, booked to the worker's lane.
        self.addChildTimeUs(c, us, !worker);
        if (worker) static_cast<Layer*>(c)->addWorkerUs(us);
    }

    Layouts* layouts_ = nullptr;
    /// A fade under way: the holder of the outgoing layers, bottom to top, its transition and start, and its level this frame.
    MoonModule outgoing_;
    LookTransition transition_;   ///< the style, length and direction of the fade
    char fadeStatus_[32] = {};    ///< the transition under way, on the card while it fades
    uint32_t fadeStartMs_ = 0;
    uint8_t fadeLevel_ = 0;
    bool fadeStarted_ = false;   ///< the incoming look rendered its first frame, which starts the fade
    bool fadeEndAsked_ = false;  ///< the end of the fade waits at the frame boundary
    bool heldEnabled_ = true;    ///< Effects' own switch as the held look had it, which a failed apply may have flipped
    WorkerPool pool_;           ///< the render workers beside the render loop
    ActiveInstance<LookPlayer> seat_{*this};   ///< the look player core reaches
    EffectsCommon inForce_;     ///< the tempo and density in force: the card's, or the audio's while it follows
    bool followed_ = false;     ///< whether the last frame followed the audio, so the first one that does starts from the card
    char following_[24] = {};   ///< "128 BPM, 34%", shown while it follows
    ActiveInstance<EffectsCommon> common_{inForce_};   ///< the tempo and density every effect reads
    LayerLoad load_;            ///< the layer load of the last second
    bool composited_ = false;   ///< whether this frame blends several layers, set before they render
};

} // namespace mm
