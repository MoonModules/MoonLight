# MoonInstaller

Three words name three different things, and a device is configured by all of them: the firmware it runs, the deviceModel it is, and the board it sits on. Getting a device onto the network is the installer's job; knowing what it is afterwards is this vocabulary.

The three words come first, then where a default legitimately comes from.

```mermaid
flowchart TB
    mcu["MCU<br/>classic · S3 · P4"]
    fw["firmware<br/>the compiled binary"]
    model["deviceModel<br/>the assembled product<br/>Olimex ESP32-Gateway Rev G"]
    board["board<br/>the bare PCB, literally"]
    name["deviceName<br/>which individual unit this is"]

    mcu --> fw
    fw -->|"seeds a per-chip default"| model
    board --> model
    model --> name

    fixes["fixes: which radios, which<br/>ethernet driver, PSRAM"]
    owns["fixes: the real pin map,<br/>buttons, mic, TX power"]

    fw -.-> fixes
    model -.-> owns

    classDef silicon fill:#4d3d1f,stroke:#c9a95f,color:#fff
    classDef product fill:#1f4d3d,stroke:#5fb89a,color:#fff
    classDef unit fill:#2d3561,stroke:#7b88c9,color:#fff
    classDef note fill:#3d2d61,stroke:#a07bc9,color:#fff
    class mcu,fw silicon
    class model,board product
    class name unit
    class fixes,owns note
```

A default belongs at the level that fixes it, which is the whole rule. The firmware seeds what the silicon decides; the deviceModel overrides it with what the product wired. So the ethernet pins appear at both levels without contradiction: the firmware offers a fallback, the catalog entry states the truth. A control nobody fixed is omitted, and stays unset for the user to wire.

![The installer picking a device model by picture](../../assets/ui/installer.png)

## The three words

The words firmware, deviceModel, board and device are defined once, in [the words for hardware](../../contributing/documentation-standards.md#the-words-for-hardware). A deviceModel is *which hardware this is*; a `deviceName` is *which individual unit this is* (see [Device name](mooncore.md#device-name-one-identity-every-network-name-derives-from-it)). The installer works with the first two:

**Firmware** is the compiled binary: chip target plus which radios, peripherals and sdkconfig fragments are included. One chip's firmware carries every Ethernet driver that chip can host; which PHY and pins a device model uses is runtime configuration. The variants themselves are listed in [firmware variants](../../reference/hardware/firmware-variants.md#firmware-variants).

**deviceModel** is the physical hardware: chip + PCB + on-board peripherals (PHY, USB-serial, PSRAM, antenna), identified by its product name. Examples: `Olimex ESP32-Gateway Rev G`, `LOLIN D32`, `Generic ESP32 Dev`. A unit cannot identify its own deviceModel, since a classic ESP32 has no readable PCB ID, so the user picks it, in the web installer or in Apply device defaults on a device's map popup. It is stored on the unit as SystemModule's `deviceModel` Text control (display-only in the UI; HTTP `/api/control` writes still apply). The catalog of valid deviceModels lives at [mooninstaller/deviceModels.json](../../mooninstaller/deviceModels.json), shared between MoonDeck and the web installer. MoonDeck reads it for its ESP32 tab's dropdown, which sets the flash baud and the provisioning settings. The web installer reads it for its picker and, during provisioning, pushes the entry's `state` document over serial, one per top-level container. The same engine as `PATCH /api/state` applies it: **"Improv = REST over serial"**, the `APPLY_OP` vendor RPC of [Improv provisioning](../../moonmodules/core/system.md#improv-provisioning). Pushing over serial sidesteps the mixed-content block that stops an HTTPS installer page from POSTing to an `http://` device. The network map, on a board's page and on MoonDeck's Live tab alike, installs onto another device it sees with the same picker, its Device row from the installer's Pages site so none of it ships in the firmware, and sends the entry's `state` as `PATCH /api/state` once MoonLight answers. **`SET_BOARD` carries only the board name**, and every other field ships over HTTP after WiFi association. Do not extend its wire format: that couples unrelated controls to the board-name lifecycle and hides the timing constraint. A pre-association control gets either its own vendor RPC dispatched before the credentials, or a board-specific sdkconfig fragment when the value is truly board-static.

A deviceModel can run multiple firmwares (the Olimex Gateway runs both `esp32-ethonly` and `esp32-lite`); a firmware can run on multiple deviceModels (`esp32` runs on any classic ESP32 dev kit with more than 4 MB of flash). The `esp32s3-opi` firmware is S3-only and does not run on the Olimex Gateway or other classic-ESP32 hardware. The codebase reserves "deviceModel" exclusively for the physical product and "firmware" exclusively for the compiled binary.
## One manifest, a writer per chip family

Every firmware's manifest has the ESP Web Tools shape, and its `chipFamily` picks the writer before anything touches the device.
An ESP32 family goes to esptool-js over Web Serial; `Teensy 4.1` goes to `teensy-writer.js`, which speaks PJRC's HalfKay bootloader protocol over WebHID, with one part, the flat image at offset 0.
Detection follows the same split: a serial port with PJRC's USB ids names itself a Teensy, with no ESP32 handshake.
A board without a serial port, held in its bootloader by its program button, is reached from a canceled port pick, the one moment it is needed.
Each next platform adds its writer here and nothing else, as the UF2 boards will.

**The installer measures the board** instead of asking: chip, revision, flash size from the flash chip's ID and, on an S3, the PSRAM interface from the in-package efuses. It writes the layout for the measured size, the matching partition table and a bootloader built with that size in its header and its digest, as the manifest lists them per size; the migration image picks the largest layout the measured flash holds the same way. A flash chip that reports no size gets the smallest layout, which boots on every board of the firmware and leaves the rest of the flash unused ([flash-layout.js](../../../mooninstaller/flash-layout.js)). A chosen device model's firmware is checked against the measurement, and a mismatch names the fact that differs rather than installing ([firmware variants](../../reference/hardware/firmware-variants.md)).

**The installer owns the serial port** from the flash through the reboot, Improv provisioning and the push of the device model's settings, so one orchestrator, `install-orchestrator.js`, drives all of it. Each pushed document waits for the board's acknowledgement and is sent again when refused. The release keeps the last five stable and five prerelease builds on the installer's own site. Web Serial flashes an image the page reads from its own origin, and GitHub's release downloads allow no cross-origin read. GitHub Pages publishes it from the release workflow alone, with the repository's Pages source set to GitHub Actions.

The device UI updates a device the same two ways: it hands the release URL to the device, and a device without TLS answers that route with 501.
The browser then downloads the image from the release's copy on the installer's site, which allows a cross-origin read, and uploads it.

Needs: test

## Config provenance: MCU → deviceModel

Firmware-vs-deviceModel is a **two-level** model for **where a pin or setting default comes from**. The installer and MoonDeck use it so a user picks their hardware instead of hand-typing every GPIO. A default belongs at the level that *fixes* it:

- **MCU → firmware.** The chip (classic / S3 / P4) and the compiled binary. Fixes silicon- and build-wired facts: native-radio presence, PSRAM, and **which Ethernet *driver* is compiled in**, RMII EMAC (classic/P4) vs W5500 SPI (S3), i.e. `hasEthernet` and the driver kind. These are the compile-time `hasI2sMic` / `hasWiFi` / `hasEthernet` constants in `platform_config.h`; the firmware variant *is* the MCU choice. The firmware also ships a **per-chip default eth pin *seed*** (`platform::ethConfigDefault`), a fallback so an un-configured unit at least attempts a sensible map, but that is only a seed, *not* the truth for any specific product (see below).
- **deviceModel → the assembled product.** Everything physical about a specific product, *overriding the firmware seed where the product differs*. The **actual** Ethernet PHY pin map, PHY type and MDC/MDIO/clock for this product. The catalog entry sets them on the Ethernet card, whose pins `ethInit` takes in place of `ethConfigDefault`: the Olimex Gateway's `ethType:1, ethRstGpio:5, ethClockGpio:17` are Olimex-specific rather than the generic-classic seed. The same entry carries the C6 SDIO pins, the button pins, the on-board status LED, **and** whatever else is wired on the product, such as a mic, LED strands or a loopback jumper. One catalog entry per deviceModel captures all of it.

So the Ethernet pins live at **both** levels, and that's not a contradiction: the firmware *seeds* a per-chip default, the deviceModel *fixes* the real map. The driver (which Ethernet stack) is firmware-only; the pin map is firmware-seeded but deviceModel-authoritative.

**The deviceModel is one level, there is no separate per-unit provenance level.** Whether a control is PCB-fixed or user-wired is not a taxonomy the code tracks; it falls out of what the catalog entry lists. A bare dev kit lists few controls (the user wires the rest, so those stay unset); a finished product lists more (its wiring is fixed). Same kind of entry, different completeness, no `kind:` flag.

**The governing rule is "default only where the hardware fixes it"**, the [Defaults rule](../../contributing/coding-standards.md#defaults) applied to pin provenance. An entry defaults a control by *including* it and leaves a user-wired control unset by *omitting* it, so the data carries the rule with no level-tagging. It covers settings as well as pins. `txPowerSetting` is set per entry because whether a rig sustains full-power WiFi TX is a brownout property of the assembly and its power supply rather than the chip. The catalog pins `Network.txPowerSetting: 8` for the ESP32-S3 DevKitC-1, which browns out at full power on typical USB. The catalog is [`mooninstaller/deviceModels.json`](../../mooninstaller/deviceModels.json) (its fields in [`deviceModels.schema.json`](../../mooninstaller/deviceModels.schema.json), its rules in the [installer README](../../mooninstaller/README.md#the-device-catalog)).
