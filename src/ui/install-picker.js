// MoonLight install picker — shared by the on-device UI (OTA flash) and the
// GitHub Pages installer (first flash via Web Serial). Renders Release +
// Device + Firmware dropdowns and an Install button; the caller wires the
// onInstall callback to the right install transport.
//
// Same data source, two install transports:
//   - Device UI: caller POSTs the chosen .bin URL to /api/firmware/url; the
//     device's HTTPS client downloads + writes to the OTA partition. No CORS
//     in the data path.
//   - Web installer: caller hands the chosen manifest URL to the custom
//     install-orchestrator.js (which drives esptool-js + improv-wifi-serial-sdk
//     over Web Serial). Manifest and binaries must be same-origin with the
//     page (CORS), which is why the Pages site self-hosts the last N releases.
//
// The picker is a presentation+state machine; it does not decide *how* to
// install. The caller passes an onInstall(firmware, manifestUrl, binaryUrl, entry, release)
// callback and wires it to the right transport.
//
// "Firmware" here is the compiled binary variant (chip + radios + sdkconfig
// fragments), not the physical device. See docs/explanation/architecture/mooninstaller.md § Firmware
// vs device. Release assets are named per firmware variant
// (moonlight-<variant>-v<ver>.bin, manifest-<variant>.json).
//
// Sections (top to bottom):
//   1. Constants + module state
//   2. The release feed
//   3. Asset parsing (manifest-*.json → firmware, moonlight-*.bin → binary)
//   4. Compatibility filter (OTA only)
//   5. Relative-time helper
//   6. DOM construction + event wiring
//
// Tests: the pure helpers below — `isCompatible`, `parseFirmwaresFromAssets`,
// `mergeFirmwares` — are exported (alongside `installPicker`) and unit-tested in
// test/js/installer-firmware-merge.test.mjs (run: `node --test test/js`). They're
// pure (data in, data out, no DOM), so the test imports and exercises the real
// functions. The DOM-wiring half of this file isn't node-testable; its contracts
// are pinned by the catalog/firmware check scripts + the scenario suite instead.

// ---------------------------------------------------------------------------
// 1. Constants + module state
// ---------------------------------------------------------------------------

// The release feed the release workflow writes beside the installer on Pages: the releases Pages serves, newest first, in GitHub's release
// shape trimmed to the fields read here. Pages answers any origin with a ten-minute max-age and a Last-Modified, so the browser's HTTP cache
// decides when it is asked again, and then mostly as an empty 304; GitHub's API, with its 60 anonymous requests an hour per address, is not asked.
const RELEASES_FEED = "https://moonmodules.org/MoonLight/install/releases.json";
// How long the page reads the list it holds before it asks the feed again, answered or not: the feed's own max-age.
const RELEASES_MAX_AGE_MS = 10 * 60 * 1000;

// Persisted user selection — survives page reloads and full browser restarts,
// so a returning user doesn't have to re-pick their firmware every time; these
// are intent, not data, and never expire on their own.
const PREF_RELEASE_KEY  = "MoonLight.picker.releaseTag";
const PREF_FIRMWARE_KEY = "MoonLight.picker.firmware";
const PREF_DEVICE_KEY   = "MoonLight.picker.device";
// The key this one replaced. A visitor who picked a device before the board->device rename
// has it saved under the old name, and their browser is not ours to migrate: the new key is
// written and this one is read as a fallback, so a returning visitor keeps their pick.
const PREF_DEVICE_KEY_LEGACY = "MoonLight.picker.board";

// A link may name what to preselect: `?release=v5.0.0&firmware=esp32s3-opi&device=...`
// It outranks the saved preference, since a link is the sender's intent and the preference
// is the visitor's habit, and a support link that lands on the wrong device helps nobody.
// An unknown value falls through to the saved preference rather than selecting nothing.
function urlParam(name) {
    try {
        return new URLSearchParams(window.location.search).get(name);
    } catch {
        return null;   // a document with no location, such as a test harness
    }
}

// Firmware variants published but NEVER RUN ON HARDWARE — flagged in the dropdown so a
// user knows before flashing. The P4 rev3 images are built for the current v3.x silicon,
// which no bench device has (both are v1.3 "engineering samples"), so they are published
// for someone with a v3 device to try: without them a v3 device has no image at all, since
// the rev1 binary is rejected by its bootloader. Remove a key once its variant is
// bench-verified.
const EXPERIMENTAL_FIRMWARES = new Set(["esp32p4rev3"]);

// The one list of what the 4 MB tier (-lite) leaves out, which the picker links while a -lite firmware is picked.
const LITE_TIER_URL = "https://moonmodules.org/MoonLight/reference/hardware/firmware-variants.html#the-4-mb-tier-lite";

// One picker instance per init() call. Each tracks its own state so multiple
// pickers on a page (unused today but possible) don't fight over selections.
function makeState() {
    return {
        container: null,
        ownFirmwareKey: null,
        downloadKey: null,
        onInstall: null,
        onDetect: null,        // web installer only: opens serial, returns the
                               // detected chip-family string ("ESP32" / "ESP32-S3").
                               // null on on-device OTA (no local serial), which is
                               // also what gates the Detect button off there.
        detectedChip: null,    // chip family from the last successful Detect, or null
        detectedFacts: null,   // what that Detect read from an ESP32: description, features, flash size (measuredFirmware)
        suggested: null,       // on a running device that reports its facts: the firmware they name, { firmware, note }
        fits: null,            // and whether a firmware runs on its board (firmwareFits), which widens the offer across names
        runDetect: null,       // render() fills this with the detect routine when
                               // the Detect button is present; runDetect() public
                               // method calls it (host's auto-fire on port grant)
        enableDevicePicker: true, // true on web installer, false on on-device OTA
        // Optional caller-owned DOM element rendered just above the Install
        // button row. The web installer uses this to slot its "Erase chip
        // first" checkbox between the firmware dropdown and the Install
        // button without giving the picker any erase-specific knowledge —
        // keeps the picker reusable on the on-device OTA UI (where erase
        // makes no sense). The picker takes ownership: it appendChild's
        // the node on every render(), so the same instance survives the
        // re-renders triggered by release-list reloads.
        installRowExtras: null,
        extrasAfterInstall: false,
        extrasNeedRelease: false,   // the extras install only with a release picked, so the status view leaves them out
        moonbaseOnly: false,
        targetChip: null,      // another device's chip ("esp32s3"), or its revision line ("esp32p4rev3"), which a device's map installs onto: firmwares and devices of it only
        releases: [],          // normalized release records from the API
        sortedReleases: [],    // releases sorted newest-first; render() fills this
        releaseIdx: 0,         // index into sortedReleases
        firmware: null,        // selected firmware key
        devices: [],            // parsed mooninstaller/deviceModels.json, [] if unavailable
        selectedDevice: null,   // user pick from device <select>; "" for (any device)
        deviceResolved: false,  // has the link/preference default been applied yet? render()
                                // runs on every setHostMode toggle, and re-resolving there
                                // threw away the pick the visitor made after the first one.
        blocker: null,         // () => the host's reason Install must wait, "" when nothing blocks it: the web
                               // installer's unpicked USB port, the map's Tasmota without SetOption128. The host
                               // re-evaluates through notifyReadyChanged or the handle's refresh. null: ungated.
        deviceSupport: null,    // device-catalog + chip-detect helpers injected by
                               // the web installer (install-picker-devices.js); null
                               // on-device, so no device code ships in the firmware.
    };
}

// Module-level handle to the most recently mounted picker's state, so the
// host page can call installPicker.getSelectedDevice() without threading the
// state object through every callback. Web installer mounts exactly one
// picker per page; if a future page mounts multiple, this becomes wrong
// (returns whichever initialized last). See comment at makeState — pickers
// are otherwise isolated.
let _lastState = null;
// A setHostMode() that arrived before init() mounted the state. Applied by init().
let _pendingHostMode = null;

// ---------------------------------------------------------------------------
// 2. The release feed
// ---------------------------------------------------------------------------

// Safe localStorage accessors for the persisted user selection (release tag, firmware), which survives across browser sessions: private
// Safari throws on getItem/setItem entirely, so a hostile storage backend is a "no preference" miss, not an exception.
function safeLocalGet(key) {
    try { return localStorage.getItem(key); } catch (_) { return null; }
}
function safeLocalSet(key, value) {
    try { localStorage.setItem(key, value); } catch (_) { /* ignore */ }
}

// The one fetch in flight, shared: the device UI asks from its update badge every second and from the map on every draw.
let releasesInFlight = null;
// The last list parsed and the Last-Modified it came with, so a reply the HTTP cache answers is not parsed again each second; an offline page
// keeps showing it. Last-Modified rather than the ETag, since a cross-origin page may read only the safelisted headers.
let releasesMemo = null;   // { modified, data }
let releasesAskedAt = 0;   // when the feed was last asked, answered or not

// Returns the release list, highest version first, or null while none has loaded: the one list the picker, the update badge and the network map read.
// `revalidate` asks the server past the HTTP cache's ten minutes, for a view the user opened to see what is new.
async function loadReleases({ revalidate = false } = {}) {
    if (releasesInFlight) return releasesInFlight;   // a request on its way answers every caller, a cold page's second one included
    if (!revalidate && releasesAskedAt && Date.now() - releasesAskedAt < RELEASES_MAX_AGE_MS) return releasesMemo?.data ?? null;
    releasesInFlight ??= fetchReleases(revalidate).finally(() => { releasesInFlight = null; });
    return releasesInFlight;
}

// The fetch behind loadReleases: the list parsed when it changed, the last one when the feed does not answer.
async function fetchReleases(revalidate) {
    releasesAskedAt = Date.now();
    try {
        const res = await fetch(RELEASES_FEED, revalidate ? { cache: "no-cache" } : undefined);
        if (res.ok) {
            const modified = res.headers?.get?.("last-modified") ?? null;
            if (!modified || modified !== releasesMemo?.modified) releasesMemo = { modified, data: await res.json() };
            return releasesMemo.data;
        }
    } catch (_) { /* no network: the list already shown */ }
    return releasesMemo?.data ?? null;
}

// The highest-versioned stable release, the first in the feed's version order that holds it (the feed keeps five).
const latestStable = (releases) => (releases || []).find(r => !r.prerelease && !r.draft) || null;
// The release tagged `tag`, such as the moving `latest`, or null.
const releaseByTag = (releases, tag) => (releases || []).find(r => r.tag_name === tag) || null;

// ---------------------------------------------------------------------------
// 3. Asset parsing
// ---------------------------------------------------------------------------

// The release assets' names, one home for each: an app image for a board and a host alike, MoonBase per chip, the migration image per chip.
// An app image starts with the prefix the device reports (`assetPrefix`, from its kReleaseAssetUrlFormat); a device too old to report one asks
// for `firmware-<name>`, which a release keeps for every name such a device carries.
const firmwareAssetName = (firmware, version, prefix = "moonlight") => `${prefix}-${firmware}-v${version}.bin`;
const moonbaseAssetName = (chip) => `shared-moonbase-${chip}.bin`;
const migrateAssetName = (chip) => `shared-migrate-${chip}.bin`;

// The asset of `rel` named `name`: its address and the SHA-256 GitHub names for it, both null when the release carries none.
function releaseAsset(rel, name) {
    const asset = (rel?.assets || []).find(a => a.name === name);
    return { url: asset?.browser_download_url ?? null, sha256: asset?.digest?.replace(/^sha256:/, "") ?? null };
}

// A release asset's copy on the web installer's site under `base`, which serves it cross-origin where GitHub's own download does not; any
// other address as given.
function mirrorUrl(url, base) {
    const m = /^https:\/\/github\.com\/MoonModules\/MoonLight\/releases\/download\/([^/]+)\/([^/]+)$/.exec(url || "");
    return m ? `${base}releases/${m[1]}/${m[2]}` : url;
}

// Each release's `assets[]` contains both manifest-<firmware>.json and
// moonlight-<firmware>-v<ver>(.bin|-bootloader-<size>mb.bin|-partition-table-<size>mb.bin), or firmware- in a release from before that prefix.
// The picker needs: per-firmware → {manifestUrl, binaryUrl}. Manifest URL drives
// ESP Web Tools (web installer); binary URL drives /api/firmware/url (device OTA).
function parseFirmwaresFromAssets(assets, tag, moonbaseOnly = false) {
    if (!assets) return [];
    const firmwares = new Map();
    const manifestRe = /^manifest-(.+)\.json$/;
    // A release with `moonlight-` images also carries `firmware-<old name>` copies for devices that still ask by an old name; those are skipped.
    const prefix = assets.some(a => a.name.startsWith("moonlight-")) ? "moonlight" : "firmware";
    const binaryRe = new RegExp(`^${prefix}-(.+)-v.+?\\.bin$`);  // app .bin only (no -bootloader/-partition-table/-ota-data)

    for (const a of assets) {
        const m = manifestRe.exec(a.name);
        if (m) {
            const firmware = m[1];
            const entry = firmwares.get(firmware) || { firmware, manifestUrl: null, binaryUrl: null };
            entry.manifestUrl = a.browser_download_url;
            firmwares.set(firmware, entry);
        }
    }
    // A HOST build also ships archives and installers, offered as a DOWNLOAD for a computer that is
    // not running MoonLight yet, or one its host or its user updates; the caller decides what that means. Each platform
    // lists its asset patterns in the firmware registry (HOST_BUILDS), the friendliest form first:
    // a .dmg to drag, a setup.exe that installs, a .deb apt installs, over the archive that is there
    // for scripting. Download takes the first pattern the release has an asset for.
    for (const b of HOST_BUILDS) {
        const found = [];
        for (const re of b.assets) {
            const rx = new RegExp(re);
            for (const a of assets) if (rx.test(a.name)) found.push({ name: a.name, url: a.browser_download_url });
        }
        if (!found.length) continue;
        // Keyed apart from the host's own program of the same name, which the .bin loop below adds.
        firmwares.set(`download:${b.key}`, { firmware: b.key, manifestUrl: null, binaryUrl: found[0].url, isHost: true, assets: found });
    }

    for (const a of assets) {
        // MoonBase, when the caller asked for it. `shared-moonbase-<chip>.bin` is one image per
        // CHIP rather than per variant, and it has no manifest of its own, so it is admitted here
        // and exempted from the manifest requirement below.
        //
        // Only the ON-DEVICE card asks. The web installer writes MoonBase already, and always
        // has: a serial flash applies the whole manifest, which stages this same asset at the
        // factory offset (generate_manifest.py). What is new is installing it OVER THE NETWORK,
        // into a device whose recovery image is broken and which therefore cannot be reached the
        // usual way without a cable. So this mode is off by default and the installer is
        // unaffected: it was excluded outright while the only network route wrote the APP slot,
        // where an image that can install but not run the show would have been a brick.
        if (moonbaseOnly) {
            const mb = /^shared-moonbase-(.+)\.bin$/.exec(a.name);
            if (mb) {
                firmwares.set(mb[1], { firmware: mb[1], manifestUrl: null,
                                       binaryUrl: a.browser_download_url, isMoonBase: true });
            }
            continue;
        }
        // Reject the part-suffixed .bins (bootloader / partition-table / ota-data / moonbase):
        // they're install fragments, not the main image. The OTA path needs the app image only.
        if (/(?:-(?:bootloader|partition-table)(?:-\d+mb)?|-ota-data|moonbase[^/]*|-slot0)\.bin$/.test(a.name)) continue;
        const m = binaryRe.exec(a.name);
        if (m) {
            const firmware = m[1];
            const entry = firmwares.get(firmware) || { firmware, manifestUrl: null, binaryUrl: null };
            entry.binaryUrl = a.browser_download_url;
            entry.sha256 = a.digest?.replace(/^sha256:/, "") || null;   // GitHub's digest, which a host checks before it installs the image
            firmwares.set(firmware, entry);
        }
    }
    // An OTA firmware needs BOTH a manifest and a binary: a partial upload (the
    // mid-release-publish race) shouldn't appear in the dropdown. A host archive and a host's
    // own program qualify on their file alone, a manifest being what a flash over USB reads.
    return Array.from(firmwares.values())
        .filter(f => f.binaryUrl && (f.manifestUrl || f.isHost || f.isMoonBase || isHostProgram(f.firmware)));
}

// Merge a release's published firmwares with locally-staged extras (preview only).
// Same-named local entry wins (it overrides the published bin with the local build);
// a local-only firmware (not yet in any release) is added. Returns a fresh array.
function mergeFirmwares(published, extras) {
    if (!extras || !extras.length) return published;
    const byName = new Map(published.map(f => [f.firmware, f]));
    for (const e of extras) {
        if (e && e.firmware && e.manifestUrl && e.binaryUrl) byName.set(e.firmware, e);
    }
    return Array.from(byName.values());
}

// ---------------------------------------------------------------------------
// 4. Compatibility filter (OTA only)
// ---------------------------------------------------------------------------

// The picker's download mode, as its own firmware key: the host build for the machine viewing the page, on the web installer's
// "This computer" and on the Firmware card of a program its container or its user updates.
export const HOST_DOWNLOAD = "host-download";

// Whether `f` is the kind on offer: a download in download mode, a board's firmware or a host's own program otherwise.
// A host's archive and its program share one firmware key, so the kind tells them apart, in the list and at the install alike.
const ofOfferedKind = (f, ownFirmwareKey) => !!f.isHost === (ownFirmwareKey === HOST_DOWNLOAD);

// The entry an install acts on: the picked firmware, of the kind on offer.
export const pickedEntry = (firmwares, firmware, ownFirmwareKey) =>
    (firmwares || []).find(f => f.firmware === firmware && ofOfferedKind(f, ownFirmwareKey));

// A host's own program, moonlight-host-<os>-<arch>-v<version>.bin, which a running host installs over the air.
const isHostProgram = (firmware) => /^host-(?!download$)/.test(firmware || "");

// Bespoke rule for MoonLight's firmware keys: strip the `-eth*` suffix from
// both sides; equal identities are mutually OTA-compatible. So `esp32` and
// `esp32-ethonly` can flash each other (same physical ESP32 silicon; the variant
// decides which radios are compiled in), as can the legacy `esp32-eth-wifi`
// key (still reported by devices flashed before the variant collapse; it strips
// to `esp32`). `esp32s3-opi` is only compatible with itself. Web installer passes ownFirmwareKey=null → all candidates compatible.
function isCompatible(ownFirmwareKey, candidateFirmwareKey, downloadKey = hostKeyForThisHost()) {
    // Download mode: the package for `downloadKey`, a device's own build on its card, else the OS the browser runs on, so a Mac is offered the .dmg and not the Windows .zip.
    // The archive shares its key with the host's own program, which the caller's download filter keeps out of this list.
    if (ownFirmwareKey === HOST_DOWNLOAD) return candidateFirmwareKey === downloadKey;
    // A host's own program installs on that host only; a board the web installer flashes takes its own firmware.
    if (isHostProgram(candidateFirmwareKey)) return ownFirmwareKey === candidateFirmwareKey;
    if (!ownFirmwareKey) return true;
    if (ownFirmwareKey === candidateFirmwareKey) return true;
    // A classic ESP32 also takes the builds that run on every classic board, as firmwareFits rules on the installer site.
    const everyClassic = ["esp32-lite", "esp32-ethonly", "esp32-rev1-lite"];
    return (ownFirmwareKey === "esp32" || everyClassic.includes(ownFirmwareKey)) && everyClassic.includes(candidateFirmwareKey);
}

// Whether the picker offers `firmware` to a board: its MoonBase key's chip exactly; a target chip's firmwares, or a revision line's when the target
// names one, since a P4 app built for another revision does not boot, narrowed by the variant the board runs when known, since another variant of
// the chip can panic on its PSRAM; else the variants compatible with its own.
function offersFirmware({ moonbaseOnly, targetChip, ownFirmwareKey, downloadKey, fits }, firmware) {
    if (moonbaseOnly) return firmware === ownFirmwareKey;
    if (fits && ownFirmwareKey && ownFirmwareKey !== HOST_DOWNLOAD) return fitsAcrossNames(ownFirmwareKey, fits, firmware);
    const target = downloadKey || hostKeyForThisHost();
    const onTarget = /rev\d+$/.test(targetChip || "") ? firmware.split("-")[0] === targetChip : firmwareChip(firmware) === targetChip;
    if (targetChip) return onTarget && (!ownFirmwareKey || isCompatible(ownFirmwareKey, firmware, target));
    return isCompatible(ownFirmwareKey, firmware, target);
}

// With no specific device chosen, the Detect line also says what the board told and the firmware it names; "" otherwise.
function measuredSuffix(state) {
    const chosen = state.selectedDevice ? state.devices.find(b => b.name === state.selectedDevice) : null;
    if (!state.detectedFacts || (chosen && !/generic/i.test(chosen.name))) return "";
    return ` · ${state.deviceSupport.measuredFirmware(state.detectedChip, state.detectedFacts).note}`;
}

// A running device's facts name its firmware (measuredFirmware), from `ownHardware`, a promise of its summary's { chip, hardware }. The rule
// lives in install-picker-devices.js, which `loadDeviceSupport` fetches from the installer site; a site from before the rule lacks
// it, and the offer stays by name. Null for a host, for MoonBase, or when the device does not answer.
async function deviceSuggestion(ownHardware, loadDeviceSupport) {
    try {
        const own = await ownHardware;
        if (!own || !own.hardware || !loadDeviceSupport) return null;
        const ds = await loadDeviceSupport();
        if (!ds || !ds.measuredFirmware || !ds.factsFromDevice || !ds.firmwareFits) return null;
        const suggested = ds.measuredFirmware(own.chip, ds.factsFromDevice(own.hardware));
        return { suggested, fits: (firmware) => ds.firmwareFits(firmware, suggested) };
    } catch (_) {
        return null;   // offline, or the site unreachable: the offer stays by name
    }
}

// A running device that reports its facts is offered its own firmware and every firmware its board fits (firmwareFits), across names.
function fitsAcrossNames(ownFirmwareKey, fits, firmware) {
    return firmwareChip(firmware) === firmwareChip(ownFirmwareKey) && (firmware === ownFirmwareKey || fits(firmware));
}

// The chip a firmware variant is built for, as a device reports it: esp32s3 for esp32s3-n16r8, esp32p4 for esp32p4rev1, esp32 for esp32-eth.
function firmwareChip(firmware) {
    return firmware.split("-")[0].replace(/rev\d+$/, "");
}

// A catalog chip family as firmware keys spell it: "ESP32-S3" is esp32s3.
function chipKey(family) {
    return String(family || "").toLowerCase().replace(/-/g, "");
}

// The other way: a chip key as the catalog and esptool name the family, esp32s3 is "ESP32-S3", esp32 the classic "ESP32"; another key as given.
function chipFamilyOf(key) {
    const k = String(key || "");
    return k === "esp32" ? "ESP32" : /^esp32[a-z]/.test(k) ? `ESP32-${k.slice(5).toUpperCase()}` : k;
}

// The host builds of the firmware registry (moondeck/build/firmwares.py), written here by
// generate_firmwares.py because the picker is embedded in the firmware, where no firmwares.json
// can be fetched. `label` names a build in the Device row and the Firmware option.
// <generated:host-builds>
const HOST_BUILDS = [
    {"key": "host-macos-arm64", "label": "macOS arm64", "assets": ["^MoonLight-macos-arm64-v.+\\.dmg$", "^MoonLight-macos-arm64-v.+\\.tar\\.gz$"]},
    {"key": "host-windows-x64", "label": "Windows x64", "assets": ["^MoonLight-windows-x64-v.+-setup\\.exe$", "^MoonLight-windows-x64-v.+\\.zip$"]},
    {"key": "host-linux-x64", "label": "Linux x64", "assets": ["^moonlight_.+_amd64\\.deb$", "^MoonLight-linux-x64-v.+\\.tar\\.gz$"]},
    {"key": "host-linux-arm64", "label": "Linux arm64", "assets": ["^moonlight_.+_arm64\\.deb$", "^MoonLight-linux-arm64-v.+\\.tar\\.gz$"]},
    {"key": "host-android-arm64", "label": "Android arm64", "assets": ["^MoonLight-android-arm64-v.+\\.apk$"]},
];
// </generated:host-builds>
const HOST_LABEL = Object.fromEntries(HOST_BUILDS.map(b => [b.key, b.label]));

// A board built before the 2026-11-21 rename reports its firmware's old name; each maps to the firmware that serves it now (OLD_NAMES in the registry, written here by generate_firmwares.py).
// <generated:old-names>
const OLD_FIRMWARE_NAMES = {"esp32": "esp32-lite", "esp32-16mb": "esp32", "esp32-pico": "esp32", "esp32-eth": "esp32-ethonly", "esp32-wrover": "esp32-rev1-lite", "esp32s3-zero": "esp32s3-qspi-lite", "esp32s3-n8r2": "esp32s3-qspi", "esp32s3-n8r8": "esp32s3-opi", "esp32s3-n16r8": "esp32s3-opi", "esp32s3-n32r16": "esp32s3-opi-oflash", "esp32p4rev1-eth-wifi": "esp32p4rev1", "esp32p4rev3-eth-wifi": "esp32p4rev3", "esp32p4rev1-eth": "esp32p4rev1", "esp32p4rev3-eth": "esp32p4rev3"};
// </generated:old-names>

// The firmware name to match a board's reported one against `firmwares`: its own when the release has it, else the one that serves it now.
function servedName(reported, firmwares) {
    if (!reported || (firmwares || []).some(f => f.firmware === reported)) return reported;
    return OLD_FIRMWARE_NAMES[reported] || reported;
}

// Which host archive belongs to the machine viewing this page. Null on an OS we do not package,
// which leaves the list empty rather than offering a download that will not run.
function hostKeyForThisHost() {
    const p = (navigator.platform || "") + " " + (navigator.userAgent || "");
    if (/Win/i.test(p)) return "host-windows-x64";
    // Before Linux, which both carry: a phone or tablet says Android, a Quest's browser names the headset.
    if (/Android|Quest|OculusBrowser/i.test(p)) return "host-android-arm64";
    if (/Mac/i.test(p)) return "host-macos-arm64";
    if (/Linux|X11/i.test(p)) return /aarch64|arm64/i.test(p) ? "host-linux-arm64" : "host-linux-x64";
    return null;
}

// ---------------------------------------------------------------------------
// 5. Relative-time helper
// ---------------------------------------------------------------------------

// "2 days ago", "in 3 hours", etc. Uses Intl.RelativeTimeFormat (Chrome 71+,
// every modern browser). 15 lines, no external library.
const rtf = new Intl.RelativeTimeFormat("en", { numeric: "auto" });
// The moving prerelease's tag is always `latest`; which build that is lives in its name, the version string the release workflow writes.
/// A release as a person reads it: a stable release by its tag, the moving prerelease as `latest` plus its version.
function releaseLabel(r) {
    return r.tag_name === "latest" && r.name && r.name !== r.tag_name ? `latest ${r.name}` : r.tag_name;
}

function relativeTime(iso) {
    if (!iso) return "";
    const diffMs = new Date(iso) - new Date();
    const units = [
        ["year",   365 * 24 * 60 * 60 * 1000],
        ["month",   30 * 24 * 60 * 60 * 1000],
        ["week",     7 * 24 * 60 * 60 * 1000],
        ["day",          24 * 60 * 60 * 1000],
        ["hour",              60 * 60 * 1000],
        ["minute",                 60 * 1000],
    ];
    for (const [unit, ms] of units) {
        if (Math.abs(diffMs) >= ms) return rtf.format(Math.round(diffMs / ms), unit);
    }
    return rtf.format(Math.round(diffMs / 1000), "second");
}

// ---------------------------------------------------------------------------
// 6. DOM construction + event wiring
// ---------------------------------------------------------------------------

// The device catalog + chip-detection logic (loadDevices / fillDeviceOptions /
// applyDetectedChip) lives in install-picker-devices.js and is injected via
// init({ deviceSupport }): WEB INSTALLER ONLY. This file embeds into the device
// firmware (embed_ui.cmake), and the device's OTA picker passes no deviceSupport,
// so none of that code ships on the device. render() reaches the injected
// functions through state.deviceSupport; every use is guarded by it being set.

// Builds the picker UI into `state.container`. Idempotent — calling more than
// once just rebuilds.
//
// Uses the same `.control-row` / `.control-label` / `<select>` shape as the
// rest of `createControl()` in app.js so the picker visually integrates with
// the card it's mounted in. The web installer overrides these with its own
// styles in mooninstaller/index.html, which gives the installer page the same
// look without app.js loading.
// Draw the field rows immediately, before the network fetches resolve, so the
// user sees the full form straight away instead of a lone "Loading…" line that
// pops into Release/Device/Firmware on a slow connection. Each <select> is
// disabled and shows a spinning "Loading…" placeholder until render() swaps in
// the real options. Same row markup as render() so the swap is seamless. The
// Device row is included whenever the picker is in device-picker mode. If the
// catalog ends up empty, render() simply omits it (the skeleton row vanishes on
// the swap, which on a fast same-origin deviceModels.json fetch is imperceptible).
function renderSkeleton(state) {
    // A select can't host an animated element in its option text, so the spinning
    // ring (.rp-spinner, styled by the installer page) sits in the row next to a
    // disabled select showing a plain "Loading…" placeholder. Where .rp-spinner
    // isn't defined (the on-device picker's host page), the span is simply empty —
    // the "Loading…" text still reads as a waiting state.
    const field = `<span class="rp-spinner"></span>` +
        `<select class="rp-select" disabled><option>Loading…</option></select>`;
    const row = (label) =>
        `<div class="control-row"><span class="control-label">${label}</span>${field}</div>`;
    const deviceRow = state.enableDevicePicker ? row("Device") : "";
    state.container.innerHTML = row("Release") + deviceRow + row("Firmware") + `
        <div class="control-row rp-status-row">
            <span class="control-label"></span>
            <span class="rp-status">Fetching releases…</span>
        </div>`;
}

// The Releases row saying why no release can be picked, with the caller's other ways to install (a URL, a file) kept below it, unless the
// caller's extras need a release to install with, as the map's move does.
function renderStatus(state, text) {
    state.container.innerHTML =
        `<div class="control-row"><span class="control-label">Releases</span><span class="rp-status"></span></div>`;
    state.container.querySelector(".rp-status").textContent = text;
    if (state.installRowExtras && !state.extrasNeedRelease) state.container.appendChild(state.installRowExtras);
}

function render(state) {
    // newest-first; releases without `published_at` (drafts) sort last.
    const sorted = state.releases.slice().sort((a, b) => {
        const aT = a.published_at ? Date.parse(a.published_at) : 0;
        const bT = b.published_at ? Date.parse(b.published_at) : 0;
        return bT - aT;
    });
    state.sortedReleases = sorted;

    // Row order: Release → Device → Firmware. Release first because it's the version the user wants to flash (the picker's primary identity); Device second so the firmware narrowing happens in front of Firmware; Firmware last so it shows the narrowed list immediately below the device that filtered it.
    // The device row only renders when (a) the caller didn't opt out and (b) the catalog loaded: on-device OTA passes enableDevicePicker:false, since a device flashing itself already knows what it is, and a catalog that failed to load on the web installer (rare) falls back to a two-row Release+Firmware layout with no narrowing.
    // In host mode the target is the computer viewing the page rather than a device, so there is no catalog to narrow by. The web installer draws its own Device row (a picture grid it hides in this mode), so naming the computer here would be a second one; only the on-device card, which has no device row of its own, gets the static label.
    const hostMode = state.ownFirmwareKey === HOST_DOWNLOAD;
    const deviceRow = (hostMode && !state.enableDevicePicker) ? `
        <div class="control-row">
            <span class="control-label">Device</span>
            <span class="rp-status">${HOST_LABEL[state.downloadKey || hostKeyForThisHost()] || "this computer"}</span>
        </div>` : (!hostMode && state.enableDevicePicker && state.devices.length > 0) ? `
        <div class="control-row">
            <span class="control-label">Device</span>
            <select id="rp-device" class="rp-select"></select>
        </div>` : "";
    state.container.innerHTML = `
        <div class="control-row">
            <span class="control-label">Release</span>
            <select id="rp-release" class="rp-select"></select>
        </div>` + deviceRow + `
        <div class="control-row">
            <span class="control-label">Firmware</span>
            <select id="rp-firmware" class="rp-select"></select>
        </div>
        <div class="control-row" id="rp-lite-row" hidden>
            <span class="control-label"></span>
            <span class="rp-status">-lite: the 4 MB tier, with fewer features to fit. <a href="${LITE_TIER_URL}" target="_blank" rel="noopener">What it leaves out</a></span>
        </div>
        <div class="control-row" id="rp-install-row">
            <span class="control-label"></span>
            <button id="rp-install" class="action-btn" type="button">Install</button>
        </div>
        <div class="control-row rp-status-row">
            <span class="control-label"></span>
            <span id="rp-status" class="rp-status"></span>
        </div>
    `;
    // installRowExtras: caller-owned element slotted right before the
    // Install row. Re-attached on every render() so the row survives the
    // innerHTML reset above. insertBefore moves the existing DOM node
    // rather than cloning — the caller wires the listeners once and they
    // keep firing across renders.
    if (state.installRowExtras) {
        const installRow = state.container.querySelector("#rp-install-row");
        // BEFORE the Install row by default, which is where an option that MODIFIES the install
        // belongs (the web installer's erase checkbox). `extrasAfterInstall` puts them after
        // instead, for rows that are alternative ways to install rather than options on this one:
        // the device card's URL and File rows, which otherwise pushed the Install button away
        // from the two dropdowns it acts on.
        if (state.extrasAfterInstall) installRow.after(state.installRowExtras);
        else state.container.insertBefore(state.installRowExtras, installRow);
    }

    const deviceEl = state.container.querySelector("#rp-device");
    const releaseEl = state.container.querySelector("#rp-release");
    const firmwareEl = state.container.querySelector("#rp-firmware");
    const installBtn = state.container.querySelector("#rp-install");
    const statusEl = state.container.querySelector("#rp-status");

    if (deviceEl && state.deviceSupport) {
        // Full catalog, no chip filter yet. The "(any device)" pass-through
        // means the firmware dropdown shows every compatible firmware, just
        // as if the device picker didn't exist.
        state.deviceSupport.fillDeviceOptions(deviceEl, state.devices, "(any device)");
        // Restore the user's last picked device if it's still in the catalog
        // (the catalog may have changed since their last visit; falling
        // through to "(any device)" if their pick is gone is the safe shape).
        // The parameter is ours to name, so there is one spelling of it. The storage key below is
        // NOT ours: it sits in a visitor's browser under the name it was written with, which is why
        // that one keeps a fallback and this one does not.
        //
        // ONCE PER MOUNT. render() runs again on every setHostMode() toggle, so resolving here
        // each time re-applied `?device=` over a device the visitor picked afterwards: open a
        // device link, pick another, switch to the host target and back, and the link's device
        // returned. The flag makes the link a default rather than a standing instruction.
        if (!state.deviceResolved) {
            state.deviceResolved = true;
            // `??`, not `||`: an explicit "(any device)" is stored as "", which is falsy, so `||`
            // read a deliberate "no device" as "nothing saved" and fell through to the legacy key.
            const saved = state.targetChip ? null : safeLocalGet(PREF_DEVICE_KEY) ?? safeLocalGet(PREF_DEVICE_KEY_LEGACY);   // a device card's picker keeps no pick of its own
            const wantedDevice = urlParam("device") ?? saved;
            if (wantedDevice === "") {
                state.selectedDevice = "";
            } else if (wantedDevice && state.devices.find(b => b.name === wantedDevice)) {
                state.selectedDevice = wantedDevice;
            }
        }
        deviceEl.value = state.selectedDevice || "";
    }

    // One option per release, newest-first. RC tags carry a "(beta)" suffix
    // and a different color so a casual user can't mistake them for a
    // production release. The compatibility filter at the firmware step
    // handles the "is this binary for my chip?" question, so the release
    // dropdown doesn't pre-filter on it — a user can still see every release
    // that exists, even ones whose binaries don't match their firmware.
    //
    // Use textContent rather than innerHTML so a tag name that contains
    // HTML (a compromised release tag, a typo with a literal `<`) renders
    // as text instead of getting injected. r.tag_name is release-feed-supplied
    // — outside our control once the picker fetches it.
    releaseEl.replaceChildren();
    sorted.forEach((r, i) => {
        const opt = document.createElement("option");
        opt.value = String(i);
        const flag = r.prerelease ? " (beta)" : "";
        const age = relativeTime(r.published_at);
        opt.textContent = `${releaseLabel(r)}${flag} · ${age}`;
        releaseEl.appendChild(opt);
    });

    // Default selection order:
    //   1. Last release tag the user picked, if it's still in the list.
    //   2. Newest stable.
    //   3. Newest prerelease (falls through when no stable exists yet).
    const wantedTag = urlParam("release") || safeLocalGet(PREF_RELEASE_KEY);
    const savedIdx = wantedTag ? sorted.findIndex(r => r.tag_name === wantedTag) : -1;
    const firstStable = sorted.findIndex(r => !r.prerelease);
    state.releaseIdx = savedIdx >= 0 ? savedIdx
                     : firstStable >= 0 ? firstStable
                     : 0;
    releaseEl.value = String(state.releaseIdx);

    // Whether the firmware dropdown currently holds a valid, flashable selection.
    // refreshFirmwareDropdown() sets it; applyInstallEnabled() ANDs it with the
    // port gate so a port-change can re-enable/disable Install without rebuilding
    // the dropdown.
    let firmwareReady = false;

    // Final Install-button gate: a valid firmware AND nothing the host names blocking it. Shows the
    // reason as the button title so the disabled state isn't a mystery.
    function applyInstallEnabled() {
        const why = state.blocker ? state.blocker() : "";
        installBtn.disabled = state.installing || !(firmwareReady && !why);   // one install at a time, whatever a host's refresh asks
        installBtn.title = !firmwareReady ? "Select a firmware to flash" : why;
    }
    state.applyInstallEnabled = applyInstallEnabled;

    function refreshFirmwareDropdown() {
        firmwareEl.disabled = false;  // re-enable in case prior state had a single-firmware device
        firmwareReady = false;
        const r = sorted[state.releaseIdx];
        if (!r) {
            firmwareEl.innerHTML = `<option value="">—</option>`;
            installBtn.disabled = true;
            return;
        }
        // A host archive and a flashable firmware are never alternatives in the same list:
        // the web installer with no ownFirmwareKey accepts every candidate, which would otherwise
        // offer "macOS arm64" as something to flash onto an ESP32. The target picked in the Port
        // row decides which kind is on offer.
        const wantHost = state.ownFirmwareKey === HOST_DOWNLOAD;
        const own = servedName(state.ownFirmwareKey, r.firmwares);
        let compatible = (r.firmwares || [])
            .filter(f => ofOfferedKind(f, state.ownFirmwareKey))
            // A MoonBase key is a CHIP ("esp32s3"), not a firmware variant, so the variant rule
            // (which strips -eth and compares) does not apply: an exact chip match is the whole
            // question, and offering another chip's image is what the device's own header check
            // exists to refuse.
            .filter(f => offersFirmware({ ...state, ownFirmwareKey: own }, f.firmware));
        // Narrow by selected device (web installer only, since selectedDevice stays
        // null on the on-device picker since the device <select> isn't rendered).
        // Defensive: a device the user picked that isn't in the catalog (e.g.
        // catalog edited mid-session) skips the narrow — better than rejecting
        // every firmware silently.
        // With no specific device chosen (a generic entry or the pass-through), what the board tells about itself
        // names the one firmware (measuredFirmware); a specific device keeps its own list.
        const device = state.selectedDevice ? state.devices.find(b => b.name === state.selectedDevice) : null;
        const measured = !wantHost && state.detectedFacts && (!device || /generic/i.test(device.name))
            ? state.deviceSupport.measuredFirmware(state.detectedChip, state.detectedFacts) : null;
        let mismatch = "";
        if (measured && measured.firmware) {
            compatible = compatible.filter(f => f.firmware === measured.firmware);
        } else if (device && !wantHost) {
            // A chosen device's firmware is checked against what the board told: a mismatch names the facts rather than installing.
            const board = state.detectedFacts ? state.deviceSupport.measuredFirmware(state.detectedChip, state.detectedFacts) : null;
            compatible = compatible.filter(f => device.firmwares.includes(f.firmware) && state.deviceSupport.firmwareFits(f.firmware, board));
            if (!compatible.length && board && board.firmware && !device.firmwares.some(fw => state.deviceSupport.firmwareFits(fw, board))) {
                mismatch = `${device.name} takes ${device.firmwares.join(" or ")}, and this board reads ${board.note}: pick "Other / generic" to install that`;
            }
        }
        if (compatible.length === 0) {
            // Distinguish the no-match reasons:
            //   - download mode with no archive for this OS.
            //   - a device whose firmware exists in ANOTHER release we can see
            //     but not the selected one → a newer firmware variant (e.g. a
            //     device added after the last stable). Point the user at the
            //     release that has it instead of dead-ending. This is exactly
            //     the case for devices added between releases: their binary only
            //     lands in `latest` / the next tag, not the older stable.
            //   - otherwise → genuinely no build for this device/firmware.
            let reason;
            if (mismatch) {
                reason = mismatch;   // the chosen device's firmware differs from what the board told
            } else if (state.ownFirmwareKey === HOST_DOWNLOAD) {
                reason = (state.downloadKey || hostKeyForThisHost())
                    ? "this release has no build for this host"
                    : "no host build is packaged for your OS: build from source";
            } else if (state.selectedDevice) {
                const device = state.devices.find(b => b.name === state.selectedDevice);
                const wanted = device ? device.firmwares : [];
                // Newest other release whose assets include a firmware this device needs.
                const elsewhere = sorted.find((rel, idx) =>
                    idx !== state.releaseIdx
                    && (rel.firmwares || []).some(f => wanted.includes(f.firmware)));
                reason = elsewhere
                    ? `${state.selectedDevice} needs a newer release, select ${elsewhere.tag_name}${elsewhere.prerelease ? " (beta)" : ""} above`
                    : `no compatible firmware for ${state.selectedDevice} in this release`;
            } else {
                reason = "no compatible firmwares in this release";
            }
            firmwareEl.innerHTML = `<option value="">— ${reason} —</option>`;
            installBtn.disabled = true;
            state.firmware = "";
            showLiteHint();
            return;
        }
        // Same XSS guard as the release dropdown: textContent over innerHTML.
        // f.firmware comes from parseFirmwaresFromAssets parsing GitHub asset
        // names with a strict regex, so the risk is lower here, but
        // consistency wins.
        firmwareEl.replaceChildren();
        compatible.forEach(f => {
            const opt = document.createElement("option");
            opt.value = f.firmware;
            // The dropdown shows the bare firmware key, so a variant that flashes but
            // is unverified must carry its own visible warning here — the firmwares.json
            // `description` isn't loaded by the picker (it parses names from release asset
            // filenames), so a user picking blind would see nothing.
            // A host entry is a download, so name the file rather than the variant key: the
            // user is about to receive that file and will look for it by name.
            opt.textContent = f.isHost
                ? HOST_LABEL[f.firmware] || f.firmware
                : EXPERIMENTAL_FIRMWARES.has(f.firmware)
                    ? `⚠️ ${f.firmware} (untested: no device to verify on)`
                    : state.suggested && f.firmware === state.suggested.firmware && f.firmware !== own
                        ? `${f.firmware} (suggested for this board: ${state.suggested.note.split(":")[0]})`
                        : f.firmware;
            firmwareEl.appendChild(opt);
        });
        // The button says what it will do. A host entry is downloaded and opened by the user;
        // a firmware is flashed by the device. Same control, two honest verbs.
        const selEntry = compatible.find(f => f.firmware === state.firmware) || compatible[0];
        installBtn.textContent = (selEntry && selEntry.isHost) ? "Download" : "Install";

        // Precedence: own firmware > last user pick > device default > first
        // compatible.
        //   1. The device's currently-flashed firmware (ownFirmwareKey) wins
        //      because the OTA picker's natural default is "re-flash what
        //      I'm running" — even if last week the user flashed something
        //      else. Only present on the on-device picker; the web installer
        //      passes null so this branch falls through.
        //   2. localStorage saved pick wins next: a returning user expects
        //      their last choice to stick across page loads, including the
        //      case where they once picked a non-default variant (e.g. esp32-ethonly
        //      on Olimex, whose default is esp32-lite). Filtered through `compatible`
        //      so a stale saved value (release dropped that firmware) falls
        //      through harmlessly.
        //   3. The device's default firmware: the FIRST entry in its `firmwares`
        //      array (firmwares[0] is the default by convention). Fallback for
        //      first-time visitors.
        //   4. First option in the narrowed list — last-resort fallback.
        const savedFirmware = safeLocalGet(PREF_FIRMWARE_KEY);
        const savedHere = savedFirmware && compatible.find(f => f.firmware === savedFirmware);
        // A link naming a firmware outranks every default below it, including the running
        // one: the sender knows which image they mean.
        const linkFirmware = urlParam("firmware");
        const linkHere = linkFirmware && compatible.find(f => f.firmware === linkFirmware);
        let preferred = null;
        if (linkHere) {
            preferred = linkFirmware;
        } else if (own && compatible.find(f => f.firmware === own)) {
            preferred = own;
        } else if (savedHere) {
            preferred = savedFirmware;
        } else if (state.selectedDevice) {
            const device = state.devices.find(b => b.name === state.selectedDevice);
            const deviceDefault = device && device.firmwares && device.firmwares[0];
            if (deviceDefault && compatible.find(f => f.firmware === deviceDefault)) {
                preferred = deviceDefault;
            }
        }
        state.firmware = preferred || compatible[0].firmware;
        firmwareEl.value = state.firmware;
        showLiteHint();
        // Single-firmware UX: when the narrow leaves exactly one option, the
        // <select> reads as a fixed badge (user sees what's being flashed but
        // can't change it — there's nothing to change to). Re-enabled at the
        // top of refreshFirmwareDropdown for the next call.
        firmwareEl.disabled = (compatible.length === 1);
        firmwareReady = true;
        applyInstallEnabled();   // a valid firmware — but still gated on the port
    }
    // One line under the field while a -lite firmware is picked, linking the one list of what the tier leaves out.
    function showLiteHint() {
        const row = state.container.querySelector("#rp-lite-row");
        if (row) row.hidden = !/-lite$/.test(state.firmware || "");
    }
    refreshFirmwareDropdown();

    releaseEl.addEventListener("change", () => {
        state.releaseIdx = Number(releaseEl.value);
        // Persist the tag name (not the index) — indexes shift when new releases
        // land, but tag names are stable identifiers.
        const r = sorted[state.releaseIdx];
        if (r) safeLocalSet(PREF_RELEASE_KEY, r.tag_name);
        refreshFirmwareDropdown();
    });

    firmwareEl.addEventListener("change", () => {
        state.firmware = firmwareEl.value;
        showLiteHint();
        // Only a flashable variant is worth remembering. There is one host archive per
        // host and the OS picks it, so storing it would just overwrite the ESP32 variant a
        // returning user chose.
        if (!state.firmware.startsWith("host-")) safeLocalSet(PREF_FIRMWARE_KEY, state.firmware);
    });

    if (deviceEl) {
        // Picking a device narrows the firmware dropdown and may pre-select
        // the device's default firmware (firmwares[0]). Persisted to localStorage so a
        // returning user (who usually flashes the same device over and over)
        // doesn't have to re-pick. Same rationale as PREF_FIRMWARE_KEY; a user
        // flashing a different device picks from the dropdown, and the new
        // choice persists.
        deviceEl.addEventListener("change", () => {
            state.selectedDevice = deviceEl.value;
            if (!state.targetChip) safeLocalSet(PREF_DEVICE_KEY, state.selectedDevice);
            refreshFirmwareDropdown();
        });
    }

    if (deviceEl && state.onDetect && state.deviceSupport) {
        // The detect routine: opens the serial port (via onDetect — the seam to
        // the serial/esptool code in install-orchestrator.js), reads the chip
        // family, narrows the device list to that family. The Detect BUTTON lives
        // in the host page (under the port picker), not here — the page calls
        // installPicker.runDetect() and shows the returned status string. This
        // keeps the button out of the firmware-embedded picker, and the
        // narrowing logic in the picker (which owns the device <select>).
        // Returns a status string for the caller to display ("" on success-less
        // states is never returned — applyDetectedChip always yields a message).
        state.runDetect = async (onStatus) => {
            if (onStatus) onStatus("Detecting…");
            // Clear any prior detection up front so a failed re-detect can't leave
            // the device list narrowed to a stale chip family (e.g. detect S3, then
            // a later detect fails on a wrong port — without this the list would
            // still hide the classic devices and claim an S3 was found).
            state.detectedChip = null;
            state.detectedFacts = null;
            let status;
            try {
                // A family ("ESP32", "ESP32-S3", ...) or, from an ESP32's detect, the family and what the board tells about itself.
                const detected = await state.onDetect();
                state.detectedChip = typeof detected === "string" ? detected : detected.family;
                state.detectedFacts = typeof detected === "string" ? null : state.deviceSupport.factsFromEsptool(detected.facts);
                status = state.deviceSupport.applyDetectedChip(state, deviceEl);
                status += measuredSuffix(state);
            } catch (e) {
                // Restore the full, unfiltered device list, since detection did not land,
                // so don't keep any narrowing from a previous attempt.
                state.deviceSupport.fillDeviceOptions(deviceEl, state.devices, "(any device)");
                state.selectedDevice = "";
                deviceEl.value = "";
                // Detect is optional: the full catalog is still shown, so the user can
                // pick their device and flash regardless. Say so, because a bare "Detect
                // failed" reads like a dead end. (A brand-new chip whose esptool-js /
                // device chip DB predates it can't be auto-identified yet, but its
                // firmware flashes fine once picked manually.)
                status = `Detect failed: ${e && e.message ? e.message : e}: pick your device below and flash anyway`;
            }
            if (!state.targetChip) safeLocalSet(PREF_DEVICE_KEY, state.selectedDevice || "");
            refreshFirmwareDropdown();
            if (onStatus) onStatus(status);
            return status;
        };
    }

    installBtn.addEventListener("click", async () => {
        const r = sorted[state.releaseIdx];
        if (!r || !state.firmware || state.installing) return;
        // Belt-and-suspenders: never flash without a picked port when the host
        // gates on one (the button is already disabled in that state, but a stale
        // enablement shouldn't let a flash through). The dropdown stays the place
        // to pick a port.
        if (state.blocker && state.blocker()) { applyInstallEnabled(); return; }
        const entry = pickedEntry(r.firmwares, state.firmware, state.ownFirmwareKey);
        if (!entry) return;
        // Mismatch guard: if Detect ran and the user then overrode the device to
        // one of a different chip family, confirm before flashing the wrong
        // binary (which would fail at the bootloader with a cryptic error).
        // Gated on detectedChip, which is only ever set on the web installer —
        // never reached on the on-device OTA build.
        if (state.detectedChip && state.selectedDevice) {
            const device = state.devices.find(b => b.name === state.selectedDevice);
            if (device && device.chip && device.chip !== state.detectedChip
                && !confirm(`You picked ${state.selectedDevice} (${device.chip}) but the connected device is ${state.detectedChip}. Flash anyway?`)) {
                return;
            }
        }
        // Install click is the strongest "yes, this is my choice" signal, so remember it
        // explicitly in addition to the on-change writes above, in case the user reaches
        // this point without having touched the dropdowns (defaults restored, click
        // straight through). Host keys are excluded for the reason given at that write.
        safeLocalSet(PREF_RELEASE_KEY, r.tag_name);
        if (!entry.isHost) safeLocalSet(PREF_FIRMWARE_KEY, state.firmware);
        state.installing = true;
        installBtn.disabled = true;
        statusEl.textContent = entry.isHost
            ? `Downloading ${releaseLabel(r)}…`
            : `Installing ${releaseLabel(r)} (${state.firmware})…`;
        try {
            // A caller that follows the install to its end answers what came of it, which the status line then says.
            const outcome = await state.onInstall(state.firmware, entry.manifestUrl, entry.binaryUrl, entry, releaseLabel(r), r.tag_name);
            statusEl.textContent = typeof outcome === "string" ? outcome
                : entry.isHost ? `Download started. Open it to install.`
                : `Install request sent — watch device status for progress.`;
        } catch (e) {
            statusEl.textContent = `Error: ${e && e.message ? e.message : e}`;
        } finally {
            // Recompute via the gate, not a blind enable — a flash with no port
            // picked (host gates on one) must stay disabled after the attempt.
            state.installing = false;
            applyInstallEnabled();
        }
    });
}

// ---------------------------------------------------------------------------
// Public entry point
// ---------------------------------------------------------------------------

// Pure helpers exported for unit testing (test/js/installer-firmware-merge.test.mjs).
// They take data and return data — no DOM, no fetch — so a node test can exercise
// the real functions rather than a re-implemented copy.
export { OLD_FIRMWARE_NAMES, servedName, parseFirmwaresFromAssets, mergeFirmwares, isCompatible, offersFirmware, releaseLabel, firmwareChip, chipKey, chipFamilyOf,
         loadReleases, latestStable, releaseByTag, releaseAsset, firmwareAssetName, moonbaseAssetName, migrateAssetName, mirrorUrl };

export const installPicker = {
    /**
     * Web installer only: switch between flashing a device over USB and downloading the
     * host build for the machine viewing the page. The port dropdown offers "This
     * computer" as an entry alongside the USB ports, and picking it lands here.
     *
     * The same download mode a host's Firmware card uses when its container or its user updates
     * it: isCompatible() maps HOST_DOWNLOAD to this host's archive, so the labels, the
     * Download button and the download itself follow with no second implementation. The
     * device picker is hidden while it is on, because no device is being flashed.
     */
    setHostMode(on) {
        const state = _lastState;
        // Called before init() finished mounting: remember it, and init applies it once the
        // state exists. Without this the host's opening default is silently dropped.
        if (!state) { _pendingHostMode = on; return; }
        const want = on ? HOST_DOWNLOAD : null;
        if (state.ownFirmwareKey === want) return;
        state.ownFirmwareKey = want;
        render(state);
    },

    /**
     * Mount a picker into the given container.
     * @param {object} opts
     * @param {HTMLElement} opts.container - DOM element to mount into.
     * @param {string|null} opts.ownFirmwareKey - device's MM_FIRMWARE_NAME for
     *   OTA compatibility filtering, or null for the web installer (no filter).
     * @param {(firmware: string, manifestUrl: string, binaryUrl: string, entry: object, label: string, tag: string) => Promise<string|void>} opts.onInstall
     *   - Called when the user clicks Install. The picker doesn't decide how
     *     to install: the caller decides. A string it answers is the final status line.
     * @param {() => Promise<string>} [opts.onDetect] - web installer only:
     *   opens the serial port and returns the connected chip-family string
     *   ("ESP32" / "ESP32-S3"). When provided, the picker renders a "Detect
     *   my device" button that narrows the device list to the detected family.
     *   Omit on the on-device OTA picker (no local serial) — the button then
     *   never renders. All serial/esptool work lives behind this callback.
     * @param {boolean} [opts.enableDevicePicker=true] - true on the web
     *   installer (renders a device <select> above firmware, narrows firmware
     *   list to the device's compatible variants); false on the on-device OTA
     *   picker where the device already knows its deviceModel (SystemModule).
     * @param {HTMLElement} [opts.installRowExtras] - optional caller-owned
     *   element rendered just above the Install button row. Web installer
     *   uses this for the "Erase chip first" checkbox; on-device OTA omits
     *   it. The picker re-attaches the SAME node on every render(), so
     *   listeners the caller wired on the element keep firing.
     * @param {boolean} [opts.extrasNeedRelease] - the extras install only
     *   with a release picked, so a release list that does not load shows
     *   its status alone (the map's move).
     * @param {string} [opts.targetChip] - another device's chip ("esp32s3") or revision line ("esp32p4rev3"), for a device's
     *   map installing onto it: the firmware and device lists hold that chip's only.
     * @param {object} [opts.deviceSupport] - the device-catalog + chip-detection
     *   helpers ({ loadDevices, fillDeviceOptions, applyDetectedChip }) from
     *   install-picker-devices.js. WEB INSTALLER ONLY: the Pages page imports
     *   that module and passes it here. Omitted on the on-device OTA picker, so
     *   the device code never has to ship in the firmware (this file embeds into
     *   the device; install-picker-devices.js does not). With no deviceSupport the
     *   device <select> is simply not populated and the picker is Release+Firmware.
     *
     *   This is dependency injection: the host that needs the optional device
     *   capability supplies it, and this shared file never imports the device
     *   module itself. That keeps the dependency pointing the right way (the
     *   embedded-everywhere picker knows nothing installer-specific) AND keeps the
     *   device code physically out of the firmware, since an `import` cannot, since the
     *   device would then have to embed the imported file too (no bundler /
     *   tree-shaking here; embed_ui.cmake gzips this file verbatim).
     */
    async init({ container, ownFirmwareKey, onInstall, onDetect = null,
                 enableDevicePicker = true, installRowExtras = null, blocker = null,
                 moonbaseOnly = false, extrasAfterInstall = false, extrasNeedRelease = false,
                 deviceSupport = null, extraFirmwaresByTag = null, targetChip = null, downloadKey = null,
                 ownHardware = null, loadDeviceSupport = null }) {
        const state = makeState();
        state.container = container;
        state.ownFirmwareKey = ownFirmwareKey || null;
        state.onInstall = onInstall;
        state.onDetect = onDetect;
        state.enableDevicePicker = enableDevicePicker;
        state.installRowExtras = installRowExtras;
        state.extrasAfterInstall = extrasAfterInstall;
        state.extrasNeedRelease = extrasNeedRelease;
        // Offer the MOONBASE image instead of the app firmwares: one per chip, unversioned, and
        // installed into the factory slot. The on-device card sets this from its image selector.
        state.moonbaseOnly = moonbaseOnly;
        state.blocker = blocker;
        state.deviceSupport = deviceSupport;
        state.targetChip = targetChip;
        // In download mode the package for this firmware key, a device's own build on its card; null is the computer viewing the page.
        state.downloadKey = downloadKey;

        // Show the full field skeleton immediately (each select spins) instead of
        // a single "Loading…" row, so a slow release fetch doesn't leave the form
        // looking empty under the Port row. render() replaces this on success;
        // the error branches below replace it with their message.
        renderSkeleton(state);
        // Parallel: the release feed, asked past the HTTP cache since a picker opens to install what is new, + local deviceModels.json
        // (fast, ~5ms). The devices fetch only runs when the device picker is on AND
        // the host injected deviceSupport (web installer): the on-device OTA picker
        // does neither, so it skips the fetch and ships no device code.
        const [data, devices, suggestion] = await Promise.all([
            loadReleases({ revalidate: true }),
            (enableDevicePicker && deviceSupport) ? deviceSupport.loadDevices() : Promise.resolve([]),
            deviceSuggestion(ownHardware, loadDeviceSupport),
        ]);
        if (suggestion) { state.suggested = suggestion.suggested; state.fits = suggestion.fits; }
        state.devices = targetChip ? devices.filter(d => chipKey(d.chip) === firmwareChip(targetChip)) : devices;
        _lastState = state;
        // Honour a mode the host chose while the release fetch was still in flight.
        if (_pendingHostMode !== null) {
            if (_pendingHostMode) state.ownFirmwareKey = HOST_DOWNLOAD;
            _pendingHostMode = null;
        }
        if (!data) return renderStatus(state, "The release list does not load; refresh to retry.");
        // Normalize: enrich each release with its parsed firmwares list, then
        // merge in any locally-staged firmwares for that tag (preview only — the
        // host injects extraFirmwaresByTag so a brand-new firmware that isn't in
        // the published release's assets yet is still flashable from local bins;
        // a local entry overrides a same-named published one).
        state.releases = data.map(r => ({
            tag_name: r.tag_name,
            name: r.name || r.tag_name,
            prerelease: !!r.prerelease,
            published_at: r.published_at || r.created_at,
            html_url: r.html_url,
            firmwares: mergeFirmwares(
                parseFirmwaresFromAssets(r.assets, r.tag_name, state.moonbaseOnly),
                extraFirmwaresByTag && extraFirmwaresByTag[r.tag_name]),
        }))
        // Drop releases with zero usable firmwares (no firmware-* / manifest-* assets).
        .filter(r => r.firmwares.length > 0);

        if (state.releases.length === 0) return renderStatus(state, "No releases with installable firmware found.");
        render(state);
        // This picker's own picked device, for a host with several pickers on its page, where the getters below answer the last one mounted.
        return { selectedDeviceEntry: () => state.devices.find(d => d.name === state.selectedDevice) || null,
                 refresh: () => state.applyInstallEnabled && state.applyInstallEnabled() };
    },

    /**
     * Re-evaluate the Install button's enabled state — call from the host
     * whenever what its blocker reads changes, the web installer's USB port.
     * No-op until the picker has rendered (applyInstallEnabled is wired during render()).
     */
    notifyReadyChanged() {
        if (_lastState && _lastState.applyInstallEnabled) _lastState.applyInstallEnabled();
    },

    /**
     * Returns the user-picked device name (catalog `name` field) from the
     * most recently mounted picker, or "" when the picker is in
     * "(any device)" mode, the catalog is unavailable, or the picker isn't
     * mounted yet. Used by the install-orchestrator to know what to push
     * via Improv APPLY_OP (the device-model ops are applied as REST-over-serial) after WiFi provisioning succeeds.
     */
    getSelectedDevice() {
        return _lastState ? (_lastState.selectedDevice || "") : "";
    },

    /**
     * The picked device's chip family from deviceModels.json ("ESP32-S3",
     * "ESP32-S31", …), or "" when no device is picked / not in the catalog. The
     * host uses it to special-case chips the browser flasher can't handle.
     */
    getSelectedDeviceChip() {
        if (!_lastState || !_lastState.selectedDevice || !_lastState.devices) return "";
        const entry = _lastState.devices.find(b => b.name === _lastState.selectedDevice);
        return (entry && entry.chip) || "";
    },

    /**
     * The picked device's deviceModels.json TX-power cap
     * (the WiFi entry's controls.txPowerSetting), or null when the device has none /
     * no device is picked. The orchestrator pushes it over Improv BEFORE
     * provisioning: brown-out-prone devices (a weak LDO / marginal supply) fail their first
     * association at full power, so the cap can't wait for the post-online
     * HTTP fan-out.
     */
    getSelectedDeviceTxPower() {
        if (!_lastState || !_lastState.selectedDevice || !_lastState.devices) return null;
        const entry = _lastState.devices.find(b => b.name === _lastState.selectedDevice);
        // Each device's state document carries its own controls; the TX-power cap lives on the
        // Network.WiFi child's.
        const net = entry && entry.state && entry.state.Network;
        const v = net && net.WiFi && net.WiFi.txPowerSetting;
        // The SET_TX_POWER RPC validates a whole-dBm value in 0..21 (platform.h);
        // reject anything outside that so a bad catalog value can't poison the
        // brown-out mitigation path.
        return (Number.isInteger(v) && v >= 0 && v <= 21) ? v : null;
    },

    /**
     * Chip family from the last successful Detect ("ESP32" / "ESP32-S3"), or ""
     * if Detect hasn't run / failed / isn't wired. Always "" on the on-device
     * OTA picker (no onDetect). Currently informational; the mismatch guard at
     * install time reads state.detectedChip directly.
     */
    getDetectedChip() {
        return _lastState ? (_lastState.detectedChip || "") : "";
    },

    /**
     * Forget the last Detect's chip — call when the user re-picks a port, so the
     * port dropdown doesn't briefly show the previous port's chip before the
     * fresh detect lands. runDetect() also clears it at its start; this covers
     * the window before that runs.
     */
    clearDetectedChip() {
        if (_lastState) { _lastState.detectedChip = null; _lastState.detectedFacts = null; }
    },

    /**
     * Detect the connected chip and narrow the device list to its family. Called
     * by the host's "Detect my device" button (under the port picker) and auto-
     * fired after a fresh port grant (the ESP Web Tools / ESPHome model: detect
     * immediately on connect). `onStatus(text)` is invoked with "Detecting…"
     * then the final status ("Detected ESP32-S3 — …" / "Detect failed: …") so
     * the page can show progress; the final string is also returned. No-op
     * returning "" if the picker isn't mounted or detect isn't wired (on-device
     * OTA). Never throws — failures come back as a status string.
     */
    async runDetect(onStatus) {
        if (_lastState && _lastState.runDetect) return await _lastState.runDetect(onStatus);
        return "";
    },
};
