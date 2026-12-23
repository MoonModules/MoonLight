// A full renderCards() rebuilds the module DOM, so it destroys an open native select or a field
// being typed into, the control disappears from under the cursor mid-click.
//
// Both re-render triggers must therefore check `userIsEditing()` first: the /api/types arrival, and
// the WebSocket FULL STATE. The WS one is what users actually hit, because a full state is sent on
// every (re)connect, a browser under load on a big layout reconnects repeatedly, and a dropdown
// becomes impossible to select before it vanishes. Reported on Discord (2026-08-25): "every time I
// get near the option it disappears", and still present after disabling the preview, which is what
// ruled out preview cost as the cause.
//
// app.js is a browser script rather than a module, so this pins the contract by reading the source:
// every renderCards() call on a state-arrival path is guarded. A behavioural test would need a DOM.
//
// Run: `node --test "test/js/**/*.test.mjs"`.

import { test } from "node:test";
import assert from "node:assert/strict";
import { readFileSync } from "node:fs";
import { fileURLToPath } from "node:url";
import { dirname, join } from "node:path";
import { fnSource } from "./app-source.mjs";

const ROOT = join(dirname(fileURLToPath(import.meta.url)), "..", "..");
const app = readFileSync(join(ROOT, "src", "ui", "app.js"), "utf8");

test("the editing guard lives in exactly one place", () => {
    const defs = app.match(/function userIsEditing\s*\(/g) || [];
    assert.equal(defs.length, 1, "userIsEditing must have one home, not be re-implemented per caller");
    // The predicate must cover all three interaction shapes a rebuild would destroy.
    const body = app.slice(app.indexOf("function userIsEditing"));
    for (const shape of ["input, textarea", 'select[data-open="true"]', "getSelection()"]) {
        assert.ok(body.includes(shape), `userIsEditing must consider ${shape}`);
    }
});

// A press on a switch leaves focus on its checkbox. Counted as editing, it parked the Stats card on its old structure after consent went on, so the charts stayed empty until focus moved.
test("a focused switch or segment is not an edit, a focused text field is", () => {
    const guard = (el) => new Function("document", "window", `${fnSource("userIsEditing")}; return userIsEditing();`)(
        { activeElement: el, querySelector: () => null }, { getSelection: () => null });
    const matchesFor = (tag, type) => (sel) => {
        if (sel === "input, textarea") return tag === "input" || tag === "textarea";
        if (sel === '[type="checkbox"], [type="radio"]') return type === "checkbox" || type === "radio";
        return false;
    };
    const el = (tag, type) => ({ matches: matchesFor(tag, type), closest: () => null });
    assert.equal(guard(el("input", "checkbox")), false);
    assert.equal(guard(el("input", "radio")), false);
    assert.equal(guard(el("input", "text")), true);
    assert.equal(guard(el("textarea", "")), true);
});

// A select keeps focus after its pick. Counted by focus, the redraw a pick caused waited until focus moved: "change an effect and the front end doesn't re-render until I refocus elsewhere" (Discord, 2026-12-12).
test("a focused select with its popup closed is not an edit, one with its popup open is", () => {
    const guard = (open) => new Function("document", "window", `${fnSource("userIsEditing")}; return userIsEditing();`)(
        { activeElement: { matches: () => false, closest: (q) => (q === "select" ? {} : null) },
          querySelector: (q) => (open && q === 'select[data-open="true"]' ? {} : null) },
        { getSelection: () => null });
    assert.equal(guard(false), false, "a pick leaves focus on the select, and the redraw it caused must not wait");
    assert.equal(guard(true), true, "a rebuild under an open popup snaps the menu shut");
});

test("every select on the page is marked open from its press, focus or opening key until a pick, Escape or focus change closes it", () => {
    const listeners = {};
    const doc = { addEventListener: (name, fn, capture) => { assert.equal(capture, true, `${name} runs in the capture phase`); listeners[name] = fn; } };
    new Function(`${fnSource("trackOpenSelects")}; return trackOpenSelects;`)()(doc);
    const select = { dataset: {} };
    const on = (name) => listeners[name]({ target: { closest: (q) => (q === "select" ? select : null) } });
    on("pointerdown"); assert.equal(select.dataset.open, "true");
    on("change");      assert.equal(select.dataset.open, "false", "a pick closes the popup while focus stays");
    on("focusin");     assert.equal(select.dataset.open, "true");
    on("focusout");    assert.equal(select.dataset.open, "false");
    const key = (k) => listeners.keydown({ key: k, target: { closest: (q) => (q === "select" ? select : null) } });
    key(" ");                 assert.equal(select.dataset.open, "true", "Space opens a focused select's popup");
    key("Escape");            assert.equal(select.dataset.open, "false", "Escape closes it with the value as it was");
    key("ArrowDown");         assert.equal(select.dataset.open, "true", "an arrow opens it on macOS");
    on("change");             assert.equal(select.dataset.open, "false", "where an arrow steps the value instead, its change clears the mark");
    const field = { dataset: {} };
    listeners.pointerdown({ target: { closest: () => null, dataset: field.dataset } });
    assert.equal(field.dataset.open, undefined, "only a select is marked");
    assert.ok(app.includes("trackOpenSelects(document);"), "the page installs the tracking once");
});

test("a rebuild gives a focused select's focus to its successor, marked closed, so the next arrow steps it", () => {
    const select = (mid, key) => ({ dataset: { mid, key }, matches: (q) => q === "select[data-mid]", focus() { doc.activeElement = this; this.dataset.open = "true"; } });
    const old = select("Drivers", "fixture");
    const doc = { activeElement: old, nodes: [], querySelectorAll() { return this.nodes; } };
    const withSelectFocus = new Function("document", `${fnSource("withSelectFocus")}; return withSelectFocus;`)(doc);
    const fresh = select("Drivers", "fixture");
    withSelectFocus(() => { doc.activeElement = null; doc.nodes = [select("Drivers", "curve"), fresh]; });
    assert.equal(doc.activeElement, fresh, "the select with the same module and control takes focus");
    assert.equal(fresh.dataset.open, "false", "a step is no open popup, so the next redraw still runs");
    const field = { dataset: {}, matches: () => false };
    doc.activeElement = field;
    withSelectFocus(() => { doc.nodes = [select("Drivers", "fixture")]; });
    assert.equal(doc.activeElement, field, "focus elsewhere stays where it is");
    assert.ok(app.includes('if (e.key === "Escape" && e.target.matches?.("select")) renderIfDeferred();'), "Escape runs a redraw a closed popup deferred");
    assert.ok(app.includes("function renderCards() { withSelectFocus(buildCards); }"), "every rebuild of the cards hands the focus over");
});

test("the WebSocket full state does not rebuild the DOM while the user is interacting", () => {
    // The handler stores `state` then decides whether to re-render; the guard must sit between.
    const i = app.indexOf("if (!Array.isArray(data.modules)) return;");
    assert.ok(i > 0, "WS full-state handler not found, this test needs updating");
    const handler = app.slice(i, i + 1200);
    const guardAt = handler.indexOf("userIsEditing()");
    const renderAt = handler.indexOf("renderStructure()");
    assert.ok(guardAt > 0, "the WS full state must check userIsEditing() before rebuilding");
    assert.ok(renderAt > 0, "the WS full state renders through renderStructure()");
    assert.ok(guardAt < renderAt, "the guard must precede the render, or the DOM is already gone");
    const fn = app.slice(app.indexOf("function renderStructure"));
    assert.ok(fn.slice(0, fn.indexOf("\n}\n")).includes("renderCards()"), "renderStructure must rebuild the cards");
});

// A full state deferred mid-edit renders when the edit ends, not on the next full state, which comes only on a schema change or a reconnect:
// without that, a board preset switched elsewhere shows its pins only after a page refresh.
test("a full state deferred while editing renders as soon as the edit ends", () => {
    const i = app.indexOf("if (!Array.isArray(data.modules)) return;");
    const handler = app.slice(i, i + 1200);
    assert.ok(handler.includes("structuralRenderPending = true"), "the deferral must remember the render it skipped");
    const deferred = app.slice(app.indexOf("function renderIfDeferred"));
    const body = deferred.slice(0, deferred.indexOf("\n}\n"));
    assert.ok(body.includes("structuralRenderPending") && body.includes("renderStructure()"), "the deferred render checks for one pending");
    assert.ok(app.includes('addEventListener("focusout", renderIfDeferred)'), "focus leaving a field ends an edit");
    assert.ok(/addEventListener\("change", \(e\) => \{ if \(e\.target\.matches\?\.\("select"\)\) renderIfDeferred\(\); \}\)/.test(app),
              "a select's pick ends an edit, and moves no focus");
    assert.ok(app.includes('addEventListener("selectionchange"'), "a cleared text selection ends an edit too, and moves no focus");
});

test("a truncated preview frame feeds no adaptation counters: validate first, then count", () => {
    // Source-pinned: renderPreviewFrame must complete BOTH length checks before adaptFrames_ or
    // windowDrops_ move, or a garbage frame steers the resolution controller.
    const src = readFileSync(new URL("../../src/ui/preview3d.js", import.meta.url), "utf8");
    const fn = src.slice(src.indexOf("function renderPreviewFrame"));
    const body = fn.slice(0, fn.indexOf("drawLights(rgb)"));
    const lastCheck = body.lastIndexOf("byteLength < 9 + count * 3");
    assert.ok(lastCheck > 0, "the body-length check must exist");
    assert.ok(body.indexOf("adaptFrames_++") > lastCheck, "frames counted only after full validation");
    assert.ok(body.indexOf("windowDrops_ +=") > lastCheck, "drops counted only after full validation");
});

// A slider's number box is sized to its range, so a five-digit value such as 11647 shows whole rather than cut to 1164 (host, 2026-11-07).
test("every slider's number box comes from one helper that sizes it to its range", () => {
    const i = app.indexOf("function valueBox(min, max, value)");
    assert.ok(i > 0, "no valueBox helper");
    const body = app.slice(i, app.indexOf("\n}\n", i));
    assert.ok(/String\(max\)\.length/.test(body) && /String\(min\)\.length/.test(body),
              "the width must follow the longest number the range holds");
    assert.equal((app.match(/className = "control-value-input"/g) || []).length, 1,
                 "a number box built outside the helper would keep the fixed width");
});

// A playlist step rebuilds Effects, which reshapes the tree and sends every page a full state: the File Manager, shown meanwhile, was rebuilt on each step and lost its open folders (2026-12-22).
test("a full state rebuilds the cards only when the shown root's shape changed, values and telemetry left to the patch path", () => {
    const decl = app.match(/const PATCHED_FIELDS = [^\n]+\n/)[0];
    const shapeOf = new Function(`${decl}${fnSource("shapeOf")}; return shapeOf;`)();
    const card = (value, extra = {}) => ({ name: "Probe", type: "ProbeModule", tickTimeUs: value, dynamicBytes: value, status: `${value}`, severity: "status",
        controls: [{ name: "showHidden", type: "bool", value: value % 2 === 0 }, { name: "rows", type: "list", value: [value], detail: [value] }], ...extra });
    assert.equal(shapeOf(card(1)), shapeOf(card(2)), "values, list detail and header telemetry are no part of the shape");
    assert.notEqual(shapeOf(card(1)), shapeOf(card(1, { children: [{ name: "Layer", type: "Layer", controls: [] }] })), "a child added reshapes it");
    assert.equal(shapeOf(null), null);
    const render = fnSource("renderStructure");
    const compares = render.indexOf("shapeOf(root) === renderedShape_"), rebuilds = render.indexOf("renderCards()");
    assert.ok(compares >= 0 && rebuilds >= 0 && compares < rebuilds, "renderStructure compares the shape before it rebuilds");
    assert.ok(fnSource("buildCards").includes("renderedShape_ = shapeOf(root)"), "every build records the shape it drew");
});

// The patch's header fields have their home in the device's state wire; the UI's list of what a patch updates in place follows it.
test("the fields a shape leaves out are the ones the device patches", () => {
    const wire = readFileSync(join(ROOT, "src", "core", "system", "HttpServerState.cpp"), "utf8");
    const header = [...wire.matchAll(/"%s\/@(\w+)"/g)].map(m => m[1]);
    assert.ok(header.length > 0, "the wire names its header leaves");
    const listed = new Function(`${app.match(/const PATCHED_FIELDS = [^\n]+\n/)[0]}; return PATCHED_FIELDS;`)();
    assert.deepEqual([...listed].sort(), [...header, "value", "detail"].sort());
    assert.ok(fnSource("loadTypes").includes("renderedShape_ = null"), "a new type catalog rebuilds the cards whatever their shape");
});
