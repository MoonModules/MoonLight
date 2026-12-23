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
- **A transition is an A/B mix.** Before the incoming preset applies, the outgoing layers step aside into a holder Effects hosts outside its children, so the incoming ones take the same names, a replace leaves them alone, and a walk over the tree still reaches them: a feature they read, such as the audio analysis, keeps running (the product owner's choice of 2026-12-22 over building the incoming set aside, which needs the state-document engine to apply into a subtree; moved from Drivers into Effects the same day, after Audio Spectrum went black fading out). Effects renders the outgoing set in its pool beside the incoming one and keeps the fade's level; Drivers composites the outgoing set into a frame of its own and mixes it with the incoming composite, (1−t)·A + t·B for a crossfade, as a video mixer's A/B bus does; another transition is another mix function. When the fade ends the outgoing layers are deleted at the frame boundary. The extra frame is output-sized and lives only during the fade; a fade starts only when the free heap holds about the look once more and that frame.
- **Degrades visibly**: both looks render during a fade, so memory and render time double; an incoming look that does not fit is a cut, and the status line says so. Moving heads take the new aim at once, since opacity fades color.
- **The start of a fade stays smooth**: the next item's preset is read ahead while the current one plays (preroll), so a step applies from memory; a step rebuilds Effects alone. Read was the largest part of a step once the rebuild was scoped (step 6).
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

   **Prepare is the largest part on both**, growing with the lights and the layers; most of it was the whole tree rebuilt per step, which step 6 scoped to Effects. Apply grows with the layers, about 40 ms a layer on the S3: creating modules, which building aside moves too. Read is 20 to 35 ms on the S3 for a file of a few hundred bytes, the same at every size: preroll takes it out. A computer applies in under 10 ms, below a frame, so the freeze is a board's. Stop rule met: the largest part named, nothing tuned.
2. ✅ **Pads and active presets in `ControlModule.json`** (2026-12-19). Tested on the desktop and on an ESP32-S3: the pads, the active preset and the migration survive a reboot. The `deviceState` control flag, which only a module's own file holds; the `presets` list saves `{name, slot}` per preset on a pad, and `activeLayouts`, `activeEffects`, `activeDrivers`, `activeServices` name the active preset per container; `$slot` removed from presets, the engine, the look trust boundary and integrating.md; the reserved root keys (`$…` and `type`) stay ignored at every level, which `SharedControls` `effectsOnly` uses. A preset on no pad lists below the grid, applies on a click and takes a pad on a drag; the gallery places its preset on the first free pad by name; moving a pad writes no preset file; a rename keeps the pad. A [MIGRATING](../reference/MIGRATING.md) entry: the first scan moves a file's `$slot` into `ControlModule.json` and rewrites the file. Unit tests pin the reboot round trip of pads and active preset, a preset from outside on no pad, a move onto a taken pad, the migration, and device state left out of a Control preset. The 64-row cap stays until step 3 needs more.
3. ✅ **The Playlist container and the player, cuts only** (2026-12-19). Tested on the desktop, in the UI, and on an ESP32-S3, where a step applies in 36 to 72 ms and internal RAM stays where it was. `PlaylistModule` ([PlaylistModule.h](../../src/core/system/PlaylistModule.h)) with its card, its `items` list control of `{preset, duration}`, the transport (`playing`, `stop`, `previous`, `next`), shuffle, repeat off, one or all, and a `nowPlaying` line; `Playlist` as the fifth capturable container with a pink pad, `activePlaylist` beside the other active names. Device state is `playing`, `startItem` and `startedAt`: the item playback started from and when, written on a start, pause, step by hand or stop, so repeat one resumes its own item. Loading a playlist, by its pad or a document, starts it from the first item. A step applies its preset live through `ControlModule::applyPreset`, at the frame boundary through the new `Scheduler::callAtFrameBoundary`, since a tick may not block; `platform::wallSeconds()` reads the wall clock, 0 while unset. Unit tests pin the order, shuffle once per pass, each repeat mode, stepping and pausing by hand, the reboot resume with and without a clock, that a step writes nothing, that a change by hand during playback is saved, and a playlist preset without its play state that starts when applied. On the desktop: two items played in a loop with `Effects.json` untouched, and a restart resumed at the item the clock named.
4. ✅ **Renames and nesting** (2026-12-22). `renamePreset` rewrites the playlists naming the old name, through `MoonModule::onPresetRenamed`. An item names an effects preset or a playlist; the player keeps a stack of positions, reads a nested playlist's items from its preset when its item comes up and plays its pass whole, in its own order, once. An item that does not play is skipped and named on the status line until the next step (`gone is missing, skipped`, `p4 nests too deep, skipped`, another kind of preset), and two passes with no item that plays stop the player. Nesting stops three playlists below the loaded one. Saving a playlist that would play itself, directly or through the playlists it names, is refused, through `MoonModule::refuseSaveAs`. The tick only notices an item's time is up; the walk, which may read a file, runs at the frame boundary. A reboot resumes inside a nested playlist where the wall clock says. Unit tests pin each case: the missing and wrong-kind skip, no item that plays, the nested pass, stepping by hand into and out of one, the cycle refusal, the depth bound and the nested resume. On the desktop: a nested playlist played whole between two looks, a missing item skipped and named.
5. ✅ **Preroll** (2026-12-22). Tested on the host and on two boards; the product owner judged the fades on the classic ESP32 at 8×8 right. The next item's preset read ahead while the current one plays, so a step applies from memory and the file read (37 to 41 ms of a 50 ms step on the 64×64 board) leaves the freeze. Only the next look is read ahead, one document, so a board without PSRAM holds one preset more at most. `PresetPrefetch` ([PresetPrefetch.h](../../src/core/system/PresetPrefetch.h)) reads it on a background task with a 3 KB stack, started at the first request; `ControlModule::readAhead` names the look and `applyPreset` takes it when the path matches and no preset was saved, renamed or deleted since, else reads the file as before. The player names the next look after each step where the order says it: the next item, after a nested pass too, or the first of an unshuffled next pass. What is read ahead is optional memory: a short heap (`platform::shortOfMemory`, now the one home of the low-memory test) reads nothing ahead, and the low-memory signal stops the task at the frame boundary. Unit tests pin the handover, a miss, the stop and restart, the short heap and a platform without tasks, a step applying from memory, a preset saved after the read, and the low-memory stop. On the bench (2026-12-22): a step on the 64×64 board takes 15 to 18 ms, read 3 to 6 of it (the hold of the outgoing look included), against 49 to 53 before; on the classic ESP32 without PSRAM at 8×8, 13 to 24 ms, read 1 to 3, crossfading Bouncing Balls and Lissajous. A step by hand wrote the play state it marked to flash at the next step, before its fade (50 to 260 ms, counted in the read part); with that state volatile, a step by hand takes what an automatic one does, 13 to 18 ms on both boards, and a step back on the 64×64 board, a look not read ahead, 39 to 41 ms. Where the player stands is volatile since (product owner, 2026-12-22: flash wear, the stall, and restarts being rare): `playing` alone is device state, written on play, pause, stop and the last item's end, so a reboot plays a playing playlist from its first item; `startItem`, `startedAt`, the wall-clock resume and its catch-up in whole passes are gone (a step more than an item late moves on one item), and stop, previous and next are live controls, so a step writes nothing. Building the incoming layers aside is in the backlog, since prepare is now 10 to 12 ms of the step (product owner, 2026-12-22).
6. ✅ **The A/B crossfade.** Written and tested on the host (2026-12-22). `ControlModule::applyPreset` takes a transition and its fade; a look whose document replaces Effects' layers comes in through `LookPlayer`, the core interface `Effects` implements and seats (it replaced the function-pointer look hooks on 2026-12-23): hold moves the layers playing into the holder `Effects` hosts, restore puts them back when the apply fails. `Effects` renders the held layers in its pool and keeps the fade's level, from the first frame the incoming look renders to the frame boundary that deletes them; `Drivers` composites them into their own frame, keeps the motion channels of the incoming look, and mixes with `crossfade` in BlendMap.h. A fade that does not fit the free heap is a cut, said on the Effects card; a mix frame refused at the prepare is a cut, said on the Drivers card; a new fade ends the one under way. A playlist item carries `transition` (crossfade by default, or cut) and `fade` in seconds (2 by default). Unit tests pin the mix at the start, halfway and the end, the output kept for one unmapped layer, both fallbacks, the restore, a fade replacing one under way, a moving look fading out, a fading look's feature demand, and an item's transition reaching the hook. On the bench (2026-12-22): the S3 (8×8) and the 64×64 HUB75 board fade between Bouncing Balls and Lissajous; Audio Spectrum fading out went black at once, its layer out of the tree, which the move into Effects fixes; a short freeze shows before each fade starts, the same with a cut. The move into Effects brings Audio Spectrum's fade-out on the 64×64 board. The freeze was the step rebuilding the whole tree, 212 to 285 ms on the 64×64 board, prepare 183 to 242 of it: a look document writes `enabled` with the value it holds, and `Scheduler::setEnabled` now rebuilds only on a flip, so a step rebuilds Effects alone; Drivers re-prepares alone for a new layer, its drivers keeping their setup; the palette scripts are listed at the first prepare and on a file change, no longer on every prepare (80 ms). A step now takes 49 to 53 ms (read 37 to 41, apply 1, prepare 10 to 12); the read is what step 5's preroll removes. The product owner judged the fades on the 64×64 board right (2026-12-22).
7. ✅ **An item that ends when finished** (2026-12-22). A duration of 0 plays an item until its look ends. Each effect counts its own ends (`EffectBase::ends`, 0 for an endless one), `Effects::lookEnds` sums them over the layers playing, and core reaches it through `LookPlayer::activeEnds`; the item moves on once the count passes the one taken when it started, so an item played again waits for its look's next end. The FSEQ Player counts its file's ends and plays one file, picked from `MediaFileList` as the GIF and video sources pick theirs, with a `loop` switch; its own playlist, shuffle, loop modes, previous and next and crossfade are removed, with a MIGRATING entry. Tests pin the duration-0 item, the count across a second pass and the player's ends, looped and not.
8. ⏳ **The gallery bundle.** Installing a playlist brings its presets, nested playlists, scripts and media files; the name clash rule. A test per case in the gallery's tests.
9. ⏳ **Groups and the WLED API.** A playlist on a group member applies each item on every member at a fleet-clock time; `/json/state` answers `playlist`. Open: WLED numbers presets, and clients such as Home Assistant keep the number, so a preset without a pad needs a number that never shifts; until this step decides how (a permanent id per preset is one way), `/presets.json` numbers presets by pad and a preset without one stays out. On the bench: two boards in a group play one playlist in step; WLED Native starts a playlist.
10. ✅ **Memory tiers** (2026-12-23). `MemoryTier` and its reserve table `kTierReserve` in platform_heap.h, Linux's watermark per zone: the free heap left steps 8 KB a tier, lights 32 KB, all lights 40 KB, effect 48 KB, mapping 56 KB, optional 64 KB, and every tier above the lights keeps the network's 40 KB block too. `fitsWithReserve(bytes, tier, block)` is the one check; a buffer takes its owner's tier from `MoonModule::memoryTier()`, by role, and ScratchBuffer checks it on every resize, which effect buffers skipped before. A layer's full box takes the all-lights tier and a reduced one the lights tier; MappingLUT the mapping tier, its own reserve check gone, and a page must fit the largest block; a fade, a GIF's decoder, a look read ahead and the preview's backlog the optional tier; PolarLut's own budget check gone, its resizes checked instead. The preview sizes itself to the network's block, with its floor of 256 points past it. Unit tests pin a lower tier refused where a higher one fits, the block kept above the lights tier, and an effect's buffer refused where a driver's fits. On the bench (2026-12-23) the product owner saw the classic ESP32 without PSRAM keep its lights whole with a GIF playing at 32×32; with WiFi up it holds 82 to 85 KB free, its largest block 73 to 77 KB.
11. ✅ **More transitions** (2026-12-23). The product owner judged the styles on the 64×64 board and the classic ESP32. An item shows only the fields its style uses, and the pad's fade hides under a cut. The styles are `Transition` in [LookTransition.h](../../src/core/system/LookTransition.h), with an item's `angle` and `in` beside its `fade` in `LookTransition`, which core's hold hook passes to Effects; Drivers keys each light from the layout once at the fade's start (one byte a light, in the fade's optional-tier check) and mixes by style through [transition.h](../../src/light/powerfunctions/transition.h); Control's `padTransition` and `padFade` bring a pad's look in. A `random` style draws any style but the cut, an angle in steps of 45 degrees and a side at each apply, and the Effects card names the transition under way. The video editor's set beside cut and dissolve (the crossfade): wipe, with an angle; iris, in or out; barn door, horizontal or vertical; dissolve to random; dip to black. Each style is one function from a light's position and the fade's progress to its mix level, in the per-light mix Drivers already does (step 6), so a style covers 1D, 2D and 3D layouts by the coordinates (a wipe's line is a plane in 3D, an iris's circle a sphere) and its edge can have a soft width. The angle and in-or-out are settings of the item beside `fade`, so one style covers the directions WLED lists as separate styles. Inspired by blazoncek's segment transitions in WLED (`TRANSITION_*` in FX.h, 24 styles in his fork's stable and dev branches, read in a clone): a style there is a clip per pixel, a hard edge, fairy dust a hash of the pixel's index against the progress, so it needs no stored order, which dissolve to random takes over. Left out: push, since the mix runs after mapping, where lights sit anywhere and a shifted position has no light to read; and fading the settings when the incoming look runs the same effects, since many settings cannot be blended (options, switches, text) and a board short of memory already gets a cut that says so. A look applied by hand from a pad comes in by a pad transition, a Control setting of a style and a fade time passed to `applyPreset`, a cut by default, as a lighting console fades a cue. Unit tests pin each style's level at the start, halfway and the end, the angle and the in-or-out, and a pad applying with its transition; on the bench the product owner judges them on the 64×64 board.
12. ✅ **Document** (2026-12-22). The [Make and play a playlist](../moonwalk.md#playlist) process, and presets.md naming what a playlist pad does; presets without pads and the Playlist container were already on presets.md. The playlist's facts have one home, its catalog card from PlaylistModule.h, so a reference page of its own would be a second copy; the FSEQ Player's help moves to step 7, which changes it.

## What it removes

`$slot` as a file's own key: a preset file is a state document and nothing else, and its reserved root keys stay ignored as in every document. The FSEQ Player's own playlist: its cursor, shuffle pass, loop mode and list. The rule that every preset sits on a pad, with the 64-preset cap on what a device keeps.

## Verification

Host first: the unit tests of each step and a scenario that plays a playlist with crossfades, recording frame time over the fades. On a board: steps 6, 9, 10 and 11 as named, the product owner's eyes as the measurement.

## Backlog

- Several tracks, as a video editor stacks them: one main look running all the time on the bottom track, and presets on tracks above it fading in and out for a while (product owner, 2026-12-22). A track owns a group of layers above the tracks under it, takes presets scoped to its group, and steps its own group aside for a transition; Effects keeps one holder and one fade level per track where it keeps one now, and the composite already stacks the groups by layer order and opacity.
- A live deck, as Madrix's left and right decks or a DJ's two players: a cued next look picked by hand while the current one plays, and a crossfader slider that sets the fade level in place of the clock (product owner, 2026-12-22). Taking the cue is a step: the look playing steps aside into the holder and the cued one comes in. The slider drives `Effects`' fade level, and the fade ends when the slider reaches the far end. A cued look built aside (step 5) can be shown on a preview before it goes live, as a deck shows its next track.
- Building an incoming look aside: its layers created and prepared outside the live tree while the outgoing look renders, then attached in one step, and a mapping table reused when an incoming layer has the same layout and modifiers as an outgoing one. Worth it when prepare grows again, on many layers or large layouts.
- More transitions: wipe, dissolve, each one mix function.
- Moving heads moving between positions during a fade, not jumping.
- Playlists in Home Assistant's effect list over MQTT.
