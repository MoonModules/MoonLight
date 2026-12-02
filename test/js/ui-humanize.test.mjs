// A control's label is its name in words: sentence case, acronyms in capitals, a number apart from a word and joined to a single letter,
// and a Panels control's per-panel twin read as "(panels)". The name itself stays the API key.
//
// Run: `node --test test/js`.

import { test } from "node:test";
import assert from "node:assert/strict";
import { humanize } from "../../src/ui/uikit.js";

const cases = {
    panelWidth: "Panel width",
    ledsPerPin: "LEDs per pin",
    bridgeIp: "Bridge IP",
    fps: "FPS",
    ethSpiMiso: "Ethernet SPI MISO",
    mirrorX: "Mirror X",
    lfo1Rate: "LFO 1 rate",
    player2: "Player 2",
    d0Pin: "D0 pin",
    t0h: "T0H",
    ddp_port: "DDP port",
    snakeP: "Snake (panels)",
    "X++P": "X++ (panels)",
    "X++": "X++",
    "GameSpeed (FPS)": "Game speed (FPS)",
    "inverse X": "Inverse X",
    "Rectangle depth": "Rectangle depth",
    nrOfLEDs: "Nr of LEDs",
    addedIps: "Added IPs",
    rssi: "RSSI",
    mclkPin: "MCLK pin",
    ampm: "AM/PM",
};

for (const [name, label] of Object.entries(cases)) {
    test(`the control ${name} reads "${label}"`, () => {
        assert.equal(humanize(name), label);
    });
}
