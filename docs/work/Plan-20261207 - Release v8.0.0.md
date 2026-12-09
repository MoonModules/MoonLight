# Plan: Release v8.0.0

Plan of 2026-12-07, a Restructure, approved the same day. **Goal: v8.0.0 tagged and published with every binary, the installer, the help, the site and the MoonTube clips, after a smoke test on every platform, and with the one-release upgrade rule announced for v9.0.0.** The steps of the [Release](../moonwalk.md#release) process are its frame. This plan holds what v8 adds to them.

## Decisions

- **The version is 8.0.0.** The tree carries 7.1.0 today. MIGRATING's section for the coming release holds 50 breaking changes, and a release with breaking changes takes a major number (product owner, 2026-12-07).
- **From v9.0.0, upgrades go one major release at a time.** A device or a backup reaches vX.0.0 from v(X-1).0.0, and older ones step through each major release. v8 announces the rule and keeps every migration it has. v9 is the first release to enforce it: it drops the firmware's two temporary migrations and the migrate.js entries older than v8.0.0, as the card [Drop the migrations older than v8.0.0 in v9.0.0](https://github.com/users/MoonModules/projects/5?pane=issue&itemId=332584581) describes (product owner, 2026-12-07).
- **The effect set's v8 steps are not bound to this release.** They land between v8 and v9 ([the effect set](Plan-20261129%20-%20The%20effect%20set%2C%20on%20strips%2C%20panels%20and%20cubes.md)).
- **The release notes are the GitHub draft** "8.0.0" (untagged, last edited 2026-11-30). They are edited on GitHub and kept nowhere else.

## Steps

### The tree

1. ⏳ **The version line is 8.0.0.** Every place that names the coming release as 7.1.0: `library.json`, `docs/reference/openapi.yaml`, MIGRATING's `## v7.1.0` heading, and whatever a `git grep 7.1.0` finds that names the line rather than a past build. Dev builds then number as `8.0.0-dev.N`. Test: `compute_version.py` reports 8.0.0-dev.N, and the Android version code ranks above 7.1.0's.
2. ⏳ **MIGRATING announces the upgrade rule.** Its intro states that from v9.0.0 a release is reached from the major release before it, so a device on v7 or older updates to v8.0.0 before it moves on to v9, and a backup is restored on v8.0.0 first. The release notes' "Before you update" says the same in one line.
3. ⏳ **`fixtureRef` goes.** A driver saves its profile's name in `fixture` since 2026-10-05, and `DriverBase` still reads the hidden `fixtureRef` an older config saved beside a row number. Remove the hidden control and `DriverBase::adoptLegacyName` with its two calls, and add one migrate.js entry mapping `fixtureRef` onto `fixture`, so a backup from before 2026-10-05 still restores its profile. A device updated over the air straight from such a build sets its driver's profile again, and MIGRATING says so. Test: a migrate.js test restores a pre-2026-10-05 driver with its profile, and the `DriverBase` tests pass without the legacy path.

### The release

4. ⏳ **Release notes up to date.** The draft covers merges up to #279. Merges #280 to #286 and everything after them up to the tag are still to add, among them the HUB75 brightness and depth work, MoonBase's join reason and TX cap, passwords as a mask, and FSEQ and E1.31 fixes. "Before you update" gains the upgrade rule from step 2.
5. ⏳ **A release candidate, `v8.0.0-rc1`.** The tag runs the whole release workflow: every binary, the installer manifests, the site, and the pre-release channel. Check that the installer lists rc1 within the run:
   - **Why it can lag.** The installer's release list is staged into the Pages site at deploy time, and `deploy-pages` in `.github/workflows/release.yml` runs only on `main`, the one ref the `github-pages` environment allows. On v4.0.0 (2026-08-24) a main deploy listed the releases a second before the new one existed, and the installer offered v3.0.0 for hours.
   - **What covers it.** `restage-pages-for-tag` re-invokes the workflow on `main` with the tag, so the deploy runs under the allowed ref. The open question is whether that second run can still list the releases before the new one exists.
   - **If rc1 lags:** re-run the workflow with the tag, and fix it before step 9. One option is a branch policy on the `github-pages` environment that also allows `v*` tags (repo admin), which removes the second run.

   The device's own Firmware card reads `api.github.com` live and is unaffected.
6. ⏳ **Smoke test on rc1**: the [smoke test](#smoke-test) below, every row.
7. ⏳ **MoonTube clips** (product owner starts the series, a few hours). Update the captions and steps that v8 made false. Add `moontube/clips/18-whats-new-in-8.json` for what v8 shows on a screen, and embed it at the top of [Videos](../videos.md) in place of version seven's. Re-record every clip on a fresh host build, with a bench board on the network for the install clip.
8. ⏳ **Pre-release checks on the tagged tree.** Every commit and merge check, triggers ignored, and one ESP32 firmware per chip family, as [Release](../moonwalk.md#release) lists them.
9. ⏳ **Tag `v8.0.0`.** Afterwards, check four things:
   - the installer offers v8.0.0 as the newest stable release;
   - a v7.0.0 device sees the update offer on its Firmware card;
   - the docs site shows v8;
   - the clips play on the site.

## Smoke test

Each row is one install as a user makes it, from the published rc1 assets. A row passes on five checks:

- it installs by the path named;
- it boots;
- the UI loads;
- an effect runs on its lights, or on the preview where it drives none;
- it updates itself to the next build where it can, or else from v7.0.0 over the air.

The product owner's eyes judge the lights.

| Platform | Install path | Machine | Also checks |
|--|--|--|--|
| ESP32 classic | Web installer, then over the air from v7.0.0 | A cube on `esp32`, and the MoonBase test board on `esp32-ethonly` | Ethernet only, MoonBase |
| ESP32-S3 | Over the air from v7.0.0 | A cube on `esp32s3-qspi-lite`, and the HUB75 matrix on `esp32s3-opi-oflash` | HUB75 on LCD_CAM, pin expander on LCD-MM |
| ESP32-C3 | Over the air from v7.0.0 | A cube on `esp32c3` | Flicker-free output with WiFi on |
| ESP32-P4 | Web installer | The P4 testbench (`esp32p4rev1`) | WiFi through the C6 |
| ESP32-P4 HDMI | Web installer | An Olimex ESP32-P4-PC with a screen on its HDMI port | The picture through the LT8912B bridge, on the output code it shares with the DSI panel since #287 |
| ESP32-S31 | Web installer | The S31 Function-CoreBoard | Octal PSRAM boot |
| Teensy 4.1 | `flash_teensy.py` from the release asset | The Teensy bench | Ethernet, GPIO-DMA output |
| macOS | Release asset, by hand once, then the Firmware module | The product owner's MacBook | Self-update to rc2 |
| Windows | Release asset, by hand once, then the Firmware module | The Windows mini PC | Self-update to rc2 |
| Linux x86-64 | The `.deb` | A Linux live USB booted on the Windows mini PC, the bench's x86-64 machine | The installed service starts at boot |
| Raspberry Pi | The `.deb` (arm64) | The Pi 5 | HDMI output, HUB75 on RP1 PIO |
| Linux arm64 board | The `.deb` | The NanoPi R3S | HDMI output scaled by the display controller |
| Container | The published image | The NanoPi R28S | A ColorLight PanelCard |
| Android | The APK | The Meta Quest 3, or an Android phone | Self-update to rc2 |

A failing row blocks the tag. It is fixed, and rc2 runs that row again, plus every row the fix's files touch.

## Community testing

Users test the features they have hardware for on the `latest` build now and on rc1, posted as a test plan in [a #forum post](https://discord.com/channels/700041398778331156/1579625680268697771/1579625680268697771). The post lists the open rows, the replies report results, and this table records them. A row lists only what `main` holds: an open pull request's feature gets its row when it merges. A row keeps its number for good: a new row takes the next free number, and a removed row's number is never reused. A report names the row's number, the board, the firmware, the build number and what was seen. A row stays open until someone reports it. The smoke test above still runs on rc1.

| # | Feature | Hardware | What to check | Tested so far |
|--|--|--|--|--|
| 1 | HUB75 `minRefresh` and 8-bit on LCD_CAM | ESP32-S3 HUB75 board with any panel | Drag `minRefresh`: the refresh and duty on the card, the picture, video | dev.300 on a Waveshare ESP32-S3-RGB-Matrix with 3 mm and 4 mm pitch 64x32 1/16-scan panels: brighter at low refresh, a USB brown-out above half brightness, minor bright seams to describe; 3 mm and 2.5 mm 1/32-scan panels too, the 2.5 mm pair at the board's heap limit (Discord, 2026-12-07). Open: 2 mm pitch |
| 2 | HUB75 on an ESP32-P4 chip | ESP32-P4 board with a HUB75 header | A panel lit on LCD_CAM, `minRefresh` dragged | Open |
| 3 | HUB75 on a Raspberry Pi | Pi 5 (PIO) or Pi 3/4 (GPIO) | A panel lit, the measured refresh | Bench, November |
| 4 | HDMI | Olimex ESP32-P4-PC; a Linux, macOS or Windows computer | A picture on the screen, scaled to fit | dev.313 on a NanoPC T4 (host-linux-arm64): 800x600 upscaled to 2560x1440 at 32 to 35 fps, its touchscreen not yet (Discord, 2026-12-08); macOS, a 480x270 grid in a 2940x1912 window (bench, 2026-12-09). Open: the Olimex ESP32-P4-PC, Windows |
| 5 | MoonBase update | A board that needs a TX power cap; an ESP32-P4 over WiFi | MoonBase installs from the Firmware card and joins WiFi | Bench: a classic ESP32 at a capped TX power, the P4 testbench through its C6 |
| 6 | Audio sync | A board beside a WLED-MM or another MoonLight sending audio | Beat effects follow the sender | Open |
| 7 | Devices map and moves | WLED, Tasmota or ESPHome devices on the network | They appear on the map; a move to MoonLight keeps its WiFi | Bench, 2026-11-22 |
| 8 | Pictures on the device | Any board with a filesystem | A GIF and an MJPEG play by name | Open |
| 9 | Hosts | Android, a `.deb` on Linux, the container | Install, run, update itself from the Firmware module | host-linux-arm64 runs on a NanoPC T4, dev.313 (Discord, 2026-12-08). Open: Android, the `.deb`, the container, the update |
| 10 | Home Assistant | Home Assistant with HACS | Devices found, faders and pads as entities | Started on dev.300: a panel reacting to a radar sensor's distance (Discord, 2026-12-07) |
| 11 | DSI panel | Guition JC8012P4A1 | Local effects and a DDP stream on the glass, solid red in RGB565 and RGB888, the rate on the card | Batch 2602 by the contributor, before the merge (#287), and on `latest` since dev.306 in his videos (Discord, 2026-12-08). Open: another batch |
| 12 | Preview of a big layout | Any board or computer; a grid of 256x256 or more, or a mapped panel wall | Its shape at every detail level, the № numbers following the wiring, the preview's and the LEDs' frame rates | dev.313 build 32f5c641 on a NanoPC T4: an 800x600 grid passes; 1920x1800 slow but as designed (Discord, 2026-12-08). Open: a board, a panel wall |
| 13 | Layouts | A panel wall, or a Colorlight card | `position`, `rotate`, `mirror` and `shape` place and mask the wall | Open: `rotate` and `position` reported breaking the output through a Colorlight card (Discord, 2026-12-03) |
| 14 | Restore a v7 Backup | A Backup saved on v7 | Restored on `latest`, every card comes back | Open |

## Cards it absorbed

Deleted on approval (2026-12-07): "Stop reading fixtureRef after the release that follows 2026-10-05", now step 3, and "A tagged release does not reach the web installer until the next main deploy", now step 5's check.

## Backlog

- [Publish SHA-256 sums with release assets](https://github.com/users/MoonModules/projects/5?pane=issue&itemId=287087501), one step in the release staging. It is optional for v8.

## What it removes

- The `fixtureRef` control and its legacy adoption.
- Two cards.
- The standing question of how far back an upgrade reaches, answered from v9 on.
