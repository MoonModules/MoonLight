// A control above the reader's mode keeps its value when the mode drops; one holding a value other than its type's default shows read-only, so the lower mode sees it.
//
// Run: `node --test test/js`.

import { test } from "node:test";
import assert from "node:assert/strict";
import { fnSource } from "./app-source.mjs";

// The render decision over a stubbed page: the reader's mode and the types' defaults.
const page = (mode, defaults) => new Function("mode", "defaults", `
    const uiMode = () => mode;
    const defaultFor = (type, name, ctrl) => (ctrl && ctrl.default !== undefined) ? ctrl.default : defaults[name];
    ${fnSource("controlValuesEqual")}
    ${fnSource("controlHeld")}
    ${fnSource("heldText")}
    ${fnSource("controlRendersGenerically")}
    return { controlHeld, heldText, controlRendersGenerically };
`)(mode, defaults);

const mod = { name: "Drivers", type: "Drivers" };
const relayPins = (value) => ({ name: "relayPins", type: "text", minMode: 1, value });
const multicore = (value) => ({ name: "multicore", type: "bool", minMode: 1, value });
const loopbackTxPin = (value) => ({ name: "loopbackTxPin", type: "pin", minMode: 2, value });
const defaults = { relayPins: "", multicore: true, loopbackTxPin: 255 };

test("in user mode an expert control at its default stays out of sight, and one set away from it shows held", () => {
    const g = page(0, defaults);
    assert.equal(g.controlRendersGenerically(mod, relayPins("")), false);
    assert.equal(g.controlRendersGenerically(mod, relayPins("12")), true);
    assert.equal(g.controlHeld(mod, relayPins("12")), true);
    assert.equal(g.controlRendersGenerically(mod, multicore(true)), false);
    assert.equal(g.controlRendersGenerically(mod, multicore(false)), true);
});

test("in its own mode a control renders editable, the one way it shows there", () => {
    const g = page(1, defaults);
    assert.equal(g.controlRendersGenerically(mod, relayPins("")), true);
    assert.equal(g.controlHeld(mod, relayPins("12")), false);
});

test("expert mode shows a developer control held only when it is set away from its default", () => {
    const g = page(1, defaults);
    assert.equal(g.controlRendersGenerically(mod, loopbackTxPin(255)), false);
    assert.equal(g.controlHeld(mod, loopbackTxPin(4)), true);
});

test("a hidden control stays hidden, held or not", () => {
    assert.equal(page(0, defaults).controlRendersGenerically(mod, { ...relayPins("12"), hidden: true }), false);
});

test("a readout stays out of the held rows: holding takes a default to differ from", () => {
    const g = page(0, defaults);
    assert.equal(g.controlHeld(mod, { name: "txPower", type: "display-int", minMode: 1, value: 20 }), false);
});

test("a held value reads as the reader reads it: a choice by its option, a switch as on or off, a number with its unit", () => {
    const g = page(0, defaults);
    assert.equal(g.heldText({ type: "select", options: ["none", "90", "180"], value: 2 }), "180");
    assert.equal(g.heldText({ type: "bool", value: false }), "off");
    assert.equal(g.heldText({ type: "uint16", value: 60, unit: "mA" }), "60 mA");
    assert.equal(g.heldText({ type: "select", options: ["0", "90"], value: 1, unit: "°" }), "90 °");
    assert.equal(g.heldText({ type: "text", value: "12,13" }), "12,13");
});
