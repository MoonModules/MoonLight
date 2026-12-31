# Plan: the network map, groups and supersync

Devices shows what is on the network, lets devices form groups, and lets a group act as one: the same controls and the same clock, up to one effect spread over many boards (supersync), and finally groups across the internet (MoonOrbit). Each step ships on its own, and the map came first, so every later step is visible the moment it lands.

The plan has two parts. **The steps** lead to supersync, numbered 1 to 16; its 10 to 14 are steps 11 to 15 of [Core light](Plan-20261229%20-%20Core%20light,%20one%20picture%20on%20every%20light.md). **Beside the steps** are the fleet's other work the map made possible: updating every kind of device, moving other firmwares to MoonLight and back, and the map's own reach. The design the steps rest on follows them, as reference.

## Where it stands

| Phase | Steps | Status | What it gives | Its demo |
|--|--|--|--|--|
| **See the network** | 1 to 5 | ✅ | a map of every device, what each offers and sends, its health, and a blink to find it | the bench drawn as one map |
| **Act as a group** | 6 to 9 | 6 to 8 ✅, 9 🧪 | groups, shared controls and presets, group updates, one clock | a line sweeping straight across boards |
| **One effect across the group** | 11 to 15 of [Core light](Plan-20261229%20-%20Core%20light,%20one%20picture%20on%20every%20light.md) | ⏳ | supersync, from streaming to every board computing its own part | a ball crossing screens; Pong with two gamepads |
| **Beyond the LAN** | 15 and 16 | ⏳ | the same groups across the internet, and help for another user by looking at their device | a Pong rally between two homes; a user's setup replicated on a helper's desktop |

✅ done · 🧪 built, its test open · 🚧 in progress · ⏳ not started

## The steps toward supersync

### See the network

#### 1. Devices on top, drawn as a map ✅

Shipped: the [Discovery card](../moonmodules/core/devices.md#discovery), its map, growth and what memory refuses; the allocation rule in [moonmodule.md](../explanation/architecture/moonmodule.md#lifecycle-propagation-to-children).

#### 2. This device's flows and services ✅

Shipped: the map's edges, each module's own flows and services, on the [Discovery card](../moonmodules/core/devices.md#discovery).

#### 3. Peers' flows: the whole MoonLight map ✅

Shipped: the peers' maps merged, broken links and unreachable peers, on the [Discovery card](../moonmodules/core/devices.md#discovery).

#### 4. A peer's summary, and identify ✅

Shipped: a node's summary and identify on the [Discovery card](../moonmodules/core/devices.md#discovery); the summary's fields under `/api/system` in [the REST API](../reference/openapi.yaml).

#### 5. What drives each device's lights ✅

Shipped: the `outputs` of `/api/system` in [the REST API](../reference/openapi.yaml), shown on each node of the [Discovery card](../moonmodules/core/devices.md#discovery).

### Act as a group

#### 6. Device groups, shared by their members ✅

Shipped: the [Device group card](../moonmodules/core/devices.md#devicegroup), and its replication in [mooncore.md](../explanation/architecture/mooncore.md#multi-device-runtime).

#### 7. A group acts as one ✅

Shipped: shared controls in [mooncore.md](../explanation/architecture/mooncore.md#multi-device-runtime) and on the [Device group card](../moonmodules/core/devices.md#devicegroup); a group's name in `receivers` in [How feedback works](../reference/control-surface.md#how-feedback-works).

#### 8. Update a group ✅

Shipped: Updating the members, the waves and the skipped, on the [Device group card](../moonmodules/core/devices.md#devicegroup); one node's update on the [Discovery card](../moonmodules/core/devices.md#discovery).

#### 9. Clock sync 🧪 (built 2026-11-19: the fleet clock, apply at T, effects on fleet time; test: the spread under 1 ms and the line sweep across boards)

- Absorbs the backlog card, with two changes: the reference is the clock reference role, not a configured leader; and a member measures its offset by the NTP exchange (four timestamps, request and reply), not a one-way send, since the round trip is what measures the delay. The same exchange then works over any transport, the LAN and step 15's relay alike. Aim: under a millisecond on the LAN.
- **No NTP module** (product owner, 2026-11-19): NTP proper is wall time from an internet server, about 10 ms; a group needs its members to agree with each other, whatever the internet does. Only NTP's on-wire exchange is taken (RFC 5905 § 8).
- **One fleet clock** (product owner, 2026-11-19): every MoonLight device on the network shares one time base, the reference the lowest live device id Discovery hears, so a device in two groups has one clock. Each device asks the reference once a second until synced, then every 16 s, as NTP's poll interval backs off.
- **Where it lives.** The math in `core/util/ClockSync.h`, pure and host-tested: offset and delay from t1 to t4, NTP's clock filter (the last eight samples, the one with the least delay trusted), a small correction slewed and a large one stepped, so the clock never runs backwards under an effect. The exchange on its own socket and a small receive task, as `/moonlight/clock` by unicast to the reference: a timestamp taken at a 20 ms read would be up to 20 ms late, so t2 and t4 are taken as the task wakes on the datagram, and t3 just before the reply goes out. One reading, `FleetTime::nowUs()`, for the hybrid clock's physical part, step 11's `elapsed()` and "apply at T". The group's status names the reference and the spread.
- **Apply at T, a fixed lead first** (product owner, 2026-11-19): a shared control or look goes out in an OSC bundle whose timetag is 100 ms ahead; a member holds it until then, and one not synced applies it on arrival. The lead is derived from the measured round trips once the bench shows WiFi's.
- **A change applies at a time, not on arrival**: a preset or control change is stamped "apply at T", a little in the future, in an OSC bundle's timetag, which OscPacket now accepts. Members that receive it at different moments switch together, which is what lets latency, and step 15's internet, stay invisible.
- With step 7's shared controls, a group now shares both its controls and its time: the base every level of the next phase builds on.
- **If the exchange is not precise enough over WiFi: the access point's own clock.** Every 802.11 access point broadcasts its 64-bit TSF timer (Timing Synchronization Function) in its beacons, and every station on it keeps its copy aligned to within microseconds; the ESP32 reads it with `esp_wifi_get_tsf_time()`. It covers the WiFi devices on one access point, not Ethernet boards, desktops, or devices on other access points or mesh nodes, which keep the exchange. The textbook combination keeps the fleet clock as the one time base and adds TSF as a sharper source in `ClockSync.h` where it applies: the exchange measures the offset between TSF time and the reference, and TSF then holds the WiFi members together far more tightly than WiFi round trips allow. Anjin's "Wifi comes with gifts" (Discord, 2026-11-19) may point here; his weekend work on time sync is to ask about before building it.
- **Measured by:** the offset spread across a bench group; stop rule named before the first run.
- **Built (2026-11-19).** The arithmetic in [ClockSync.h](../../src/core/util/ClockSync.h) and fleet time for every task (`FleetTime`, two published slots, so a reader preempting the writer never waits); the service in [FleetClock.h](../../src/core/system/FleetClock.h), held by the Devices container beside the hybrid clock, its beacon on 239.255.77.80 and its exchange on port 65511, answered to the asking port; the hybrid clock's physical part and effects' `elapsed()` on fleet time, so `LinesEffect` is the line sweep; shared controls and looks sent as OSC bundles applying 100 ms ahead, held by a member on the fleet clock (`DeviceGroupSync`). The measurement is `moondeck/diag/measure_fleet_clock.py`. One open point: the device where a change is made applies it at once, so it leads the members by the lead time.
- **Tested (2026-11-19), by the agent.** The desktop, .122 (classic) and .115 (C3) on one reference, MM-dn2-2, within seconds of booting. First measurement over WiFi, 60 exchanges each: a spread of 5.1 ms with ±4.1 ms measurement error, the boards' best round trips 4 to 8 ms, so neither the sync nor the measurement resolves below a few milliseconds there. Next: TSF; the boards' WiFi power save is already off (`WIFI_PS_NONE` at every station start, [platform_esp32.cpp](../../src/platform/esp32/platform_esp32.cpp)).
- **The line sweep, on the product owner's eyes (2026-11-20).** All nine 3x3 boards on a6f18d2e's build with the review fixes, LinesEffect on axis x: the nine lines move equally. `measure_fleet_clock.py` over 60 rounds: every board answering, the estimates within 1.9 ms of SS-0-0, each bound ±6.5 ms from the Mac's WiFi round trips, so the 1 ms aim stays unshown by measurement.
- **Verified by:** a vertical line sweeping across boards side by side, the textbook display-sync test (genlock checks on video walls): straight across a seam when the clocks agree, a step when they do not, the step's width over the line's speed being the clock error.
- **The bench for it (product owner, 2026-11-19):** nine ESP32 boards on WiFi, each driving one 16x16 panel, laid out 3x3. LinesEffect, axis x, on every board: each sweeps its own panel on fleet time, so in step the nine lines move together and a board behind shows its line trailing. One line across the whole 3x3 is step 11's group canvas.
- **Notes from the 3x3 bench (2026-11-19).** All nine moved from WLED-MM 0.14 over the network and run one build in group SuperSync, on SS-0-0's clock within ±4.5 ms; on/off and brightness reach every member.
    - *Frame-rate independent is not yet in step.* A stateful effect that scales its steps by the frame time runs at one speed at any frame rate, but boards at different rates sample different moments, so their pictures drift apart. In step across boards means a frame that is a function of fleet time (level 1), randomness hashed from the group tick (step 12), or a fixed timestep on fleet time (step 13).
    - *Layouts belong to the group as one canvas, not as copies.* The shared part is one layout of the whole wall, nine 16x16 panels each a contiguous run; each member's driver window (start, count) picks its tile, which is the region of [Core light](Plan-20261229%20-%20Core%20light,%20one%20picture%20on%20every%20light.md)'s step 11. Until then each board's own Grid is set by hand (serpentine).
    - *A preset recall trailed, and a pull does not scale.* Each member fetched the preset from the maker over HTTP at the same moment, a thundering herd on one ESP32: fetches hung past ESP-IDF's per-operation timeout, and a hung one blocked that board's every later recall. A spread, a retry and a deadline made nine boards follow, but the maker still answers N requests, and a look lands after T. Replaced by the push below.
- **A look is pushed to the group, one mechanism for every size (product owner, 2026-11-19).** Trickle-based object dissemination, Deluge's design (Hui and Culler, 2004), NORM's NACK repair (RFC 5740), on the group's own multicast address:
    - *The maker pushes.* A look applied here becomes an object, its name, stamp, size and digest, in numbered chunks of 1 KB with the fleet time it applies at; the maker multicasts every chunk, a few per 20 ms read. A small preset is one chunk.
    - *Members advertise what they hold.* The Trickle repeats carry each member's look stamp, size, digest and the chunks it has, the anti-entropy the values already use.
    - *A missing chunk is asked for.* A member short of chunks multicasts the ones it lacks (a NACK); any member holding them answers at its own offset, and one that hears them sent first stays quiet.
    - *Applied at T.* Complete and its digest matching, the look applies at its fleet time, so every member switches together as a shared value does; one that completes later applies on completion.
    - *Guaranteed:* every member that is up ends with the whole look, and one that was off catches up from any peer when it returns.
    - *Subtraction:* the HTTP pull goes, its fetch, JsonFetch's use here, and the spread, retry and deadline.
    - **Verified by:** unit tests for one chunk, many chunks, a lost chunk repaired, a late member, a digest mismatch refused; the 3x3 bench switching presets on every panel at once.
    - *Any file, not only a look.* The object is a document of up to 32 KB, so the same push carries a MoonLive script to every member: the object names a file to write rather than a document to apply, and the members' modules running that script pick it up as a file change does. Next, after the look.
- **Four kinds of group: two choices, independent (product owner, 2026-11-19).** Whether the members' layouts are identical, and whether each shows the whole picture (mirrored) or its part of one picture (canvas).

    | | Mirrored: each member shows the whole picture | Canvas: each member shows its part of one picture |
    |--|--|--|
    | **Identical layouts** | the 3x3 bench today: the fleet clock, the shared controls and the look | **the 3x3 wall's goal**: one picture over nine equal tiles, each member's region a cell of a regular grid |
    | **Different layouts** | each member draws the whole effect at its own size and shape | regions of any size and position in one canvas, gaps included (the ball crossing the screens of [Core light](Plan-20261229%20-%20Core%20light,%20one%20picture%20on%20every%20light.md)'s step 11) |

    Every kind needs the fleet clock and, for stateful effects, levels 3 to 5. Canvas adds the shared canvas and each member's region and window; identical tiles make that the regular case, the first canvas to build.
    - *A group needs one firmware generation.* Release boards ignore the timed bundles, so a mixed group follows only on its newer members (MIGRATING, timed group changes).

### One effect across the group

Steps 10 to 14 moved to [Core light](Plan-20261229%20-%20Core%20light,%20one%20picture%20on%20every%20light.md) on 2026-12-29 (product owner) as its steps 11 to 15, with the complexity levels they rest on: the group canvas with Halo and Whole is its step 11, lockstep its step 13 and the streamed fallback its step 14.

### Beyond the LAN

#### 15. MoonOrbit: groups over the internet, through MoonCloud (stretch) ⏳

Devices in different places, owned by different people, in one group: a show running at several sites, or friends' installations running as one. MoonOrbit is a working name.

- **A relay, not a stream.** Only the clock and the changes travel: the controls, presets and "apply at T" stamps. Each device renders locally, so internet bandwidth stays small and latency hides behind step 9's scheduled changes. Pixels over the internet stay out of scope, so a group across sites runs effects at levels 1 to 6 and step 10's streaming stays within each site.
- **Outbound only.** A device behind a home router cannot accept a connection, so each member opens one outbound WebSocket to MoonCloud, and MoonCloud relays within the group. On Cloudflare that is one Durable Object per group, beside the existing Worker ([MoonCloud](../explanation/architecture/mooncloud.md)).
- **Opt-in and private**, as MoonCloud is today: a group is joined by a secret code the owner shares, the relay keeps no history, and the [privacy policy](../legal/privacy-policy.md) gains what the relay sees. Messages could be signed or encrypted with the group secret so the relay cannot read them; decided in the step.
- **Reach:** ESP32 boards and the desktop, which have TLS; a Teensy joins through an open page until it has TLS.
- **Measured by:** offset spread and change-to-light delay between two sites; stop rule named before the first run.
- **Verified by:** a bench board and a board at another address in lockstep, judged on a shared video call; a Pong rally between the two homes, one pad in each, paired with that home's own computer or phone.

#### 16. Remote support over MoonOrbit ⏳

A user with a problem shares their device, and a helper sees it and replicates the setup on their own desktop: "share your device in MoonOrbit and I will reproduce it". A support session is a group of two over step 15's relay, the helper reading the user's device as a page reads a peer on the LAN.

- **The user starts it.** A "share for support" button on the user's device shows a short code, valid for a limited time and ended by the user at any moment. The helper enters it in their own MoonLight, and the user's device appears on the helper's map.
- **Read-only by default.** The helper reads the summary, the state, the log and the flows through the relay's request/response. A change on the user's device needs the user to allow writing for that session.
- **Replicate on the desktop.** "Copy setup" loads the user's state into the helper's desktop instance, desktop first as every change is; a module needing hardware the desktop lacks (pins, a driver's peripheral) loads and idles, as it would on a board without that hardware. The copy is the same one the Backlog's "copy a device's settings" needs, so both share one export.
- **Secrets never travel.** Password controls (WiFi, MQTT, API keys) are left out of what is shared and copied; the [privacy policy](../legal/privacy-policy.md) names what a session shows.
- **Verified by:** a bench board at another address shared by code, its setup copied onto the desktop and showing the same effect, no password in the copy, and a write refused until the sharer allows it.

## Beside the steps

Each ships on its own, in any order.

### Updating every kind of device

#### Every desktop updates itself through the Firmware module ✅

Shipped: a host's self-update in [mooncore.md](../explanation/architecture/mooncore.md#platform-abstraction), the Linux service and its rollback in [the service](../reference/installing-on-linux.md#the-service), the app on Android in [Running MoonLight on Android](../reference/installing-on-android.md#what-the-app-does).

#### The map updates a desktop as it updates a board ✅

Shipped: [the service](../reference/installing-on-linux.md#the-service), updated from the map as a board is, and [Docker](../reference/installing-on-linux.md#docker), updated by its host; the `update` field of `/api/system` in [the REST API](../reference/openapi.yaml).

#### A container updated from the map, through Watchtower ⏳

Asked by the product owner (2026-11-12), after the desktops.

- **The container stays without the Docker socket**, so the device never holds root on its host. Watchtower holds it, and its HTTP API (`--http-api-update`, a token) starts an update of the containers it watches, the same on Linux, Docker Desktop for macOS and Windows, and a NAS.
- **The browser cannot call it, so the device does.** Watchtower's API takes its token only as an `Authorization: Bearer` header and sets no CORS header, so a page served by one device cannot post to it from another. The container's MoonLight calls it instead, as it fetches its own image: two Firmware controls, shown only in `host` mode, Watchtower's address and its token, a password control the state shows as a fixed mask; `/api/system` saying a host updater is set; and `POST /api/firmware/host-update`, beside the MoonBase and coprocessor routes, which answers 202 and posts from a background task to `/v1/update?image=ghcr.io/moonmodules/moonlight`, so only MoonLight's container updates. Watchtower blocks until it is done and stops this very container mid-request, so a cut connection is the update under way; a 401 or a refused connection goes on the Firmware status. The platform's `httpFetch` gains a header argument.
- **The map's part.** A container node whose summary names a host updater gets "Update to … through Watchtower", pressed twice like a board's, posting to the route and watching `/api/system` as the board path does, the watch loop shared rather than copied. Without a Watchtower set, the node says its host updates it, as now.
- **Adds** a route, two controls and a client argument; the token lives on the device alone, so the browser-side setting the first draft planned does not exist.
- **Podman's auto-update** has no API and stays the host's, and so does a Kubernetes rollout (belrik runs both, Discord 2026-11-13).
- **Verified by:** .156's container updated from another device's map through a Watchtower on the NanoPi, run with the Docker socket, `--http-api-update`, a token and its port mapped beside MoonLight's 8080; the container on `:latest`, since Watchtower follows the tag a container runs, an older image tagged `latest` locally so the test has somewhere to go.

#### MoonBase and the WiFi coprocessor updated from the map 🧪 (test: the coprocessor at the next ESP-Hosted bump, since a device refuses a radio image of another major.minor, so a C6 falls behind only when the app moves on; MoonBase verified on MM-BD3C, 2026-11-17)

Asked by the product owner (2026-11-12), after the desktops.

- **The routes exist.** `POST /api/firmware/moonbase-update-url` takes the release's MoonBase image, and `POST /api/firmware/coprocessor-update-url` with an empty URL takes the image matching the device's own release; the device fetches either itself, as it does the app.
- **What the map needs: when each one is due.** `/api/system` reports a MoonBase that does not match the app (the Firmware card's `moonbaseMismatch`) and an outdated coprocessor (`coprocessorMismatch`), each absent while current.
- **What the map offers.** A node's popup shows "Update MoonBase" and "Update WiFi coprocessor" beside the app's update, only when due, each pressed twice like the app's, posting to its route and watching `/api/system` until the peer reports it current. A board without TLS is sent to its own Firmware card, as for the app.
- **Verified by:** a bench board with an older MoonBase and the P4 with an older coprocessor image, each brought current from another device's map.

#### The map marks a device behind its channel ✅

Shipped: a node's mark and its popup's update on the [Discovery card](../moonmodules/core/devices.md#discovery); the channel in [Update MoonLight](../moonwalk.md#update-firmware); `moonbaseMismatch` and `coprocessorMismatch` in [the REST API](../reference/openapi.yaml).

#### MoonBase on every device ⏳ (after WLED to MoonLight from the map)

- Every layout carries MoonBase in a factory slot: recovery without a cable on every board, one update path, and on an 8 or 16 MB board the second app slot's flash going to the filesystem. Today the two-slot variants are the larger S3s (N8R8, N16R8) and the P4.
- Waits for the migration step: its power-cut rounds on each chip family are what MoonBase on that chip is trusted on.
- A device already on a two-slot layout cannot change its table through a network update, so it moves with the same migration image, uploaded through MoonLight's own update page: the program that migrates a WLED device migrates a two-slot MoonLight one. A MIGRATING entry.
- **Verified by:** a bench S3 N16R8 and the P4 moved from two slots to MoonBase over the network, then updated through MoonBase and recovered from a cut mid-update.

### Other firmwares, to MoonLight and back

#### WLED to MoonLight from the map ✅

Shipped: [Migrating over the air](../reference/migrating-over-the-air.md) and the [Move a WLED device](../moonwalk.md#migrate-wled) process; a board in MoonBase on the map in [moonbase.md](../explanation/architecture/moonbase.md#on-the-devices-map).

#### ESPHome, Tasmota and others to MoonLight from the map ✅

Shipped: [What can move](../reference/migrating-over-the-air.md#what-can-move), and each firmware's guards the map keeps in [security](../explanation/security.md#the-devices-map).

#### MoonBase's page installs through the shared picker ✅

Shipped: [On the Devices map](../explanation/architecture/moonbase.md#on-the-devices-map), and the retry step of [Move a WLED device](../moonwalk.md#migrate-wled).

#### WLED, WLED-MM, Tasmota and ESPHome installed on a device 🚧 (built: the installer's section and the map's links, 2026-11-17; next: the way back through MoonBase for WLED, the MoonDeck action)

Asked by the product owner (2026-11-17): the way back from MoonLight, and a bench that can set up any firmware the map moves.

- **Over USB, or through MoonBase.** A device's own update route refuses an image that is not MoonLight's (`isAppImage`), and a board MoonLight moved carries MoonBase's partition table, which none of the four boots from, so no plain upload installs them.
- **Through MoonBase, asked by the product owner (2026-11-17): the migration image run backwards.** The migration image (`moonbase/migrate/`, 387 lines) already moves a board from WLED's, Tasmota's or ESPHome's layout to MoonBase's, power-cut safe: it copies itself out of the slot it overwrites, writes the bootloader and table it carries, and carries the networks over. The way back is the same steps toward the target's layout: the target's app downloaded from its own release into a slot MoonBase is not running from, the target's table (WLED's 4 and 16 MB tables are in `esp32/partitions/` already, built for the migration image) and its bootloader, then the choice of app.
    - *What it costs per firmware:* its table and bootloader per flash size, its release asset's name, and its networks written its own way (WLED's `wsec.json`, Tasmota's settings, ESPHome's preferences), then a power-cut round on each chip family, as the way in had.
    - *What it loses:* MoonBase itself, since none of the four has a factory slot, so the way back to MoonLight is the migration image again, through the old firmware's update page.
    - *Order:* WLED first, whose tables exist and whose settings the way in already reads; WLED-MM shares its layout; Tasmota's safeboot layout and ESPHome's later.
- **Built (2026-11-22): the installer writes other firmware itself, each from its own project's site.** [other-firmwares.json](../../mooninstaller/other-firmwares.json) lists them: Troy's WLED and ESPHome by the ESP Web Tools manifests on their own Pages, Tasmota by its factory image per chip, WLED and WLED-MM by their latest GitHub release with the boot files their own installers keep ([install.wled.me](https://install.wled.me/), [MoonModules' installer](https://moonmodules.org/WLED-WebInstaller/)), WLED's bootloader re-flagged for the board's flash size and the apps through WLED's CORS mirror. After a Detect the dropdown lists the builds for the board's chip, flash size and PSRAM, named with their versions; the install takes the connected chip's build and gives the WiFi over Improv where the firmware takes it. [other-firmwares.js](../../mooninstaller/other-firmwares.js) and [manifest.js](../../mooninstaller/manifest.js) hold the rules, which [install_other_firmware](../../moondeck/MoonDeck.md#install_other_firmware) runs for agents and the migration test, now on the latest WLED. The map's move confirm links the section.
- **Tested (2026-11-22):** WLED 16.0.1 on a classic ESP32 16 MB, an S3 N16R8 and a C3 4 MB; WLED-MM 14.7.1 on the S3, whose S3 builds speak Improv on UART0, so a board on its native USB opens WLED-AP (the reason asked of the WLED-MM team); Tasmota 16.0.0 and ESPHome 26.9.2 on the ESP32 with the WiFi over Improv, once the frames ended with the newline ESP Web Tools sends; Troy's WLED on the Olimex P4-PC; the migration test's seven rounds against WLED 16 on the ESP32. Open: an S3 with 8 MB flash, WLED-MM on the ESP32 and the C3, the browser's WiFi step for Tasmota and ESPHome, the test's S3 rounds. Tasmota's P4 builds (a choice by chip revision) and WLED's WROOM-2 build, which its own installer does not offer, stay out.

#### WLED's LED outputs and 2D layout carried into MoonLight ⏳

Asked by Anjin (Discord, 2026-11-11) for a WLED strip cut by segments into a 2D display; for the next branch.

- **In the browser, not on the device.** The map's move already reads WLED's `/json/cfg` (its Ethernet board) and `/json/info` (its chip) before the upload. It reads `/json/state` too and turns what maps into one state document, applied with the device defaults as one `PATCH /api/state` once MoonLight answers. No byte in the migration image or MoonBase; the translation loads from the installer's site as the picker does, or costs a few KB of `app.js`.
- **What maps:** WLED's LED outputs (`hw.led.ins`: GPIO, length, LED type, color order) become MoonLight's driver pins and a layout of that length; WLED's own 2D matrix (`hw.led.matrix`: panel size, serpentine, orientation) becomes a Grid layout.
- **What is offered, never applied unasked:** segments that chop one strip into equal ranges, which WLED knows only as start and stop, are suggested as a grid of that many rows, serpentine or not, for the user to confirm.
- **What stays behind:** effects, palettes and presets, which do not map one to one.
- **Verified by:** JS tests on captured `cfg.json` and `/json/state` from WLED 0.15 and 16; a bench WLED with a matrix moved and lit as before; Anjin's device.

#### WLED, ESPHome and Tasmota working with MoonLight ⏳

WLED is the obvious partner; ESPHome and Tasmota run on far more devices in a home, mostly sensors, buttons and relays rather than lights. What each can bring, and what MoonLight would use; a claim marked *to check* is confirmed in that project's source before it is built on.

| Role | WLED | ESPHome | Tasmota |
|--|--|--|--|
| **Shows MoonLight's pixels**: MoonLight renders, their LEDs show it, through NetworkSendDriver | receives DDP, E1.31 and Art-Net (realtime mode) | the `e131` light effect, and the `wled` effect that takes WLED's UDP realtime protocol | Art-Net on its addressable LEDs (*to check*) |
| **Sends its pixels to MoonLight**: their effect on MoonLight's lights, through Network Receive | a network LED output sending DDP, E1.31 or Art-Net | none | none |
| **Shares on, brightness, color**: one switch for every light | WLED's UDP sync (port 21324), which MoonLight could join for power and brightness | through MQTT or Home Assistant | through MQTT or Home Assistant |
| **Sends sound**: an audio source for audio-reactive effects | WLED's audio sync (port 11988), which MoonLight already receives | a microphone's level, shared over its UDP packet transport (*to check*) | none |
| **Gives inputs**: buttons, motion, light level, a remote | buttons and IR, as WLED sync or presets | any sensor or binary sensor, sent by its `http_request` action to MoonLight's REST API, or over MQTT | buttons, PIR, lux sensors, sent by a Rule's `WebSend` to MoonLight's REST API, or over MQTT |
| **Switches and measures power**: the LED supply off while MoonLight is off, its watts on the map | a relay pin | a smart plug or relay with an energy sensor | a smart plug or relay with an energy monitor, the commonest Tasmota device |
| **Found on the map** | ✅ presence packet and mDNS | ✅ mDNS | ✅ an added address |
| **In a group** (step 6 on) | a pixel receiver for a streamed effect (level 1), and a member of WLED sync | a pixel receiver, an input | a pixel receiver (*to check*), an input, the group's power |
| **Moved to MoonLight** | ✅ | ✅ | ✅ |

- **First candidates**, each small and on paths that exist: *send my lights to this WLED* from the map, a NetworkSendDriver aimed at the node; *switch the supply with MoonLight*, a Tasmota or ESPHome plug following MoonLight's on and off; *a sensor drives a control*, a button, motion or lux reading mapped to a MoonLight control or preset over MQTT or the REST API.
- **What stays theirs:** their own guards (Tasmota's Referer check, ESPHome's native API key), never bypassed; MoonLight talks to them through what each publishes, as the map already does.
- **Verified by:** each first candidate on the bench, a WLED, an ESPHome and a Tasmota board each doing its part beside a MoonLight board on the map.

### The map's reach

#### Every Hue bridge on the map ⏳

- Not only a bridge a HueDriver points at: Hue's own discovery, mDNS `_hue._tcp`, through a passive listen to mDNS announcements, or SSDP on port 1900. With the rest of the Backlog's More discovery, since they share the mechanism.
- It needs a hardware test: mDNS queries were ended by a pool exhaustion on the ESP32, so the passive listen is a hypothesis until a board runs it.
- **Verified by:** a Hue bridge nobody configured on the bench map.

#### Every neighbor's MAC, by ARP ✅

Shipped: an added address's MAC from ARP on the [Discovery card](../moonmodules/core/devices.md#discovery), and ARP read from this device's own table in [security](../explanation/security.md#the-devices-map).

#### A security and privacy check of the map ✅

Shipped: [security](../explanation/security.md), the trust boundary, [the Devices map](../explanation/security.md#the-devices-map) and the review a feature beyond the network gets.

#### MoonDeck and the web installer reviewed against the map 🚧 (MoonDeck's half done 2026-11-18; next: the web installer's half, and the replug test)

Where MoonDeck, the web installer and the map each do one job, finding devices, device models, installing, board details and other firmwares, one of each pair stays and the other goes.

- **MoonDeck's half, decided by the product owner (2026-11-18), landed:** the map runs fleet operations and MoonDeck what needs the source tree. MoonDeck's Live tab draws the same map and popup (`src/ui/devicemap.js`), hears the devices itself on UDP 65506 (`moondeck/_presence.py`), adds its USB actions to the popup (`moondeck_ui/popup.js`), and finds a board's port by its MAC when used, never storing one (`moondeck/_usb.py`); its subnet scan, device list, deviceModel push and own update route are gone. How it works: [MoonDeck.md](../../moondeck/MoonDeck.md).
- **The web installer's half, open:** its device models applied over serial (`APPLY_OP`) against the map's Apply device defaults, and its device report against the popup.
- **Later, its own decision:** the map installing over USB through Web Serial, as the web installer does; browsers allow it on https and localhost only, so from the desktop app's page and not from a board's.
- **Verified by:** the list of overlaps found, each with its decision, and the code and docs that one of each pair leaves behind removed. For MoonDeck: its Live tab draws the same map as a board's page; with no MoonLight running it lists a board that announces itself and one on USB; a board replugged to another port is flashed by MAC without a manual pick.

## The design

The principles every step follows and the messages they send. How an effect spreads over a group, the complexity levels, is in [Core light](Plan-20261229%20-%20Core%20light,%20one%20picture%20on%20every%20light.md).

### The principles

- **One building block.** Devices is a top-level container like Services. Its children are MoonModules: the discovery list, and one module per group, added and removed the way an effect is.
- **The UI stays generic.** The map is a list drawn as a graph, the way a list can already be drawn as pads: a list source declares `listAsGraph()`, each row a node and an `edges` array on a row its adjacency list, the textbook graph representation. `app.js` draws it as SVG with a force-directed layout (Fruchterman-Reingold, hand-written, no library). The rows keep the list's streaming and live updates, the UI learns nothing about Devices, and any list can be drawn this way.
- **Listen always, ask on demand** (product owner, 2026-11-09). Listening costs only the packets that arrive anyway and stays on, since group state and a missing member depend on it. Asking costs traffic and work: ArtPoll and SSDP probes, the REST reads of peers for the map and the summaries. Those run only while something reads them, a Devices card open in a browser or a module that needs them, the pull model the preview and [Demand](../../src/core/module/Demand.h) follow. No scan button.
- **Each device reports only itself.** A board on a switched network sees broadcast, the multicast groups it joins and its own unicast, never traffic between two others. So every MoonLight device reports its own flows, and the page merges what its peers report into one map. A flow between two foreign devices stays unseen.
- **No upper limit**, the architecture's [dynamic over fixed-size](../explanation/architecture/moonmodule.md#lifecycle-propagation-to-children) rule. The device list, the flow table and a group's members grow on demand. They grow at a new sighting, a rare event and not a frame, by doubling, so N devices cost about log₂ N allocations, in PSRAM where the board has it. The hot path only iterates.
- **Graceful degradation when memory is short**, the [allocate-and-degrade rule](../explanation/architecture/moonlight.md#degradation-cascade) the light pipeline already follows. Growth is checked against `platform::HEAP_RESERVE` before allocating, so the fleet never takes memory the lights, WiFi or HTTP need. When growth is refused, it steps down, best to worst:
  1. **Keep what matters, drop the rest.** This device, group members and configured peers are pinned. Among the others, the device heard longest ago is replaced first (least recently used), foreign and unknown devices before MoonLight ones.
  2. **Drop the flows memory refuses.** A flow or service that does not fit is left out of the map that second, and the status says memory full.
  3. **Read, don't hold.** A device reading its group streams the members' summaries through without storing them.
  4. **Say so.** The card's status says "memory full", and the map draws what is held. A count of the devices heard but not held would itself take memory per device, so the status names the state rather than a number.

  When memory returns, the lists grow again by themselves. Never a crash, never the lights' memory.
- **Swarm scale.** Hundreds of devices on one network, so nothing costs O(N²). A device hears N presence packets per period; a change to a group goes out once by multicast, not as N unicasts; the page reads N peers with a bounded number of requests in flight; the map draws a large group as one node with its count, opened on a click.

### The messages

No new protocol (product owner, 2026-11-09): each kind of message already has its textbook one, and what is designed is the rules on top. The only new formats are documents: the summary and flows JSON, and the OSC addresses of group state.

The four kinds of message, with the protocol each rides, are in [the multi-device runtime](../explanation/architecture/mooncore.md#multi-device-runtime).

- **Audio sync stays its own packet.** It is a stream at ~42 packets a second, WLED-compatible in one format; carrying must-arrive state in it would tie that state to a lossy stream.
- **State, not commands.** A group's state is published as absolute values ("preset X, apply at T"), on a change at once and then repeated, so a lost packet is repaired by the next repeat and a member that joins or reboots catches up. Applying a value twice changes nothing, so no acknowledgements are needed and a swarm costs one multicast send. Presence already works this way. REST stays for what is not state: an update, identify, reading a peer.
- **Apply at a time.** OSC bundles carry an NTP timetag, OSC 1.0's own "execute at T". [OscPacket.h](../../src/core/services/OscPacket.h) recognizes bundles and rejects them today, "a timed batch we have no use for yet"; step 9 gives them their use.
- **No races, no loops:**
  - **Leaderless: every member may write** (product owner, 2026-11-09). Each value is a last-writer-wins register (Shapiro et al., *Conflict-free Replicated Data Types*, 2011): it carries a timestamp and its writer's device id, a device applies only a newer one, and a tie goes to the higher id. Every member converges on the same value whatever order packets arrive in, so concurrent edits do not race: two people on one slider at once, one edit wins and all agree which. The timestamp is a hybrid logical clock (Kulkarni et al., 2014), which orders edits before step 9 syncs the clocks and by real time after. Duplicates, reordering and stale values are ignored for the same reason. Today's shared controls are peer-to-peer with an echo check ([OscService.h](../../src/core/services/OscService.h)); whether two boards changing one control at once can end apart is a hypothesis, which the registers settle either way.
  - **No forwarding.** A device publishes only what it wrote itself and never re-sends what it received, so no loop can form.
  - **Coalescing.** A slider drag publishes at most ~20 times a second, the latest value winning.
  - **Repeats by Trickle** (RFC 6206, the IETF's for low-power networks, used by RPL): a member stays quiet when it has lately heard others send the same version, its interval doubling while the group agrees and snapping back to fast on any difference. Traffic stays near flat as a group grows, where every member repeating every second would cost each device N packets a second.
  - **Roles, derived, not elected.** A job needing one doer, the clock reference, the member that renders in [Core light](Plan-20261229%20-%20Core%20light,%20one%20picture%20on%20every%20light.md)'s step 14 and sends keyframes in its step 13, the one running a group update, goes to the lowest live device id unless the owner pins one. Every member computes the same answer from the same membership, so no messages are exchanged to agree.
- **MoonOrbit carries the same messages.** One WebSocket per device to the relay carries the same OSC packets and request/response pairs, so a group behaves alike on the LAN and over the internet.

## Backlog

Seeing the network:

- **More discovery**: ArtPoll replies (every Art-Net node, any brand, and the card's dead-receiver skip), SSDP on port 1900 (Hue, Sonos, many IoT devices), ESPHome, Tasmota; a passive listen to mDNS announcements, a hypothesis to test against the pool exhaustion that ended mDNS queries.
- **Conflict detection**: duplicate names, two senders on one universe, two audio sync senders, a configured receiver that is silent.
- **Link quality per peer**, from the per-sender frame counts.
- **Devices placed on a floor plan** on the map, instead of the force layout.
- **A group drawn as its wall** (product owner, 2026-11-20): on the map, a group's members with a place in the wall (`positionX`, `positionY`, `positionZ` on their Layouts) are drawn at their positions in the group's box, as display settings draw monitors; members without one keep the force layout.
- **A map of thousands**: Barnes-Hut in the force layout, O(N log N), once a swarm makes the plain layout slow.
- **The desktop advertising mDNS** (the platform card), so a desktop instance is findable by name.

Acting on devices and groups:

- **The fleet clock's adjustment in the platform layer** (product owner, 2026-11-19): the published fleet time (`FleetTime`'s one static in [ClockSync.h](../../src/core/util/ClockSync.h)) moves beside `platform::uptimeUs()`, as an operating system's kernel holds the clock adjustment (`adjtime`) its NTP daemon steers; core keeps the arithmetic and the service, and `src/core` holds no mutable static for it (check_code's rule).

- **Group id from a random clock sequence** (CodeRabbit on #256, 2026-11-18): a group's id is the creating MAC and the moment it was made, so one board making a group at the same uptime on two boots repeats an id a peer's deletion marker may still refuse. RFC 4122 version 1 adds a random clock sequence for this, which needs a platform random source first.
- **A retained leave record per device group** (CodeRabbit on #256, 2026-11-18): a device that leaves a group, or is removed from it, drops the module and with it the stamp of its removal, so an older copy from a third member adopts the group again, and a self-removal a peer's copy settles before it went out never reaches the others. The fix is a saved record of the leave (group id and its stamp) beside the deletion markers: re-adopted only on a newer addition, and the self-removal kept sendable.
- **List options carry a value, not a position** (CodeRabbit on #256, 2026-11-18): a list picker sends the index of the option the page showed, which the device resolves against its list at submit time, so a Discovery row aging out between the two adds the wrong device to a group. A core change for every picker: option sets whose entries carry a stable key, the MAC for a group member, resolved by key.
- **An APT repository beside the self-update** (asked by wompslab in [issue 247](https://github.com/MoonModules/MoonLight/issues/247), 2026-11-15, and by belrik on Discord): the textbook Linux update, a signed repository on GitHub Pages with a keyring package, so `apt upgrade` installs the next version as the Firmware card does; flatpak and snap are not on the table. The self-update came first because an update from the map has to work without root; the repository joins it for the administrator who updates every package at once. The post-install script already treats an `apt install` as the administrator's choice over a self-update. About a day in the release workflow. Agreed in principle with the reporter, to pick once the current round settles.
- **Signed releases, every device**: a release signature (minisign or Ed25519, the public key compiled in) checked before any install, board or desktop, as Sparkle and apt check theirs; the SHA-256 proves integrity, the signature would prove origin beyond TLS to GitHub. Asked 2026-11-13, deferred by the product owner.
- **Hue paired once**, the bridge identity moving from each HueDriver into Devices.
- **The command half for foreign devices** (`DevicePlugin::command()`): WLED brightness, Hue, Tasmota.
- **Copy a device's settings to the group**, and a backup of the whole group, on the export step 16 builds.
- **A wall of a thousand devices** (product owner, 2026-11-20): the rendering scales as it is, each device's work set by its own lights alone; the coordination around it does not yet.
    - The wall as an aggregate: a device keeps the bounding box's extremes rather than every member's place, so the cost stays fixed at any size, where the list of at most 64 places derives a wrong wall beyond 64 members.
    - A hierarchical fleet clock, NTP's strata: a few devices sync to the reference and the rest to them, where every device asking one reference every 16 s is about 60 requests a second at a thousand.
    - The network: a thousand boards on wired Ethernet or many access points, one access point serving roughly 30 to 100 clients and multicast on WiFi running at its slowest rate.
- **The user's preview in a support session**, the preview stream over the relay at a coarse rung, so the helper also sees the lights.
- **Scheduled group updates** run by a member with no page open.
- **Non-IP transports**: MQTT-only devices, Zigbee and Thread.

Effects and games across a group:

- **MoonLive scripts declare their level by inference**: the compiler sees whether a script keeps globals across frames (memory) or calls a random builtin (level 3), so a script needs no declaration of its own.
- **Turn-based games over MoonOrbit**, delay not mattering and a game's state a few dozen bytes. A game is a list of moves and only the player on turn writes move n, so moves never conflict; the board and move number repeat as group state, so a rebooted board is back in the game within a second. Four in a row first (7×6, rules of ~50 lines, a falling disc; under a name of its own, Connect Four being Hasbro's), then Reversi and chess on 8×8, chess's move checking in the browser rather than the firmware. Beside them a shared pixel canvas, every pixel a last-writer-wins register, the purest demo of the leaderless design. Input to pick a square: a gamepad cursor, a tap on the web preview, touch, or an 8×8 MIDI pad grid.

## Cards this plan absorbs

The interop plugins and their command half live in the Backlog above, and the shared clock is step 9.

Related cards that stay on [the Project](https://github.com/users/MoonModules/projects/5):

- *ArtPoll discovery: know which tubes are alive*, a NetworkSendDriver card, its discovery half named in the Backlog.
- *The desktop build advertises no mDNS*, a platform card, named in the Backlog.
- *Read a vehicle's CAN bus and drive lights from it*: its "MoonSync" convoy note is this plan's groups and clock sync, over MoonOrbit when each car is on its own mobile data.

## What it removes

Devices as a wired child of Network; the device list's 32-row cap, the list seam's 255-row cap and OscService's 8 hosts; PictureService's inline reserve check, moved to core; the four typed peer lists, replaced by a group; typing a peer's address where discovery already knows it; a bespoke group protocol; acknowledgement and retry machinery, which state repeated with versions makes unnecessary; a leader election, which derived roles make unnecessary; and, from the Backlog, the per-driver Hue pairing.
