// The backup/restore engine core (src/ui/migrate.js): the filesystem walk that builds a
// bundle, the dirs-before-files restore ordering, and the restore report that names what an old
// config loses on new firmware. Pure functions with injected I/O, so these run with mocks.
// Run: `node --test test/js/backup-bundle.test.mjs`.

import { test } from "node:test";
import assert from "node:assert/strict";

import { collectFiles, restoreDirs, diffRestore, cloneIdentity, restoreBundle } from "../../src/ui/migrate.js";

const tree = {
    "/": [{ name: ".config", isDir: true, size: 0 }, { name: "scripts", isDir: true, size: 0 }],
    "/.config": [{ name: "Network.json", isDir: false, size: 15 },
                 { name: "presets", isDir: true, size: 0 }],
    "/.config/presets": [{ name: "p1.json", isDir: false, size: 9 }],
    "/scripts": [{ name: "a.mle", isDir: false, size: 7 }],
};
const content = {
    "/.config/Network.json": '{"ssid":"abc"}\n',
    "/.config/presets/p1.json": '{"x":123}',
    "/scripts/a.mle": "let x=1",
};

test("the walk collects every file at every depth, byte-verified", async () => {
    const { files, skipped } = await collectFiles(async d => tree[d] || [], async p => content[p]);
    assert.deepEqual(Object.keys(files).sort(), Object.keys(content).sort());
    assert.equal(files["/scripts/a.mle"], "let x=1");
    assert.deepEqual(skipped, []);
});

test("a non-text file is skipped and named, not archived mangled", async () => {
    // Reading binary as UTF-8 inflates it (replacement characters), so bytes > listed size.
    const t = { ...tree, "/scripts": [...tree["/scripts"], { name: "fw.bin", isDir: false, size: 3 }] };
    const c = { ...content, "/scripts/fw.bin": "\uFFFD\uFFFD\uFFFD" };   // 9 bytes for a 3-byte file
    const { files, skipped } = await collectFiles(async d => t[d] || [], async p => c[p]);
    assert.deepEqual(skipped, ["/scripts/fw.bin"]);
    assert.equal(files["/scripts/fw.bin"], undefined);
    assert.deepEqual(Object.keys(files).sort(), Object.keys(content).sort());   // the rest intact
});

test("a truncated read fails the backup loudly instead of archiving it", async () => {
    const bad = { ...content, "/scripts/a.mle": "let " };   // 4 bytes, listing says 7
    await assert.rejects(
        collectFiles(async d => tree[d] || [], async p => bad[p]),
        /truncated/);
});

test("the HLS segment dir is transient encoder output, never backed up", async () => {
    const t2 = {
        "/": [{ name: ".hls", isDir: true, size: 0 }, { name: "ok.json", isDir: false, size: 2 }],
        "/.hls": [{ name: "stream.m3u8", isDir: false, size: 5 }],
    };
    const { files, skipped } = await collectFiles(async d => t2[d] || [], async () => "ok");
    assert.deepEqual(Object.keys(files), ["/ok.json"]);   // segments neither archived...
    assert.deepEqual(skipped, []);                        // ...nor noise in the report
});

test("a mid-walk rewrite re-lists once and archives the fresh bytes", async () => {
    // The device's debounced autosave can rewrite a file between listing and read: the walk
    // re-lists and re-reads once, so the grown file is archived, not misread as non-text.
    let listCalls = 0;
    const t2 = {
        "/": [{ name: "grow.json", isDir: false, size: 4 }],
    };
    const fetchDir = async d => {
        listCalls++;
        if (listCalls > 1) return [{ name: "grow.json", isDir: false, size: 9 }];
        return t2[d] || [];
    };
    const { files, skipped } = await collectFiles(fetchDir, async () => "grown-new", "/");
    assert.deepEqual(skipped, []);
    assert.equal(files["/grow.json"], "grown-new");
});

test("a file that fails to read is reported as failed, not as a skipped binary; the rest still archive", async () => {
    const t2 = { "/": [
        { name: "ok.json", isDir: false, size: 2 },
        { name: "gone.json", isDir: false, size: 5 },
    ] };
    const { files, skipped, failed } = await collectFiles(
        async d => t2[d] || [],
        async p => { if (p === "/gone.json") throw Error("404"); return "ok"; });
    assert.deepEqual(failed, ["/gone.json"]);
    assert.deepEqual(skipped, []);
    assert.deepEqual(Object.keys(files), ["/ok.json"]);
});

test("siblings of one type are matched by name and checked against their own controls", () => {
    // Two script modules of the same type publish DIFFERENT controls; the diff matches each child by its name, as the device applies it.
    const state = [{ name: "Effects", type: "Effects", controls: [], children: [
        { name: "Script", type: "MoonLiveEffect", controls: [{ name: "script" }, { name: "speed" }] },
        { name: "Script-2", type: "MoonLiveEffect", controls: [{ name: "script" }, { name: "cols" }] },
    ] }];
    const doc = (second) => JSON.stringify({ Effects: { "$patch": "replace", enabled: true,
        Script: { type: "MoonLiveEffect", speed: 3 },
        "Script-2": { type: "MoonLiveEffect", ...second } } });
    assert.deepEqual(diffRestore({ "/.config/Effects.json": doc({ cols: 8 }) }, state), []);
    // A control that is real on the first sibling only is reported on the second.
    const r = diffRestore({ "/.config/Effects.json": doc({ speed: 3 }) }, state);
    assert.equal(r.length, 1);
    assert.equal(r[0].kind, "control");
    assert.match(r[0].where, /Script-2\.speed/);
});

test("restore creates parent directories before children, each once", () => {
    const dirs = restoreDirs({
        "/.config/presets/p1.json": "", "/.config/Network.json": "", "/scripts/a.mle": "",
    });
    assert.deepEqual(dirs, ["/.config", "/scripts", "/.config/presets"]);
});

const liveState = [
    { name: "Network", type: "NetworkModule", controls: [{ name: "ssid" }, { name: "password" }] },
    { name: "Effects", type: "Effects", controls: [{ name: "enabled" }],
      children: [{ name: "Noise", type: "NoiseEffect", controls: [{ name: "speed" }] }] },
];

test("the report names a module this firmware lacks", () => {
    const r = diffRestore({ "/.config/OldDriver.json": '{"OldDriver":{"enabled":true,"a":1}}' }, liveState);
    assert.equal(r.length, 1);
    assert.equal(r[0].kind, "module");
    assert.match(r[0].detail, /module OldDriver does not exist/);
});

test("the report names a control this firmware lacks, defaults noted", () => {
    const cfg = JSON.stringify({ Network: { "$patch": "replace", ssid: "x", enabled: true, oldKnob: 3 } });
    const r = diffRestore({ "/.config/NetworkModule.json": cfg }, liveState);
    assert.equal(r.length, 1);
    assert.equal(r[0].kind, "control");
    assert.match(r[0].detail, /oldKnob/);
    assert.match(r[0].detail, /back at the default/);
});

test("a control gone from a matched child is reported on that child", () => {
    const cfg = JSON.stringify({ Effects: { Noise: { type: "NoiseEffect", speed: 5, oldKnob: 1 } } });
    const r = diffRestore({ "/.config/Effects.json": cfg }, liveState);
    assert.equal(r.length, 1);
    assert.equal(r[0].kind, "control");
    assert.match(r[0].where, /Effects\.Noise\.oldKnob/);
    assert.match(r[0].detail, /does not exist on NoiseEffect/);
});

test("an unknown child type is reported once, not per key", () => {
    const cfg = JSON.stringify({ Effects: {
        Noise: { type: "NoiseEffect", speed: 5 },
        Gone: { type: "GoneEffect", a: 1, b: 2 },
    } });
    const r = diffRestore({ "/.config/Effects.json": cfg }, liveState);
    assert.equal(r.length, 1);                       // GoneEffect once, not per key
    assert.equal(r[0].kind, "module");
    assert.match(r[0].detail, /GoneEffect/);
});

test("a fully modern config yields an empty report; preset payloads are skipped", () => {
    const r = diffRestore({
        "/.config/NetworkModule.json": '{"Network":{"ssid":"x","password":"y"}}',
        "/.config/presets/p1.json": '{"whatever":"Layers"}',
    }, liveState);
    assert.deepEqual(r, []);
});

test("a child the live tree does not hold yet has its type checked and its controls left alone", () => {
    const files = { "/.config/Services.json": JSON.stringify({ Services: { Audio: { type: "AudioService", gain: 5 } } }) };
    const state = [{ name: "Services", type: "Services", controls: [], children: [] }];
    assert.deepEqual(diffRestore(files, state, ["Services", "AudioService"]), []);
    // without the registry entry the same file reports the missing child type
    const rep = diffRestore(files, state, ["Services"]);
    assert.equal(rep.length, 1);
    assert.match(rep[0].detail, /AudioService does not exist/);
});


// A clone: pole 1's backup onto pole 2. Everything but the identity comes from the backup.
const pole1 = {
    "/.config/SystemModule.json": JSON.stringify({ System: { deviceName: "Pole-1", logLevel: 3 } }),
    "/.config/NetworkModule.json": JSON.stringify({ Network: { mDNS: true,
        WiFi: { type: "WiFiModule", known: [{ ssid: "venue", password: "secret1" }], txPowerSetting: 2 },
        Ethernet: { type: "EthernetModule", ethType: 1, ipSettings: 1, ip: "10.0.0.1", gateway: "10.0.0.254", subnet: "255.255.255.0", dns: "10.0.0.254" } } }),
    "/.config/Effects.json": JSON.stringify({ Effects: { Layer: { type: "Layer",
        Receive: { type: "NetworkReceiveEffect", universe_start: 0, channels_per_universe: 510 } } } }),
    "/.config/identity": "02 11 22 33 44 55\n",
    "/moonlive/show.mle": "class S {}",
};
const pole2 = {
    "/.config/SystemModule.json": JSON.stringify({ System: { deviceName: "Pole-2" } }),
    "/.config/NetworkModule.json": JSON.stringify({ Network: {
        WiFi: { type: "WiFiModule", known: [{ ssid: "venue", password: "secret2" }] },
        Ethernet: { type: "EthernetModule", ethType: 3, ipSettings: 1, ip: "10.0.0.2", gateway: "10.0.0.254", subnet: "255.255.255.0", dns: "10.0.0.254" } } }),
};

test("a clone keeps the target's name, WiFi networks, static IP and Ethernet wiring, and takes everything else from the backup", () => {
    const { files, report } = cloneIdentity(pole1, pole2);
    const sys = JSON.parse(files["/.config/SystemModule.json"]).System;
    assert.equal(sys.deviceName, "Pole-2");
    assert.equal(sys.logLevel, 3);
    const net = JSON.parse(files["/.config/NetworkModule.json"]).Network;
    assert.deepEqual(net.WiFi.known, [{ ssid: "venue", password: "secret2" }]);
    assert.equal(net.WiFi.txPowerSetting, 2);
    assert.equal(net.Ethernet.ip, "10.0.0.2");
    assert.equal(net.Ethernet.ethType, 3);   // the target board's PHY, not the backup's
    assert.equal(files["/moonlive/show.mle"], "class S {}");
    assert.ok(report.every(e => e.kind === "kept"));
});

test("a clone never carries the backup's stored hardware address, which the device's name derives from", () => {
    const { files } = cloneIdentity(pole1, pole2);
    assert.ok(!("/.config/identity" in files));
});

test("a clone stops on a backup identity file that is not a settings object, so the target keeps its own", () => {
    for (const bad of ["null", "\"abc\"", "7", "[]", "{not json"]) {
        assert.throws(() => cloneIdentity({ "/.config/NetworkModule.json": bad }, pole2), /nothing was written/);
    }
});

test("a clone stops on a target identity file that read but does not parse, so a short read never drops what the device holds", () => {
    for (const bad of ["{\"Network\": {", "null", "[]"]) {
        assert.throws(() => cloneIdentity(pole1, { ...pole2, "/.config/NetworkModule.json": bad }), /nothing was written/);
    }
});

test("a clone onto a device with no value of its own drops the backup's, so the device keeps its default", () => {
    const { files } = cloneIdentity(pole1, {});
    const doc = JSON.parse(files["/.config/SystemModule.json"]);
    assert.ok(!("deviceName" in doc.System));
    assert.ok(!("ip" in JSON.parse(files["/.config/NetworkModule.json"]).Network.Ethernet));
});

// A device answering a restore from pole2's files and recording what is written; `failing` names a path whose read fails.
const deviceFetch = (written, failing, keyCheck = "") => async (url, opts = {}) => {
    const path = decodeURIComponent((url.split("path=")[1] || ""));
    if (url.startsWith("/api/system")) return { ok: true, json: async () => ({ secretsKeyCheck: keyCheck }) };
    if (url.startsWith("/api/state")) return { ok: true, json: async () => ({ modules: [] }) };
    if (url.startsWith("/api/types")) return { ok: true, json: async () => ({ types: [] }) };
    if (url.startsWith("/api/dir")) return { ok: true };
    if (opts.method === "POST") { written[path] = opts.body; return { ok: true }; }
    if (path === failing) return { ok: false, status: 500 };
    return path in pole2 ? { ok: true, text: async () => pole2[path] } : { ok: false, status: 404 };
};

test("restoreBundle reads the target's identity before writing, and writes the clone", async () => {
    const written = {};
    const fetchFn = deviceFetch(written);
    await restoreBundle({ format: "MoonLight-config-backup", version: 1, files: pole1 }, fetchFn, true);
    assert.equal(JSON.parse(written["/.config/SystemModule.json"]).System.deviceName, "Pole-2");
    assert.ok(!("/.config/identity" in written));
    assert.equal(written["/.config/Effects.json"], pole1["/.config/Effects.json"]);   // the show comes across as it is
});

test("a clone keeps the target's value where the backup has none, since the file is written whole", () => {
    const backup = { ...pole1, "/.config/NetworkModule.json": JSON.stringify({ Network: { mDNS: false, Ethernet: { type: "EthernetModule" } } }) };
    const net = JSON.parse(cloneIdentity(backup, pole2).files["/.config/NetworkModule.json"]).Network;
    assert.equal(net.Ethernet.ip, "10.0.0.2");
    assert.deepEqual(net.WiFi.known, [{ ssid: "venue", password: "secret2" }]);
    assert.equal(net.mDNS, false);   // the backup's own setting, carried over
});

test("a clone whose read of the target's identity fails stops before writing anything", async () => {
    const written = {};
    const fetchFn = deviceFetch(written, "/.config/NetworkModule.json");
    await assert.rejects(restoreBundle({ format: "MoonLight-config-backup", version: 1, files: pole1 }, fetchFn, true), /nothing was written/);
    assert.deepEqual(written, {});
});

const bundleOf = (files) => ({ format: "MoonLight-config-backup", version: 1, files });
// A stored password as the device seals it: the key check value first, then the nonce, ciphertext and tag (SecretSeal.h).
const sealed = (keyCheck) => `enc1:${keyCheck}:${"A".repeat(142)}==`;
const wifiFile = (password) => JSON.stringify({ Network: { WiFi: { known: [{ id: 1, ssid: "home", password }] }, MQTT: { password } } });

test("a restore onto the device that sealed the backup's passwords uploads them as they are and asks for none", async () => {
    const written = {}, asked = [];
    const file = wifiFile(sealed("0a1b2c3d"));
    const { entries } = await restoreBundle(bundleOf({ "/.config/NetworkModule.json": file }), deviceFetch(written, undefined, "0a1b2c3d"), false, ssid => { asked.push(ssid); return "x"; });
    assert.deepEqual(asked, []);
    assert.equal(written["/.config/NetworkModule.json"], file);   // the device opens its own values at load
    assert.ok(!entries.some(e => e.kind === "password"));
});

test("a restore onto another device asks for the WiFi network's password and lists the other sealed ones to re-enter", async () => {
    const written = {}, asked = [];
    const { entries } = await restoreBundle(bundleOf({ "/.config/NetworkModule.json": wifiFile(sealed("0a1b2c3d")) }), deviceFetch(written, undefined, "99999999"), false, ssid => { asked.push(ssid); return "typed-secret"; });
    assert.deepEqual(asked, ["home"]);
    const net = JSON.parse(written["/.config/NetworkModule.json"]).Network;
    assert.equal(net.WiFi.known[0].password, "typed-secret");
    assert.equal(net.MQTT.password, sealed("0a1b2c3d"));   // left as it is: the device keeps its own password for a value it cannot open
    const listed = entries.filter(e => e.kind === "password");
    assert.equal(listed.length, 1);
    assert.match(listed[0].where, /MQTT\.password/);
});

test("a WiFi password the restore onto another device is not given stays as it is and is listed too", async () => {
    const written = {};
    const file = wifiFile(sealed("0a1b2c3d"));
    const { entries } = await restoreBundle(bundleOf({ "/.config/NetworkModule.json": file }), deviceFetch(written, undefined, "99999999"), false, () => "");
    assert.equal(entries.filter(e => e.kind === "password").length, 2);
    assert.equal(written["/.config/NetworkModule.json"], file);
});

test("a text value of the full sealed shape restored onto another device is left as it is and asked for by no prompt", async () => {
    const written = {}, asked = [];
    const file = JSON.stringify({ MoonTalk: { message: sealed("0a1b2c3d") } });
    await restoreBundle(bundleOf({ "/.config/MoonTalkModule.json": file }), deviceFetch(written, undefined, "99999999"), false, ssid => { asked.push(ssid); return "x"; });
    assert.equal(written["/.config/MoonTalkModule.json"], file);
    assert.deepEqual(asked, []);
});

test("a backup with plain-text passwords, from before sealing, restores them as they are", async () => {
    const written = {};
    const file = wifiFile("plain-secret");
    await restoreBundle(bundleOf({ "/.config/NetworkModule.json": file }), deviceFetch(written, undefined, "0a1b2c3d"), false, () => "x");
    assert.equal(written["/.config/NetworkModule.json"], file);   // the device seals them at its next save
});

test("a restore whose target does not report its key check stops before writing, rather than emptying every password", async () => {
    const written = {};
    await assert.rejects(restoreBundle(bundleOf({ "/.config/NetworkModule.json": wifiFile(sealed("0a1b2c3d")) }), deviceFetch(written, undefined, ""), false, () => "x"), /nothing was written/);
    assert.deepEqual(written, {});
});

test("a restore whose target does not report its key check goes through when no value is sealed, a text that only starts like one included", async () => {
    const written = {};
    const file = JSON.stringify({ Network: { Notes: { text: "enc1:deadbeef:notes" } } });
    await restoreBundle(bundleOf({ "/.config/NetworkModule.json": file }), deviceFetch(written, undefined, ""), false, () => "x");
    assert.equal(written["/.config/NetworkModule.json"], file);
});

test("a text value that only starts like a sealed one is left as it is", async () => {
    const written = {};
    const file = JSON.stringify({ Network: { Notes: { text: "enc1:deadbeef:notes" } } });
    await restoreBundle(bundleOf({ "/.config/NetworkModule.json": file }), deviceFetch(written, undefined, "99999999"), false, () => "x");
    assert.equal(written["/.config/NetworkModule.json"], file);
});
