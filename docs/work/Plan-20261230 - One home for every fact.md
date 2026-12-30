# Plan: one home for every fact

Plan of 2026-12-30, a Refactor, for approval (product owner). **Goal: every value, list and rule the sweep of 2026-12-30 found in two places has one home, and its readers reference that home, so no code keeps two copies in step.** It answers the first principle: every fact and every piece of logic has exactly one home.

## What prompted it

Two copies were caught and removed on 2026-12-29 and 30 (product owner): each effect card held its own copy of the tempo and the density, kept in step by the scheduler, and then each layer held a copy the Effects card handed it. Both became a reference: the Effects card seats its two values through [ActiveInstance](../../src/core/util/ActiveInstance.h) and an effect reads them there. The product owner asked whether there are more.

## What exists

A read-only sweep by a Researcher on 2026-12-30 found 25 entries. Six were checked again by hand (1, 2, 4, 5, 17, 18 below, in the sweep's numbering) and hold; every other entry is checked against the code when its step starts, since a sweep's report is a lead and the code is the proof.

**A module holding a copy of another module's value:**

1. The global brightness, copied into every driver: `lastGlobalBrightness_` in [DriverBase.h](../../src/light/drivers/DriverBase.h), pushed by `Drivers::passBufferToDrivers`, `rebuildAllCorrections` and `rampDrivers`.
2. The fixture motion slots, copied into every layer: `fixture_` in [Layer.h](../../src/light/layers/Layer.h), pushed by `Drivers::publishFixtureChannels`, which reaches Effects' children only, so the outgoing layers of a crossfade keep what they had.
3. The wall's place and box, copied both ways between [Layouts](../../src/light/layouts/Layouts.h) and [Devices](../../src/core/system/Devices.h) in `Layouts::tick1s`, a second late.
4. `motionHeld`, pushed into every driver each second by `Drivers::updateMotionHold`.
5. The fixture profile names, copied into every driver: `fixtureOptions_[48]` in DriverBase.h, 192 bytes a driver on a board, and one choice held as both a row and an id.
6. The Control card's faders, encoders and switches, each a copy of the control it drives, pulled every 20 ms and saved in two files. Documented as a design ("ControlModule owns the state").
7. The palette choice, held as the selector, a read-only `paletteScript` text and the script module's own name; the palette list is held in `Drivers` and republished to `LivePalettes`.
8. A device group's name, held as the module's name and as `groupName_`. Documented as a design, since the two differ when the tree has the name taken.
9. Build constants copied into RAM: the version and the firmware name in `FirmwareUpdateModule` and `MoonStatsModule`, 88 bytes of flash constants.
10. `Drivers::summary_`, a prepare-time copy of the light count and the channels a light.
11. A control a worker thread reads, mirrored by hand in two modules: `AudioService` (`squelchNow_`, `instrumentNow_`, `analysisNow_`) and `MediaFileList` (three atomics). One concept, written twice.
12. The Ethernet settings, copied into the platform before bring-up on ESP32 and Teensy.

**One list or constant, defined twice in C++:**

13. The blend modes: `BlendOp`, `BlendMode`, the map between them and the option names, their order unguarded.
14. The addressing names and the protocol names, each in two or three headers.
15. The severity names, three times.
16. The Ethernet wirings, in `EthPresets.h` and in the ESP32 `platform_config.h`.
17. `hasHeavyCompute`, defined in three platform headers and read nowhere.
18. MoonLive's function limit, `kMaxIrEntries` and `kMaxEntryPoints`, both 8, held together by a comment.
19. The desk's bank sizes, in `InputMapping.h` and `ControlModule.h`.

**C++ against JS, Python, CMake and docs:**

20. The flat-config migration, in `migrate.js` and again in C++ (`StateDocument.cpp` and three network modules), though `migrate.js` says the device runs none.
21. The display-name rule, four implementations that already differ, though `/api/types` sends the name.
22. Script extensions, roles and folders, in about nine places.
23. UI copies of what the device sends or could send: lane names, firmware image labels used as keys, the preset name rule (twice, with different expressions), the preset folder and grid, the module name length, the WLED Ethernet board list.
24. Build and check duplicates, three already drifted: the three generation steps written out in three CMake projects, the reserved-pin table in code and in a doc, and what a check covers restated per script.
25. MoonDeck tools restating device facts: the boot tree in `reset_device.py`, the protocol options, the string tunings.

**Smaller ones:** the correction settings copied into `correction_` at every rebuild, the 350/700/1250 ns default three times, `Drivers::dark_` as a copy of safe mode, RandomMap's own generator beside core's `Random`, each driver's `#if` gate written twice, the placement control names three times, two OSC packers in Python, three index-aligned tables in ControlModule, `Layer::setChannelsPerLight` called by tests alone.

**Left as they are:** a pointer handed down is a reference; a change-detection snapshot, a derived cache rebuilt on the cold path and a per-frame snapshot for the hot path each hold derived state, with one home for the fact.

## End state

- A reader reaches the owner: through a pointer it already holds, through the owner's seat, or through an accessor on its parent.
- A list has one table beside its enum, and every select, name lookup and document reads that table.
- What the UI and the tools need, the device publishes once and they read.
- A control a worker thread reads has one core construct, and both services use it.
- The measure of each step: fewer lines, fewer bytes a driver or a layer, and the function that kept the copies in step gone.

## Decisions

- **The Control card's slots (6)**: binding a slot to its target's own storage removes the copy, the 20 ms pull and the double save. It changes how a surface, a group member and a preset see a slot, so it is a design of its own. Open for the product owner.
- **A group's two names (8)**: they differ on purpose when a name is taken. Open: keep both, or one name with the tree's suffix shown.
- **Saved by index (14)**: `AudioService` saves its addressing choice by index, so one names table reorders it and costs a MIGRATING entry.
- **Which side keeps the migration (20)**: the C++ side is marked temporary, so `migrate.js` is the home unless a device must migrate with no browser.

## Steps

Each step is one finding or one small group, with its test, and is measured before and after (flash, bytes a module, lines).

1. ⏳ **Delete what nothing reads**: `hasHeavyCompute` (17), `MEMORY_TYPES` in the UI (23), `Layer::setChannelsPerLight` moved to the tests that call it.
2. ⏳ **One constant**: the MoonLive function limit (18), the desk's bank sizes with the 64 pads (19), the LED timing default.
3. ⏳ **One table beside the enum**: the blend modes (13), the severity names (15), the protocol names and the addressing names with their MIGRATING entry (14).
4. ⏳ **Drivers read the container**: the brightness (1) and `motionHeld` (4), so `rebuildCorrection()` takes no level and the two fan-out loops go.
5. ⏳ **Layers read the fixture slots where the output seats them** (2), which also gives the outgoing layers of a crossfade the current slots.
6. ⏳ **The profile list has one home** (5): the select takes an option provider, as the palette select does, and one field holds the choice.
7. ⏳ **The wall has one home** (3): Layouts reads `devices_->wall()` where it holds the pointer, and core reads the place through a seat.
8. ⏳ **The palette choice and its list** (7): the script's name is read from the list, and `LivePalettes` owns the list.
9. ⏳ **Constants stay in flash** (9, 10): read-only controls bound to the constant, and `summary()` answering from the layer.
10. ⏳ **A control a worker reads** (11): one core construct for a control bound to atomic storage, used by the audio service and the media list.
11. ⏳ **The platform takes its settings as arguments** (12, 16): `ethInit(cfg)`, and the chip default naming its preset row.
12. ⏳ **The device publishes, the UI and the tools read** (21, 22, 23, 25): the display name, the script table, the preset rule and grid, the name length.
13. ⏳ **One migration** (20), on the side the decision picks.
14. ⏳ **Build and check duplicates** (24): the generation steps in one CMake include, the pin table generated into its doc, a check's coverage in one place.
15. ⏳ **The smaller ones**, each in the change that next touches its file.
16. ⏳ **The Control card's slots and a group's names** (6, 8), once decided.
17. ⏳ **A second sweep** over what the first did not open: the bodies of the HTTP, MQTT, Devices and group-sync modules, the Midi, Osc, Infrared, Button, Analog and Gamepad services, the effect bodies, the MoonLive backends, the host platform and Android.

## Verification

Each step: its tests, the host suite, and the flash and heap numbers before and after on one board. A step that removes a per-driver or per-layer member shows it in `sizeof`. The product owner judges steps 4 to 8 on the bench, since they touch brightness, motion and the palette.

## Backlog

- A check that catches the shape at write time: a loop that assigns a plain value into each child, and a name table declared apart from its enum.
