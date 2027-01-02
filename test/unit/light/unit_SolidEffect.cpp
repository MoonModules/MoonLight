/// @module SolidEffect

#include "doctest.h"
#include <cstring>
#include <string>
#include "light/layouts/Layouts.h"
#include "light/effects/SolidEffect.h"
#include "light/layouts/GridLayout.h"

namespace {

/// A grid of lights with Solid on it in one color mode.
struct SolidGrid {
    mm::Layouts layouts;
    mm::GridLayout grid;
    mm::Layer layer;
    mm::SolidEffect solid;

    SolidGrid(mm::lengthType w, mm::lengthType h, mm::lengthType d, uint8_t mode) {
        grid.width = w;
        grid.height = h;
        grid.depth = d;
        layouts.addChild(&grid);
        layer.setLayouts(&layouts);
        layer.setChannelsPerLight(3);
        solid.colorMode = mode;
        layer.addChild(&solid);
        layer.applyState();
    }

    /// One frame's color, checked to be on every light.
    mm::RGB frame() {
        layer.tick();
        REQUIRE(layer.buffer().count() > 0);
        const uint8_t* d = layer.buffer().data();
        for (size_t i = 1; i < layer.buffer().count(); i++)
            for (int c = 0; c < 3; c++) CHECK(d[i * 3 + c] == d[c]);
        return mm::RGB{d[0], d[1], d[2]};
    }
};

/// The one color Solid's Palette avg mode fills with, for a palette and a floor.
mm::RGB averageOf(const mm::Palette& palette, uint8_t minRGB) {
    const mm::Palette saved = *mm::Palettes::active();
    mm::Palettes::setActiveDirect(palette);
    SolidGrid g(4, 1, 1, mm::SolidEffect::kColorPaletteAvg);
    g.solid.minRGB = minRGB;
    const mm::RGB average = g.frame();
    mm::Palettes::setActiveDirect(saved);
    return average;
}

}   // namespace

// The Color mode fills every light with the picked color.
TEST_CASE("SolidEffect mode 0 fills the buffer with one uniform color") {
    SolidGrid g(4, 4, 1, mm::SolidEffect::kColorFlat);
    g.solid.color = 0x643219;   // red 100, green 50, blue 25
    const mm::RGB c = g.frame();
    CHECK(g.layer.buffer().count() == 16);
    CHECK(c.r == 100);
    CHECK(c.g == 50);
    CHECK(c.b == 25);
}

// At full whiteness every light shows the white of the temperature alone, whatever the color: warm at 3,000 K, cold at 6,500 K.
TEST_CASE("SolidEffect at full whiteness fills with the white of its temperature") {
    SolidGrid g(3, 1, 1, mm::SolidEffect::kColorFlat);
    g.solid.whiteness = 255;
    g.solid.temperature = 3000;
    const mm::RGB warm = g.frame();
    CHECK(warm.r == 255); CHECK(warm.g == 180); CHECK(warm.b == 107);
    g.solid.temperature = 6500;
    const mm::RGB cold = g.frame();
    CHECK(cold.r == 255); CHECK(cold.g == 249); CHECK(cold.b == 253);
}

// The effect runs at a degenerate 0x0x0 grid and at every color mode without crashing.
TEST_CASE("SolidEffect survives a 0x0x0 grid across all color modes") {
    SolidGrid g(0, 0, 0, mm::SolidEffect::kColorFlat);
    for (uint8_t mode = 0; mode < mm::SolidEffect::kColorModeCount; mode++) {
        g.solid.colorMode = mode;
        g.layer.applyState();
        g.layer.tick();  // must not crash on an empty grid
    }
    CHECK(true);
}

// The card shows the mode first, under it the one control that mode reads, the color or the floor, and then the white blended into either.
TEST_CASE("SolidEffect shows each color mode's own controls, the mode first") {
    mm::SolidEffect solid;
    const auto shown = [&](uint8_t mode) {
        solid.colorMode = mode;
        solid.rebuildControls();
        std::string names;
        for (uint8_t i = 0; i < solid.controls().count(); i++)
            if (!solid.controls()[i].hidden) names += std::string(solid.controls()[i].name) + " ";
        return names;
    };
    CHECK(shown(mm::SolidEffect::kColorFlat) == "colorMode color whiteness temperature ");
    CHECK(shown(mm::SolidEffect::kColorPaletteAvg) == "colorMode minRGB whiteness temperature ");
}

// Whiteness fades the color toward the white of the temperature: none of it at 0, all of it at 255, and halfway each channel sits between the two.
TEST_CASE("SolidEffect blends its color toward the white by whiteness") {
    SolidGrid g(3, 1, 1, mm::SolidEffect::kColorFlat);
    g.solid.color = 0x0000C8;        // blue 200
    g.solid.temperature = 3000;      // white 255, 180, 107
    g.solid.whiteness = 0;
    const mm::RGB none = g.frame();
    CHECK(none.r == 0); CHECK(none.g == 0); CHECK(none.b == 200);
    g.solid.whiteness = 255;
    const mm::RGB all = g.frame();
    CHECK(all.r == 255); CHECK(all.g == 180); CHECK(all.b == 107);
    g.solid.whiteness = 128;
    const mm::RGB half = g.frame();
    CHECK(half.r == 128); CHECK(half.g == 90);
    CHECK(half.b > 107); CHECK(half.b < 200);   // blue falls from the color's toward the white's
}

// The white blends into the palette's average as it does into a picked color.
TEST_CASE("SolidEffect blends white into the palette average") {
    mm::Palette red;
    for (uint8_t i = 0; i < mm::Palette::kEntries; i++) red.entry[i] = mm::RGB{200, 0, 0};
    const mm::Palette saved = *mm::Palettes::active();
    mm::Palettes::setActiveDirect(red);
    SolidGrid g(3, 1, 1, mm::SolidEffect::kColorPaletteAvg);
    g.solid.temperature = 3000;
    const mm::RGB plain = g.frame();
    g.solid.whiteness = 255;
    const mm::RGB white = g.frame();
    mm::Palettes::setActiveDirect(saved);
    CHECK(plain.r >= 199); CHECK(plain.g == 0); CHECK(plain.b == 0);   // the palette lookup rounds a flat 200 down by one
    CHECK(white.r == 255); CHECK(white.g == 180); CHECK(white.b == 107);
}

// Solid's color is one control the UI offers as a color picker: a number field flagged as a color, 0xRRGGBB, which fills every light with its three channels.
TEST_CASE("SolidEffect's color is one color-picker control") {
    mm::SolidEffect solid;
    solid.rebuildControls();
    bool found = false;
    for (uint8_t i = 0; i < solid.controls().count(); i++) {
        const auto& c = solid.controls()[i];
        if (std::strcmp(c.name, "color") != 0) continue;
        found = true;
        CHECK(c.color);
        CHECK(c.numberField);
        CHECK(c.min == 0);
        CHECK(c.max == 0xFFFFFF);
    }
    CHECK(found);
}

// The floor drops the palette's dark entries from the average: a palette that is mostly black averages dark, and its lit entries alone average to their own color.
TEST_CASE("SolidEffect's palette average leaves out entries under minRGB") {
    mm::Palette half;   // red on the first eight entries, black on the rest
    for (uint8_t i = 0; i < mm::Palette::kEntries; i++) half.entry[i] = i < 8 ? mm::RGB{200, 0, 0} : mm::RGB{0, 0, 0};
    const mm::RGB withBlack = averageOf(half, 0);
    const mm::RGB lit = averageOf(half, 150);
    CHECK(lit.r > withBlack.r);   // the average of the lit entries alone is brighter
    CHECK(lit.r >= 150);
    CHECK(lit.g == 0);
    CHECK(lit.b == 0);
}

// A floor above every entry of the palette counts them all, so the lights stay lit.
TEST_CASE("SolidEffect averages the whole palette when the floor would drop every entry") {
    mm::Palette dim;
    for (uint8_t i = 0; i < mm::Palette::kEntries; i++) dim.entry[i] = mm::RGB{40, 0, 0};
    const mm::RGB all = averageOf(dim, 0), floored = averageOf(dim, 255);
    CHECK(floored.r > 0);
    CHECK(floored.r == all.r);
}
