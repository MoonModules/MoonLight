#pragma once

#include "light/effects/EffectBase.h"

namespace mm {

/// Axis-aligned planes sweep in sync, where red, green and blue name the x, y and z axis.
/// @card LinesEffect.gif
///
/// A test pattern for verifying a preview's axis orientation. The `lines` mode sweeps a plane along each axis, and the `panel dots` mode shows a static panel-mapping aid where each panel lights one more dot than the last.
class LinesEffect : public EffectBase {
public:
    /// Catalog tags for the visual catalog.
    const char* tags() const override { return "💫🧩"; }
    /// All three planes need all three axes.
    Dim dimensions() const override { return Dim::D3; }
    /// A plane's place is a function of time alone, so each device draws where the wall's planes cross its own lights.
    Footprint footprint() const MM_NONBLOCKING override { return Footprint::Region; }

    /// The sweep's axis choices, in option order.
    enum Axis : uint8_t { kAxisAll, kAxisX, kAxisY, kAxisZ, kAxisCount };
    /// The two display modes, in option order.
    enum Mode : uint8_t { kModeLines, kModePanelDots, kModeCount };

    /// Sweep speed in BPM, in `lines` mode.
    uint8_t speed = 30;
    /// Which plane sweeps: all, x, y or z, in `lines` mode.
    uint8_t axis  = kAxisAll;
    /// Sweep the planes, or show the static panel dots.
    uint8_t mode  = kModeLines;
    /// The panel width the dots walk, in `panel dots` mode.
    uint8_t panelW = 16;
    /// The panel height the dots walk, in `panel dots` mode.
    uint8_t panelH = 16;

    /// Publish the sweep, the axis and the panel geometry, hiding whichever mode is inactive.
    void defineControls() override {
        static constexpr const char* kAxisOptions[] = {"all", "x (red)", "y (green)", "z (blue)"};
        static constexpr const char* kModeOptions[] = {"lines", "panel dots"};
        controls_.addSelect("mode", mode, kModeOptions, kModeCount);
        // defineControls reruns on every control change, so toggling `mode` re-hides these.
        const bool dots = (mode == kModePanelDots);
        controls_.addControl("speed", speed, 1, 240);
        controls_.setHidden(controls_.count() - 1, dots);          // lines only
        controls_.addSelect("axis", axis, kAxisOptions, kAxisCount);
        controls_.setHidden(controls_.count() - 1, dots);          // lines only
        controls_.addControl("panelW", panelW, 1, 64);
        controls_.setHidden(controls_.count() - 1, !dots);         // panel dots only
        controls_.addControl("panelH", panelH, 1, 64);
        controls_.setHidden(controls_.count() - 1, !dots);         // panel dots only
    }

    /// Sweep the three planes, or draw the panel dots when that mode is chosen.
    void tick() MM_NONBLOCKING override {
        uint8_t* buf = buffer();

        // A zero in any dimension leaves a null buffer, so guard before the clear below.
        if (!buf) return;

        memset(buf, 0, static_cast<size_t>(nrOfLights()) * channelsPerLight());
        const draw::Canvas cv = canvas();
        if (mode == kModePanelDots) { panelDots(cv); return; }

        // A sawtooth over the full range, kept wide against an overflow.
        const uint32_t period = 60000u / static_cast<uint32_t>(speed ? speed : 1);
        const uint16_t beat   = static_cast<uint16_t>(
            (static_cast<uint64_t>(elapsed() % period) * 65535u) / period
        );

        // Each plane sweeps the whole picture along its axis, a box one light thin that the canvas clips to this device's part.
        const Coord3D whole = cv.extent();
        const Coord3D last{static_cast<lengthType>(whole.x - 1), static_cast<lengthType>(whole.y - 1), static_cast<lengthType>(whole.z - 1)};
        // Bucketed so the sweep reaches the last index, where the textbook form falls one short.
        const auto sweepIndex = [&](lengthType n) { return static_cast<lengthType>(static_cast<uint32_t>(beat) * static_cast<uint32_t>(n) / 65536u); };
        const Coord3D at{sweepIndex(whole.x), sweepIndex(whole.y), sweepIndex(whole.z)};

        // Red sweeps along x, left to right.
        if (whole.x > 1 && (axis == kAxisAll || axis == kAxisX)) draw::fillBox(cv, {at.x, 0, 0}, {at.x, last.y, last.z}, RGB{255, 0, 0});

        // Green sweeps along y, top to bottom.
        if (whole.y > 1 && (axis == kAxisAll || axis == kAxisY)) draw::fillBox(cv, {0, at.y, 0}, {last.x, at.y, last.z}, RGB{0, 255, 0});

        // Blue sweeps along z, front to back, on a volume.
        if (whole.z > 1 && (axis == kAxisAll || axis == kAxisZ)) draw::fillBox(cv, {0, 0, at.z}, {last.x, last.y, at.z}, RGB{0, 0, 255});
    }

private:
    /// The mapping aid: each panel-sized block of this device lights one more dot than the last, readable straight off a wall.
    void panelDots(const draw::Canvas& cv) const {
        const lengthType w = cv.dims.x, h = cv.dims.y;
        const lengthType pw = panelW ? panelW : 1;
        const lengthType ph = panelH ? panelH : 1;
        const lengthType panelsPerRow = (w + pw - 1) / pw;
        for (lengthType py = 0; py < h; py += ph) {
            for (lengthType px = 0; px < w; px += pw) {
                const lengthType dots = (py / ph) * panelsPerRow + (px / pw) + 1;   // the first panel shows one dot
                const lengthType run = std::min({dots, pw, static_cast<lengthType>(w - px)});
                // White, for the clearest read, by index: the dots count this device's own panels.
                for (lengthType i = 0; i < run; i++) draw::pixel(cv, static_cast<size_t>(py) * w + px + i, RGB{255, 255, 255});
            }
        }
    }
};

} // namespace mm
