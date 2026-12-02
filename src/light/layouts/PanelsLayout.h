#pragma once

#include "light/layouts/LayoutBase.h"
#include "light/layouts/PanelLayout.h"   // the matrix walk, run over the panel grid and inside each panel

namespace mm {

/// An M × N grid of matrix panels, tiled into one large display for a video wall.
/// @card PanelsLayout.gif
///
/// The wiring is two walks, each set on its own: an outer one over the panel grid and an inner one over each panel's lights, as @ref PanelLayout wires one.
///
/// @attribution Boustrophedon
///
/// @technical
///
/// Both walks are @ref PanelLayout objects: one over the grid of panels, and at each cell one offset by its tile. The panels tile edge to edge into one matrix.
class PanelsLayout : public LayoutBase {
public:
    /// Named panel wiring orders across the wall, in option order; custom uses the per-axis outer controls.
    enum Chain : uint8_t {
        kChainCustom,
        kChainTopLeftSerpentine,
        kChainTopRightSerpentine,
        kChainBottomLeftSerpentine,
        kChainBottomRightSerpentine,
        kChainTopLeftRows,
        kChainTopRightRows,
        kChainBottomLeftRows,
        kChainBottomRightRows,
        kChainCount
    };
    /// Display labels for the panel chain patterns.
    static constexpr const char* kChainOptions[kChainCount] = {
        "custom",
        "top-left serpentine",
        "top-right serpentine",
        "bottom-left serpentine",
        "bottom-right serpentine",
        "top-left rows",
        "top-right rows",
        "bottom-left rows",
        "bottom-right rows",
    };

    /// How many panels across.
    lengthType horizontalPanels = 2;
    /// How many panels down.
    lengthType verticalPanels   = 2;
    /// Named panel chain order; custom reveals the per-axis controls below.
    uint8_t    chain            = kChainCustom;
    /// Which axis the panel grid walks first.
    uint8_t    wiringOrderP     = 0;
    /// Whether the panel grid's x counts up.
    bool       incXP            = true;
    /// Whether its y counts up.
    bool       incYP            = true;
    /// Serpentine across the panel grid: alternate panel rows run in reverse.
    bool       snakeP           = false;
    /// Rotate alternate panel passes 180 degrees for flipped chains.
    bool       rotateP          = false;

    /// Each panel's width in lights.
    lengthType panelWidth  = 16;
    /// Each panel's height in lights.
    lengthType panelHeight = 16;
    /// Which axis a panel walks first.
    uint8_t    wiringOrder = 0;
    /// Whether a panel's x counts up.
    bool       incX        = true;
    /// Whether its y counts up.
    bool       incY        = true;
    /// Serpentine inside each panel: alternate lines run in reverse.
    bool       snake       = true;

    /// The controls a user sets on the card.
    void defineLayoutControls() override {
        // The panel grid, the outer walk.
        controls_.addControl("horizontalPanels", horizontalPanels, 1, 32);
        controls_.addControl("verticalPanels",   verticalPanels,   1, 32);
        controls_.addSelect("chain", chain, kChainOptions, kChainCount);
        const bool hideCustom = (chain != kChainCustom);
        const uint8_t firstCustom = controls_.count();
        controls_.addSelect("wiringOrderP", wiringOrderP, PanelLayout::kWiringOptions, PanelLayout::kWiringCount);
        controls_.addControl("X++P",  incXP);
        controls_.addControl("Y++P",  incYP);
        controls_.addControl("snakeP", snakeP);
        for (uint8_t i = firstCustom; i < controls_.count(); i++) controls_.setHidden(i, hideCustom);
        controls_.addControl("rotateP", rotateP);

        // Each panel, the inner walk, its size clamped to what the coordinate type holds.
        controls_.addControl("panelWidth",  panelWidth,  1, 512);
        controls_.addControl("panelHeight", panelHeight, 1, 512);
        controls_.addSelect("wiringOrder", wiringOrder, PanelLayout::kWiringOptions, PanelLayout::kWiringCount);
        controls_.addControl("X++",   incX);
        controls_.addControl("Y++",   incY);
        controls_.addControl("snake", snake);
    }

    /// The catalog tags: 💫, a MoonLight origin.
    const char* tags() const override { return "💫"; }
    /// How many axes this layout places lights on.
    Dim dimensions() const override { return Dim::D2; }

    /// How many lights the current settings place.
    nrOfLightsType lightCount() const override {
        // Widened before the multiply, so an oversized wall clamps rather than wrapping.
        uint32_t panelCount  = static_cast<uint32_t>(horizontalPanels) * static_cast<uint32_t>(verticalPanels);
        uint32_t perPanel    = static_cast<uint32_t>(panelWidth) * static_cast<uint32_t>(panelHeight);
        uint64_t n = static_cast<uint64_t>(panelCount) * perPanel;
        return clampedCount(n);
    }

    /// Emit every light's coordinate, in wiring order, walking panels by the selected chain pattern or custom outer walk and placing each panel at its tile.
    void placeLights(const CoordSink& sink) const override {
        LightEmitter e{&sink, lightCount()};
        PanelLayout panel;
        panel.panelWidth = panelWidth;
        panel.panelHeight = panelHeight;
        panel.wiringOrder = wiringOrder;
        panel.incX = incX;
        panel.incY = incY;
        panel.snake = snake;
        if (chain > kChainCustom && chain < kChainCount) placeNamedChain(e, panel);
        else placeCustomChain(e, panel);
    }

private:
    /// Place one panel at tile `(px, py)`, rotating its emitted coordinates 180 degrees around the tile when `rotated` is set while forwarding panel boundaries.
    void placeTile(LightEmitter& e, const PanelLayout& panel, lengthType px, lengthType py, bool rotated) const {
        const lengthType ox = static_cast<lengthType>(px * panelWidth);
        const lengthType oy = static_cast<lengthType>(py * panelHeight);
        if (!rotated) {
            e.place(panel, ox, oy);
            return;
        }
        struct Rotator { LightEmitter* e; lengthType ox, oy, w, h; };
        Rotator rot{&e, ox, oy, panelWidth, panelHeight};
        panel.placeLights(CoordSink{
            [](void* rc, nrOfLightsType, lengthType lx, lengthType ly, lengthType lz) {
                auto* r = static_cast<Rotator*>(rc);
                r->e->addLight(static_cast<lengthType>(r->ox + (r->w - 1 - lx)),
                               static_cast<lengthType>(r->oy + (r->h - 1 - ly)), lz);
            },
            [](void* rc, nrOfLightsType, lengthType lx, lengthType ly, lengthType lz) {
                auto* r = static_cast<Rotator*>(rc);
                r->e->addGap(static_cast<lengthType>(r->ox + (r->w - 1 - lx)),
                             static_cast<lengthType>(r->oy + (r->h - 1 - ly)), lz);
            },
            &rot,
            [](void* rc) {
                static_cast<Rotator*>(rc)->e->nextPanel();
            }});
    }

    /// Walk panels using one of the named row chain patterns, keying serpentine and rotateP on the wire-order pass index.
    void placeNamedChain(LightEmitter& e, const PanelLayout& panel) const {
        struct ChainSpec { bool fromRight; bool fromBottom; bool serpentine; };
        static constexpr ChainSpec kSpecs[kChainCount - 1] = {
            {false, false, true},   // top-left serpentine
            {true,  false, true},   // top-right serpentine
            {false, true,  true},   // bottom-left serpentine
            {true,  true,  true},   // bottom-right serpentine
            {false, false, false},  // top-left rows
            {true,  false, false},  // top-right rows
            {false, true,  false},  // bottom-left rows
            {true,  true,  false},  // bottom-right rows
        };
        const ChainSpec& spec = kSpecs[chain - 1];
        for (lengthType rowStep = 0; rowStep < verticalPanels; rowStep++) {
            const lengthType py = spec.fromBottom ? static_cast<lengthType>(verticalPanels - 1 - rowStep) : rowStep;
            const bool oddPass = (rowStep & 1) != 0;
            const bool goRight = (spec.serpentine && oddPass) ? spec.fromRight : !spec.fromRight;
            const bool rotated = rotateP && oddPass;
            for (lengthType colStep = 0; colStep < horizontalPanels; colStep++) {
                const lengthType px = goRight ? colStep : static_cast<lengthType>(horizontalPanels - 1 - colStep);
                placeTile(e, panel, px, py, rotated);
            }
        }
    }

    /// Walk panels using the custom per-axis outer walk, rotating odd passes on the outer axis when rotateP is set.
    void placeCustomChain(LightEmitter& e, const PanelLayout& panel) const {
        PanelLayout grid;
        grid.panelWidth = horizontalPanels;
        grid.panelHeight = verticalPanels;
        grid.wiringOrder = wiringOrderP;
        grid.incX = incXP;
        grid.incY = incYP;
        grid.snake = snakeP;
        struct Tiler { const PanelsLayout* self; LightEmitter* e; const PanelLayout* panel; bool yx; };
        Tiler tiler{this, &e, &panel, wiringOrderP == 1};
        grid.placeLights(CoordSink{[](void* c, nrOfLightsType, lengthType px, lengthType py, lengthType) {
            auto* t = static_cast<Tiler*>(c);
            const bool rotated = t->self->rotateP && (((t->yx ? px : py) & 1) != 0);
            t->self->placeTile(*t->e, *t->panel, px, py, rotated);
        }, nullptr, &tiler});
    }

};

} // namespace mm
