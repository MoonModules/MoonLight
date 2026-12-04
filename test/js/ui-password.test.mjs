// A password reaches the page as a fixed mask, a Password control's and a list field's alike: the mask is the placeholder and the field stays the user's.
//
// Run: `node --test test/js`.

import { test } from "node:test";
import assert from "node:assert/strict";
import { src, fnSource } from "./app-source.mjs";

test("a password control puts the server's mask in the placeholder and leaves the field empty", () => {
    const control = fnSource("createControl");
    const at = control.indexOf('case "password": {');
    assert.notEqual(at, -1);
    const body = control.slice(at, control.indexOf("break;", at));
    assert.ok(body.includes("input.placeholder = passwordPlaceholder(ctrl.value)"));
    assert.ok(!body.includes("input.value ="), "the field starts empty");
    // A list row's password field is drawn by createControl itself, so the one case serves both.
    assert.ok(fnSource("fillEditableListDetail").includes("createControl(rowMid, null, ctrl, write)"));
});

test("a patch refreshes a password's placeholder and never overwrites what was typed", () => {
    const at = src.lastIndexOf('case "password": {');
    const body = src.slice(at, src.indexOf("break;", at));
    assert.ok(body.includes("input.placeholder = passwordPlaceholder(ctrl.value)"));
    assert.ok(!body.includes("input.value"));
});

// The page sets ctrl.value to the typed text after a send, so the placeholder shows only whether one is stored: the mask, whatever the text.
test("a password placeholder is the fixed mask when a password is stored and empty when none is, whatever was typed", () => {
    const passwordPlaceholder = new Function(`${fnSource("passwordPlaceholder")} return passwordPlaceholder;`)();
    assert.equal(passwordPlaceholder("********"), "********");
    assert.equal(passwordPlaceholder("typed-secret"), "********");
    assert.equal(passwordPlaceholder(""), "");
});

test("the page has no decoder for an obfuscated password", () => {
    assert.ok(!src.includes("decodePassword"));
});

test("the hold-to-peek eye shows the typed text while pressed and masks it on release", () => {
    const listeners = {};
    const peek = { addEventListener(name, fn) { listeners[name] = fn; } };
    const peekButton = new Function("document", `${fnSource("peekButton")} return peekButton;`)({ createElement: () => peek });
    const input = { type: "password", value: "typed" };
    peekButton(input);
    listeners.mousedown();
    assert.equal(input.type, "text");
    assert.equal(input.value, "typed");
    listeners.mouseup();
    assert.equal(input.type, "password");
    assert.equal(input.value, "typed");
});
