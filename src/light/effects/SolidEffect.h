#pragma once

#include "core/util/math16.h"                 // isqrt: the average
#include "light/effects/LightEffectBase.h"   // frame() once a frame, light() once a light

#include <cstring>   // std::memcmp: has the palette changed

namespace mm {

/// One color on every light, in three modes: a color picked on a color wheel, a white by its color temperature, or the palette's one average color.
/// @card SolidEffect.gif
///
/// How bright it shows is the layer's `opacity` and the global brightness, as for every effect. The palette spread across the lights is the Gradient effect.
///
/// @technical
///
/// A frame is one color, which `tick()` writes as a fill: a clear rather than a shader pass, at half the time a light on a 64x64 panel.
///
/// ## White is a color, and the driver picks the LEDs
///
/// The White mode fills with the color of a blackbody at `temperature`, warm at 2,700 K and cold at 6,500 K, through `kelvinToRgb`. A layer holds red, green and blue, so on a light with a white LED the driver's `whiteMode` moves the neutral share of any color onto it.
///
/// ## The palette's average
///
/// The RMS average of the palette's entries that reach `minRGB`, which a plain mean would darken, worked out again when the palette or the floor changes. A floor above every entry counts them all, so the lights stay lit.
class SolidEffect : public LightEffectBase<SolidEffect> {
public:
    /// Catalog tags: MoonLight origin, SuperSync, and a reference effect.
    const char* tags() const override { return "💫🧩⭐"; }

    /// The Color mode's color, as 0xRRGGBB.
    int32_t color = 0xB60F62;
    /// The White mode's color temperature, warm low and cold high.
    uint16_t temperature = 2700;
    /// Which of the three color modes fills the layer.
    uint8_t colorMode = kColorFlat;
    /// The average skips palette entries darker than this on every channel.
    uint8_t minRGB = 10;

    static constexpr const char* kColorModeOptions[] = {"Color", "White", "Palette avg"};
    /// The color modes, in option order, ending with how many the select offers.
    enum ColorMode : uint8_t { kColorFlat, kColorWhite, kColorPaletteAvg, kColorModeCount };

    /// Publish the mode first, then the one control that mode reads: the color, the temperature or the floor.
    void defineControls() override {
        controls_.addSelect("colorMode", colorMode, kColorModeOptions, kColorModeCount);
        // defineControls reruns on every control change, so picking a mode shows its own control.
        controls_.addControl("color", color, 0, 0xFFFFFF);
        controls_.setColorField(controls_.count() - 1);
        controls_.setHidden(controls_.count() - 1, colorMode != kColorFlat);
        controls_.addControl("temperature", temperature, kKelvinMin, kKelvinMax);
        controls_.setUnit(controls_.count() - 1, "K");
        controls_.setHidden(controls_.count() - 1, colorMode != kColorWhite);
        controls_.addControl("minRGB", minRGB, 0, 255);
        controls_.setHidden(controls_.count() - 1, colorMode != kColorPaletteAvg);
    }

    /// What every light of a frame reads: the one color.
    struct Frame { RGB color; };

    /// Pick the frame's color by the mode: @xref{white-is-a-color-and-the-driver-picks-the-leds}.
    Frame frame() MM_NONBLOCKING {
        if (colorMode == kColorFlat) return {RGB{static_cast<uint8_t>(color >> 16), static_cast<uint8_t>(color >> 8), static_cast<uint8_t>(color)}};
        if (colorMode == kColorWhite) return {kelvinToRgb(temperature)};
        return {average()};
    }

    /// Write the frame's color as a fill.
    void tick() MM_NONBLOCKING override { draw::fill(canvas(), frame().color); }

    /// One light's color: the frame's.
    static RGB light(Coord3D, const Frame& f) MM_NONBLOCKING { return f.color; }

private:
    Palette builtFrom_{};        ///< the palette the average was worked out from
    RGB average_{};              ///< the RMS average of its entries that reach the floor
    uint8_t builtMinRGB_ = 0;    ///< the floor it was worked out with
    bool built_ = false;         ///< whether it holds anything yet

    /// The palette's average, worked out again when the palette or the floor changed: @xref{the-palettes-average}.
    RGB average() MM_NONBLOCKING {
        const Palette& pal = *Palettes::active();
        if (built_ && builtMinRGB_ == minRGB && std::memcmp(pal.entry, builtFrom_.entry, sizeof(pal.entry)) == 0) return average_;
        builtFrom_ = pal;
        builtMinRGB_ = minRGB;
        built_ = true;
        uint32_t sum[3] = {0, 0, 0}, n = 0;
        // Two passes at most: the entries that reach the floor, then every entry when the floor leaves none.
        for (uint8_t floor = minRGB; n == 0; floor = 0)
            for (uint32_t i = 0; i < 256; i++) {
                const RGB e = colorFromPalette(pal, static_cast<uint8_t>(i));
                if (!reachesFloor(e, floor)) continue;
                sum[0] += static_cast<uint32_t>(e.r) * e.r;
                sum[1] += static_cast<uint32_t>(e.g) * e.g;
                sum[2] += static_cast<uint32_t>(e.b) * e.b;
                n++;
            }
        average_ = RGB{static_cast<uint8_t>(isqrt(sum[0] / n)), static_cast<uint8_t>(isqrt(sum[1] / n)), static_cast<uint8_t>(isqrt(sum[2] / n))};
        return average_;
    }
};

} // namespace mm
