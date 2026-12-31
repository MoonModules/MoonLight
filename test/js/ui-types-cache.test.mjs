// The type catalog shows the copy the device sent last at once, then the fresh answer only when it changed, since a board takes seconds to build one.

import { test } from "node:test";
import assert from "node:assert/strict";
import { fnSource } from "./app-source.mjs";

const catalog = (...names) => JSON.stringify({ types: names.map(name => ({ name })) });

// loadTypes with its globals stubbed: the stored copy, the device's answer, and the renders it asks for.
function harness({ cached = null, answer = null, status = 200, editing = false, stateKnown = true }) {
    const store = { mm_types: cached };
    const renders = [];
    const io = { answer, status };   // what the device answers next, which a test may change between attempts
    const fetch = () => Promise.resolve({ ok: io.status === 200, status: io.status, text: () => Promise.resolve(io.answer) });
    const run = new Function("lsRead", "state", "userIsEditing", "renderCards", "fetch", "localStorage", "setTimeout",
        "let availableTypes = [], structuralRenderPending = false, typesShown = null;\nconst LS_TYPES = 'mm_types';\n" +
        fnSource("loadTypes") +
        "\nreturn { loadTypes, types: () => availableTypes.map(t => t.name), pending: () => structuralRenderPending };")(
        (k, d) => store[k] ?? d, stateKnown ? { modules: [] } : null, () => editing, () => renders.push(1), fetch,
        { setItem: (k, v) => { store[k] = v; } }, () => {});
    return { ...run, store, renders, io };
}
const settle = () => new Promise((r) => setTimeout(r, 0));

test("the cached catalog shows at once, before the device answers", () => {
    const h = harness({ cached: catalog("Gradient") });
    h.loadTypes();
    assert.deepEqual(h.types(), ["Gradient"]);
    assert.equal(h.renders.length, 1);
});

test("an answer equal to the cached copy keeps the one draw", async () => {
    const h = harness({ cached: catalog("Gradient"), answer: catalog("Gradient") });
    h.loadTypes();
    await settle(); await settle();
    assert.equal(h.renders.length, 1);
});

test("a changed answer replaces the catalog, is stored, and redraws", async () => {
    const h = harness({ cached: catalog("Gradient"), answer: catalog("Gradient", "Fire") });
    h.loadTypes();
    await settle(); await settle();
    assert.deepEqual(h.types(), ["Gradient", "Fire"]);
    assert.equal(h.store.mm_types, catalog("Gradient", "Fire"));
    assert.equal(h.renders.length, 2);
});

test("a refused or cut-short answer keeps the cached copy and stays out of the store", async () => {
    for (const bad of [{ status: 507, answer: "{\"error\":\"out of memory\"}" }, { answer: "{\"types\":[{\"na" }]) {
        const h = harness({ cached: catalog("Gradient"), ...bad });
        h.loadTypes();
        await settle(); await settle();
        assert.deepEqual(h.types(), ["Gradient"]);
        assert.equal(h.store.mm_types, catalog("Gradient"));
    }
});

test("with no cached copy, or one of the wrong shape, the list starts empty and the device's answer shows and is stored", async () => {
    for (const cached of [undefined, '{"types":{}}', '{"types":[null,{"name":7}]}', "not json"]) {
        const h = harness({ cached, answer: catalog("Fire") });
        h.loadTypes();
        assert.deepEqual(h.types(), []);
        await settle(); await settle();
        assert.deepEqual(h.types(), ["Fire"]);
        assert.equal(h.store.mm_types, catalog("Fire"));
    }
});

test("a field being edited holds the redraw as pending, and no state means no redraw yet", () => {
    const editing = harness({ cached: catalog("Gradient"), editing: true });
    editing.loadTypes();
    assert.equal(editing.renders.length, 0);
    assert.equal(editing.pending(), true);
    const early = harness({ cached: catalog("Gradient"), stateKnown: false });
    early.loadTypes();
    assert.deepEqual(early.types(), ["Gradient"]);
    assert.equal(early.renders.length, 0);
});

test("a retry compares the answer with the catalog on screen, not with what another tab stored meanwhile", async () => {
    const h = harness({ cached: catalog("Gradient"), status: 500 });
    h.loadTypes();   // shows the cached copy; the request fails
    await settle(); await settle();
    h.store.mm_types = catalog("Gradient", "Fire");   // another tab stored the fresh catalog
    h.io.status = 200;
    h.io.answer = catalog("Gradient", "Fire");
    h.loadTypes(1);
    await settle(); await settle();
    assert.deepEqual(h.types(), ["Gradient", "Fire"]);
});
