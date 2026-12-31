#pragma once

#include "light/effects/EffectBase.h"

namespace mm {

/// Distance from the center sets a per-column wave phase, so the lit surface ripples like water.
/// @card RipplesEffect.gif
///
/// The effect writes a height across y, so it wants real depth to read as a surface, and a flat layout collapses it to a single row. Its sibling @ref WaterRippleEffect simulates a real wave equation on a plane.
///
/// @attribution David Jupijn
class RipplesEffect : public EffectBase {
public:
    /// Catalog tags: MoonLight origin, a water ripple.
    const char* tags() const override { return "💫🦅🧩"; }
    /// The surface fills a volume, so all three axes are used.
    Dim dimensions() const override { return Dim::D3; }
    /// A column's height is a function of its place and the time, so each device of a wall draws its part of one surface.
    Footprint footprint() const MM_NONBLOCKING override { return Footprint::Region; }

    /// Wave animation rate.
    uint8_t speed = 50;
    /// Wavefront spacing; low is tight rings, high is wide.
    uint8_t interval = 128;

    /// Publish the ripple's speed and its spacing.
    void defineControls() override {
        controls_.addControl("speed", speed, 0, 99);
        controls_.addControl("interval", interval, 1, 254);
    }

    /// Light one pixel per floor column, at the height its wave phase gives.
    void tick() MM_NONBLOCKING override {
        uint8_t* buf = buffer();
        const uint8_t cpl = channelsPerLight();
        // The surface spans the whole picture: its center and its height are the wall's, and the canvas clips each column's light to this device's part.
        const draw::Canvas cv = canvas();
        const Coord3D whole = cv.extent();

        // Every column lights at most one height, so the rest must be cleared.
        std::memset(buf, 0, static_cast<size_t>(nrOfLights()) * cpl);

        // Scaled to the layout's height, so the look holds at any grid size.
        const float rippleInterval = 1.3f * ((255.0f - static_cast<float>(interval)) / 128.0f)
                                     * std::sqrt(static_cast<float>(whole.y));
        if (rippleInterval < 0.01f) return;

        // The phase, one turn every 2π · 6.4 · (100 - speed) ms, as a 32-bit fraction of a turn that wraps where fleet time does: days of milliseconds as a float leave the phase no bits, and their sine is the slowest on a chip with no FPU.
        constexpr float kTurn = 6.2831853f, kWrap = 4294967296.0f;
        const uint32_t turnsPerMs = static_cast<uint32_t>(kWrap / (kTurn * 6.4f * (100.0f - static_cast<float>(speed))));
        const float timeInterval = static_cast<float>(elapsed() * turnsPerMs) * (kTurn / kWrap);

        const float cx = static_cast<float>(whole.x - 1) / 2.0f;
        const float cz = static_cast<float>(whole.z - 1) / 2.0f;
        const Palette& pal = *Palettes::active();
        const uint32_t hueBase = elapsed() / 50u;

        const Coord3D from = cv.from(), to = cv.to();
        for (lengthType wz = from.z; wz < to.z; wz++) {   // this device's columns of the picture's floor
            for (lengthType wx = from.x; wx < to.x; wx++) {
                const float dx = static_cast<float>(wx) - cx;
                const float dz = static_cast<float>(wz) - cz;
                // The distance from the floor's center, scaled to the height.
                const float dist = std::sqrt(dx * dx + dz * dz) / 9.899495f * static_cast<float>(whole.y);
                const float phase = dist / rippleInterval + timeInterval;
                const lengthType wy = static_cast<lengthType>(std::floor(static_cast<float>(whole.y) / 2.0f * (1.0f + std::sin(phase))));
                // Already a wheel index, so it reads straight as a palette index.
                draw::pixel(cv, {wx, wy, wz}, colorFromPalette(pal, static_cast<uint8_t>(hueBase + static_cast<uint32_t>(wx) * 3u + static_cast<uint32_t>(wz) * 7u), 255));
            }
        }
    }
};

} // namespace mm
