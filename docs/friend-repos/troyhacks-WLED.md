# troyhacks/WLED: monthly activity digest

What landed on [troyhacks/WLED](https://github.com/troyhacks/WLED)'s `mdev` branch, month by month. External-context reference, a factual log of a friend repo's activity, not MoonLight's own history or roadmap. Newest month on top. The reusable prompt that generates these lives in [index.md](index.md).

This is a personal fork of [MoonModules/WLED-MM](https://github.com/MoonModules/WLED-MM) (the `mdev` branch), so much of the `mdev` traffic is merges from and alignments with the MM and upstream WLED lines; the bullets below pick out what a *user* of this fork would notice. Summarized from the local clone (`git log --first-parent origin/mdev`; August 2026 and earlier via the GitHub commits API), filtering out build-number bumps, merge commits, typo/comment churn, and pure refactors. No release is cut from this fork (its releases page is empty and the scheduled nightly workflow fails), so months are kept whole.

**Branch note, the experiments live off `mdev`.** troyhacks branches heavily: `mdev` is the merge/alignment stream, but the distinctive work happens in named experimental branches (HDMI output, ESP32-P4, W5500 Ethernet, hardware-panel ports, voice control, a pure-IDFv5 port, a new settings subsystem, an FFT-free audio-reactive measurement, USB-host control surfaces). Those are *experiments*, not necessarily destined for `mdev`, so each month below carries a separate **Experimental branches** line for what moved on them, the frontier of what this fork is probing.

## November 2026

No activity on `mdev`: the tip is still the 2026-08-24 merge of `MoonModules:mdev`, so there are 0 commits in the window. No versioned release was published, so the month is kept whole.

The October experiment continues as `P4_Experimental_Dev` (the `troy/hdmi-on-p4-experimental` branch no longer exists), with 158 commits from 2026-11-01 to 2026-11-23. Two branches start from its tip on 2026-11-23: `P4_Pure_IDF` (84 more) and `wip/display-and-usb-audio` (4 more), 246 commits in all.

**Tempo and beat effects** (`P4_Experimental_Dev`)

- AudioReactive gains a tempo tracker that finds the beat in the audio input itself (onsets in the 40 to 160 Hz band, a phase-locked comb), so beat effects run without a Pioneer deck attached. Two estimators, a narrow steady one and a whole-band one that must converge before it may move the grid, stop a 128 BPM track jumping to 160.
- The bar's downbeat is the user's to set (a serial key, an info-pane button or `{"AudioReactive":{"setDownbeat":true}}`), and Scrolling Text's #BPM counts 1, 2, 3, 4 from it; later commands take the estimate, shift the bar, hint the rate and re-lock (`relockTempo`).
- The tempo shows on the HDMI wall (macros, a spectrum analyzer with a scale and peak hold) and in the web UI as a tempo panel with a drift readout and a correct button.
- Beat Strobe sweeps across the layout one region per flash, and a new Beat Sweep moves a light left then right across each bar over a ribbon of the 16 display bands, with 32 sub-effects picked by a slider. A Loop Sweep that followed the DJ's loop was added and undone the same day.

**DJ sync sources**

- The ProLink v3 usermod has a Safe Mode, on by default: the board only listens, with no announce packets and no metadata queries to the deck. BPM and beat still arrive; title, artwork and waveform do not.
- A new Denon StageLinq usermod follows a PRIME GO's clock, and Ableton Link is decoded as a third source (tempo, transport and phase, with no peer handshake). One source drives at a time: Pioneer first, then Denon, then Ableton.
- Audio sync sends and receives the MoonModules format ("MoMo") beside WLED v2, picked in the sync settings (v2 by default, MoMo or both), and a received beat becomes a fourth source, "NETWORK" (PR #14, from MoonLight's maintainer). PR #13 publishes the latest build on GitHub Pages with factory images and an ESP Web Tools manifest, so the board can be installed from a browser.

**Control surfaces and remotes**

- A generic USB HID control-surface usermod reads each controller from a JSON profile in the filesystem, so a controller can be added without a rebuild. It ships a Native Instruments Kontrol F1 profile (knobs, faders, 16 preset pads, an encoder that pages presets) and drives Soomfon CN003 and Mirabox stream decks over the OpenDeck protocol, with pictures on the keys; several devices can sit behind one hub.
- An ESP32-C5 remote: a WaveShare C5 board with a 320x320 screen runs WLED as an audio-sync receiver, shows who is sending, the beat board's tempo and its own state, and changes the other board's presets. Only the changed parts of the screen are sent (102 ms down to 19 ms). Zigbee on the C5 was tried and parked, with ESPHome named as the way.
- A button can trigger an action, and a usermod can own a button.
- One firmware serves both console types: output goes to native USB and UART0, input comes from both. The HDMI bridge is detected at boot instead of assumed, the SD card takes its own power rail, the HDMI link waits 5 s per attempt instead of 15, and Art-Net works with no monitor attached.

**Pure ESP-IDF build** (`P4_Pure_IDF`, from 2026-11-24)

- The P4 firmware boots as a pure ESP-IDF project with no Arduino core: lights, audio from the ES8311, web server, Ethernet, HDMI and USB host all run on the board, over a platform layer that replaces the Arduino API.
- The build moves to ESP-IDF 5.5.5 and then to ESP-IDF 6.1 (pioarduino 61.04.00, picolibc, mbedTLS 4).
- New chips: the ESP32-P4 rev 3 (with a firmware bundle and zip), the ESP32-S31 (Wi-Fi 6 on the chip, gigabit Ethernet over RGMII on its CoreBoard) and the ESP32-S3.
- A native HUB75 panel driver, ported from MoonLight (LCD_CAM or PARLIO), with a README mapping each file back to its MoonLight source. It then gains an "address leads the data" order after Espressif's example, a row offset setting for panels that decode one row late, a latch blanking margin against bright lines at row boundaries, a closing black row, and brightness applied as lit time at the output instead of twice.
- Fixes found along the way: a crash from a websocket client freed during the tempo push (now used under the library's own lock); a `dtostrf` truncation that emptied the gamma field and blocked saving the LED settings page; a USB host that could not see past a hub and rejected every device; an SD card mounted on the Wi-Fi coprocessor's slot, which took the coprocessor down; and a lock deadlock that starved the watchdog.

**Display and USB audio** (`wip/display-and-usb-audio`, 2026-11-23)

- The P4's display is a setting instead of a build flag: a panel table (ILI9881C, EK79007, ST7703, or an HDMI bridge), a Config, Display page, and detection over I2C. USB audio as an analysis source is written but stops at the IDF's 256-byte control transfer limit.

Most commit messages carry a MiniMax co-author trailer, some a Claude Code one. An outside pull request with audio-reactive fixes (PR #15) is open against `P4_Experimental_Dev`.

_Checked: commits on `mdev` for author-date 2026-11-01..2026-11-30 (0 commits, tip b537e0c9 dated 2026-08-24), via `git log --first-parent origin/mdev` after `git fetch --all --tags`. All remote branches were scanned for November commits; three moved, nested: `P4_Experimental_Dev` 158 commits (cd4184dc 2026-11-01 .. e6c20ca2 2026-11-23, its local merges bringing in PRs #13 and #14), `P4_Pure_IDF` 242 (the same 158, then e5a49f83 2026-11-24 .. 150f6db3 2026-11-30; its 2026-12-01 commits fall outside the window) and `wip/display-and-usb-audio` 162 (the same 158, then cdf52d81 .. f0af6acf, 2026-11-23). Releases published in November 2026: none (`repos/troyhacks/WLED/releases` is empty). Issue search `repo:troyhacks/WLED+is:issue+created:2026-11-01..2026-11-30` and `closed:2026-11-01..2026-11-30` both return 0, the issue tracker is disabled on this fork._

## October 2026

No activity on `mdev`: the branch tip is still the 2026-08-24 merge of `MoonModules:mdev`, so there are 0 commits in the window. No versioned release was published, so the month is kept whole.

- **Experimental branches:** `troy/hdmi-on-p4-experimental` is the only branch that moved, and it moved a lot: 69 commits between 2026-10-02 and 2026-10-30 (36 files, about 14,000 lines added).
- Nearly all of the commits rework the audio-reactive usermod on the ESP32-P4 HDMI board. The FFT is out of the measurement: 31 ISO third-octave bands are now read from two biquad filter banks (8 low bands at 3 kHz, 23 at 48 kHz), cutting latency by 27 to 38 ms and CPU six-fold.
- Effects read 16 of the 31 bands, and which 16 is a live setting with seven patterns (from "Sub Sub - 20Hz" to "Mid Bass - 80Hz").
- The AGC and the "target pink" curve give way to a latched loudest-band reference and a once-measured input-chain calibration, checked bar for bar against a hardware RTA (white noise rises, pink reads flat).
- The GEQ PPA effect gains an "RTA Mode" checkbox that draws all 31 bars, and every effect that reads the bands now snapshots them first (readers could see the frame change under them).
- The ES8311 codec's line input drops from +30 dB to 0 dB analog gain (it was overloading the ADC), and the codec input gain becomes a live setting on the ES8311 and ES8388.
- Hang fix: the analysis task parks itself at a safe point instead of being suspended while holding the publish lock.
- Hang fix: one shared I2C bus now serves the codec, the HDMI bridge and the touch controller (under the IDF v5 driver the second bus installed on a pin pair silently took the pins from the first, so codec writes NACKed forever).
- HDMI: a tearing fix, and after a link timeout the display stack is torn down and rebuilt instead of re-initialized, so a missing or slow monitor no longer panics the board.
- P4: the USB-Serial-JTAG peripheral is handed from the IDF to the Arduino HWCDC (ending a reset loop under console traffic), and a reset on serial disconnect on combined Serial+JTAG boards is fixed.
- Started but not working: a `usermod_v3_deck` usermod that makes the P4 the USB host for a Soomfon CN003 / Mirabox N4 stream deck (keys, encoders, LCD keys as a WLED control surface), stuck at transport bring-up with commands going out and no input arriving.
- The Pioneer Pro DJ Link effect (live deck title, artist and waveform) gains auto scaling and fixes.
- A `tools/verify_ar.py` checker reads `/json/ar` from a running board and checks its invariants, and the simulation scripts move to `tools/ar_sim/`.
- Many commit messages carry a Claude Code or MiniMax co-author trailer. The branch's 2026-11-01..03 commits (a tempo tracker, LTO back on) fall outside the window.

_Checked: commits on `mdev` for author-date 2026-10-01..2026-10-31 (0 commits, tip b537e0c9 dated 2026-08-24), via `git log --first-parent origin/mdev` after `git fetch --all --tags`. All 31 remote branches were scanned for October commits; only `troy/hdmi-on-p4-experimental` moved (69 commits, 913a8b9d 2026-10-02 .. 3fdf015a 2026-10-30, three of them self-merges). Releases published in October 2026: none (`repos/troyhacks/WLED/releases` is empty; the scheduled `Deploy Nightly` workflow on `mdev` ran daily through 2026-10-08 and ended in failure each time, with every build job passing). Issue search `repo:troyhacks/WLED+is:issue+created:2026-10-01..2026-10-31` and `closed:2026-10-01..2026-10-31` both return 0, the issue tracker is disabled on this fork._

## September 2026

No activity on `mdev`: the branch tip is still the 2026-08-24 merge of `MoonModules:mdev`, so there are 0 commits in the window. No versioned release was published, so the month is kept whole.

- **Experimental branches:** `troy/hdmi-on-p4-experimental` is the active frontier, with 5 commits between 2026-09-08 and 2026-09-12. It adds HDMI output on the ESP32-P4 (a new `wled_hdmi` module of about 800 lines plus changes to the serial, pin and core files); the commit messages go from "First merge commit, not working" to "HDMI mostly working", "HDMI init fixes" and a safety commit, and also carry 16-bit fixes for the Paintbrush effect. `FLow-toys` (1 commit, 2026-09-26) adds a FlowToys usermod, and also touches the MPU6050 IMU and games usermods. `M5Stack_Core_S3_Display` (2026-09-04 and 2026-09-15) picks up a fix for an unsigned wrap-around in `getLastActiveSegmentId` and a merge of `mdev`. `Olimex_HDMI_Output` has one housekeeping commit and `P4_experimental` has a merge of a build-config update (`platformio.ini`) from a contributor.

_Checked: commits on `mdev` for author-date 2026-09-01..2026-09-30 (0 commits, tip b537e0c9 dated 2026-08-24), via `git log --first-parent origin/mdev` after `git fetch --all --tags`. Remote branches with September commits: `troy/hdmi-on-p4-experimental` (5), `FLow-toys` (1), `M5Stack_Core_S3_Display` (2), `Olimex_HDMI_Output` (1), `P4_experimental` (1). Releases published in September 2026: none (`repos/troyhacks/WLED/releases`). Issue search `repo:troyhacks/WLED+is:issue+created:2026-09-01..2026-09-30` and `closed:2026-09-01..2026-09-30` both return 0, the issue tracker is disabled on this fork._

## August 2026

No independent work on `mdev`: the 2 commits in the window are an alignment with the MoonModules line (a merge of `MoonModules:mdev` on 2026-08-24, bringing in the audio-reactive dependency pin plus the ARTI scripting robustness work and the Waveshare S3 Matrix Driver board profile that had accumulated upstream since June), and the MM commit itself. Nothing user-facing originates in this fork on `mdev`. No versioned release was published, so the month is kept whole.

- **Experimental branches:** `P4_experimental` is the active frontier, with 20 commits in August. The Pro DJ Link integration gained a strobe effect and can now switch playlists the way AutoMusic does, and its effect shuffling no longer washes everything to white. Art-Net output was reworked so custom pixel remapping applies to it, large pixel counts were fixed, and the custom mapping table now saves only the part actually in use and shows unmapped entries as `-1` rather than a large number. On ESP32-P4, external SD card audio input over I2S now reads correctly under IDF v5.

_Checked: commits on `mdev` for author-date 2026-08-01..2026-08-31 (2: b537e0c9 merge, f2d32c9c inherited from MoonModules/WLED-MM), via `gh api repos/troyhacks/WLED/commits?sha=mdev&since=2026-08-01T00:00:00Z&until=2026-09-01T00:00:00Z`. All 28 branches were scanned for August activity; only `P4_experimental` moved (20 commits, 2026-08-04 ... 2026-08-29). Releases published in August 2026: none (`repos/troyhacks/WLED/releases`), so no month split. Issue search `repo:troyhacks/WLED+is:issue+created:2026-08-01..2026-08-31` and `closed:2026-08-01..2026-08-31` both return 0, the issue tracker is disabled on this fork._

## July 2026

No user-facing activity: no commits were merged to `mdev` in July 2026 (the branch's most recent commit is still dated 2026-05-20), and no versioned release was published. The repository's issue tracker is disabled, so no issues were opened or closed.

- **Experimental branches:** nothing moved in July either, the most-recently-touched branch, `P4_experimental` (ESP32-P4), had no July commit either, and neither did any other branch.

_Checked: merged commits on `mdev` for author-date 2026-07-01..2026-08-01 (0 commits); commits on `P4_experimental` for the same window (0); releases published in July 2026 (none); issue search `repo:troyhacks/WLED is:issue created:2026-07-01..2026-07-31` and `closed:2026-07-01..2026-07-31` (0 results, issues disabled on this fork)._

## June 2026

No user-facing activity: no commits were merged to `mdev` in June 2026 (the branch's most recent commit is dated 2026-05-20), and no versioned release was published. The repository's issue tracker is disabled, so no issues were opened or closed.

_Checked: merged commits on `mdev` for author-date 2026-06-01..2026-06-30 (0 commits); releases published in June 2026 (none); issue search `repo:troyhacks/WLED is:issue created:2026-06-01..2026-06-30` and `closed:2026-06-01..2026-06-30` (0 results, issues disabled on this fork)._

## May 2026

*~18 commits on `mdev`, 2026-05-01 … 2026-05-31.*

- Quieter month on `mdev`, alignment with upstream/MM, smaller effect and build-flag fixes; the heavy lifting was in the Nov–Jan window.
- **Experimental branches:** `P4_experimental` (ESP32-P4) and `M5Stack_Core_S3_Display` both saw work, the two most-recently-touched branches in the repo.

## April 2026

*~53 commits on `mdev`, 2026-04-01 … 2026-04-30.*

- Continued PixelForge (image + scrolling-text interface) refinements and effect/UI fixes.
- Ongoing alignment with upstream WLED and WLED-MM busmanager / segment paths.
- **Experimental branches:** `Olimex_HDMI_Output` (HDMI video output on Olimex hardware) and `T-Display-P4_Experimental` (ESP32-P4 board bring-up).

## March 2026

*~46 commits on `mdev`, 2026-03-01 … 2026-03-31.*

- Effect and 2D-matrix fixes; build-target and partition adjustments.
- More upstream-compatibility alignment in the segment / bus drawing code.
- **Experimental branches:** `Pure_IDFv5_Port` (a from-scratch ESP-IDF v5 port, no Arduino) and `New-Settings-Subsystem` (settings rework with usermod auto-detection) both started.

## February 2026

*~59 commits on `mdev`, 2026-02-01 … 2026-02-28.*

- Audio-reactive receive path hardening continued (sequence checks, packet handling).
- Effect tuning and PixelForge follow-ups.
- **Experimental branches:** `mdev+W5500` (W5500 SPI-Ethernet support layered onto `mdev`).

## January 2026

*~138 commits on `mdev`, 2026-01-01 … 2026-01-31.*

**New**

- **PixelForge** image/GIF tooling gained image rotation; WLED-MM-specific adjustments.
- **RMTHI** (high-speed RMT LED output) now works on ESP32-S2 and S3; new 16 MB ESP32-with-Ethernet build target.
- Random colors via the JSON API (`"col":["r","r","r"]`); Animartrix optional gamma correction + math-optimization speedups.
- Nightly-build automation: automatic version stamping, cleaner release notes, "Nightly mdev Build" titling.

**Fixed**

- DMX output rate-limiting to prevent a watchdog reset; ESPDMX and Philips Hue robustness improvements.
- Audio-reactive UDP: automatic packet drop + improved format/sequence detection; user option to purge the audio queue.
- Always allow the serial console on S3/C3/C6; fix Hub75 removal breaking Hub75 builds.

**Experimental branches**

- `W5500_Support` (W5500 SPI-Ethernet, S3 Ethernet range moved up) and `DF2301Q_Voice_Control` (on-device voice control with hot-plug retry) both active.

## December 2025

*~97 commits on `mdev`, 2025-12-01 … 2025-12-31.*

**New**

- **WLEDPixelForge**: a new image and scrolling-text interface (`pxmagic`), with 1D GIF support, blur option, and version-14.x adaptations.
- Effect math sped up (up to ~3× faster); inlined hot-path color/segment functions; more segment/effect data allowed on PSRAM boards.
- DDP-over-websockets / DDP-over-WS stability; E1.31 kill switch; `dnrgbw` realtime mode.

**Fixed / hardened**

- Large **preset/ledmap robustness pass**: fixed `presets.json` corruption (mutex protection on the write path), ledmap-parser robustness, reduced UI freeze when updating presets.
- Extensive **mutex / critical-section redesign** across segment and `bus.show` paths, fixes for semaphore leaks, "giving a semaphore never taken", and realtime-lock race conditions.

## November 2025

*~166 commits on `mdev`, 2025-11-01 … 2025-11-30.*

**New**

- **Full Codepage-437 / high-ASCII text support** (UTF-8→UTF-16 decoder) for scrolling text and GIFs.
- Improved 1D GIF support (blur option, bugfixes); `WLEDMM_FASTPATH` enabled for all ESP32 builds; device-ID + version-reporting features.
- WLED-MM branding for the update message box; various Help/README link updates.

**Fixed / hardened**

- HUB75 speedups and DMA-cleanup ordering; 2D drawPixel optimizations; JMap use-after-free fixes.
- USB-mode handling reworked for CDC-on-boot boards (fixes serial breakage and stale-UI-after-update issues).
- ESP8266: dropped the GIF player (too much RAM), reverted to a known-good async webserver.

**Experimental branches**

- A burst of hardware-panel and video-output branches: `ESP32-P4-86-Panel-ETH-2RO` (P4 86-size panel with Ethernet), `HDMI-Experiment` (HDMI output + "maybe faster Art-Net"), and `WaveShare_10.1_Panel` (WaveShare 10.1″ panel).

## October 2025

*~32 commits on `mdev`, 2025-10-01 … 2025-10-31.*

- **DDP-over-websockets** added; HUB75 skips color-temperature correction for performance.
- `setPixelColor` / `getPixelColor` hot-path optimizations (cached-bus path, `colorKtoRGB` fix, IRAM placement); particle-FX framebuffer memory-calc fix.
- Bugfixes: preset-corruption prevention, IR-JSON buffer-overrun, low-brightness gradient smoothness.

## September 2025

*~15 commits on `mdev`, 2025-09-01 … 2025-09-30.*

- New **Shimmer** effect; reverse-checkmark option for Twinklecat.
- Build process learns to extract the GitHub repo/version into the firmware; 2D-matrix-generator preview fix; AutoPlaylist race-condition fix.
