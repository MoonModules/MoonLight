// The root a user was last on survives a refresh, whichever state arrives first.
//
// The WebSocket full state is what the first render draws, so it consults the saved selection; without it a refresh lands on Control, not the root left open.
//
// So this pins the rule at its source: the arrival path restores before the render that reads it.
//
// Run: `node --test test/js`.

import { test } from "node:test";
import assert from "node:assert/strict";
import { src, fnSource } from "./app-source.mjs";

/// restoreSelectedRoot, given a tree, what localStorage holds and the page's query; returns the root and the tabs it selected.
function restoreWithTabs({ modules, saved, already = null, search = "" }) {
    const tabs = {};
    let replaced = null;
    const build = new Function("state", "lsRead", "LS_SELECTED", "LS_TABS", "selectedModuleIn", "selectedTabs",
                               "safeLocalSet", "location", "history", `
        let selectedModule = selectedModuleIn;
        ${fnSource("findModule")}
        ${fnSource("findParentOf")}
        ${fnSource("revealModule")}
        ${fnSource("restoreSelectedRoot")}
        restoreSelectedRoot();
        return selectedModule;`);
    const root = build({ modules }, () => saved, "mm_selectedRoot", "mm_selectedTabs", already, tabs, () => {},
                       { search, pathname: "/" }, { replaceState: (_s, _t, url) => { replaced = url; } });
    return { root, tabs, replaced };
}

/// restoreSelectedRoot's root alone, for the cases without a link.
function restore(args) {
    return restoreWithTabs(args).root;
}

const TREE = [{ name: "Control" }, { name: "Layouts" }, { name: "File Manager" }, { name: "System" }];

test("the saved root is restored, so a refresh returns to where the user was", () => {
    assert.equal(restore({ modules: TREE, saved: "File Manager" }), "File Manager");
    assert.equal(restore({ modules: TREE, saved: "Layouts" }), "Layouts");
});

test("a choice made this session is not overwritten by what was saved earlier", () => {
    // The user clicked System a moment ago; a later full state must not send them back.
    assert.equal(restore({ modules: TREE, saved: "File Manager", already: "System" }), "System");
});

test("a saved root that is no longer in the tree is ignored, leaving the fallback to choose", () => {
    // A module deleted since the last visit, or a config from another device.
    assert.equal(restore({ modules: TREE, saved: "Gone" }), null);
    assert.equal(restore({ modules: TREE, saved: null }), null);
});

test("a link naming a module opens it with its tab selected, over what was saved", () => {
    // The captive portal sends a phone to `?open=WiFi`: the Network root, its WiFi tab open.
    const tree = [{ name: "Control" }, { name: "Network", children: [{ name: "Ethernet" }, { name: "WiFi" }, { name: "AccessPoint" }] }];
    const r = restoreWithTabs({ modules: tree, saved: "Control", already: "Control", search: "?open=WiFi" });
    assert.equal(r.root, "Network");
    assert.equal(r.tabs.Network, "WiFi");
    assert.equal(r.replaced, "/", "the query is dropped, so a refresh shows what the user chose since");
    // A name not in the tree is ignored, and the saved root restores as usual.
    assert.equal(restore({ modules: tree, saved: "Control", search: "?open=Gone" }), "Control");
});

test("an empty or absent tree leaves the selection alone rather than guessing", () => {
    assert.equal(restore({ modules: [], saved: "File Manager" }), null);
});

test("the state arrival restores the selection before the render that reads it", () => {
    // The actual bug: the WebSocket handler set `state` and rendered without consulting the saved root.
    // Checking the call site, because a correct restoreSelectedRoot nobody calls is the bug itself.
    const wsAt = src.indexOf("if (!Array.isArray(data.modules)) return;");
    assert.notEqual(wsAt, -1, "the websocket full-state handler moved");
    // To the RENDER, not to the first setTargetFps: the mid-edit early-return above it mentions the
    // same call, and slicing there cut the block off before the lines under test.
    const wsBlock = src.slice(wsAt, wsAt + 1200);
    assert.ok(wsBlock.includes("renderStructure()"), "the websocket path renders through renderStructure()");
    const fnAt = src.indexOf("function renderStructure");
    const fn = src.slice(fnAt, src.indexOf("\n}\n", fnAt));
    const restoreAt = fn.indexOf("restoreSelectedRoot()");
    assert.notEqual(restoreAt, -1, "the websocket path must restore the saved root");
    // Both renders read the selection: the in-place update of an unchanged shape and the full rebuild.
    for (const render of ["updateValues()", "renderCards()"]) {
        const renderAt = fn.indexOf(render);
        assert.notEqual(renderAt, -1, `renderStructure renders through ${render}`);
        assert.ok(restoreAt < renderAt, `restore must run BEFORE ${render}, which reads the selection`);
    }
});
