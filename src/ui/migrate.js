// The migration engine and its data: THE authoritative log of every machine-mappable schema
// break, applied in the BROWSER to a config backup before upload, the device never executes
// migration logic (its loader ignores unknown keys, defaults absent ones, clamps stale values,
// and names on File Manager a module it drops). MIGRATING.md keeps only the breaks no map can express (erase-flash moves,
// behavior changes) and points here for the rest.
//
// Rules of this file:
//  - CUMULATIVE: entries only append, dated newest-first inside each map. Each firmware release
//    embeds the map as of that release, so every release's Restore migrates any older backup
//    exactly TO that release, no version stamps needed.
//  - RETIRED NAMES ARE RESERVED: the maps apply unconditionally, so a retired file, type,
//    control, or option name must never be reintroduced with a new meaning.
//  - Three honesty levels, matching what an entry actually preserves: plain renames map
//    silently-but-reported; deterministic value moves `set` the new value; anything
//    chip-dependent or semantics-changing gets a "review" report entry instead of a guess.
//  - A control retired on purpose is a CONTROL_RETIREMENTS entry: dropped from the backup and
//    reported "retired" with its reason, a known break rather than a missing control.
//  - A control that moves to a wired child module is a CHILD_MOVES entry: a transform stage after the renames, the one non-rename break so far.

import { typeDisplayName, kNameMax } from "./help.js";

// Old .config filename → new (the file IS the module's typeName).
export const FILE_RENAMES = {
    "Layers.json": { to: "Effects.json", date: "2026-08-08" },   // Layers container → Effects (L.E.D. naming)
    "LayoutGroup.json": { to: "Layouts.json", date: "2026-05" }, // early container type renames
    "DriverGroup.json": { to: "Drivers.json", date: "2026-05" },
};

// Old module type value (any "type" / "N.type" key) → new type. `set` writes a control the
// merge made explicit when its value is deterministic; `review` flags what a map cannot decide.
export const TYPE_RENAMES = {
    // Rainbow is Gradient on the diagonal: the palette once across x and y, the same through the depth, and every entry however dark; a turn took Rainbow one beat of its speed, Gradient 8 beats of the tempo.
    "RainbowEffect": { type: "GradientEffect", date: "2026-12-30", set: { "xRepeat": 1, "yRepeat": 1, "zRepeat": 0, "minRGB": 0 },
                       review: "set the Effects card's tempo to 8 times Rainbow's speed, 255 at most: Gradient turns once in 8 beats" },
    // LavaLamp is Metaballs' lava mode on its three blobs; its bpm, radius and intensity carry over by name, the gain one step of 256 higher than the lamp's.
    "LavaLampEffect": { type: "MetaballsEffect", date: "2026-12-29", set: { "mode": "lava", "count": 3 } },
    // Random and StarSky folded into Twinkle, whose modes are the curves over a light's cycle and whose density and floor replace their own controls.
    "RandomEffect": { type: "TwinkleEffect", date: "2026-12-23", set: { "mode": "random" },
                      review: "set density and tempo on the Effects card: Random's fade has no equivalent" },
    "StarSkyEffect": { type: "TwinkleEffect", date: "2026-12-23", set: { "mode": "twinklefox", "floor": 40 },
                       review: "a night sky: on the Effects card a density near 4% and a low tempo, and the Starlight palette" },
    // Every service is named for its role, so OSC takes the Service suffix its siblings carry.
    "OscModule": { type: "OscService", date: "2026-10-15" },
    // The scanner became the board's I2C bus, which every device on it shares; its sda and scl carry over.
    "I2cScanModule": { type: "I2cBusModule", date: "2026-10-06" },
    // The library of named channel wirings takes the DMX industry term. Its list control follows (CONTROL_RENAMES).
    "LightPresetsModule": { type: "FixtureProfilesModule", date: "2026-10-03" },
    // The two arcade effects took moon names: MoonMan chomps among the invaders, MoonInvaders marches ghosts. Their count controls follow (CONTROL_RENAMES).
    "PacmanEffect": { type: "MoonManEffect", date: "2026-11-17" },
    "SpaceInvadersEffect": { type: "MoonInvadersEffect", date: "2026-11-17" },
    "Layers": { type: "Effects", date: "2026-08-08" },
    // Noise2D folded into Noise, which renders the same field on a panel. Noise2D's `speed` (a 0..15
    // divisor) and its `scale` in lights have no equivalent: Noise takes its rate from the Effects
    // card's `tempo` and counts its `scale` in blobs across the picture.
    "Noise2DEffect": { type: "NoiseEffect", date: "2026-09-05",
                       review: "set the Effects card's tempo and Noise's scale: Noise2D's speed and scale have no equivalent" },
    // Infrared was rebuilt around learned-code ROWS, so the single-target controls it used to
    // carry (`code on/off`, `code brightness up`, ...) have no equivalent: the codes themselves
    // are gone and the remote has to be re-learned. The module carries over, which is what stops
    // it vanishing from the tree on boot.
    "IrService": { type: "InfraredService", date: "2026-09-02",
                   review: "re-learn the remote: the old per-action code controls became rows" },
    // The three parallel drivers merge into ParallelLedDriver + a `peripheral` Select (values
    // per the peripheral-option rename in CONTROL_VALUE_RENAMES). Parlio and the MoonI80
    // backend map deterministically; the esp_lcd backend's name depends on the chip, review,
    // not a guess.
    "MultiPinLedDriver": { type: "ParallelLedDriver", date: "2026-07-23",
                           review: "peripheral must be re-picked (chip-dependent: I2S-IDF on classic, LCD-IDF on S3/P4)" },
    "MoonLedDriver": { type: "ParallelLedDriver", date: "2026-07-23", set: { "peripheral": "LCD-MM" },
                       review: "peripheral set to LCD-MM (S3/P4 only), re-pick on another chip" },
    "ParlioLedDriver": { type: "ParallelLedDriver", date: "2026-07-23", set: { "peripheral": "Parlio" } },
    // Driver types renamed for a human-readable UI; both later merged (above), so the map
    // jumps straight to the end state.
    "I80LedDriver": { type: "ParallelLedDriver", date: "2026-07-16",
                      review: "peripheral must be re-picked (chip-dependent: I2S-IDF on classic, LCD-IDF on S3/P4)" },
    "MoonI80LedDriver": { type: "ParallelLedDriver", date: "2026-07-16", set: { "peripheral": "LCD-MM" },
                          review: "peripheral set to LCD-MM (S3/P4 only), re-pick on another chip" },
};

// Old control name → new, SCOPED by module type: `onTypes` lists the (post-rename) types the
// rename applies to, exact names, or "*Suffix" matching any type ending in Suffix. Scoping is
// mandatory: a bare-name rename is a landmine for every other module using that name (found on
// the bench: a blanket fps → targetFps corrupted NetworkSendDriver's own `fps`). `review` marks
// a value-semantics change: the name maps, the value needs the user's eye. `replaces` marks an old
// name that outranks a saved value of the new one: it wins in either key order, and an empty one
// is dropped, the saved value standing.
// The audio service, HUB75 driver, and control module, which several entries below scope to.
const AUDIO_SERVICE = ["AudioService"];
const HUB75_DRIVER = ["Hub75Driver"];
const CONTROL_MODULE = ["ControlModule"];

export const CONTROL_RENAMES = {
    // A unit moved out of the name into the control's `unit`, which the UI draws after the field.
    "debounceMs": { name: "debounce", date: "2026-12-02", onTypes: ["ButtonService"] },
    "staleMs": { name: "stale", date: "2026-12-02", onTypes: ["PictureService"] },
    "t0hNs": { name: "t0h", date: "2026-12-02", onTypes: ["RmtLedDriver"] },
    "t1hNs": { name: "t1h", date: "2026-12-02", onTypes: ["RmtLedDriver"] },
    "periodNs": { name: "period", date: "2026-12-02", onTypes: ["RmtLedDriver"] },
    "pwmLsbNs": { name: "pwmLsb", date: "2026-12-02", onTypes: HUB75_DRIVER },
    "ringPadUs": { name: "ringPad", date: "2026-12-02", onTypes: ["ParallelLedDriver"] },
    "lowHz": { name: "low", date: "2026-12-02", onTypes: ["FreqMatrixEffect"] },
    "highHz": { name: "high", date: "2026-12-02", onTypes: ["FreqMatrixEffect"] },
    // HUB75 scanRate became scan with auto (rows/2) as index 0 and 1/4..1/32 overrides.
    "scanRate": {
        name: "scan", date: "2026-12-02", onTypes: HUB75_DRIVER,
        // The old index maps here rather than in CONTROL_VALUE_RENAMES, which keys on the new name: only a saved `scanRate` carries an index, while a saved `scan` already holds its label.
        values: new Map([[0, "1/8"], [1, "1/16"], [2, "1/32"], ["0", "1/8"], ["1", "1/16"], ["2", "1/32"]]),
        review: "scan now defaults to auto (rows / 2) with 1/4, 1/8, 1/16 and 1/32 overrides: review on folded-scan panels",
    },
    // The MIDI desk's USB switch names both places a desk can be: a `source` select, browser or USB.
    "usb": { name: "source", date: "2026-10-08", onTypes: ["MidiService"] },
    "pacmen": { name: "moonmen", date: "2026-11-17", onTypes: ["MoonManEffect"] },
    "ghosts": { name: "invaders", date: "2026-11-17", onTypes: ["MoonManEffect"] },
    // Light presets are fixture profiles: the library's row list, and the Select every driver uses to pick a row.
    "presets": { name: "profiles", date: "2026-10-03", onTypes: ["FixtureProfilesModule"] },
    "lightPreset": { name: "fixture", date: "2026-10-03", onTypes: ["*Driver"] },
    // The profile's name an older config saved beside a row number: the name wins, since a longer library moved the row.
    // Jumps straight to the end state (presetRef → fixtureRef → fixture).
    "presetRef": { name: "fixture", date: "2026-10-05", onTypes: ["*Driver"], replaces: true },
    "fixtureRef": { name: "fixture", date: "2026-10-05", onTypes: ["*Driver"], replaces: true },
    // One rule for reaching many receivers: a list is `receivers`, and how packets travel is `addressing`.
    "ips": { name: "receivers", date: "2026-10-02", onTypes: ["NetworkSendDriver"] },
    "lightsPerIp": { name: "lightsPerReceiver", date: "2026-10-02", onTypes: ["NetworkSendDriver"] },
    "feedbackTo": { name: "receivers", date: "2026-10-02", onTypes: ["OscService"] },
    // The devices a service sends to are receivers, as sACN and Art-Net call them.
    "hosts": { name: "receivers", date: "2026-11-17", onTypes: ["NetworkSendDriver", "AudioService", "OscService"] },
    "lightsPerHost": { name: "lightsPerReceiver", date: "2026-11-17", onTypes: ["NetworkSendDriver"] },
    // The address MIDI invites is the session's participant, RTP-MIDI's term.
    "host": { name: "participant", date: "2026-11-17", onTypes: ["MidiService"] },
    "wledCompatible": { name: "addressing", date: "2026-10-02", onTypes: ["DevicesModule"] },
    // One name for one thing: the service is AudioService, the frame is AudioFrame, so the control
    // that makes a sprite effect follow the music is audioReactive. Scoped to the seven effects that
    // declare it, per the rule above.
    "soundReactive": {
        name: "audioReactive", date: "2026-09-05",
        onTypes: ["FishTankEffect", "FlyingToastersEffect", "MoonManEffect", "PongEffect",
                  "MoonInvadersEffect", "SpriteFountainEffect", "MovingHeadEffect"],
    },
    // AudioSpectrum's level bar grew into every readout drawn with the bars: the frequency, the gate, the ranges and the pitch classes.
    "levelBar": { name: "readouts", date: "2026-11-04", onTypes: ["AudioSpectrumEffect"] },
    // ControlModule's encoders spell the word out: the interface uses the industry term, the UI
    // abbreviates it to `enc` for the strip. Scoped, because `enc1` is a plausible name anywhere.
    "enc1": { name: "encoder1", date: "2026-08-30", onTypes: CONTROL_MODULE },
    "enc2": { name: "encoder2", date: "2026-08-30", onTypes: CONTROL_MODULE },
    "enc3": { name: "encoder3", date: "2026-08-30", onTypes: CONTROL_MODULE },
    "enc4": { name: "encoder4", date: "2026-08-30", onTypes: CONTROL_MODULE },
    "enc5": { name: "encoder5", date: "2026-08-30", onTypes: CONTROL_MODULE },
    "enc6": { name: "encoder6", date: "2026-08-30", onTypes: CONTROL_MODULE },
    "enc7": { name: "encoder7", date: "2026-08-30", onTypes: CONTROL_MODULE },
    "enc8": { name: "encoder8", date: "2026-08-30", onTypes: CONTROL_MODULE },
    // PreviewDriver's fps → targetFps (now trades resolution for rate). Other drivers keep `fps`.
    "fps": { name: "targetFps", date: "2026-08-25", onTypes: ["PreviewDriver"] },
    // The correction Select every LED driver inherits from DriverBase.
    // Jumps straight to the end state (preset → lightPreset → fixture).
    "preset": { name: "fixture", date: "2026-07-23", onTypes: ["*Driver"] },
    // AudioService's sync collapses into mode + a separate send-audio switch.
    "sync": { name: "mode", date: "2026-07-22", onTypes: AUDIO_SERVICE,
              review: "was off/send/receive; now mode (local/receive/simulate) plus a separate 'send audio' switch: review both" },
    // forceRing's 3-option select becomes the useRing switch.
    "forceRing": { name: "useRing", date: "2026-07-17", onTypes: ["ParallelLedDriver"],
                   review: "was a 3-option select (auto/ring/wholeFrame), now a switch: review the value" },
    // Plain-language control names.
    "shiftRegister": { name: "pinExpander", date: "2026-07-16", onTypes: ["ParallelLedDriver"] },
    "asyncTransmit": { name: "doubleBuffer", date: "2026-07-16", onTypes: ["ParallelLedDriver"] },
};

// A control removed on purpose → why, scoped like the renames. Its stored value is dropped, since nothing carries it.
export const CONTROL_RETIREMENTS = {
    // Random's and StarSky's own controls, which the Effects card's density and tempo and Twinkle's floor replace; `speed` is Rainbow's too, restored as a Gradient.
    "fade": { date: "2026-12-23", onTypes: ["TwinkleEffect"], detail: "the Effects card's density and tempo set the sparkle now" },
    "star_fill_ratio": { date: "2026-12-23", onTypes: ["TwinkleEffect"], detail: "now density, the share of lights that twinkle" },
    "usePalette": { date: "2026-12-23", onTypes: ["TwinkleEffect"], detail: "Twinkle always reads the palette: pick Starlight for white stars" },
    "speed": { date: "2026-12-23", onTypes: ["TwinkleEffect", "LissajousEffect", "GradientEffect"], detail: "now tempo, on the Effects card" },
    // The tempo and the density are the Effects card's, one value for every effect, so Twinkle's own go, and Noise's `bpm`.
    "bpm": { date: "2026-12-30", onTypes: ["TwinkleEffect", "NoiseEffect"], detail: "now tempo, on the Effects card" },
    "density": { date: "2026-12-30", onTypes: ["TwinkleEffect"], detail: "now density on the Effects card, in percent: 128 was 50%" },
    // Solid's color is one control on a color picker, a layer holds no white channel, its opacity dims it, and Gradient spreads the palette.
    "red": { date: "2026-12-29", onTypes: ["SolidEffect"], detail: "now color, one control: pick it again" },
    "green": { date: "2026-12-29", onTypes: ["SolidEffect"], detail: "now color, one control: pick it again" },
    "blue": { date: "2026-12-29", onTypes: ["SolidEffect"], detail: "now color, one control: pick it again" },
    "white": { date: "2026-12-29", onTypes: ["SolidEffect"], detail: "the driver's whiteMode sets the white LED from the color" },
    "brightness": { date: "2026-12-29", onTypes: ["SolidEffect"], detail: "the layer's opacity dims it" },
    "randomColors": { date: "2026-12-30", onTypes: ["SolidEffect"], detail: "now on Gradient, which spreads the palette" },
    // Lissajous colors each light from its place on the curve, so its trail is the share of the curve behind the head, the Effects card's density, where it was a fade.
    "fadeRate": { date: "2026-12-23", onTypes: ["LissajousEffect"], detail: "now density, the share of the curve lit behind the head" },
    "length": { date: "2026-12-29", onTypes: ["LissajousEffect"], detail: "now density, on the Effects card" },
    // HUB75 derives panel size and chain length from the layout (nextPanel()); only parallel lanes stay on Pi.
    "rows": { date: "2026-12-02", onTypes: HUB75_DRIVER, detail: "the layout owns panel height now" },
    "cols": { date: "2026-12-02", onTypes: HUB75_DRIVER, detail: "the layout owns panel width now" },
    "panelsPerLane": { date: "2026-12-02", onTypes: HUB75_DRIVER, detail: "derived from the layout's panels divided by lanes" },
    // The audio levels set themselves (MIGRATING: floor, gain and levels give way to squelch).
    "levels": { date: "2026-11-04", onTypes: AUDIO_SERVICE, detail: "the levels set themselves" },
    "gain": { date: "2026-11-04", onTypes: AUDIO_SERVICE, detail: "the levels set themselves" },
    "floor": { date: "2026-11-04", onTypes: AUDIO_SERVICE, detail: "now squelch, dB over the learned floor; not carried over" },
    // A board always answers on its name (MIGRATING: mDNS is always on).
    "mDNS": { date: "2026-11-11", onTypes: ["NetworkModule"], detail: "mDNS is always on" },
};

// A module type removed on purpose → why. A saved child of that type is dropped, since no module takes it.
export const TYPE_RETIREMENTS = {
    // MIGRATING: the Tasks card is MoonShine's System tasks band.
    "TasksModule": { date: "2026-11-27", detail: "the Tasks card is MoonShine's System tasks band" },
    // MIGRATING: a playlist item with the tag `all effects` plays every effect in turn.
    "DemoReelEffect": { date: "2026-12-30", detail: "a playlist item with the tag all effects plays every effect in turn" },
};

// Old control VALUE → new, keyed by the control's (post-rename) name. Same honesty levels:
// `value` when the move is deterministic, `review` when only the user (or the chip) can decide.
export const CONTROL_VALUE_RENAMES = {
    // The usb switch's off and on become the source's browser and USB.
    "source": { onTypes: ["MidiService"], values: {
        false: { value: 0, date: "2026-10-08" },
        true: { value: 1, date: "2026-10-08" },
    } },
    // wledCompatible's switch becomes addressing's index: multicast, or multicast + broadcast.
    "addressing": { onTypes: ["DevicesModule"], values: {
        false: { value: 0, date: "2026-10-02" },
        true: { value: 1, date: "2026-10-02" },
    } },
    // "E1.31 multicast" left the protocol list; E1.31 with addressing multicast replaces it.
    "protocol": { onTypes: ["NetworkSendDriver"], values: {
        3: { value: 1, date: "2026-10-02", review: "protocol was 'E1.31 multicast': now E1.31, set addressing to multicast" },
    } },
    // Audio modes reordered simple-to-advanced, so the default is what works with nothing
    // attached. The indices are persisted, so every saved value moves: 0 was local audio and
    // is now simulate, 2 was simulate and is now local audio. A device without a network has
    // only two of them, where local audio is 1, which this map cannot tell apart from a
    // networked device's receive: hence the review on that one.
    "mode": { onTypes: AUDIO_SERVICE, values: {
        0: { value: 2, date: "2026-09-23" },
        2: { value: 0, date: "2026-09-23" },
        1: { date: "2026-09-23",
             review: "audio mode 1 was 'receive network' on a networked device and 'simulate' on one without: re-pick it" },
    } },
    // Peripheral options renamed to name the silicon block, not the bus protocol.
    "peripheral": { onTypes: ["ParallelLedDriver"], values: {
        "MoonI80": { value: "LCD-MM", date: "2026-07-30" },
        "i80": { date: "2026-07-30",
                 review: "peripheral 'i80' must be re-picked (chip-dependent: I2S-IDF on classic, LCD-IDF on S3/P4)" },
    } },
};

// Value renames inside preset files (/.config/presets/*): the captured container and its role.
// Applied as a quoted-token replace over the whole file, so a USER value that exactly equals a
// token (a captured Text control holding "Layers") is rewritten too; accepted, the report names
// every replacement so a false positive is visible, and parsing preset JSON here would duplicate
// the device's reader for two tokens.
export const PRESET_VALUE_RENAMES = {
    // Alongside the Layers → Effects container rename.
    "Layers": { to: "Effects", date: "2026-08-08" },
    "layer": { to: "effects", date: "2026-08-08" },
};


// One module of a flat config object, the keys under `prefix`, as a state document member: its controls, then its children named as the device names them.
// A child takes its saved `$name`, else the name the live module of its type under `live` has, since main.cpp names the modules it wires, else its type's.
function documentNode(cfg, prefix, type, unique, live) {
    const node = type ? { type, "$patch": "replace" } : { "$patch": "replace" };
    for (const [k, v] of Object.entries(cfg)) {
        const rest = k.startsWith(prefix) ? k.slice(prefix.length) : null;
        if (rest !== null && !rest.includes(".") && rest !== "type" && rest !== "$name") node[rest] = v;
    }
    const liveLeft = [...((live && live.children) || [])];
    // Every child index the file holds, in order: a retired child leaves a gap, and the children after it still restore.
    const indices = Object.keys(cfg).map(k => k.startsWith(prefix) && /^(\d+)\.type$/.exec(k.slice(prefix.length))).filter(Boolean).map(m => Number(m[1]));
    for (const i of indices.sort((a, b) => a - b)) {
        const t = cfg[`${prefix}${i}.type`];
        const at = liveLeft.findIndex(c => c.type === t);
        const match = at >= 0 ? liveLeft.splice(at, 1)[0] : undefined;
        const name = cfg[`${prefix}${i}.$name`] || (match && match.name) || typeDisplayName(t);
        node[unique(name)] = documentNode(cfg, `${prefix}${i}.`, t, unique, match);
    }
    return node;
}

// Names unique across one document, as the device keeps them, starting from the ones already taken.
function uniqueNames(taken = []) {
    const used = new Set(taken);
    return (name) => {
        let n = name;
        for (let i = 2; used.has(n); i++) n = name.slice(0, kNameMax - `-${i}`.length) + `-${i}`;
        used.add(n);
        return n;
    };
}

/// A config file saved before configs were state documents (2026-10-08): flat dotted keys, rewritten as the module's document, `{"<name>":{...}}`.
/// The module and its children are named as the live tree names them where it has them, so a module wired in code is found rather than created twice.
export function configToDocument(flat, type, live = []) {
    const top = live.find(m => m.type === type);
    const rootName = top ? top.name : typeDisplayName(type);
    return { [rootName]: documentNode(flat, "", null, uniqueNames([rootName]), top) };
}

// A flat config file always records its module's `enabled`; a document's only root key is its module.
const isFlatConfig = (parsed) => parsed && typeof parsed === "object" && !Array.isArray(parsed) && "enabled" in parsed;

/// A preset saved before presets were state documents (2026-10-04): flat `<Container>.<i>.<control>` keys under a `captures` header, rewritten as the document the device applies.
/// Each container's keys without its prefix are its config file, so the config renames apply to them as well; names are unique across the document, as on the device.
export function presetToDocument(flat, file, report) {
    const doc = Number.isInteger(flat.slot) ? { $slot: flat.slot } : {};
    const containers = String(flat.captures).split(",").filter(Boolean);
    const unique = uniqueNames(containers);
    for (const container of containers) {
        // A container renamed since keeps its old key prefix in the file.
        const prefixes = [container, ...Object.entries(FILE_RENAMES)
            .filter(([, r]) => r.to === `${container}.json`).map(([f]) => f.slice(0, -".json".length))];
        const sub = {};
        for (const [k, v] of Object.entries(flat)) {
            const p = prefixes.find(x => k.startsWith(`${x}.`));
            if (p) sub[k.slice(p.length + 1)] = v;
        }
        const cfgFile = `/.config/${container}.json`;
        doc[container] = documentNode(moveToChild(renameKeys(sub, cfgFile, report), cfgFile, report), "", null, unique);
    }
    report.push({ kind: "renamed", where: file, detail: "preset → state document (2026-10-04)" });
    return doc;
}

// Controls that moved from a container onto a wired child, keyed by the container's type.
// A moved key leaves the container; a copied one stays, because the container still reads it; a `row` entry folds keys into the first row of one of the child's lists.
export const CHILD_MOVES = {
    "NetworkModule": [
        // The wired interface became Network's Ethernet child; its IP settings start as the shared ones were, which the WiFi entry below then takes for its network.
        {
            child: "EthernetModule", date: "2026-10-03",
            move: ["ethBoard", "ethType", "ethPhyAddr", "ethRstGpio", "ethMdcGpio", "ethMdioGpio",
                   "ethClockGpio", "ethClockExtIn", "ethSpiMiso", "ethSpiMosi", "ethSpiSck", "ethSpiCs",
                   "ethSpiIrq"],
            copy: { addressing: "ipSettings", ip: "ip", gateway: "gateway", subnet: "subnet", dns: "dns" },
        },
        // The station became Network's WiFi child: the one network becomes the first known one, keeping the IP settings it had.
        {
            child: "WiFiModule", date: "2026-10-03",
            move: ["txPowerSetting"],
            row: { list: "known", key: "ssid",
                   fields: { ssid: "ssid", password: "password", addressing: "ipSettings",
                             ip: "ip", gateway: "gateway", subnet: "subnet", dns: "dns" } },
        },
    ],
};

// Move a container's controls onto its wired children, creating a child's entry at the next free index when the backup predates it (the device matches wired children by type).
function moveToChild(obj, file, report) {
    const stem = file.slice(file.lastIndexOf("/") + 1, -".json".length);
    const moves = CHILD_MOVES[stem];
    if (!moves) return obj;
    let out = { ...obj };
    for (const mv of moves) {
        const has = (k) => Object.prototype.hasOwnProperty.call(out, k);
        const moving = (mv.move || []).filter(has);
        // Copied only alongside a move, so a device that never had the child does not gain one.
        const copying = moving.length ? Object.keys(mv.copy || {}).filter(has) : [];
        // A row only where its identifying key has a value, so an unconfigured backup gains no empty row.
        const rowKeys = mv.row && has(mv.row.key) && out[mv.row.key] !== ""
                      ? Object.keys(mv.row.fields).filter(has) : [];
        const dropKeys = mv.row ? Object.keys(mv.row.fields).filter(has) : [];
        if (!rowKeys.length && dropKeys.length) {
            // Nothing to carry, so the keys go, said rather than silent.
            for (const k of dropKeys) delete out[k];
            report.push({ kind: "review", where: `${file} ${dropKeys.join(", ")}`, detail: `dropped: no ${mv.row.key} to build a ${mv.child} ${mv.row.list} row from (${mv.date})` });
        }
        if (!moving.length && !copying.length && !rowKeys.length) continue;
        let n = 0;
        while (has(`${n}.type`) && out[`${n}.type`] !== mv.child) n++;
        if (!has(`${n}.type`)) out[`${n}.type`] = mv.child;
        for (const k of moving) {
            out[`${n}.${k}`] = out[k];
            delete out[k];
            report.push({ kind: "renamed", where: `${file} ${k}`, detail: `moved to ${mv.child} (${mv.date})` });
        }
        for (const k of copying) {
            out[`${n}.${mv.copy[k]}`] = out[k];
            report.push({ kind: "renamed", where: `${file} ${k}`, detail: `copied to ${mv.child} as ${mv.copy[k]} (${mv.date})` });
        }
        if (rowKeys.length) {
            // Into the child's saved list when it has one, first since it was the one network; a row already naming it stays as saved.
            const listKey = `${n}.${mv.row.list}`;
            const list = Array.isArray(out[listKey]) ? out[listKey] : [];
            const row = { id: list.reduce((m, r) => Math.max(m, Number(r.id) || 0), 0) + 1 };
            for (const k of Object.keys(mv.row.fields)) if (has(k)) row[mv.row.fields[k]] = out[k];
            const key = mv.row.fields[mv.row.key];
            if (list.some(r => r[key] === row[key])) {
                report.push({ kind: "review", where: `${file} ${rowKeys.join(", ")}`, detail: `${mv.child}'s ${mv.row.list} list already has ${row[key]}; its saved row was kept (${mv.date})` });
            } else {
                out[listKey] = [row, ...list];
                report.push({ kind: "renamed", where: `${file} ${rowKeys.join(", ")}`, detail: `moved to ${mv.child}'s ${mv.row.list} list (${mv.date})` });
            }
        }
        for (const k of dropKeys) delete out[k];
    }
    return out;
}

// Does `type` fall under an entry's onTypes scope? Exact name, or "*Suffix" wildcard.
function typeInScope(onTypes, type) {
    if (type === undefined) return false;   // orphan chain: leave the key untouched
    return onTypes.some(t => t.startsWith("*") ? type.endsWith(t.slice(1)) : type === t);
}

// Rewrite one parsed .config object in place-ish (returns a new object), collecting report
// entries as {kind: "renamed"|"review", where, detail}.
function renameKeys(obj, file, report) {
    const out = {};
    // Pre-pass: each prefix chain's module type, POST type-rename (key order in the file is
    // arbitrary, so this cannot ride the main loop). The top-level type is the filename stem.
    const stem = file.slice(file.lastIndexOf("/") + 1, -".json".length);
    const nodeTypes = { "": own(TYPE_RENAMES, stem)?.type ?? stem };
    const replaced = new Set();   // keys a `replaces` rename wrote, which a plain key of the same name leaves alone
    for (const [key, value] of Object.entries(obj)) {
        if (key.endsWith(".type") && typeof value === "string") {
            nodeTypes[key.slice(0, -"type".length)] = own(TYPE_RENAMES, value)?.type ?? value;
        }
    }
    // A child of a retired type goes with every key under it, reported once at its type, as migrateDocument drops the node.
    const retiredAt = Object.keys(nodeTypes).filter(p => p && own(TYPE_RETIREMENTS, nodeTypes[p]));
    for (const [key, value] of Object.entries(obj)) {
        const under = retiredAt.find(p => key.startsWith(p));
        if (under) {
            const rt = own(TYPE_RETIREMENTS, nodeTypes[under]);
            if (key === `${under}type`) report.push({ kind: "retired", where: `${file} ${under}`, detail: `${nodeTypes[under]}: ${rt.detail} (${rt.date})` });
            continue;
        }
        // A key is a chain of child prefixes ("0.1.") plus the control name; "type" keys carry
        // module types as VALUES.
        const dot = key.lastIndexOf(".");
        const prefix = dot >= 0 ? key.slice(0, dot + 1) : "";
        const name = dot >= 0 ? key.slice(dot + 1) : key;
        // A rewritten key landing on one that already exists (a hand-edited bundle carrying
        // both old and new names) is last-write-wins, but never silently: report it.
        const collide = (k) => {
            if (k in out) report.push({ kind: "review", where: `${file} ${k}`,
                detail: "two entries map to this key; the later one won" });
        };
        if (name === "type" && typeof value === "string" && own(TYPE_RENAMES, value)) {
            const r = own(TYPE_RENAMES, value);
            out[key] = r.type;
            report.push({ kind: "renamed", where: `${file} ${key}`, detail: `${value} → ${r.type} (${r.date})` });
            if (r.review) report.push({ kind: "review", where: `${file} ${prefix}`, detail: r.review });
            if (r.set) for (const [k, v] of Object.entries(r.set)) { collide(prefix + k); out[prefix + k] = v; }
            continue;
        }
        const nodeType = nodeTypes[prefix];
        const retired = own(CONTROL_RETIREMENTS, name);
        if (retired && typeInScope(retired.onTypes, nodeType)) {
            report.push({ kind: "retired", where: `${file} ${key}`, detail: `${retired.detail} (${retired.date})` });
            continue;
        }
        const cr0 = own(CONTROL_RENAMES, name);
        const cr = cr0 && typeInScope(cr0.onTypes, nodeType) ? cr0 : null;
        if (cr?.replaces && isEmpty(value)) continue;
        const newName = cr ? cr.name : name;
        const target = prefix + newName;
        if (!cr?.replaces && replaced.has(target)) continue;   // a replacing key already set it: dropped before any report
        let newValue = cr?.values?.get(value) ?? value;
        const vmap = own(CONTROL_VALUE_RENAMES, newName);
        const vr = vmap && typeInScope(vmap.onTypes, nodeType) ? own(vmap.values, value) : null;
        if (vr) {
            if (vr.value !== undefined) {
                newValue = vr.value;
                report.push({ kind: "renamed", where: `${file} ${prefix}${newName}`, detail: `value ${value} → ${vr.value} (${vr.date})` });
            }
            if (vr.review) report.push({ kind: "review", where: `${file} ${prefix}${newName}`, detail: vr.review });
        }
        if (cr) {
            report.push({ kind: "renamed", where: `${file} ${key}`, detail: `${name} → ${cr.name} (${cr.date})` });
            if (cr.review) report.push({ kind: "review", where: `${file} ${prefix}${cr.name}`, detail: cr.review });
        }
        if (cr?.replaces && replaced.has(target)) collide(target);   // two saved names for one key: the later wins, reported
        if (cr?.replaces) replaced.add(target);
        else collide(target);   // fires for either order: rename-then-plain or plain-then-rename
        out[target] = newValue;
    }
    return out;
}

// Rename and retire a state document's controls, as renameKeys does for a flat file: a backup or a preset saved after configs became documents still holds the old names. A root module's type is its own, else the file's, else its name; a child names its own. True when one changed.
function migrateDocument(doc, type, file, report) {
    let changed = false;
    const walk = (node, nodeType, where) => {
        // A renamed type first, so the control renames below scope on the name it takes.
        const tr = typeof node.type === "string" ? own(TYPE_RENAMES, node.type) : null;
        if (tr) {
            report.push({ kind: "renamed", where: `${file} ${where}`, detail: `type ${node.type} → ${tr.type} (${tr.date})` });
            node.type = nodeType = tr.type;
            if (tr.review) report.push({ kind: "review", where: `${file} ${where}`, detail: tr.review });
            // The settings the old type implied, as renameKeys applies them to a flat file; a saved value they replace is reported.
            if (tr.set) for (const [k, v] of Object.entries(tr.set)) {
                if (k in node && node[k] !== v) report.push({ kind: "review", where: `${file} ${where}.${k}`, detail: `${node[k]} → ${v}, which ${tr.type} needs to keep the old behavior` });
                node[k] = v;
            }
            changed = true;
        }
        const replacedHere = new Set();   // keys a replacing rename wrote in this node
        for (const [key, value] of Object.entries(node)) {
            const rt = isObject(value) ? own(TYPE_RETIREMENTS, value.type) : null;
            if (rt) {
                delete node[key];
                report.push({ kind: "retired", where: `${file} ${where}.${key}`, detail: `${value.type}: ${rt.detail} (${rt.date})` });
                changed = true;
                continue;
            }
            if (isObject(value)) { walk(value, value.type, `${where}.${key}`); continue; }
            const retired = own(CONTROL_RETIREMENTS, key);
            const cr = own(CONTROL_RENAMES, key);
            if (retired && typeInScope(retired.onTypes, nodeType)) {
                delete node[key];
                report.push({ kind: "retired", where: `${file} ${where}.${key}`, detail: `${retired.detail} (${retired.date})` });
            } else if (cr && typeInScope(cr.onTypes, nodeType) && cr.replaces && isEmpty(value)) {
                delete node[key];
            } else if (cr && typeInScope(cr.onTypes, nodeType) && (cr.replaces || !(cr.name in node))) {
                if (cr.replaces && replacedHere.has(cr.name))
                    report.push({ kind: "review", where: `${file} ${where}.${cr.name}`, detail: "two entries map to this key; the later one won" });
                if (cr.replaces) replacedHere.add(cr.name);
                node[cr.name] = cr.values?.get(value) ?? value;
                delete node[key];
                report.push({ kind: "renamed", where: `${file} ${where}.${key}`, detail: `${key} → ${cr.name} (${cr.date})` });
                if (cr.review) report.push({ kind: "review", where: `${file} ${where}.${cr.name}`, detail: cr.review });
            } else if (cr && typeInScope(cr.onTypes, nodeType)) {
                delete node[key];   // the new name already holds the value, so the old key is left over
            } else continue;
            changed = true;
        }
    };
    for (const [name, root] of Object.entries(doc)) if (isObject(root)) walk(root, root.type || type || name, name);
    return changed;
}

/// Apply every known rename to a backup bundle's files. Returns {files, report}: a NEW files
/// map (the input is not mutated) and the list of what changed / what needs review. Files that
/// are not .config JSON (scripts, anything unparsable) pass through untouched.
/// `live`, the device's /api/state modules, names what a flat config file becomes as a document.
export function applyMigrations(files, live = []) {
    const out = {};
    const report = [];
    for (const [path, content] of Object.entries(files)) {
        let newPath = path;
        const base = path.slice(path.lastIndexOf("/") + 1);
        // Depth one only, mirroring the device's own one-level config rule: a PRESET the
        // user happened to name Layers.json is their file, not a container's.
        if (path === "/.config/" + base && FILE_RENAMES[base]) {
            const fr = FILE_RENAMES[base];
            newPath = path.slice(0, path.lastIndexOf("/") + 1) + fr.to;
            report.push({ kind: "renamed", where: path, detail: `file → ${newPath} (${fr.date})` });
        }
        if (newPath.startsWith("/.config/presets/")) {
            // Preset payloads reference the captured container by name; two known value renames.
            let text = content;
            for (const [oldV, pr] of Object.entries(PRESET_VALUE_RENAMES)) {
                const token = JSON.stringify(oldV);
                if (text.includes(token)) {
                    text = text.split(token).join(JSON.stringify(pr.to));
                    report.push({ kind: "renamed", where: newPath, detail: `preset value ${oldV} → ${pr.to} (${pr.date})` });
                }
            }
            // A flat preset becomes a document, the only format the device applies.
            let parsed = null;
            try { parsed = JSON.parse(text); } catch (_) { /* not JSON: restored as it is */ }
            if (parsed && typeof parsed === "object" && !Array.isArray(parsed) && "captures" in parsed) {
                text = JSON.stringify(presetToDocument(parsed, newPath, report));
            } else if (isObject(parsed) && migrateDocument(parsed, null, newPath, report)) {
                text = JSON.stringify(parsed);   // already a document: its old names still go
            }
            out[newPath] = text;
            continue;
        }
        if (newPath.startsWith("/.config/") && newPath.endsWith(".json")) {
            try {
                const parsed = JSON.parse(content);
                const type = newPath.slice("/.config/".length, -".json".length);
                if (!isFlatConfig(parsed)) {   // already a document: its old names still go
                    out[newPath] = isObject(parsed) && migrateDocument(parsed, type, newPath, report) ? JSON.stringify(parsed) : content;
                    continue;
                }
                const migrated = moveToChild(renameKeys(parsed, newPath, report), newPath, report);
                out[newPath] = JSON.stringify(configToDocument(migrated, type, live));
                report.push({ kind: "renamed", where: newPath, detail: "config → state document (2026-10-08)" });
                continue;
            } catch (_) {
                report.push({ kind: "review", where: newPath, detail: "not valid JSON; restored as-is" });
            }
        }
        out[newPath] = content;
    }
    return { files: out, report };
}

// ---------------------------------------------------------------------------------------------
// The backup/restore engine core: pure, injectable I/O, node-testable. app.js wires it to the
// real /api endpoints and the File Manager toolbar.
// ---------------------------------------------------------------------------------------------

/// Walk the whole device filesystem and build the backup bundle's files map. Returns
/// {files, skipped, failed}. skipped lists non-text files; failed lists files whose download failed. fetchDir(absPath) -> [{name, isDir, size}]; fetchFile(absPath) -> string.
/// Every file's byte length is verified against the listing's size: FEWER bytes than listed
/// (a read stopping short of its promised length) throws rather than archiving a silently
/// incomplete backup; MORE bytes means the file is not text (reading binary as UTF-8 inflates
/// via replacement characters), it is skipped and reported, since the bundle carries text only.
export async function collectFiles(fetchDir, fetchFile, root = "/") {
    const files = {};
    const skipped = [];
    const failed = [];
    // Transient machine output is not config: the HLS segment dir is rewritten every second
    // by the encoder and would only fill the report with skipped binaries.
    const kTransientDirs = ["/.hls"];
    async function walk(dir) {
        const entries = await fetchDir(dir);
        for (let e of entries) {
            const p = (dir === "/" ? "" : dir) + "/" + e.name;
            if (kTransientDirs.includes(p)) continue;
            if (e.isDir) {
                await walk(p);
            } else {
                let text;
                // A failed read (the file vanished between listing and fetch, or its path
                // exceeds the API's length cap) is reported as failed instead of aborting
                // the whole backup; a SHORT read still aborts, silent truncation is worse.
                try { text = await fetchFile(p); }
                catch (_) { failed.push(p); continue; }
                let bytes = new TextEncoder().encode(text).length;
                if (bytes !== e.size) {
                    // A mismatch can also be the device REWRITING the file between listing and
                    // fetch (its debounced config autosave): re-list once and re-read before
                    // judging, so a mid-walk save is not misread as truncation or binary.
                    const relisted = (await fetchDir(dir)).find(x => x.name === e.name);
                    if (relisted) e = relisted;
                    try { text = await fetchFile(p); }
                    catch (_) { failed.push(p); continue; }
                    bytes = new TextEncoder().encode(text).length;
                }
                if (bytes < e.size) {
                    throw new Error(`${p}: got ${bytes} of ${e.size} bytes (truncated read)`);
                }
                if (bytes > e.size) { skipped.push(p); continue; }   // not text (UTF-8 inflation)
                files[p] = text;
            }
        }
    }
    await walk(root);
    return { files, skipped, failed };
}

/// The directories a restore must create, parents before children (POST /api/dir is
/// non-recursive), deduplicated, root excluded.
export function restoreDirs(files) {
    const dirs = new Set();
    for (const path of Object.keys(files)) {
        const parts = path.split("/").filter(Boolean);
        let acc = "";
        for (let i = 0; i < parts.length - 1; i++) {
            acc += "/" + parts[i];
            dirs.add(acc);
        }
    }
    return [...dirs].sort((a, b) => a.split("/").length - b.split("/").length || (a < b ? -1 : 1));
}

/// The restore report: diff the restored .config module documents against the live /api/state
/// module tree plus the /api/types registry. Returns entries {kind, where, detail} in the same
/// shape applyMigrations emits:
///  - "module": a module the document names does not exist on this firmware (re-add by hand)
///  - "control": a key's control name is gone (its value is back at the default)
/// A child is matched to the live tree by name, as the device applies it. typeNames (the /api/types
/// registry) matters because a child the live tree does not hold yet is created when the document
/// applies, so only its type can be checked; its controls cannot, and the device skips unknown keys.
export function diffRestore(files, stateModules, typeNames = []) {
    const report = [];
    const known = new Set(typeNames);
    (function walk(mods) {
        for (const m of mods || []) { known.add(m.type); walk(m.children); }
    })(stateModules);

    for (const [path, content] of Object.entries(files)) {
        if (!path.startsWith("/.config/") || !path.endsWith(".json")) continue;
        if (path.startsWith("/.config/presets/")) continue;   // preset payloads, not module files
        let doc;
        try { doc = JSON.parse(content); } catch (_) { continue; }   // applyMigrations already flagged it
        if (!isObject(doc)) continue;
        const check = (obj, live, where) => {
            for (const [key, value] of Object.entries(obj)) {
                if (key.startsWith("$") || key === "type" || key === "enabled" || value === null) continue;
                if (isObject(value)) {
                    if (value.type && !known.has(value.type)) {
                        report.push({ kind: "module", where: `${path} ${where}.${key}`, detail: `child module type ${value.type} does not exist on this firmware` });
                        continue;
                    }
                    const child = live && (live.children || []).find(c => c.name === key);
                    check(value, child && (!value.type || child.type === value.type) ? child : undefined, `${where}.${key}`);
                } else if (live && !(live.controls || []).some(c => c.name === key)) {
                    report.push({ kind: "control", where: `${path} ${where}.${key}`, detail: `control ${key} does not exist on ${live.type}; its value is back at the default` });
                }
            }
        };
        for (const [name, obj] of Object.entries(doc)) {
            if (name.startsWith("$") || !isObject(obj)) continue;
            const top = (stateModules || []).find(m => m.name === name);
            if (!top) { report.push({ kind: "module", where: path, detail: `module ${name} does not exist on this firmware` }); continue; }
            check(obj, top, name);
        }
    }
    return report;
}

/// A plain JSON object, neither null nor an array.
const isObject = (v) => v !== null && typeof v === "object" && !Array.isArray(v);
// A table's own entry for `key`: a saved name such as "constructor" is a name like any other, not a key into Object's prototype.
const own = (table, key) => (Object.hasOwn(table, key) ? table[key] : undefined);
// A saved value that holds no name or number: an empty string, null or absent.
const isEmpty = (v) => v === "" || v == null;

// What makes a device itself rather than its configuration: a clone keeps the target's own, as a cloned disk image gets its own machine identity.
// Each entry is a config file and the key paths in its document; a file listed with no paths is kept whole.
export const IDENTITY = {
    "/.config/SystemModule.json": [["System", "deviceName"]],
    // The Ethernet wiring is the board's own: a backup from other hardware would leave an Ethernet-only target unreachable.
    "/.config/NetworkModule.json": [["Network", "WiFi", "known"],
        ...["ipSettings", "ip", "gateway", "subnet", "dns",
            "ethBoard", "ethType", "ethPhyAddr", "ethRstGpio", "ethMdcGpio", "ethMdioGpio", "ethClockGpio", "ethClockExtIn",
            "ethSpiMiso", "ethSpiMosi", "ethSpiSck", "ethSpiCs", "ethSpiIrq"].map(k => ["Network", "Ethernet", k])],
    "/.config/identity": [],   // the host's stored hardware address, which its name derives from
};
/// Turn a backup's files into a clone of it for another device: the target's identity, from `targetFiles` (its own current files), replaces the bundle's.
/// Returns {files, report}: a key the target holds is the target's, whether or not the backup has it, and a key the target lacks is dropped, so the device keeps what it holds.
export function cloneIdentity(files, targetFiles) {
    const out = { ...files };
    const report = [];
    const at = (obj, path) => path.reduce((o, k) => (o && typeof o === "object" ? o[k] : undefined), obj);
    for (const [file, paths] of Object.entries(IDENTITY)) {
        if (!(file in out)) continue;
        if (paths.length === 0) {
            delete out[file];
            report.push({ kind: "kept", where: file, detail: "this device's own, not the backup's" });
            continue;
        }
        let doc, target = null;
        // A clone promises the target keeps its identity; a file this cannot be done on stops the clone rather than overwriting it.
        try { doc = JSON.parse(out[file]); } catch (_) { throw new Error(`the backup's ${file} is not valid JSON; nothing was written`); }
        if (!isObject(doc)) throw new Error(`the backup's ${file} is not a settings file; nothing was written`);
        if (file in targetFiles) {   // read: it must parse, since a short or broken read would otherwise drop what the device holds
            try { target = JSON.parse(targetFiles[file]); } catch (_) { target = undefined; }
            if (!isObject(target)) throw new Error(`this device's ${file} did not read as a settings file; nothing was written`);
        }
        for (const path of paths) {
            const key = path[path.length - 1];
            const mine = at(target, path);
            let parent = at(doc, path.slice(0, -1));
            if (mine !== undefined) {
                // The file is written whole, so a value the backup lacks is put back, or the target would lose it.
                parent = path.slice(0, -1).reduce((o, k) => (isObject(o[k]) ? o[k] : (o[k] = {})), doc);
                parent[key] = mine;
            } else if (isObject(parent) && key in parent) {
                delete parent[key];
            } else continue;
            report.push({ kind: "kept", where: `${file} ${path.join(".")}`, detail: "this device's own, not the backup's" });
        }
        out[file] = JSON.stringify(doc);
    }
    return { files: out, report };
}

/// Restore a backup bundle onto a device through `fetchFn`, the browser's fetch or a test's against a host: migrate, write, report.
/// `clone` keeps the target's identity (cloneIdentity) instead of restoring the backup's.
/// Returns {entries, hasNetwork}: the report's entries, and whether a network file waits for the next boot.
export async function restoreBundle(bundle, fetchFn, clone = false) {
    // Restore is the one supported upgrade path, so it reads the format the previous name wrote as well as its own.
    const kBackupFormats = ["MoonLight-config-backup", "projectMM-config-backup"];   // a bundle already saved carries the name it was saved under
    if (!kBackupFormats.includes(bundle.format) || !bundle.files) {
        throw new Error("not a config backup");
    }
    if (bundle.version !== 1) {
        throw new Error(`backup version ${bundle.version} is newer than this firmware understands`);
    }
    // The live tree names what an older flat config file becomes as a document.
    let live = [];
    try { live = (await (await fetchFn("/api/state")).json()).modules || []; } catch (_) {}
    // The rename map first: MIGRATING.md's schema breaks, applied client-side and reported.
    const migrated = applyMigrations(bundle.files, live);
    let { files } = migrated;
    const report = [...migrated.report];
    if (clone) {
        // The target's identity files, read before any write. A file it lacks (404) has nothing to keep; any other failure stops the clone, which would otherwise replace the device's identity.
        const targetFiles = {};
        for (const [file, paths] of Object.entries(IDENTITY)) {
            if (paths.length === 0 || !(file in files)) continue;
            const res = await fetchFn("/api/file?path=" + encodeURIComponent(file));
            if (res.ok) targetFiles[file] = await res.text();
            else if (res.status !== 404) throw new Error(`could not read this device's ${file} (HTTP ${res.status}); nothing was written`);
        }
        const cloned = cloneIdentity(files, targetFiles);
        files = cloned.files;
        report.push(...cloned.report);
    }
    // Directories before files (mkdir is non-recursive); existing dirs answer 500, harmless.
    for (const dir of restoreDirs(files)) {
        await fetchFn("/api/dir?path=" + encodeURIComponent(dir), { method: "POST", body: "" }).catch(() => {});
    }
    const failed = [];
    // Network config last: it applies LIVE, and joining another network mid-restore would cut
    // off the writes still to come (the AP flow's whole point).
    const ordered = Object.entries(files).sort(
        ([a], [b]) => (a.endsWith("/NetworkModule.json") ? 1 : 0) - (b.endsWith("/NetworkModule.json") ? 1 : 0));
    for (const [path, content] of ordered) {
        let res = null;
        // One retry: the device serves a single connection at a time, so a busy moment
        // drops a socket transiently (seen on the bench); only a retried failure is real.
        for (let attempt = 0; attempt < 2 && (!res || !res.ok); attempt++) {
            if (attempt) await new Promise(r => setTimeout(r, 300));
            res = await fetchFn("/api/file?path=" + encodeURIComponent(path), {
                method: "POST", headers: { "Content-Type": "application/octet-stream" }, body: content,
            }).catch(() => null);
        }
        if (!res || !res.ok) {
            failed.push({ kind: "control", where: path, detail: "write failed (" + (res ? res.status : "network") + ")" });
        }
    }
    // The report: what this firmware does not understand, plus everything the rename map did.
    let typeNames = [];
    try { live = (await (await fetchFn("/api/state")).json()).modules || []; } catch (_) {}
    try { typeNames = ((await (await fetchFn("/api/types")).json()).types || []).map(t => t.name); } catch (_) {}
    // Network bring-up is not live-re-appliable (it opts out device-side); its restored file
    // waits for the next boot, so the dialog offers the restart exactly when that matters.
    return { entries: [...report, ...failed, ...diffRestore(files, live, typeNames)],
             hasNetwork: Object.keys(files).some(p => p.endsWith("/NetworkModule.json")) };
}
