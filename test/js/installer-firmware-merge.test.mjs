// Installer firmware-list logic — the pure helpers that decide which firmwares the
// release picker offers. These back the preview-installer enhancement that lets a
// locally-built firmware (e.g. a brand-new esp32s31 not yet in any GitHub release)
// appear in the dropdown and flash from local bins, without affecting production.
//
// Two helpers, both pure (data in, data out — no DOM, no fetch), imported from the
// real module so the test exercises shipping code, not a copy:
//
//   parseFirmwaresFromAssets(assets, tag) — derive {firmware, manifestUrl, binaryUrl}
//     from a GitHub release's assets[]; a firmware needs BOTH a manifest-*.json and a
//     firmware-*-v*.bin (a partial upload mid-publish must not appear).
//   mergeFirmwares(published, extras) — merge locally-staged extras into the published
//     list; a same-named local entry overrides the published one (flash the local
//     build), a local-only firmware is added, and an incomplete extra is ignored.
//
// Run: `node --test test/js`.

import { test } from "node:test";
import assert from "node:assert/strict";

import { parseFirmwaresFromAssets, mergeFirmwares, firmwareChip, chipKey, offersFirmware, servedName, OLD_FIRMWARE_NAMES, chipFamilyOf } from "../../src/ui/install-picker.js";
import { measuredFirmware, factsFromDevice, firmwareFits } from "../../src/ui/install-picker-devices.js";

// A GitHub-style asset entry: parse keys off `name`, the URL is `browser_download_url`.
const asset = (name) => ({ name, browser_download_url: `https://gh/${name}` });

test("parseFirmwaresFromAssets: a firmware needs BOTH a manifest and an app .bin", () => {
    const assets = [
        asset("manifest-esp32.json"),
        asset("firmware-esp32-v2.0.0.bin"),
        // bootloader / partition-table / ota-data are install fragments, not the app image
        asset("firmware-esp32-v2.0.0-bootloader.bin"),
        asset("firmware-esp32-v2.0.0-partition-table.bin"),
        // a manifest with NO matching app .bin (partial upload) — must be dropped
        asset("manifest-esp32s3-n16r8.json"),
    ];
    const fw = parseFirmwaresFromAssets(assets, "v2.0.0");
    const names = fw.map((f) => f.firmware);
    assert.deepEqual(names, ["esp32"], "only esp32 has both a manifest and an app .bin");
    assert.match(fw[0].manifestUrl, /manifest-esp32\.json$/);
    assert.match(fw[0].binaryUrl, /firmware-esp32-v2\.0\.0\.bin$/);
    assert.ok(!fw[0].binaryUrl.includes("bootloader"), "the app .bin, not a fragment");
});

test("parseFirmwaresFromAssets: no/empty assets yields no firmwares", () => {
    assert.deepEqual(parseFirmwaresFromAssets(null, "latest"), []);
    assert.deepEqual(parseFirmwaresFromAssets([], "latest"), []);
});

test("mergeFirmwares: a local-only firmware (not in the release) is added", () => {
    // The S31 case: GitHub's `latest` has no esp32s31 asset yet, but the preview
    // staged a local build. The local entry must surface so the picker offers it.
    const published = [
        { firmware: "esp32", manifestUrl: "gh-m", binaryUrl: "gh-b" },
    ];
    const extras = [
        { firmware: "esp32s31", manifestUrl: "./local-m", binaryUrl: "./local-b" },
    ];
    const merged = mergeFirmwares(published, extras);
    const names = merged.map((f) => f.firmware).sort();
    assert.deepEqual(names, ["esp32", "esp32s31"]);
    assert.equal(merged.find((f) => f.firmware === "esp32s31").manifestUrl, "./local-m");
});

test("mergeFirmwares: a same-named local entry overrides the published one", () => {
    // Preview overlays local bins on the real `latest` tag — flashing a board whose
    // firmware IS published must use the LOCAL build, not the GitHub one.
    const published = [{ firmware: "esp32", manifestUrl: "gh-m", binaryUrl: "gh-b" }];
    const extras = [{ firmware: "esp32", manifestUrl: "./local-m", binaryUrl: "./local-b" }];
    const merged = mergeFirmwares(published, extras);
    assert.equal(merged.length, 1, "no duplicate — the local entry replaces the published one");
    assert.equal(merged[0].manifestUrl, "./local-m");
    assert.equal(merged[0].binaryUrl, "./local-b");
});

test("mergeFirmwares: an incomplete extra (missing manifest or binary) is ignored", () => {
    const published = [{ firmware: "esp32", manifestUrl: "gh-m", binaryUrl: "gh-b" }];
    const extras = [
        { firmware: "broken1", manifestUrl: "./m" },            // no binaryUrl
        { firmware: "broken2", binaryUrl: "./b" },              // no manifestUrl
        { manifestUrl: "./m", binaryUrl: "./b" },               // no firmware name
        { firmware: "good", manifestUrl: "./m", binaryUrl: "./b" },
    ];
    const names = mergeFirmwares(published, extras).map((f) => f.firmware).sort();
    assert.deepEqual(names, ["esp32", "good"], "only the complete extra is merged in");
});

test("mergeFirmwares: no extras returns the published list unchanged (production path)", () => {
    // In production local-firmwares.json doesn't exist, so extras is null/[] — the
    // picker must behave exactly as before, driven purely by the published assets.
    const published = [{ firmware: "esp32", manifestUrl: "m", binaryUrl: "b" }];
    assert.strictEqual(mergeFirmwares(published, null), published);
    assert.strictEqual(mergeFirmwares(published, []), published);
});

test("parseFirmwaresFromAssets: MoonBase assets are never offered as an OTA image", () => {
    // shared-moonbase-<chip>.bin is the maintenance image a MoonBase manifest references, and
    // shared-ota-data-slot0.bin its boot-slot record. Offering either as a device's OTA target
    // would replace the app with an image that can only install, not run the show.
    const assets = [
        asset("manifest-esp32.json"),
        asset("firmware-esp32-v2.0.0.bin"),
        asset("shared-moonbase-esp32.bin"),
        asset("shared-ota-data-slot0.bin"),
    ];
    const fw = parseFirmwaresFromAssets(assets, "v2.0.0");
    assert.deepEqual(fw.map((f) => f.firmware), ["esp32"]);
    assert.match(fw[0].binaryUrl, /firmware-esp32-v2\.0\.0\.bin$/,
                 "the app image stays the binary, not a MoonBase asset");
});

test("a map installing onto another device matches firmware and devices by that device's chip", () => {
    assert.equal(firmwareChip("esp32"), "esp32");
    assert.equal(firmwareChip("esp32-eth"), "esp32", "a classic's variants share its chip");
    assert.equal(firmwareChip("esp32s3-n16r8"), "esp32s3", "not the classic's, though esp32 is its prefix");
    assert.equal(firmwareChip("esp32p4rev1"), "esp32p4", "the silicon revision is a variant, not a chip");
    assert.equal(chipKey("ESP32-S3"), "esp32s3", "the catalog's family as firmware keys spell it");
    assert.equal(chipKey("ESP32"), "esp32");
});

test("a MoonBase board that reports its facts is offered every firmware it fits, so a MatrixPortal on the 4 MB tier is offered its full firmware", () => {
    // A MatrixPortal S3 (8 MB flash, 2 MB quad PSRAM) that ran the Zero image, as its MoonBase answers it.
    const hardware = { revision: "v0.2", flashMB: 8, psramMB: 2, psramMode: "quad" };
    const suggested = measuredFirmware(chipFamilyOf(firmwareChip("esp32s3")), factsFromDevice(hardware));   // MoonBase names its chip "esp32s3"
    const board = { targetChip: "esp32s3", ownFirmwareKey: "esp32s3-qspi-lite", fits: (f) => firmwareFits(f, suggested) };
    assert.ok(offersFirmware(board, "esp32s3-qspi"), "the full firmware its 8 MB and quad PSRAM take");
    assert.ok(offersFirmware(board, "esp32s3-qspi-lite"), "the firmware it ran");
    assert.ok(!offersFirmware(board, "esp32s3-opi"), "an octal-PSRAM build panics on quad PSRAM");
});

test("a board whose variant is known is offered that variant's firmwares only, the chip's other variants held back", () => {
    const zero = { targetChip: "esp32s3", ownFirmwareKey: "esp32s3-qspi-lite" };
    assert.ok(offersFirmware(zero, "esp32s3-qspi-lite"));
    assert.ok(!offersFirmware(zero, "esp32s3-opi"), "an octal-PSRAM build panics on the Zero's quad PSRAM");
    const p4 = { targetChip: "esp32p4", ownFirmwareKey: "esp32p4rev1" };
    assert.ok(offersFirmware(p4, "esp32p4rev1"), "the board's own firmware");
    assert.ok(!offersFirmware(p4, "esp32p4rev3"), "another chip revision");
    const rev3 = { targetChip: "esp32p4rev3", ownFirmwareKey: null };   // a WLED-MM P4 its chip model names revision 3
    assert.ok(offersFirmware(rev3, "esp32p4rev3"));
    assert.ok(!offersFirmware(rev3, "esp32p4rev1"), "a revision-1 app does not boot on revision 3");
    assert.ok(offersFirmware({ targetChip: "esp32p4" }, "esp32p4rev1") && offersFirmware({ targetChip: "esp32p4" }, "esp32p4rev3"),
              "a P4 of unknown revision is offered both lines");
    const wled = { targetChip: "esp32s3", ownFirmwareKey: null };   // a WLED board moving over: no MoonLight variant yet, the Device row narrows
    assert.ok(offersFirmware(wled, "esp32s3-opi") && offersFirmware(wled, "esp32s3-qspi-lite"));
    assert.ok(!offersFirmware(wled, "esp32-ethonly"), "another chip");
    assert.ok(offersFirmware({ moonbaseOnly: true, ownFirmwareKey: "esp32s3" }, "esp32s3") && !offersFirmware({ moonbaseOnly: true, ownFirmwareKey: "esp32s3" }, "esp32"));
});

test("a sized bootloader or table is an install fragment, which the firmware list leaves out", () => {
    const fws = parseFirmwaresFromAssets([asset("manifest-esp32.json"), asset("moonlight-esp32-v8.0.0.bin"), asset("moonlight-esp32-v8.0.0-bootloader-4mb.bin"),
                                          asset("moonlight-esp32-v8.0.0-partition-table-16mb.bin")], "v8.0.0");
    assert.deepEqual(fws.map((f) => [f.firmware, f.binaryUrl]), [["esp32", "https://gh/moonlight-esp32-v8.0.0.bin"]]);
});

test("a board reporting a name from before the rename is offered the firmware that serves it now", () => {
    assert.ok(Object.keys(OLD_FIRMWARE_NAMES).length > 0, "the registry's rename map reaches the picker");
    for (const [old, now] of Object.entries(OLD_FIRMWARE_NAMES)) {
        const release = [{ firmware: now }];   // a release built after the rename holds the new name only, or, for `esp32`, a name that is old and current
        const own = servedName(old, release);
        assert.equal(own, now, `${old} is served by ${now}`);
        assert.ok(offersFirmware({ targetChip: firmwareChip(now), ownFirmwareKey: own }, now), `${old} is offered ${now}`);
    }
});

test("a reported name the release has is matched as it is, the rename map consulted only when it is missing", () => {
    assert.equal(servedName("esp32", [{ firmware: "esp32" }, { firmware: "esp32-lite" }]), "esp32", "esp32 is old and current");
    assert.equal(servedName("esp32", [{ firmware: "esp32-lite" }]), "esp32-lite");
    assert.equal(servedName("esp32s3-opi", [{ firmware: "esp32s3-opi" }]), "esp32s3-opi");
    assert.equal(servedName(null, []), null);
});
