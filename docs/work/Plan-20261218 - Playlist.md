# Plan: playlist

Plan of 2026-12-18, a Feature, for approval, absorbing [#296](https://github.com/MoonModules/MoonLight/issues/296). **Goal: a playlist plays presets on a timeline, one track with a transition between two blocks, crossfade by default, so a show runs hands-free on one device or a whole group, and a show sequenced in xLights plays as one of its blocks.**

## What exists

- **One data model, the state document** ([integrating.md](../reference/integrating.md#setting-everything-at-once)): the module tree as JSON, applied as a JSON Merge Patch ([RFC 7386](https://www.rfc-editor.org/rfc/rfc7386)) by one engine, `applyStateDocument`. A top-level module's file `/.config/<Type>.json` is its state document, a list control is an array of rows (`Drivers.FixtureProfiles.profiles`), and a backup bundles the files.
- **Presets** ([presets.md](../reference/presets.md)): a preset is the state document of one container, Layouts, Effects, Drivers or Services (`kCapturable`), one file per preset in `/.config/presets/`, each on one of 64 pads through its `$slot` ([ControlModule.h](../../src/core/system/ControlModule.h), `kMaxPresets`), the one key the file holds of its own. The preset active per container is held in memory (`current_`), not saved.
- **Applying one** (`ControlModule::applyPreset`): it reads the file, applies it through `applyStateDocument`, a restore that removes what it omits, then runs `prepareTree`, which sizes each layer, builds its mapping table and allocates its buffer. Every tree change stops the render worker first ([MoonModule.cpp](../../src/core/module/MoonModule.cpp), `quiesceForMutation`), so a large preset freezes the lights for a moment.
- **Layers composite in Drivers**: each layer carries an opacity and a blend mode, and `Drivers` blends the stack into one output ([Drivers.h](../../src/light/drivers/Drivers.h)).
- **Two sequencers in effects**: `DemoReelEffect` cycles every effect on a timer, and `FseqPlayerEffect` keeps its own playlist of files with a cursor, shuffle and loop mode. `DemoReelEffect::applyPending` creates the next effect and swaps it in on the render loop.
- **The gallery** brings each MoonLive script a preset names that the device lacks, keeps the device's own copy, and refuses before writing anything when one is found nowhere ([app.js](../../src/ui/app.js), `galleryFetchScripts`).
- **Device groups** apply an Effects preset on every member, and the fleet clock times an apply ([DeviceGroup.h](../../src/core/system/DeviceGroup.h)).
- **The WLED API** serves Effects presets as `/presets.json`, keyed by pad ([HttpServerWled.cpp](../../src/core/system/HttpServerWled.cpp)).
- **Saving** is debounced at 2 s ([FilesystemModule.h](../../src/core/system/FilesystemModule.h)).

## End state

A preset file says what something is; `ControlModule.json` says where it sits and what is active; a module's own file is its running copy.

```mermaid
flowchart LR
  subgraph presets["/.config/presets/: what each preset is"]
    ocean["Ocean.json<br/>Effects"]
    show["My show.json<br/>Effects: FSEQ Player, show.fseq"]
    party["Party mix.json<br/>Playlist"]
    evening["Evening.json<br/>Playlist"]
  end
  subgraph config["/.config/: where it sits and what runs"]
    control["ControlModule.json<br/>presets on pads, activeX"]
    playlist["PlaylistModule.json<br/>the loaded playlist<br/>+ playing, startedAt"]
    effects["Effects.json<br/>the running look"]
  end
  control -- "pad 12" --> ocean
  control -- "pad 20" --> evening
  evening -- "item 1" --> ocean
  evening -- "item 2" --> show
  evening -- "item 3, nested" --> party
  playlist -. "working copy of" .-> evening
  effects -. "working copy of" .-> ocean
```

Playing an item: the player asks for a preset by name, and the light domain fades to it.

```mermaid
flowchart LR
  player["PlaylistModule<br/>(core)"] -- "applyPreset(Ocean, crossfade 2 s)" --> control["ControlModule<br/>(core)"]
  control -- "Ocean.json through applyStateDocument" --> fx["Effects<br/>outgoing layers A<br/>incoming layers B"]
  fx --> drivers["Drivers<br/>composite A, composite B,<br/>mix (1−t)·A + t·B"]
  drivers -- "fade done: A deleted" --> fx
  fx -- "finished (FSEQ end of file)" --> player
```

- **A playlist is presets on a timeline**: one track of items, each a block whose width is its duration, a transition between two blocks, crossfade by default. Order or shuffle, repeat off, one or all, and play, pause, stop, previous and next: the cue list of a lighting console (QLC+'s Chaser), with WLED's playlist as the device-side precedent. It shows as a timeline strip on a computer and as a list on a phone.
- **`PlaylistModule`**, a top-level core module with its own card, knows preset names and time and nothing about lights. `ControlModule` stays the one home of presets, and `applyPreset` takes a transition and its length. The light domain does the transition and reports an effect that finished, through a hook as the quiesce-render hook does; with none registered, an item is a cut.
- **A playlist is the state of the `Playlist` container**: `items`, a list control of rows, `shuffle` and `repeat`. `/.config/PlaylistModule.json` holds the playlist loaded in the player, as `/.config/Effects.json` holds the running look. An item carries a duration in seconds or ends when finished, a nested playlist plays its whole pass, and a transition with its fade in seconds applies into the item.

  `/.config/presets/Ocean.json`, a look:

  ```json
  { "Effects": { "$patch": "replace",
      "Layer": { "type": "Layer",
        "Swirl": { "type": "SwirlEffect", "speed": 60 } } } }
  ```

  `/.config/presets/Evening.json`, a playlist:

  ```json
  { "Playlist": {
      "items": [
        { "preset": "Ocean",     "duration": 30,         "transition": "crossfade", "fade": 2 },
        { "preset": "My show",   "until": "finished",    "transition": "crossfade", "fade": 2 },
        { "preset": "Party mix",                         "transition": "cut" }
      ],
      "shuffle": false, "repeat": "all" } }
  ```

  `/.config/PlaylistModule.json`, Evening loaded and playing: the same container, plus the device state a preset leaves out:

  ```json
  { "Playlist": {
      "items": [
        { "preset": "Ocean",     "duration": 30,         "transition": "crossfade", "fade": 2 },
        { "preset": "My show",   "until": "finished",    "transition": "crossfade", "fade": 2 },
        { "preset": "Party mix",                         "transition": "cut" }
      ],
      "shuffle": false, "repeat": "all",
      "playing": true, "startItem": 0, "startedAt": 1797580800 } }
  ```

- **A playlist preset saves that container**, as a look saves Effects: `Playlist` becomes the fifth container a preset captures, with its own pad tint, so several playlists live in `/.config/presets/` with what any preset has, a pad, renaming, the gallery, backups. Applying one loads it into the player through the same engine and starts it; it stays active beside the look it shows. The loaded playlist is a working copy, as the running look is: an edit in the player changes it, and saving writes it back to its preset.
- **Presets form a Composite**, the textbook pattern for a part and a whole behind one interface: a preset is a name, a pad and apply; a look is a leaf holding state, a playlist a composite holding references to presets, other playlists among them. The container key at a file's top tells them apart, as it tells a look from a geometry, so a file names no type of its own. A look stays a leaf, never a playlist of one, and an item is a reference, never a look written inline: each would be a second way to do one thing.
- **Items are Effects presets and other playlists**, never Layouts or Drivers presets, since those rewire pins, the rule Home Assistant follows too.
- **A preset file is a pure state document.** Which preset sits on which pad is the desk's arrangement, not the preset's content, so it moves to `ControlModule.json` as the saved rows of the `presets` list control, beside a hidden text per container naming its active preset, all marked device state, which a preset leaves out. A preset no pad names lives in the folder and a playlist can name it; the 64 pads stay for what is tapped, and a shared preset carries no author's pad. `$slot` was the last key a file held of its own, so that rule goes with it. A pad lights its active preset after a reboot, and shows when the running copy differs from it.

  `/.config/ControlModule.json`, Ocean on pad 12 and Evening on pad 20, both active:

  ```json
  { "Control": {
      "presets": [ { "name": "Ocean",   "slot": 12 },
                   { "name": "Evening", "slot": 20 } ],
      "activeEffects":  "Ocean",
      "activePlaylist": "Evening",
      "switch1Target": "Drivers.on" } }
  ```

- **Items name presets.** A name is the key, not a stable id, so a preset file and a playlist stay readable and editable by hand; the price is a reference a rename outside the card breaks, visibly. A rename on the card rewrites every playlist naming the old name, and the pads, as a database cascades a key update. A name broken outside it is skipped and named on the status line (`Ocean is missing, skipped`).
- **A playlist nests**: an item naming a playlist preset plays it whole. The player reads that file's items onto its stack of positions and does not apply it, since applying it would replace the playlist playing. A cycle is refused on save by a check of the reference graph, and nesting is bounded at a few levels.
- **An item ends** after its duration, or when its effect reports it finished: the FSEQ Player ends with its file, so a preset playing one FSEQ file is an item. The FSEQ Player keeps one file control; the sequencing lives once, in core. DemoReel stays an effect.
- **A transition is an A/B mix.** The incoming preset's layers are built beside the outgoing ones, in their own place in the tree so equal layer names stay apart. Drivers composites each set into its own frame and mixes the two, (1−t)·A + t·B for a crossfade, as a video mixer's A/B bus does; another transition is another mix function. When the fade ends the outgoing layers are deleted. The extra frame is output-sized and lives only during the fade.
- **Degrades visibly**: both looks render during a fade, so memory and render time double; an incoming look that does not fit is a cut, and the status line says so. Moving heads take the new aim at once, since opacity fades color.
- **The start of a fade stays smooth**: the incoming layers are created and prepared outside the live tree while the outgoing look renders, then attached in one step; the next item's preset is read and parsed ahead (preroll); the fade starts when the incoming set is ready; a mapping table is reused when an incoming layer has the same layout and modifiers as an outgoing one.
- **Steps are not saved**, since derived state is not saved: while a playlist plays, the look follows from the playlist, so an apply the player makes leaves the container it changes unmarked, and `Effects.json` keeps the look from before. A change made by hand during playback marks its module as any change does. Play or pause and the start time are device state, not show: saved in `PlaylistModule.json`, written once per start, and left out when a preset captures the container, through one flag on a control that any module's device state uses. After a reboot the position follows from the wall clock and the durations; with an item that ends when finished, it restarts at the item that was playing, and with no wall clock yet, at the first item.
- **The gallery brings what a playlist needs**: its presets and nested playlists, their scripts, and an FSEQ or video file when the gallery holds it, else the install names it. A preset name taken with the same content is reused, with other content it installs under a free name (`Ocean 2`) that the playlist names; a user's preset is never overwritten.
- **A group plays in step**: a playlist on one member applies each item on every member at a fleet-clock time.
- **The WLED API** answers WLED's `playlist` object, so the WLED apps and Home Assistant's WLED integration start a playlist.

## Steps

1. ✅ **Measure applying a preset** (2026-12-19). `applyPreset` reports its three parts on the Control card's status line, `applied <name> in N ms: read R, apply A, prepare P`, to a tenth of a millisecond, so step 5 measures against the same line. A one-layer preset (Noise) and a three-layer one (Plasma, Swirl, Fire), each layer replaced as a saved preset writes it, four applies each, the median shown:

   | Grid | Lights | ESP32-S3 (`esp32s3-opi`), one layer: total (read, apply, prepare) | ESP32-S3, three layers | Mac (Apple silicon), one layer | Mac, three layers |
   |--|--|--|--|--|--|
   | 8×8 | 64 | 44 ms (28, 2, 13) | 193 ms (21, 80, 92) | 1.7 ms (0.4, 0.1, 1.1) | 5 ms (0.2, 2.0, 2.6) |
   | 128×96 | 12,288 | 105 ms (29, 31, 45) | 299 ms (25, 112, 161) | 1.7 ms (0.3, 0.1, 1.3) | 4.5 ms (0.2, 1.4, 2.9) |
   | 256×192 | 49,152 | 200 ms (30, 27, 143) | 519 ms (29, 111, 379) | 4.4 ms (0.3, 0.1, 4.0) | 7.3 ms (0.2, 1.2, 6.0) |

   **Prepare is the largest part on both**, growing with the lights and the layers: step 5 builds the incoming layers aside, which takes prepare out of the freeze. Apply grows with the layers, about 40 ms a layer on the S3: creating modules, which building aside moves too. Read is 20 to 35 ms on the S3 for a file of a few hundred bytes, the same at every size: preroll takes it out. A computer applies in under 10 ms, below a frame, so the freeze is a board's. Stop rule met: the largest part named, nothing tuned.
2. ✅ **Pads and active presets in `ControlModule.json`** (2026-12-19). Tested on the desktop and on an ESP32-S3: the pads, the active preset and the migration survive a reboot. The `deviceState` control flag, which only a module's own file holds; the `presets` list saves `{name, slot}` per preset on a pad, and `activeLayouts`, `activeEffects`, `activeDrivers`, `activeServices` name the active preset per container; `$slot` removed from presets, the engine, the look trust boundary and integrating.md; the reserved root keys (`$…` and `type`) stay ignored at every level, which `SharedControls` `effectsOnly` uses. A preset on no pad lists below the grid, applies on a click and takes a pad on a drag; the gallery places its preset on the first free pad by name; moving a pad writes no preset file; a rename keeps the pad. A [MIGRATING](../reference/MIGRATING.md) entry: the first scan moves a file's `$slot` into `ControlModule.json` and rewrites the file. Unit tests pin the reboot round trip of pads and active preset, a preset from outside on no pad, a move onto a taken pad, the migration, and device state left out of a Control preset. The 64-row cap stays until step 3 needs more.
3. ✅ **The Playlist container and the player, cuts only** (2026-12-19). Tested on the desktop, in the UI, and on an ESP32-S3, where a step applies in 36 to 72 ms and internal RAM stays where it was. `PlaylistModule` ([PlaylistModule.h](../../src/core/system/PlaylistModule.h)) with its card, its `items` list control of `{preset, duration}`, the transport (`playing`, `stop`, `previous`, `next`), shuffle, repeat off, one or all, and a `nowPlaying` line; `Playlist` as the fifth capturable container with a pink pad, `activePlaylist` beside the other active names. Device state is `playing`, `startItem` and `startedAt`: the item playback started from and when, written on a start, pause, step by hand or stop, so repeat one resumes its own item. Loading a playlist, by its pad or a document, starts it from the first item. A step applies its preset live through `ControlModule::applyPreset`, at the frame boundary through the new `Scheduler::callAtFrameBoundary`, since a tick may not block; `platform::wallSeconds()` reads the wall clock, 0 while unset. Unit tests pin the order, shuffle once per pass, each repeat mode, stepping and pausing by hand, the reboot resume with and without a clock, that a step writes nothing, that a change by hand during playback is saved, and a playlist preset without its play state that starts when applied. On the desktop: two items played in a loop with `Effects.json` untouched, and a restart resumed at the item the clock named.
4. ⏳ **Renames and nesting.** ✅ (2026-12-21) `renamePreset` rewrites the playlists naming the old name, through `MoonModule::onPresetRenamed`, which a unit test pins. Open: a missing name is skipped and named; an item naming a playlist plays it whole; a cycle is refused on save; the depth bound holds. A unit test per case, the cycle and the depth limit included.
5. ⏳ **Build aside, then attach.** An incoming preset's layers created and prepared outside the live tree while the outgoing look renders, attached in one step, with preroll of the next item. Measured against step 1: the freeze at an item change.
6. ⏳ **The A/B crossfade.** Two sets of layers, each composited into its own frame, mixed by Drivers; the outgoing set deleted when the fade ends; a cut when the incoming set does not fit, named on the status line. Unit tests pin the mix at t = 0, ½ and 1, and the fallback. On a board: a crossfade between two looks on a large panel, judged by the product owner.
7. ⏳ **An item that ends when finished.** The light domain's hook reports a finished effect; the FSEQ Player reports the end of its file and keeps one file control, its own playlist removed. A test pins an FSEQ item ending with its file.
8. ⏳ **The gallery bundle.** Installing a playlist brings its presets, nested playlists, scripts and media files; the name clash rule. A test per case in the gallery's tests.
9. ⏳ **Groups and the WLED API.** A playlist on a group member applies each item on every member at a fleet-clock time; `/json/state` answers `playlist`. Open: WLED numbers presets, and clients such as Home Assistant keep the number, so a preset without a pad needs a number that never shifts; until this step decides how (a permanent id per preset is one way), `/presets.json` numbers presets by pad and a preset without one stays out. On the bench: two boards in a group play one playlist in step; WLED Native starts a playlist.
10. ⏳ **Document.** A playlist page under the reference, presets.md for presets without pads and the Playlist container, the FSEQ Player's help, and a MoonWalk process to make and play a playlist.

## What it removes

`$slot` as a file's own key: a preset file is a state document and nothing else, and its reserved root keys stay ignored as in every document. The FSEQ Player's own playlist: its cursor, shuffle pass, loop mode and list. The rule that every preset sits on a pad, with the 64-preset cap on what a device keeps.

## Verification

Host first: the unit tests of each step and a scenario that plays a playlist with crossfades, recording frame time over the fades. On a board: steps 6 and 9 as named, the product owner's eyes as the measurement.

## Backlog

- Several tracks, a layer each, which takes presets scoped to one layer.
- More transitions: wipe, dissolve, each one mix function.
- Moving heads moving between positions during a fade, not jumping.
- Playlists in Home Assistant's effect list over MQTT.
