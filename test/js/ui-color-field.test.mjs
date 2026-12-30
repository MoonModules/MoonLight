// A color field shows a color number as the browser's color picker reads it, and the live patch keeps it that way.
//
// Run: `node --test test/js`.

import { test } from "node:test";
import assert from "node:assert/strict";
import { src, fnSource } from "./app-source.mjs";

const f = new Function(`
    ${fnSource("numberFieldText")}
    ${fnSource("numberFieldValue")}
    return { numberFieldText, numberFieldValue };
`)();

const colorInput = (value = "") => ({ dataset: { color: "1" }, value });

test("a color field shows 0xB60F62 as #b60f62, and black with all six digits", () => {
    assert.equal(f.numberFieldText(colorInput(), 0xB60F62), "#b60f62");
    assert.equal(f.numberFieldText(colorInput(), 0), "#000000");
    assert.equal(f.numberFieldText(colorInput(), 255), "#0000ff");
});

test("a color field reads the picker's #rrggbb back as the same number", () => {
    for (const n of [0, 255, 0xB60F62, 0xFFFFFF]) assert.equal(f.numberFieldValue(colorInput(f.numberFieldText(colorInput(), n))), n);
});

test("a color field reads a typed color, its # typed or left out, and holds no value until all six digits are there", () => {
    for (const typed of ["#b60f62", "b60f62", " B60F62 "]) assert.equal(f.numberFieldValue(colorInput(typed)), 0xB60F62, typed);
    for (const typed of ["", "#", "#b60", "b60f6", "#b60f62a", "zzzzzz"]) assert.ok(Number.isNaN(f.numberFieldValue(colorInput(typed))), typed);
});

const hsv = new Function(`
    ${fnSource("rgbToHsv")}
    ${fnSource("hsvToRgb")}
    return { rgbToHsv, hsvToRgb };
`)();

test("the wheel's hue, saturation and value give back the color they came from", () => {
    for (const n of [0, 0xFFFFFF, 0xFF0000, 0x00FF00, 0x0000FF, 0xB60F62, 0x123456, 0x808080, 0x010203]) {
        const c = hsv.rgbToHsv(n);
        assert.equal(hsv.hsvToRgb(c.h, c.s, c.v), n, n.toString(16));
    }
    assert.deepEqual(hsv.rgbToHsv(0xFF0000), { h: 0, s: 1, v: 1 });
    assert.equal(hsv.rgbToHsv(0x00FF00).h, 120);
    assert.equal(hsv.rgbToHsv(0x0000FF).h, 240);
    assert.equal(hsv.hsvToRgb(60, 1, 1), 0xFFFF00);
});

test("a color control is drawn in the card: the palette trigger over a wheel, a value slider, a pipette and the hex field the live patch finds", () => {
    const control = fnSource("buildColorControl");
    assert.match(control, /make\("button", "palette-trigger"\)/);
    assert.match(control, /hex\.dataset\.color = "1"; hex\.dataset\.mid = moduleName; hex\.dataset\.key = ctrl\.name;/);
    assert.match(control, /hex\._redraw = follow;/);
    // Leaving the field sends the color it shows: a digit typed past a whole color cancels that color's write, and the swatch already shows it.
    assert.match(control, /hex\.addEventListener\("change", \(\) => \{ hex\.value = numberFieldText\(hex, shown\); cancelSend\(key\); write\(ctrl\.name, shown\); \}\);/);
    // The pipette uses the browser's EyeDropper where it has one, and the system's color picker elsewhere.
    assert.match(control, /if \(window\.EyeDropper\)/);
    assert.match(control, /if \(system\.showPicker\) system\.showPicker\(\); else system\.click\(\);/);
    // While the panel is open a field of it holds focus, which holds the card's rebuild as an open select does.
    assert.match(control, /value\.focus\(\{ preventScroll: true \}\)/);
    const at = src.indexOf("if (ctrl.color && isNumericType) {");
    assert.ok(at > 0 && at < src.indexOf("} else if (ctrl.numberField && isNumericType) {"));
});
