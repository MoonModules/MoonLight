# Plan: ESP-IDF v6.2

Plan of 2026-12-09, a Platform update, for approval. **Goal: every ESP32 firmware builds and runs on the ESP-IDF v6.2 GA tag, re-tested on each chip family, with the v6.2 fixes that help MoonLight adopted and the breaking changes absorbed.** The process is [Bump the ESP-IDF pin](../moonwalk.md#bump-idf); this plan holds what v6.2 adds to it.

## Why

- **Fixes in v6.2 that our boards hit:**
  - EMAC: the receive task drops fewer frames (`2c7ea399`), `esp_eth_stop` waits out the link timer (`67d4a5ed`), and the P4's EMAC DMA resets on restart (`13c12347`). These touch the panel-card send and `ethRestartTx`.
  - Crashes and races: the P4 and S31 crash on a flash write with an IRAM interrupt (`3da6184c`), P4 PSRAM corruption at startup (`4bf78f4f`), a C3 interrupt race (`cda205f7`), an I2C multi-core race (`6e712100`), and an `esp_timer` use-after-free (`537141fc`).
- **Building blocks:**
  - `sdmmc_card_deinit()` (`4cce27e1`) is the cleanup an esp_hosted release needs to make `esp_hosted_deinit()` safe on a P4 with no C6 answering, today an assert in `hosted_sdio_card_deinit`.
  - LTO support (`560fb2ab`, `1ba374b7`) is the size lever MoonBase's budget wants.
- **The window:** v6.1 is supported for 30 months from its GA, so the move is a choice of timing rather than a deadline.

## Decisions

- **The pin moves to the v6.2 GA tag, never a beta or rc.** The roadmap gives rc1 on 2026-12-23 and GA on 2026-12-31. The beta shipped four weeks late, so GA in late January 2027 or later is an estimate. The pin stays v6.1.1 until then: a v6.1.2 bugfix release, if one ships first, takes the same re-test pass.
- **Rollback after an update, open: product owner.** v6.2 turns `BOOTLOADER_APP_ROLLBACK` on by default and confirms the image just before `app_main` (`58ab269d`). Recommended: pin it off in `esp32/sdkconfig.defaults` for this move. A board updated over the air keeps its old bootloader, so turning it on gives a mixed fleet, and adopting rollback is its own topic.
- **The MoonBase LTO setting waits for v6.2's option.** v6.1.1 has no LTO option, so the `CONFIG_COMPILER_OPTIMIZATION_LTO` line in `moonbase/sdkconfig.defaults` did nothing and is removed (2026-12-09).

## Steps

1. ⏳ **A build-only trial at rc1.** Check out the rc1 tag in a second IDF tree, build every firmware with `--skip-idf-pin-check`, and list what GCC 16.1 (from 15.2) flags under our `-Wall -Wextra -Werror`, in `src/` and in the managed components. The pin does not move. Test: a list of diagnostics per firmware, or none.
2. ⏳ **The code edits v6.2 needs**, on a branch built against rc1 or GA:
   - `src/platform/esp32/platform_esp32_lcdcam.cpp:49` and `:258` call `esp_clk_tree_enable_src`, which v6.2 removes from `esp_private/esp_clk_tree_common.h`: use `esp_clk_tree_acquire_src(src, NULL)` and `esp_clk_tree_release_src(src)`.
   - `esp32/sdkconfig.defaults.esp32s31:45`: `CONFIG_ETH_EMAC_RGMII_TX_CLK_SRC_APLL` is `CONFIG_ETH_EMAC_INTERNAL_OUT_CLK_SRC_APLL` in v6.2, with no rename entry. Missed, the S31's gigabit clock falls back to AUTO, which our own comment records as failing at 125 MHz.
   - `src/platform/esp32/platform_esp32_moon_i80.cpp:130` includes `cache_utils.h`, which moved to `esp_mspi`; check it still resolves.
   - `ESP_SYSTEM_INIT_FN` is a compatibility wrapper in v6.2: check the classic PSRAM probe in `platform_esp32_gpio.cpp:72` still runs in its place in the init order.
   - The GCC 16 diagnostics from step 1.

   Test: every firmware builds clean.
3. ⏳ **The rollback decision applied**, as the product owner decides it above.
4. ⏳ **The pin moves at GA**, by [the process](../moonwalk.md#bump-idf): `moondeck/build/idf_env.py`, `release.yml`'s `esp_idf_version` and cache key, and `docs/reference/build-system.md`, whose "Why v6.1" paragraph becomes v6.2's reasons and test record.
5. ⏳ **Every firmware built**, one at a time, each with its MoonBase and the migration image.
6. ⏳ **Re-test on hardware**: a classic, an S3, an S31 and a P4 with the device scenarios, plus what v6.2 touches:
   - the S31 panel-card soak past 11 minutes (APLL modes `77c74e2a`, the EMAC rework);
   - classic PSRAM on rev1 and rev3 (the init wrapper);
   - P4 HDMI and the DSI panel at each mode (DSI horizontal timing `93138a11`);
   - the P4 WiFi build with no C6;
   - OTA from a v6.1.1 build to the v6.2 build and back, MoonBase's handoff included;
   - HUB75 and MoonI80 on an S3 (the clock-tree change);
   - SPI LED output above 32 kB (`ff1022c4`; a split transfer may gap WS2812 timing, an inference to check);
   - I2S audio input.
7. ⏳ **What v6.2 makes possible**, each its own change after the pin:
   - MoonBase with v6.2's LTO option, measured against its size budget.
   - The esp_hosted release that uses `sdmmc_card_deinit()`, which fixes the P4 deinit assert: track esp_hosted's releases (ours 2.12.9, the registry 3.1.0).
   - I2S DMA buffers in PSRAM (`66d1b5f6`), if audio's internal RAM matters on a board.

## Known issues to watch

- The S31 reads with errors or reboots at low temperature (v6.2 known issue).
- MSPI reports false errors that may panic on the P4 and S31 (v6.2 known issue).

Both are checked against the GA release notes before step 4.

## Unaffected

v6.2's breaking changes that MoonLight does not use:

- the PPA blocking callback: we call `PPA_TRANS_MODE_BLOCKING` and register none;
- `esp_async_memcpy`, the minimal build, the Key Manager, BLE and Bluetooth;
- the GDMA burst semantics: our 64 is accepted on the S3, P4 and S31;
- `SPIRAM_MALLOC_ALWAYSINTERNAL`, already 0;
- Python 3.10 as the minimum.

`gdma_link.h`, `i2s_platform.h`, `rmt_ll.h`, `parlio_ll.h` and the `lcd_ll` calls we make are unchanged. The Parlio 65,535-byte transfer cap is unchanged.

## What it removes

- The inert MoonBase LTO line, removed now.
- The v6.1 pin and its reasons in the build-system page, replaced by v6.2's.
