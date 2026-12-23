#pragma once

#include "light/effects/EffectBase.h"
#include "core/services/PictureService.h"   // the picture it samples, as audio effects include AudioService
#include "core/util/AreaSample.h"            // cellSpan, areaMean: the shrink every sampler shares
#include "platform/platform_clock.h"   // millis

namespace mm {

/// The active @ref PictureService "Picture service"'s picture on the layer, so a picture of any size shows on a layout of any size.
/// @card PictureEffect.gif
///
/// A modifier rotates, mirrors or tiles it as it does any effect, and a cube shows it on every slice.
class PictureEffect : public EffectBase {
public:
    /// Catalog tags for the visual catalog.
    const char* tags() const override { return "🖼️"; }
    /// A picture is a plane, and a cube takes it extruded.
    Dim dimensions() const override { return Dim::D2; }

    /// Maximum Picture service names shown in the picture selector.
    static constexpr uint8_t kMaxPictures = 16;

    /// Picture service this effect samples.
    uint8_t picture = 0;
    /// The ways `fit` places the picture, in option order.
    enum Fit : uint8_t { kFit, kFill, kStretch, kFitCount };
    /// Keep the aspect with bands or cropped, or stretch it to the grid.
    /// @guide **fit** shows the whole picture, with bands where its aspect leaves the grid empty. With **fill** it covers the grid and crops what overflows, and **stretch** distorts it to the grid's aspect.
    uint8_t fit = kFit;
    /// The ways `sampling` reads a cell's part of the picture, in option order.
    enum Sampling : uint8_t { kPoint, kArea, kSamplingCount };
    /// One pixel per light, or the mean of the light's rectangle.
    /// @guide **point** takes the one pixel at a light's center, sharp and the fastest. With **area** each light averages its rectangle of the picture, so fine detail stays steady when a large picture shrinks onto few lights.
    uint8_t sampling = kPoint;
    /// How far in the edge lights look, in percent; 0 is their own share.
    /// @guide A border strip's outermost lights own a sliver at the edge, where letterboxes and overscan live. Raise **edgeDepth** and they reach further in, as Hyperion's 8% does; a stride keeps the reads the same.
    uint8_t edgeDepth = 0;
    /// How slowly a light eases to a new color, as a half-life; 0 is off.
    /// @guide Raise **smoothing** and a light eases toward its new color, settling a noisy source alike on every source and board. A cut is a real jump, so **snapAbove** lands a bigger move whole; at 0 every move eases.
    uint8_t smoothing = 0;
    /// A channel moving further than this jumps instead of easing.
    uint8_t snapAbove = 80;

    /// Select a Picture service by module name; returns true when that service is live.
    bool selectPicture(const char* name) {
        if (!name || !name[0]) { pictureName_[0] = '\0'; picture = 0; picture_.setTarget(pictureName_); return true; }
        copyPictureName(name);
        picture_.setTarget(pictureName_);
        refreshPictureOptions(/*preserveName=*/true);
        return picture < pictureCount_ && std::strcmp(pictureNames_[picture], name) == 0;
    }

    /// Return the selected Picture service name, or empty when targeting the default service.
    const char* selectedPictureName() const MM_NONBLOCKING {
        return pictureName_[0] ? pictureName_ : nullptr;
    }

    /// Publish the picture selector, placement, and sampling controls.
    void defineControls() override {
        static constexpr const char* kFits[] = {"fit", "fill", "stretch"};
        static constexpr const char* kSamplings[] = {"point", "area"};
        // The scheduler rebuilds the controls before onControlChanged, so a picked index first names its service in the list it was picked from; the refresh then follows that name.
        syncNameFromIndex();
        refreshPictureOptions(/*preserveName=*/true);
        syncNameFromIndex();   // a renamed or removed service: the index keeps its place and names what is there now
        publishedOptions_ = optionCount();
        controls_.addSelect("picture", picture, pictureNames_, publishedOptions_);
        const uint8_t picIdx = static_cast<uint8_t>(controls_.count() - 1);
        controls_.setPersistLabel(picIdx);
        controls_.setHidden(picIdx, pictureCount_ <= 1);
        controls_.addSelect("fit", fit, kFits, kFitCount);
        controls_.addSelect("sampling", sampling, kSamplings, kSamplingCount);
        controls_.addControl("edgeDepth", edgeDepth, 0, 50);
        controls_.setUnit(controls_.count() - 1, "%");
        controls_.addControl("smoothing", smoothing, 0, 255);
        controls_.addControl("snapAbove", snapAbove, 0, 255);
        controls_.setHidden(static_cast<uint8_t>(controls_.count() - 1), smoothing == 0);
    }

    /// Follow a renamed Picture service and refresh the selector options.
    void onModuleRenamed(const char* from, const char* to) override {
        // The new name first, so the target below follows it; the rebuild then finds it by index.
        if (from && to && pictureName_[0] && std::strcmp(pictureName_, from) == 0) {
            copyPictureName(to);
        }
        picture_.setTarget(pictureName_);   // the services count again: a service renamed to the name this effect holds now serves it
        if (pictureListChanged()) rebuildControls();
    }

    /// Rebuild controls when Picture services are added or removed so the selector offers each one and hides for a single one; the walk's prepare may have refreshed the options already, so the count the selector was published with is compared too.
    void onTreePrepared() override {
        if (pictureListChanged() || publishedOptions_ != optionCount()) rebuildControls();
    }

    /// The picture choice, placement, and sampling redraw or resize tables, so all re-prepare.
    bool affectsPrepare(const char* name) const override {
        return std::strcmp(name, "picture") == 0
            || std::strcmp(name, "fit") == 0 || std::strcmp(name, "sampling") == 0
            || std::strcmp(name, "edgeDepth") == 0 || std::strcmp(name, "smoothing") == 0;
    }

    /// Size the range tables to the grid; the first picture fills them.
    void prepare() override {
        if (pictureListChanged()) refreshPictureOptions(/*preserveName=*/true);
        syncNameFromIndex();
        picture_.setTarget(pictureName_);   // the service this effect names, the default one while it names none
        picture_.set(true);   // the picture, decoded or drawn while this effect shows it
        cols_.resize(width());
        rows_.resize(height());
        // 8.8 per channel, and only while smoothing, since a step is often a fraction of a byte.
        const size_t cells = static_cast<size_t>(cols_.count()) * rows_.count();
        state_.resize(smoothing != 0 ? cells * 3u : 0);
        primed_ = false;
        picW_ = picH_ = 0;   // stale, so the next tick refills and draws
        lastGen_ = 0;
        lastLayerGen_ = UINT32_MAX;
    }

    /// Sample a picture that is new, or redraw one the layer overwrote; with nothing to sample the layer is cleared once.
    void tick() MM_NONBLOCKING override {
        // The time since the last tick, which the smoothing's half-life is measured in.
        const uint32_t now = platform::millis();
        dtMs_ = ticked_ ? now - lastMs_ : 0;
        lastMs_ = now;
        ticked_ = true;
        const PictureService::Reader reader(selectedPictureName());
        if (!reader) return;   // the source is swapping or filling its only picture: sample on the next tick
        const PictureFrame* f = &reader.frame();
        const Layer* l = layer();
        const uint32_t layerGen = l ? l->bufferGen() : 0;
        if (!f->rgb || !cols_ || !rows_) {
            setStatus(reader.hasService() ? "no picture: the Picture service holds none, its card says why" : "no picture: add a Picture service under Services");
            // An effect owns its background, so a missing picture shows as black rather than the last frame.
            if (lastGen_ != kNoPicture || layerGen != lastLayerGen_) draw::fill(canvas(), RGB{0, 0, 0});
            lastGen_ = kNoPicture;
            lastLayerGen_ = layerGen + 1;
            picW_ = picH_ = 0;   // a picture arriving later refills the ranges
            return;
        }
        if (status()) clearStatus();
        bool redraw = false;
        if (f->width != picW_ || f->height != picH_) {
            fillRanges(cols_.data(), static_cast<uint16_t>(cols_.count()), f->width, f->height, true);
            fillRanges(rows_.data(), static_cast<uint16_t>(rows_.count()), f->width, f->height, false);
            picW_ = f->width;
            picH_ = f->height;
            redraw = true;
        }
        // A settling smoother has not reached the picture yet, so it draws again on an unchanged one.
        if (!redraw && !settling_ && f->generation == lastGen_ && layerGen == lastLayerGen_) return;
        settling_ = false;
        gather(*f);
        primed_ = true;
        lastGen_ = f->generation;
        lastLayerGen_ = layerGen + 1;   // the Layer bumps the generation after this tick, for our own write
    }

private:
    /// One axis of a cell's source rectangle, [lo, hi) in picture pixels; empty outside a fitted picture.
    using Range = Span;

    /// An edge cell's range at `deep` picture lines in: the first reaches inward from 0, the last back from the end.
    static void reachEdge(int32_t k, int32_t used, uint32_t pic, uint32_t deep, uint32_t& lo, uint32_t& hi) {
        if (k == 0) hi = deep;
        if (k == used - 1 && pic > deep) lo = pic - deep;
    }

    /// Each cell's range along one axis: the grid's `n` cells over the picture's `picW` × `picH`, `columns` naming the axis.
    void fillRanges(Range* out, uint16_t n, uint16_t picW, uint16_t picH, bool columns) const {
        const uint32_t gw = cols_.count(), gh = rows_.count();
        uint32_t usedW = gw, usedH = gh;
        spannedCells(picW, picH, usedW, usedH);
        const int32_t used = static_cast<int32_t>(columns ? usedW : usedH);
        const uint32_t pic = columns ? picW : picH;
        const int32_t offset = (static_cast<int32_t>(columns ? gw : gh) - used) / 2;   // negative when cropped
        // What an edge cell reaches instead of its own share, deeper OR shallower. The control sets the depth rather than raising a floor under it, and 0 leaves every cell its share.
        const uint32_t deep = static_cast<uint32_t>(pic) * edgeDepth / 100u;
        for (uint32_t i = 0; i < n; i++) {
            const int32_t k = static_cast<int32_t>(i) - offset;
            if (k < 0 || k >= used) { out[i] = {0, 0}; continue; }
            const Span base = cellSpan(static_cast<uint32_t>(k), static_cast<uint32_t>(used), pic);
            uint32_t lo = base.lo, hi = base.hi;
            if (deep) reachEdge(k, used, pic, deep, lo, hi);
            if (hi <= lo) hi = lo + 1;   // an edge reaching inward can land on its own start
            out[i] = {static_cast<uint16_t>(lo), static_cast<uint16_t>(hi)};
        }
    }

    /// The cells the picture spans: the grid itself when stretched, else its aspect sets one side, smaller than the grid with bands or larger and cropped.
    void spannedCells(uint16_t picW, uint16_t picH, uint32_t& usedW, uint32_t& usedH) const {
        if (fit == kStretch || !picW || !picH) return;
        const bool wider = static_cast<uint32_t>(picW) * usedH >= static_cast<uint32_t>(picH) * usedW;
        const uint32_t scaledH = (static_cast<uint32_t>(picH) * usedW + picW / 2) / picW;   // its height at the grid's width
        const uint32_t scaledW = (static_cast<uint32_t>(picW) * usedH + picH / 2) / picH;   // its width at the grid's height
        if (wider == (fit == kFit)) usedH = scaledH ? scaledH : 1;
        else usedW = scaledW ? scaledW : 1;
    }

    /// One pass over the grid, each cell from its rectangle.
    void gather(const PictureFrame& f) {
        const uint32_t keep = halfLifeKeep(dtMs_, halfLifeMs());   // the share of each gap this step leaves
        const draw::Canvas cv = canvas();
        const uint32_t gw = cols_.count(), gh = rows_.count();
        for (uint32_t y = 0; y < gh; y++) {
            const Range r = rows_[y];
            for (uint32_t x = 0; x < gw; x++) {
                const Range c = cols_[x];
                const size_t cell = static_cast<size_t>(y) * gw + x;
                if (r.hi == r.lo || c.hi == c.lo) { draw::pixel(cv, cell, RGB{0, 0, 0}); continue; }
                const RGB want = sampling == kArea ? average(f, c, r) : at(f, (c.lo + c.hi - 1) / 2, (r.lo + r.hi - 1) / 2);
                draw::pixel(cv, cell, state_ ? eased(cell, want, keep) : want);
            }
        }
    }

    /// One cell eased toward `want` by the step's `keep`, its 8.8 state keeping the fraction of a step a byte would lose.
    RGB eased(size_t cell, RGB want, uint32_t keep) {
        const uint8_t target[3] = {want.r, want.g, want.b};
        const int32_t snap = static_cast<int32_t>(snapAbove) << 8;
        uint8_t out[3];
        for (int ch = 0; ch < 3; ch++) {
            const size_t slot = cell * 3 + ch;
            const int32_t wanted = static_cast<int32_t>(target[ch]) << 8;
            const int32_t delta = wanted - static_cast<int32_t>(state_[slot]);
            // The first picture, and any move big enough to be a cut, land whole.
            const bool jump = !primed_ || (snapAbove && (delta > snap || delta < -snap));
            const int32_t now = jump ? wanted : easeToward(state_[slot], wanted, keep);
            state_[slot] = static_cast<uint16_t>(now);
            out[ch] = static_cast<uint8_t>(now >> 8);
            if (now != wanted) settling_ = true;
        }
        return RGB{out[0], out[1], out[2]};
    }

public:
    /// Exponential smoothing: `held` moves toward `wanted`, both 8.8, leaving `keep` (0..65536, from `halfLifeKeep`) of the gap. A step below one count still moves one, so a light arrives; no time passed moves nothing.
    static int32_t easeToward(int32_t held, int32_t wanted, uint32_t keep) MM_NONBLOCKING {
        const int32_t delta = wanted - held;
        if (delta == 0 || keep >= 65536u) return held;
        int32_t now = wanted - static_cast<int32_t>(static_cast<int64_t>(delta) * keep / 65536);
        if (now == held) now += delta > 0 ? 1 : -1;
        return now;
    }

private:
    PictureDemand picture_{*this};   ///< the picture, while this effect is on
    /// The smoothing control as a half-life in milliseconds, squared so the short range gets the travel, as Trails' persistence is.
    uint32_t halfLifeMs() const { return 20u + static_cast<uint32_t>(smoothing) * smoothing / 16u; }

    /// The pixel at (x, y).
    static RGB at(const PictureFrame& f, uint32_t x, uint32_t y) {
        const uint8_t* p = f.rgb + (static_cast<size_t>(y) * f.width + x) * 3;
        return RGB{p[0], p[1], p[2]};
    }

    /// The rectangle's mean in linear light (square, average, root: gamma 2 for the display curve), from at most four reads per axis.
    static RGB average(const PictureFrame& f, Range c, Range r) {
        return areaMean(f.rgb, static_cast<size_t>(f.width) * 3u, c, r);
    }

    static void copyLabel(char (&dst)[MoonModule::kNameLen], const char* src) {
        if (!src) { dst[0] = '\0'; return; }
        size_t len = std::strlen(src);
        if (len >= MoonModule::kNameLen) len = MoonModule::kNameLen - 1;
        std::memcpy(dst, src, len);
        dst[len] = '\0';
    }

    void copyPictureName(const char* src) { copyLabel(pictureName_, src); }

    void syncNameFromIndex() {
        if (pictureCount_ == 0) { picture = 0; pictureName_[0] = '\0'; return; }
        if (picture >= pictureCount_) picture = 0;
        if (pictureCount_ == 1) {
            pictureName_[0] = '\0';
            return;
        }
        copyPictureName(pictureNames_[picture]);
    }

    uint8_t publishedOptions_ = 1;   ///< the option count the `picture` select was last published with

    /// The options the `picture` select offers: one per Picture service, and one placeholder when there is none.
    uint8_t optionCount() const { return pictureCount_ > 0 ? pictureCount_ : 1; }

    bool pictureListChanged() const {
        const uint8_t liveCount = PictureService::instanceCount();
        const uint8_t capped = liveCount < kMaxPictures ? liveCount : kMaxPictures;
        if (capped != pictureCount_) return true;
        for (uint8_t i = 0; i < capped; i++) {
            const PictureService* s = PictureService::instanceAt(i);
            if (!s || std::strcmp(pictureLabelBuf_[i], s->displayName()) != 0) return true;
        }
        return false;
    }

    void refreshPictureOptions(bool preserveName) {
        const uint8_t liveCount = PictureService::instanceCount();
        pictureCount_ = liveCount < kMaxPictures ? liveCount : kMaxPictures;
        if (pictureCount_ == 0) {
            copyLabel(pictureLabelBuf_[0], "Picture");
            pictureNames_[0] = pictureLabelBuf_[0];
            picture = 0;
            return;
        }
        for (uint8_t i = 0; i < pictureCount_; i++) {
            const PictureService* s = PictureService::instanceAt(i);
            const char* n = s ? s->displayName() : "Picture";
            copyLabel(pictureLabelBuf_[i], n);
            pictureNames_[i] = pictureLabelBuf_[i];
        }
        if (preserveName && pictureName_[0]) {
            for (uint8_t i = 0; i < pictureCount_; i++) {
                if (std::strcmp(pictureNames_[i], pictureName_) == 0) {
                    picture = i;
                    return;
                }
            }
        }
        if (picture >= pictureCount_) picture = 0;
    }

    char pictureLabelBuf_[kMaxPictures][MoonModule::kNameLen] = {};
    const char* pictureNames_[kMaxPictures] = {};
    uint8_t pictureCount_ = 0;
    char pictureName_[MoonModule::kNameLen] = {};

    ScratchBuffer<uint16_t> state_{*this};   ///< 8.8 per channel per cell, only while smoothing
    bool primed_ = false;                    ///< whether a first picture has landed whole
    bool settling_ = false;                  ///< whether the last gather left a cell short of its target
    uint32_t lastMs_ = 0;                    ///< when the last tick ran
    uint32_t dtMs_ = 0;                      ///< the milliseconds since it
    bool ticked_ = false;                    ///< whether a tick has run, so the first measures no time
    ScratchBuffer<Range> cols_{*this};   ///< each grid column's picture columns
    ScratchBuffer<Range> rows_{*this};   ///< each grid row's picture rows
    uint16_t picW_ = 0, picH_ = 0;       ///< the picture size the tables were filled for
    static constexpr uint32_t kNoPicture = UINT32_MAX;   ///< what lastGen_ holds after clearing for a missing picture
    uint32_t lastGen_ = 0;               ///< the picture last sampled
    uint32_t lastLayerGen_ = 0;          ///< the layer's write generation after that sample
};

}  // namespace mm
