#pragma once

#include "light/layouts/LayoutBase.h"
#include "light/layouts/PanelLayout.h"   // the matrix walk, run over the panel grid and inside each panel

namespace mm {

/// An M × N grid of matrix panels, tiled into one large display for a video wall.
/// @card PanelsLayout.gif
///
/// The wiring is two walks, each set on its own: an outer one over the panel grid and an inner one over each panel's lights, as @ref PanelLayout wires one.
///
/// @attribution Boustrophedon, mrcodetastic
///
/// @guide
///
/// ## Reading the panel order off your wall
///
/// Where the data enters sets the start corner: on the right `X++P` goes off, at the bottom `Y++P` goes off. A cable going sideways to the second panel is rows first. A row starting where the last one ended is `snakeP`. `rotateP` turns every second pass of panels 180 degrees.
///
/// @technical
///
/// Both walks are @ref PanelLayout objects: one over the grid of panels, and at each cell one offset by its tile. The panels tile edge to edge into one matrix.
///
/// The per-axis panel controls reach every chain type of the virtual matrix in ESP32-HUB75-MatrixPanel-DMA (`ESP32-VirtualMatrixPanel-I2S-DMA.h`), zigzags included, a test pinning each one. A named wall-pattern select would be a second way to set the same walk, and would stop at 2D.
class PanelsLayout : public LayoutBase {
public:
    /// How many panels across.
    lengthType horizontalPanels = 2;
    /// How many panels down.
    lengthType verticalPanels   = 2;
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
        controls_.addSelect("wiringOrderP", wiringOrderP, PanelLayout::kWiringOptions, PanelLayout::kWiringCount);
        controls_.addControl("X++P",  incXP);
        controls_.addControl("Y++P",  incYP);
        controls_.addControl("snakeP", snakeP);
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

    /// Emit every light's coordinate, in wiring order: a PanelLayout object walks the grid of panels, and at each cell a second one, the panel, is placed offset to its tile.
    void placeLights(const CoordSink& sink) const override {
        LightEmitter e{&sink, lightCount()};
        PanelLayout grid;
        grid.panelWidth = horizontalPanels;
        grid.panelHeight = verticalPanels;
        grid.wiringOrder = wiringOrderP;
        grid.incX = incXP;
        grid.incY = incYP;
        grid.snake = snakeP;
        PanelLayout panel;
        panel.panelWidth = panelWidth;
        panel.panelHeight = panelHeight;
        panel.wiringOrder = wiringOrder;
        panel.incX = incX;
        panel.incY = incY;
        panel.snake = snake;
        // Each cell of the grid walk places one whole panel at its tile; every second pass, counted from where the chain starts, turns 180 degrees when rotateP is set.
        struct Tiler {
            LightEmitter* e;
            const PanelLayout* panel;
            lengthType w, h;
            bool rotate, yx;
            lengthType passesX, passesY;   ///< panels across and down, to count passes from the start corner
            bool incX, incY;
            bool rotated(lengthType px, lengthType py) const {
                const lengthType pass = yx ? (incX ? px : static_cast<lengthType>(passesX - 1 - px))
                                           : (incY ? py : static_cast<lengthType>(passesY - 1 - py));
                return rotate && (pass & 1);
            }
        };
        Tiler tiler{&e, &panel, panelWidth, panelHeight, rotateP, wiringOrderP == 1, horizontalPanels, verticalPanels, incXP, incYP};
        grid.placeLights(CoordSink{[](void* c, nrOfLightsType, lengthType px, lengthType py, lengthType) {
            auto* t = static_cast<Tiler*>(c);
            const lengthType ox = static_cast<lengthType>(px * t->w);
            const lengthType oy = static_cast<lengthType>(py * t->h);
            if (!t->rotated(px, py)) {
                t->e->place(*t->panel, ox, oy);
                return;
            }
            // The panel's own marker is forwarded, so a rotated panel still ends where the driver reads a panel boundary.
            struct Rotator { LightEmitter* e; lengthType ox, oy, w, h; } rot{t->e, ox, oy, t->w, t->h};
            t->panel->placeLights(CoordSink{[](void* rc, nrOfLightsType, lengthType lx, lengthType ly, lengthType lz) {
                auto* r = static_cast<Rotator*>(rc);
                r->e->addLight(static_cast<lengthType>(r->ox + (r->w - 1 - lx)),
                               static_cast<lengthType>(r->oy + (r->h - 1 - ly)), lz);
            }, nullptr, &rot, [](void* rc) { static_cast<Rotator*>(rc)->e->nextPanel(); }});
        }, nullptr, &tiler});
    }

};

} // namespace mm
