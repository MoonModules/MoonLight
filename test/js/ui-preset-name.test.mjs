// A preset's save popup proposes a name from what the preset holds, and Enter in its name field saves it.
//
// Run: `node --test test/js`.

import { test } from "node:test";
import assert from "node:assert/strict";
import { fnSource } from "./app-source.mjs";

const tree = [
    { name: "Effects", role: "generic", children: [
        { name: "Layer", role: "layer", children: [{ name: "Planes", role: "effect" }, { name: "Mirror", role: "modifier" }] },
        { name: "Layer-2", role: "layer", children: [{ name: "Rain", role: "effect" }] },
    ] },
    { name: "Drivers", role: "generic", children: [
        { name: "FixtureProfiles", role: "generic", userEditable: false }, { name: "Preview", role: "driver", userEditable: false }, { name: "RmtLed", role: "driver" },
    ] },
    { name: "Layouts", role: "generic", children: [{ name: "Cube", role: "layout" }] },
    { name: "Empty", role: "generic", children: [{ name: "Layer-3", role: "layer", children: [] }] },
];

const propose = new Function("findModule", "NAMED_ROLES",
    `${fnSource("proposedPresetName")}; return proposedPresetName;`)(
    (name) => { const find = (ms) => { for (const m of ms) { if (m.name === name) return m; const f = find(m.children || []); if (f) return f; } return null; }; return find(tree); },
    new Set(["effect", "modifier", "layout", "driver"]));

test("a preset is named after its first effect, with the total of effects and modifiers over every layer", () => {
    assert.equal(propose("Effects"), "Planes (3)");
});

test("a layout or driver preset is named after its first layout or driver, past modules that are neither and past prewired ones", () => {
    assert.equal(propose("Layouts"), "Cube");
    assert.equal(propose("Drivers"), "RmtLed");   // the prewired Preview driver is in every Drivers container
});

test("a proposed name keeps to the device's rule: printable ASCII, no . / or backslash", () => {
    tree.push({ name: "Odd", role: "generic", children: [{ name: "Café.v2/x", role: "effect" }] });
    assert.equal(propose("Odd"), "Caf--v2-x");
    tree.pop();
});

test("a container holding nothing to name proposes its own name", () => {
    assert.equal(propose("Empty"), "Empty");
});

// The name field mirrors the device's `name` control, which a state push writes back into it: a proposal shown only in the field was gone on the next push.
test("a proposed name is set on the device's name control, so a state push keeps it", () => {
    assert.ok(fnSource("proposeName").includes('sendControl(control, "name", name)'));
    assert.ok(fnSource("openPadEditor").includes("proposeName(nameIn,"));
    assert.ok(fnSource("openDocumentPopup").includes("proposeName(nameIn,"));
});

test("a control's text field offers no browser autocomplete, and a password field no saved login", () => {
    assert.ok(/el\.autocomplete = el\.type === "password" \? "new-password" : "off"/.test(fnSource("createControl")));
});

test("Enter in a popup's name field presses the button it submits to", () => {
    const popup = fnSource("openSurfacePopup");
    assert.ok(/e\.key === "Enter"[^\n]*submitButton/.test(popup));
    assert.ok(fnSource("openPadEditor").includes("nameIn.submitButton = saveBtn"));
    assert.ok(fnSource("openDocumentPopup").includes("nameIn.submitButton = save"));
});

// A preset is a file, so its pad opens that file in the File Manager's editor, at the path ControlModule stores it.
test("a filled pad's edit button opens its preset file in the shared editor", () => {
    assert.ok(fnSource("openPadEditor").includes("openFileEditor(presetFilePath(item.name))"));
    const path = new Function(`${fnSource("presetFilePath")}; return presetFilePath;`)();
    assert.equal(path("Rainbow"), "/.config/presets/Rainbow.json");
});
