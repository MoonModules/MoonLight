// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "core/util/format.h"   // formatTo: nonblocking formatting into a fixed buffer
#include "core/util/ScratchBuffer.h"   // the lane canvas, accounted to the driver and freed with it
#include "light/drivers/Hub75Canvas.h"   // where a light of a panel-by-panel layout sits on the lane canvas
#include "light/drivers/Hub75Output.h"
#include "light/layers/Layer.h"          // the layout's lights, which the fit and the plain-rows walk read
#include "light/layouts/Layouts.h"       // where each light sits, which the plain-rows walk reads
#include "platform/Hub75Bus.h"          // kHub75EncodeMaxBitDepth: the deepest frame the encoder builds

#include <cstdint>
#include <cstdio>
#include <cstring>

namespace mm {

/// What a Raspberry Pi output shares: the panel geometry derived from the layout, the lane canvas, and the handover of a frame to a seam.
///
/// **The layout sets the geometry.** The layout's panels (`nextPanel()`) give the panel size and count, and the driver's `lanes` divides them across parallel ribbons, bounded by the board's three.
///
/// The subclass names its seam: the scan check, the call that opens the engine, the one that feeds it, the one that closes it, and the controls only that engine has. While the panels run it shows their rate and failing submits (@xref{running|Running}).
///
/// **The wiring is fixed,** the active 3-channel board's: three lanes of HUB75 data lines on the Pi's header, each lane up to 32 panels in series, so the card carries no pin controls and no wiring row.
///
/// @technical
///
/// ## Opening
///
/// open() is the one sequence the seam follows: close, derive the wall from the layout's panel record, validate the scan, open the seam, size the lane canvas, and format the status. The driver clamps the depth into the output's range when the output changes, so open() reads the depth as it is.
///
/// The subclass supplies the steps that differ through protected virtuals: optionsRefusal() for the scan check, openSeam() and seamError() for the engine, seamWarning() for what degrades it, and closeSeam().
///
/// ## The lane canvas
///
/// The seam's canvas is `cols * panelsPerLane` wide while the layout's lights run panel by panel, so with several panels per lane each panel row is copied to its place before the push; a layout of another count, or off plain rows, is the warning.
///
/// ## Running
///
/// While the panels run, tick1s() publishes the frames shown in the last second and watches the seam's failed submits: a count that rose in the last second joins the warning, so a dead panel does not read as a healthy one.
class Hub75PiOutput : public Hub75Output {
public:
    /// The lanes the board drives: three, one per HUB75 data path.
    static constexpr uint8_t kParallelMax = static_cast<uint8_t>(platform::kHub75Lanes);

    /// Add the shared `scan` select, then the seam's own controls.
    void addControls(ControlList& controls) override {
        controls.addSelect("scan", owner_->scanSel, Hub75Settings::kScanOptions, Hub75Settings::kScanCount);
        controls.setPersistLabel(controls.count() - 1);
        addSeamControls(controls);
        addBlankingControls(controls);
    }

    /// The wiring is fixed, so the output adds no wiring row above the peripheral select.
    void addWiringControls(ControlList& /*controls*/) override {}

    /// No control changes the card's shape; a blanking change reaches the engine on the next frame, so the output restates what quotes the pair now.
    bool onControlChanged(const char* name) override {
        if (open_ && Hub75Settings::isBlankingControl(name)) applyBlanking();
        return false;
    }

    /// The planes the engine drives: 2 to the encoder's most.
    DepthRange depthRange() const override { return DepthRange{2, kHub75EncodeMaxBitDepth}; }

    /// A Pi output's canvas size follows its layout, not a frame size the platform sizes.
    size_t frameBytes(uint16_t /*width*/, uint16_t /*height*/, uint8_t /*maxDepth*/) const override { return 0; }

    /// No line has a visible pin control to claim: the wiring is fixed and unlisted.
    uint8_t fixedPins(MoonModule::FixedPin* /*out*/, uint8_t /*max*/) const override { return 0; }

    /// Open the panels using the panel chain derived from the layout (@xref{opening}).
    const char* open(uint16_t /*width*/, uint16_t /*height*/) override {
        close();
        char board[16];
        std::snprintf(board, sizeof(board), "Pi %s", label_);
        DerivedWall wall;
        if (!resolveWall(wall, owner_->lanes, kParallelMax, board, message_, sizeof(message_))) return message_;
        // The seam opens on the derived wall, so it is placed first and withdrawn on a refusal: a refused wall leaves no geometry behind.
        placed_ = {wall.rows, wall.cols, wall.panelsPerLane, wall.lanes};
        if (const char* why = optionsRefusal(wall, message_, sizeof(message_))) {
            placed_ = {};
            return why;
        }
        if (!openSeam(canvasW_, canvasH_)) {
            placed_ = {};
            // Copied: the seam's text lives in a string its next open rewrites, and the status keeps the pointer.
            const char* why = seamError();
            std::snprintf(message_, sizeof(message_), "%s", why ? why : "the panels would not open");
            return message_;
        }
        open_ = true;
        lastErrors_ = shownErrors_ = 0;   // the seam counts from this open
        stalled_ = false;   // a stall still there at the first tick shows, as the tick compares against this open's state
        // A lane of several panels is not a raster: the layout's lights run panel by panel, so the push reads a second frame they are placed on.
        if (placed_.panelsPerLane > 1 && !canvas_.resize(lights() * 3)) {
            close();
            return "not enough memory for the lane canvas";
        }
        std::snprintf(status_, sizeof(status_), "%ux%u, %u-bit, %s", static_cast<unsigned>(canvasW_), static_cast<unsigned>(canvasH_),
                      static_cast<unsigned>(owner_->bitDepth), label_);
        warnFit(wall);
        return nullptr;
    }

    /// The canvas and the depth, as open() formatted them.
    const char* describe() const MM_NONBLOCKING override { return status_; }

    /// What degrades the running panels, in full, none hiding another: the seam's warning, a light count other than the canvas's, the walk's panel, then failing submits; after a close that did not finish, why.
    const char* warning() const MM_NONBLOCKING override { return (open_ || closeStuck_) && message_[0] ? message_ : nullptr; }

    /// The panels' canvas, one light per pixel.
    size_t lights() const MM_NONBLOCKING override { return open_ ? canvasLights() : 0; }

    /// Hand the frame over, at the global brightness the engine dims by.
    void show(const uint8_t* rgb, uint8_t brightness) MM_NONBLOCKING override {
        applyBrightness(brightness);
        if (canvas_.bytes() == 0) {
            push(rgb);
            return;
        }
        placeOnCanvas(rgb);
        push(canvas_.data());
    }

    /// Publish the frames shown in the last second, and fold failing submits into the warning.
    void tick1s() MM_NONBLOCKING override {
        if (!open_) return;
        const uint16_t fps = framesShown();
        if (fps != lastShown_) {   // a changed value alone re-serializes on the 1 Hz tick
            lastShown_ = fps;
            mm::formatTo(shownStr_, sizeof(shownStr_), "%u fps", fps);
        }
        watchSubmits();
    }

    /// Stop the refresh and darken the panels; a close the seam could not finish leaves its reason as the warning.
    void close() override {
        if (open_) closeSeam();
        open_ = false;
        placed_ = {};
        canvasW_ = canvasH_ = 0;
        canvas_.resize(0);
        shownStr_[0] = '\0';   // a closed panel shows an empty rate
        lastShown_ = 0xFFFF;
        message_[0] = '\0';
        const char* stuck = seamCloseError();
        closeStuck_ = stuck != nullptr;
        if (stuck) std::snprintf(message_, sizeof(message_), "%s", stuck);
        baseLen_ = std::strlen(message_);
    }

    /// The Pi's header, which one HUB75 driver per Pi drives; every Pi output claims this block, so one drives the header at a time.
    LedHwBlock hwBlock() const override { return LedHwBlock::PiHeader; }

protected:
    virtual void appendTimingWarning(detail::Text&) const {}   // GPIO keeps a nonzero PWM pulse on every plane

    /// The frames the panels showed in the last second.
    char shownStr_[16] = "";

    /// The lane canvas is `owner`'s memory, counted in its readout and freed on its release; `label` names the seam in the status and its warnings ("PIO", "GPIO").
    Hub75PiOutput(MoonModule& owner, const char* label) : label_(label), canvas_(owner) {}

    /// Panel rows derived in open(), or the seam's default while closed.
    uint16_t panelRows() const { return placed_.rows ? placed_.rows : Hub75Settings::kPiDefaults.rows; }
    /// Panel columns derived in open(), or the seam's default while closed.
    uint16_t panelCols() const { return placed_.rows ? placed_.cols : Hub75Settings::kPiDefaults.cols; }
    /// Chained panels per lane derived in open(), or the seam's default while closed.
    uint8_t panelsPerLane() const { return placed_.rows ? placed_.panelsPerLane : Hub75Settings::kPiDefaults.panelsPerLane; }
    /// Parallel lanes derived in open(), or the driver's `lanes` while closed.
    uint8_t parallel() const { return placed_.rows ? placed_.lanes : owner_->lanes; }

    /// Fill the options the seam takes: the derived panel chain, the depth and the clock edge.
    template <class Options>
    void fillOptions(Options& o) const {
        o.rows = static_cast<uint8_t>(panelRows());
        o.cols = panelCols();
        o.panelsPerLane = panelsPerLane();
        o.parallel = parallel();
        o.bitDepth = owner_->bitDepth;
        o.blankBefore = owner_->blankBefore;
        o.blankAfter = owner_->blankAfter;
        o.clockFallingEdge = owner_->clockEdgeSel == Hub75Settings::kEdgeFalling;
    }

    /// Why the resolved wall and scan settings cannot open the seam, or null when valid.
    virtual const char* optionsRefusal(const DerivedWall& /*wall*/, char* /*out*/, size_t /*cap*/) const { return nullptr; }
    /// Recompute what the output quotes from the blanking pair the card holds: the duty, as the seam's own pricing takes it.
    virtual void refreshBlanking() = 0;
    /// Add the seam's controls: the depth, the edge and the `shown` rate last.
    virtual void addSeamControls(ControlList& controls) = 0;
    /// Open the seam with the current options and answer the canvas it forms; false when it would not open.
    virtual bool openSeam(uint16_t& width, uint16_t& height) = 0;
    /// Why the seam did not open, or null.
    virtual const char* seamError() const = 0;
    /// What degrades the running seam, or null.
    virtual const char* seamWarning() const = 0;
    /// Why the seam's last close did not finish, or null.
    virtual const char* seamCloseError() const = 0;
    /// Stop the seam and release its engine.
    virtual void closeSeam() = 0;
    /// The frames the seam showed in the last second.
    virtual uint16_t framesShown() const MM_NONBLOCKING = 0;
    /// The submits the seam counted as failed since it opened.
    virtual uint32_t submitErrors() const MM_NONBLOCKING = 0;
    /// Whether a submit has been in flight for longer than the seam allows, so the panels hold their last frame.
    virtual bool seamStalled() const MM_NONBLOCKING = 0;
    /// Hand the seam the global brightness.
    virtual void applyBrightness(uint8_t brightness) MM_NONBLOCKING = 0;
    /// Hand the seam one frame of the canvas.
    virtual void push(const uint8_t* rgb) MM_NONBLOCKING = 0;

private:
    /// The canvas's pixels, one light each, whether or not the panels are open.
    size_t canvasLights() const MM_NONBLOCKING { return static_cast<size_t>(canvasW_) * canvasH_; }

    /// Build the warning, each part whole and joined with "; ": the seam's, a light count other than the canvas's, then the walk's panel.
    void warnFit(const DerivedWall& wall) {
        detail::Text t{message_, sizeof(message_)};
        if (const char* seam = seamWarning()) t.add("%s", seam);
        const uint32_t layoutLights = layer() ? layer()->physicalLightCount() : 0;
        if (layoutLights != lights())
            t.add("%slayout %u lights, panels %u", t.n ? "; " : "", static_cast<unsigned>(layoutLights), static_cast<unsigned>(lights()));
        appendWalkWarning(t, wall);
        appendTimingWarning(t);
        baseLen_ = t.n < sizeof(message_) ? t.n : sizeof(message_) - 1;
    }

    /// Take the blanking pair into what the output quotes and rebuild the warning, which the running submit watch then extends again.
    void applyBlanking() {
        refreshBlanking();
        char board[16];
        std::snprintf(board, sizeof(board), "Pi %s", label_);
        DerivedWall wall;
        if (!resolveWall(wall, owner_->lanes, kParallelMax, board, nullptr, 0)) return;
        message_[0] = '\0';
        warnFit(wall);
        failing_ = stalled_ = false;   // warnFit dropped their text: the next tick appends it again if they still hold
    }

    /// A stalled submit, or failed submits that rose in the last second, join the warning after its other parts, and leave it when they stop; a stall, the graver, shows alone.
    void watchSubmits() MM_NONBLOCKING {
        const uint32_t errors = submitErrors();
        const bool stalled = seamStalled();
        const bool failing = errors != lastErrors_;
        const bool changed = stalled != stalled_ || failing != failing_ || (failing && !stalled && errors != shownErrors_);
        lastErrors_ = errors;
        if (!changed) return;
        stalled_ = stalled;
        failing_ = failing;
        shownErrors_ = errors;
        message_[baseLen_] = '\0';
        const char* sep = baseLen_ ? "; " : "";
        char* at = message_ + baseLen_;
        const size_t room = sizeof(message_) - baseLen_;
        if (stalled) mm::formatTo(at, room, "%sthe %s is stalled: a submit has not returned, and the panels hold their last frame", sep, label_);
        else if (failing) mm::formatTo(at, room, "%sthe %s is failing: %u submits failed since it opened, and the panels may be dark", sep, label_, static_cast<unsigned>(errors));
    }

    /// Copy the corrected frame onto the canvas a panel row at a time: a panel's row is contiguous in both, so each row is one blit (@xref{the-lane-canvas}).
    void placeOnCanvas(const uint8_t* rgb) MM_NONBLOCKING {
        const size_t width = static_cast<size_t>(placed_.cols) * placed_.panelsPerLane;
        const size_t rowBytes = static_cast<size_t>(placed_.cols) * 3;
        const size_t n = canvasLights();   // show() runs while the panels are open, so this is lights() read directly
        for (size_t i = 0; i + placed_.cols <= n; i += placed_.cols) {
            const CanvasPos p = laneCanvasPos(static_cast<uint32_t>(i), placed_.rows, placed_.cols, placed_.panelsPerLane);
            const size_t to = (static_cast<size_t>(p.y) * width + p.x) * 3;
            if (to + rowBytes > canvas_.bytes()) continue;
            std::memcpy(canvas_.data() + to, rgb + i * 3, rowBytes);
        }
    }

    /// The derived wall dimensions as the panels were opened, so a control changed before the reopen moves no row.
    struct Placed {
        uint16_t rows = 0;
        uint16_t cols = 0;
        uint8_t  panelsPerLane = 1;
        uint8_t  lanes = 1;
    };

    const char* label_;   ///< the seam's name in the status line
    bool     open_ = false;
    bool     closeStuck_ = false;   ///< the seam's last close did not finish, and message_ says why
    bool     failing_ = false;   ///< whether submits failed in the last second, and the warning says so
    bool     stalled_ = false;   ///< whether a submit is stalled, and the warning says so
    char     message_[kHub75MessageMax] = "";   ///< the refusal or the running panels' warnings, whole
    size_t   baseLen_ = 0;   ///< the length of the warning's fixed parts, which the failing-submit part follows
    uint16_t canvasW_ = 0;
    uint16_t canvasH_ = 0;
    uint16_t lastShown_ = 0xFFFF;   // 0xFFFF, so the first real 0 still publishes
    uint32_t lastErrors_ = 0;   ///< the failed submits counted at the last tick
    uint32_t shownErrors_ = 0;   ///< the count the warning shows
    char     status_[32] = {};   ///< the canvas and the depth, at most "65535x65535, 8-bit, GPIO"
    Placed   placed_;
    ScratchBuffer<uint8_t> canvas_;   ///< the placed frame of lanes of several panels, empty for one panel per lane, whose lights are already a raster
};

} // namespace mm
