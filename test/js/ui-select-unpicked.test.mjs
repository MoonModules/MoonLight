// A dropdown whose value names no option, a device group's member not picked yet, shows empty rather than its first option.
//
// Run: `node --test test/js`.

import { test } from "node:test";
import assert from "node:assert/strict";
import { fnSource } from "./app-source.mjs";

// The least of a document buildChoice needs: a select starts on its first option, as a browser's does.
const make = () => {
    const node = (tag) => ({
        tagName: tag.toUpperCase(), children: [], dataset: {}, selectedIndex: tag === "select" ? 0 : undefined,
        classList: { add() {}, contains: () => false },
        appendChild(c) { this.children.push(c); }, append(...cs) { this.children.push(...cs); },
        addEventListener() {}, setAttribute() {},
    });
    return new Function("document", "dragTs", `
        const SEGMENTED_MAX = 3, SEGMENTED_CHARS = 36;
        ${fnSource("choiceIsSegmented")}
        ${fnSource("selectIndex")}
        ${fnSource("buildChoice")}
        return buildChoice;
    `)({ createElement: node, createTextNode: (t) => ({ text: t }) }, {});
};

const devices = ["MM-777-1 (192.168.1.156)", "MM-777-2 (192.168.1.199)", "MM-Cab1 (192.168.1.189)", "MM-Cab2 (192.168.1.166)"];

test("a dropdown with no pick yet shows empty, so its first option reads as a choice still to make", () => {
    const el = make()("row", { name: "device", type: "select", options: devices, value: -1 }, "k", () => {});
    assert.equal(el.tagName, "SELECT");
    assert.equal(el.selectedIndex, -1);
    assert.ok(el.children.every(o => !o.selected));
});

test("a dropdown with a pick shows that option", () => {
    const el = make()("row", { name: "device", type: "select", options: devices, value: 2 }, "k", () => {});
    assert.equal(el.selectedIndex, 0);   // left to the option marked selected, as a browser reads it
    assert.deepEqual(el.children.map(o => !!o.selected), [false, false, true, false]);
});
