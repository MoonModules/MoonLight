# Plan: Release v8.0.0

Plan of 2026-12-07, a Restructure, approved the same day. **Goal: v8.0.0 tagged and published with every binary, the installer, the help, the site and the MoonTube clips, after an install tested on every platform, and with the one-release upgrade rule announced for v9.0.0.** The steps of the [Release](../moonwalk.md#release) process are its frame. This plan holds what v8 adds to them.

## Decisions

- **The version is 8.0.0.** The tree carries 7.1.0 today. MIGRATING's section for the coming release holds 50 breaking changes, and a release with breaking changes takes a major number (product owner, 2026-12-07).
- **From v9.0.0, upgrades go one major release at a time.** A device or a backup reaches vX.0.0 from v(X-1).0.0, and older ones step through each major release. v8 announces the rule and keeps every migration it has. v9 is the first release to enforce it: it drops the firmware's two temporary migrations and the migrate.js entries older than v8.0.0, as the card [Drop the migrations older than v8.0.0 in v9.0.0](https://github.com/users/MoonModules/projects/5?pane=issue&itemId=332584581) describes (product owner, 2026-12-07).
- **The effect set's v8 steps are not bound to this release.** They land between v8 and v9 ([the effect set](Plan-20261129%20-%20The%20effect%20set%2C%20on%20strips%2C%20panels%20and%20cubes.md)).
- **No release candidate for v8.** The `latest` build serves as one, tested through [the #forum post](https://discord.com/channels/700041398778331156/1579625680268697771); a release candidate tag comes in with v9 (product owner, 2026-12-09).
- **The release notes are the GitHub draft** "8.0.0" (untagged, last edited 2026-11-30). They are edited on GitHub and kept nowhere else.

## Steps

Each open step carries its estimate, measured where a number exists: about two working days in all, the bench installs the larger half, most of it the product owner's time at the bench.

### The tree

1. ✅ **MIGRATING announces the upgrade rule** (2026-12-09; the release notes' line lands with step 3). Its intro states that from v9.0.0 a release is reached from the major release before it, so a device on v7 or older updates to v8.0.0 before it moves on to v9, and a backup is restored on v8.0.0 first. The release notes' "Before you update" says the same in one line.
2. ✅ **`fixtureRef` goes** (2026-12-09: migrate.js maps `fixtureRef` and `presetRef` onto `fixture`, the name winning over the row, an empty one dropped). A driver saves its profile's name in `fixture` since 2026-10-05, and `DriverBase` still reads the hidden `fixtureRef` an older config saved beside a row number. Remove the hidden control and `DriverBase::adoptLegacyName` with its two calls, and add one migrate.js entry mapping `fixtureRef` onto `fixture`, so a backup from before 2026-10-05 still restores its profile. A device updated over the air straight from such a build sets its driver's profile again, and MIGRATING says so. Test: a migrate.js test restores a pre-2026-10-05 driver with its profile, and the `DriverBase` tests pass without the legacy path.

### The release

3. ⏳ **Release notes up to date** (about 1.5 hours: ten merges, #280 to #289, drafted by the agent, edited by the product owner on GitHub). The draft covers merges up to #289 and the upgrade rule from step 1 in "Before you update" (2026-12-09). What merges after it up to the tag is still to add, and the commit and PR counts in its first line are counted again at the tag.
4. ⏳ **The version line is 8.0.0** (about 30 minutes with its test), the last change before the tag, so dev builds read 7.1.0-dev.N while main still announces 7.1 and MIGRATING's section has every entry. Every place that names the coming release as 7.1.0: `library.json`, `docs/reference/openapi.yaml`, MIGRATING's `## v7.1.0` heading, and whatever a `git grep 7.1.0` finds that names the line rather than a past build. Dev builds then number as `8.0.0-dev.N`. Test: `compute_version.py` reports 8.0.0-dev.N, and the Android version code ranks above 7.1.0's.
5. ⏳ **Every row closed on `latest`**, on the build to be tagged: [Community testing](#community-testing) by reports in the #forum post, [Bench installs](#bench-installs) by runs here (a bench day, 6 to 8 hours: 14 rows on 18 machines at 15 to 25 minutes each).
6. ⏳ **MoonTube clips** (2 to 3 hours of recording; the product owner starts the series). The captions, steps and slides match v8, and `18-whats-new-in-8` is written and embedded on [Videos](../videos.md) (2026-12-10). Every clip but the two install clips was recorded and voiced on 2026-12-11, the host clips on a fresh dev.321 build and the ESP32 clips on the testbench S3. Left: the two install clips after the tag.
7. ⏳ **Pre-release checks on the tagged tree** (1 to 1.5 hours: the commit checks run in about 11 minutes as measured, then the merge checks, the judgment gates and five ESP32 builds). Every commit and merge check, triggers ignored, and one ESP32 firmware per chip family, as [Release](../moonwalk.md#release) lists them.
8. ⏳ **Tag `v8.0.0`** (about 1 hour: the release workflow ran 16 minutes on main on 2026-12-08, run twice for the Pages restage, then the checks). The tag runs the workflow's tag-only steps, which `latest` never runs, so check that the installer lists v8.0.0 within the run:
   - **Why it can lag.** The installer's release list is staged into the Pages site at deploy time, and `deploy-pages` in `.github/workflows/release.yml` runs only on `main`, the one ref the `github-pages` environment allows. On v4.0.0 (2026-08-24) a main deploy listed the releases a second before the new one existed, and the installer offered v3.0.0 for hours.
   - **What covers it.** `restage-pages-for-tag` re-invokes the workflow on `main` with the tag, so the deploy runs under the allowed ref. The open question is whether that second run can still list the releases before the new one exists.
   - **If it lags:** re-run the workflow with the tag. A branch policy on the `github-pages` environment that also allows `v*` tags (repo admin) removes the second run, a fix for v9's release candidate to prove.

   The device's own Firmware card reads `api.github.com` live and is unaffected. Afterwards, check four more things:
   - the installer offers v8.0.0 as the newest stable release;
   - a v7.0.0 device sees the update offer on its Firmware card;
   - the docs site shows v8;
   - the clips play on the site.

## Community testing

Users test the features they have hardware for on the `latest` build, posted as a test plan in [a #forum post](https://discord.com/channels/700041398778331156/1579625680268697771/1579625680268697771). The post lists the open rows, the replies report results, and this table records them. A row lists only what `main` holds: an open pull request's feature gets its row when it merges. A row keeps its number for good: a new row takes the next free number, and a removed row's number is never reused. A report names the row's number, the board, the firmware, the build number and what was seen. A row stays open until someone reports it. A failing row blocks the tag.

| # | Feature | Hardware | What to check | Tested so far |
|--|--|--|--|--|
| 1 | HUB75 `minRefresh` and 8-bit on LCD_CAM | ESP32-S3 HUB75 board with any panel | Drag `minRefresh`: the refresh and duty on the card, the picture, video | dev.300 on a Waveshare ESP32-S3-RGB-Matrix with 3 mm and 4 mm pitch 64x32 1/16-scan panels: brighter at low refresh, a USB brown-out above half brightness, minor bright seams to describe; 3 mm and 2.5 mm 1/32-scan panels too, the 2.5 mm pair at the board's heap limit (Discord, 2026-12-07). The pitch is no input to the driver, so 2 mm adds nothing the 2.5 mm 1/32-scan pair did not cover; the HUB75 changes since dev.300 (the current cap, the RMT re-pack) are checked in B2 |
| 2 | HUB75 on an ESP32-P4 chip | ESP32-P4 board with a HUB75 header | A panel lit on LCD_CAM, `minRefresh` dragged | Open |
| 3 | HUB75 on a Raspberry Pi | Pi 5 (PIO) or Pi 3/4 (GPIO) | A panel lit, the measured refresh | Bench, November |
| 4 | HDMI | Olimex ESP32-P4-PC; a Linux, macOS or Windows computer | A picture on the screen, scaled to fit | dev.313 on a NanoPC T4 (host-linux-arm64): 800x600 upscaled to 2560x1440 at 32 to 35 fps, its touchscreen not yet (Discord, 2026-12-08); macOS, a 480x270 grid in a 2940x1912 window (bench, 2026-12-09). The Olimex ESP32-P4-PC is checked in B5, Windows in B9 |
| 5 | MoonBase update | A board that needs a TX power cap; an ESP32-P4 over WiFi | MoonBase installs from the Firmware card and joins WiFi | Bench: a classic ESP32 at a capped TX power, the P4 testbench through its C6 |
| 6 | Audio sync | A board beside a WLED-MM or another MoonLight sending audio | Beat effects follow the sender | Bench 2026-12-10: the desktop (dev.321) sending from its microphone, an ESP32-S3 (dev.317) receiving MoMo with the same key, onsets and bands; no beat, since a MoonLight sender has no tracker yet (audio plan step 6), so `audioBeat()` follows the onsets. The beat over sync followed troyhacks' WLED tracker on 2026-11-23, and since then only the 2026-11-26 header split touched the sync code, with `unit_BeatClock` and `unit_MoonModulesAudioSyncPacket` pinning the beat section |
| 7 | Devices map and moves | WLED, Tasmota or ESPHome devices on the network | They appear on the map; a move to MoonLight keeps its WiFi | Bench, 2026-11-22 |
| 8 | Pictures on the device | Any board with a filesystem | A GIF and an MJPEG play by name | Bench 2026-12-10, ESP32-S3 (dev.317): a GIF and an MJPEG uploaded as files, each played by name through one Picture service at 364 fps |
| 10 | Home Assistant | Home Assistant with HACS | Devices found, faders and pads as entities | Started on dev.300: a panel reacting to a radar sensor's distance (Discord, 2026-12-07); brightness and power work from an ESPHome device's entity, with no code (Discord, 2026-12-09). Open: faders and pads as entities |
| 11 | DSI panel | Guition JC8012P4A1 | Local effects and a DDP stream on the glass, solid red in RGB565 and RGB888, the rate on the card | Batch 2602 by the contributor, before the merge (#287), and on `latest` since dev.306 in his videos (Discord, 2026-12-08). A batch is the vendor's hardware, not code; since dev.306 only changes shared by every driver touched DsiDriver, pinned by `unit_DsiDriver`, and B5 runs the output code it shares |
| 12 | Preview of a big layout | Any board or computer; a grid of 256x256 or more, or a mapped panel wall | Its shape at every detail level, the № numbers following the wiring, the preview's and the LEDs' frame rates | dev.313 build 32f5c641 on a NanoPC T4: an 800x600 grid passes; 1920x1800 slow on its own HDMI screen, more pixels than the T4 carries (Discord, 2026-12-08 and 2026-12-10). A panel wall's numbers follow its wiring by the snaked-panel tests in `unit_PreviewDriver`. Bench 2026-12-10, ESP32-S3 (dev.321), a 256x256 grid with RmtLed driving its first 64 lights on an 8x8 panel: the shape whole at every level, the detail refining from 1/8 through 1/4 and 1/2 to 1/1 at `targetFps` 1, the № numbers on the driven lights, 15 fps on the board, the panel smooth, the controls answering with the preview open |
| 13 | Layouts | A panel wall, or a Colorlight card | `position`, `rotate`, `mirror` and `shape` place and mask the wall | `rotate` and `position` reported breaking the output through a Colorlight card (Discord, 2026-12-03): PanelCard sent the lights in wire order cut at the box's width; it now sends the layout's picture, pinned by host tests (2026-12-09). On dev.313 build 32f5c641 (host-linux-arm64): `shape` masks as set, and a Colorlight wall places its layout. `rotate` and `mirror` with the region modifier are still being tried. The panel's far end breaks up at 21 fps under a MoonLive palette (spectrum.mlp); it is smooth on a built-in palette, and the break-up returns with a Layouts-level `mirror` on x but not a Grid-level one. Reported as an edge case with a workaround (Discord, 2026-12-09). On dev.321, `position` and `rotate` reach the cards on one panel per card, several cards on one panel and a mix of the two, three walls showing parts of one layout; the break-up showed only with a MoonLive effect and palette plus a layout change, reproducibly in that mix (Discord, 2026-12-10) |
| 14 | Restore a v7 Backup | A Backup saved on v7 | Restored on `latest`, every card comes back | Bench 2026-12-10, ESP32-S3: a Backup taken on v7.0.0 restored on dev.321, every card back, `t0hNs` moved to `t0h` with its value, the audio levels reported as gone; the mDNS switch and the Tasks card now report as retired too |
| 15 | Your update | Any board or computer on v7 | Update the way you normally do: the board, the path (web installer, over the air, a release asset, the `.deb`, the APK, the image) and the result | host-linux-arm64 runs on a NanoPC T4, dev.313 (Discord, 2026-12-08). Bench 2026-12-10, ESP32-S3 on v7.0.0: the Firmware card's release picker found no firmware in dev.321, since the release carried no `manifest-<old name>.json`; fixed in the release step and pinned by `test_release_stage`; B2's update from v7.0.0 checks it on the next `latest`. The same card's URL field installed dev.321, and the v7 settings came through |
| 16 | Current limit | Any LED output with a known supply: a strip, a parallel driver, HUB75, a Colorlight card, Art-Net or DDP; a USB meter, or a supply that displays its current | Set `maxCurrent` to the supply's rating: full white stays within it on the meter, `maxWhite` and the status line on the card when it dims; 0 lifts the limit | Open |

## Bench installs

Each row is one install as a user makes it, from the published assets of the `latest` build, run on the bench here and numbered apart from the forum's rows. A row passes on five checks:

- it installs by the path named;
- it boots;
- the UI loads;
- an effect runs on its lights, or on the preview where it drives none;
- it updates itself to the next build where it can, or else from v7.0.0 over the air.

The product owner's eyes judge the lights. On every ESP32 row, the Firmware card and the Devices map's popup name the firmware the device's hardware facts name. A failing row blocks the tag. It is fixed, and the next `latest` build tests that row again, plus every row the fix's files touch.

| # | Platform | Machine | Install path and checks | Tested so far |
|--|--|--|--|--|
| B1 | ESP32 classic | The cube MM-777-3 on `esp32`, the MoonBase test board (Olimex ESP32-Gateway) on `esp32-ethonly` with an Ethernet cable and USB to the Mac, the IoTorero LS-3PS (over the air only), each on v7.0.0 first; Home Assistant on at 192.168.1.185 as the MQTT broker | Web installer, then over the air from v7.0.0; Ethernet only, MoonBase; each v7 name updates to its new one by the Firmware card and by MQTT, the LS-3PS from `esp32` to `esp32-lite` ([old names](../reference/MIGRATING.md#the-firmwares-take-the-names-the-silicon-decides)) | Open |
| B2 | ESP32-S3 | The cube MM-777-2 on `esp32s3-qspi-lite`, the Waveshare 64×64 HUB75 matrix on `esp32s3-opi-oflash` with its 5 V supply, the giant wall with its 5 V supply or shiffy for LCD-MM, each on v7.0.0 first; Home Assistant on at 192.168.1.185 as the MQTT broker | Over the air from v7.0.0; HUB75 on LCD_CAM, pin expander on LCD-MM; each v7 name updates to its new one by the Firmware card and by MQTT | Open |
| B3 | ESP32-C3 | The cube MM-777-4 on `esp32c3` with an LED strand, on v7.0.0 first | Over the air from v7.0.0; flicker-free output with WiFi on | Open |
| B4 | ESP32-P4 | The P4 testbench (`esp32p4rev1`) with its C6, on USB | Web installer; WiFi through the C6; the installer picks the P4's firmware and layout from what it measures | Open |
| B5 | ESP32-P4 HDMI | An Olimex ESP32-P4-PC with a screen on its HDMI port, an LED strand on a GPIO from 14 to 19 and an Ethernet cable | Web installer; the picture through the LT8912B bridge, on the output code it shares with the DSI panel since #287; the WiFi build boots on Ethernet with no C6 answering, and an LED driver on GPIO 14 to 19, which esp_hosted set up as SDIO at boot, lights its strand (where it stays dark, the fix is an `esp_hosted_deinit()` that is safe without a card, since today's asserts in `hosted_sdio_card_deinit`) | Open |
| B6 | ESP32-S31 | The S31 Function-CoreBoard, on USB | Web installer; octal PSRAM boot | Open |
| B7 | Teensy 4.1 | The Teensy bench and the regular 4.1, each with USB to the Mac, an Ethernet cable and an LED strand | The web installer, both boxes ticked; Ethernet, GPIO-DMA output | Open |
| B8 | macOS | The product owner's MacBook | Release asset, by hand once, then the Firmware module; self-update to the next `latest` build | Open |
| B9 | Windows | The Windows mini PC with a second screen | Release asset, by hand once, then the Firmware module; self-update to the next `latest` build; HDMI in a window on its own screen | Open |
| B10 | Linux x86-64 | A Linux live USB stick and a keyboard on the Windows mini PC | The `.deb`; the installed service starts at boot | Open |
| B11 | Raspberry Pi | A Pi 5 with an HDMI screen, a HUB75 panel with its supply and a HUB75 adapter on its GPIO (to buy where the lab has none) | The `.deb` (arm64); HDMI output, HUB75 on RP1 PIO | Open |
| B12 | Linux arm64 board | The NanoPi R3S with an HDMI screen and a cable on WAN | The `.deb`; HDMI output scaled by the display controller | Open |
| B13 | Container | The NanoPi R28S with a ColorLight card and its panel, the card on its own Ethernet cable from the R28S's second port | The published image; a ColorLight PanelCard | Open |
| B14 | Android | An Android phone, or the Meta Quest 3 | The APK; self-update to the next `latest` build | Open |

## Cards it absorbed

Deleted on approval (2026-12-07): "Stop reading fixtureRef after the release that follows 2026-10-05", now step 2, and "A tagged release does not reach the web installer until the next main deploy", now step 8's check.

## Backlog

- [Publish SHA-256 sums with release assets](https://github.com/users/MoonModules/projects/5?pane=issue&itemId=287087501), one step in the release staging. It is optional for v8.

## What it removes

- The `fixtureRef` control and its legacy adoption.
- Two cards.
- The release candidate for v8, which `latest` already is.
- The standing question of how far back an upgrade reaches, answered from v9 on.
