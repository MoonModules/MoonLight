# MoonDeck Script Reference

MoonDeck is MoonLight's browser-based developer console. One page builds, flashes, runs, tests, monitors and checks the project across every target, and shows and drives the devices on the network and on its USB ports. Every action it offers is a thin wrapper around a script under `moondeck/`, so the CLI (`uv run moondeck/<group>/<name>.py`) and MoonDeck run exactly the same code. Agents typically use the CLI, humans MoonDeck. For what MoonDeck *is* and where it sits in the workflow see [the MoonDeck architecture page](../docs/explanation/architecture/moondeck.md). What follows is the per-script reference.

Launch it with `uv run moondeck/moondeck.py` and open <http://localhost:8420>. The console has six tabs. **Model**, where MoonDeck opens, shows MoonModel, the repository as one model. **Repo** holds the tests, checks, tools and docs.
**Host**, **ESP32** and **Teensy** build, run or flash, and monitor a target, and **Live** shows the device map and runs against the devices selected on it.
A network bar sits above the ESP32 tab. The 🗺️ MoonWalk button in the header opens the map of every process on the contributor's stages. Each step that runs a script shows whether the change needs it, whether its pass still holds and how long it took, from `GET /api/gates`. The change is against HEAD for a commit, `?base=main` for a merge's branch, `?every=1` takes every step, as a release does. A step that runs a subprocess, as `commit` runs its four groups, stands for that subprocess's steps. `?model=1` adds the map itself, so the map draws from one generation. **Run** names the step, and MoonDeck reads its call from the process file, so a request can never add arguments of its own. A pass holds while the paths the step covers are unchanged since it ran, the tree each run saw recorded in `build/moondeck-logs/walk-runs.json`; the rule is `moondeck/docs/walk_status.py`. Script definitions live in `moondeck/moondeck_config.json` (committed); runtime state persists in `moondeck/moondeck.json` (gitignored): each network's name, subnet, WiFi credentials and port, MoonDeck's preferences, `usbMacs` (this computer's USB adapter serial to MAC cache, which Identify writes) and `liveTests` (the MACs of the devices the live tests run against). MoonDeck carries an older file's device list over on load: a ticked device into `liveTests`, an identified one into `usbMacs`.

Below: the UI behaviors common to every card, described once, then one section per script grouped by the tab it appears on. Each section gives the equivalent CLI invocation, so the page doubles as the command reference for running anything without the browser.

## UI Features

- **Status dots** on each card: grey (not run), orange (running), green (exit 0), red (exit non-zero).
- **Last-run log**: the **📄** button replays that script's last run in the log pane. It appears only on cards that have run, as soon as the first run finishes. Every run streams to `build/moondeck-logs/<id>.log` as it prints, so a Stopped run keeps its output. One file per script, overwritten each run: a last-run record, not a history. Gitignored, being derived state.
- **Run count**: every run ends `[exit code: 0] [run #7]`, counting that script's runs in `build/moondeck-logs/run-counts.json`, so two identical reports are told apart. Deleting `build/` resets it, and a missing or corrupt file costs the count, never the run.
- **Run/Stop toggle** for long-running scripts (Run host, Monitor ESP32).
- **Duration**: every card shows how long it takes, measured rather than declared: the longest of its last five passing runs per call on this machine, kept in `build/moondeck-logs/durations.json`. Deleting `build/` resets them.
- **Group headers** in the sidebar (setup, build, flash, run, test, check, scenario).
- **Destructive-action confirm**: scripts flagged `destructive: true` (e.g. Erase Flash) pop a native confirm dialog before running.
- **Tab persistence**: the selected tab survives page refresh.
- **Process detection**: on page load, MoonDeck checks whether MoonLight or idf.py is running and shows Stop. It finds a card's server by the program the process runs, its executable or the script an interpreter runs, so Stop leaves a shell or a build alone that only mentions the name in a path.
- **Network bar** (top of the ESP32 tab): switches between known networks. Each network holds its last-used serial port and its WiFi credentials (consumed by Improv). On startup MoonDeck selects the network whose subnet matches the host's LAN. The dropdown pins a selection until the pinned subnet stops matching. Add / Rename buttons manage the catalog, a network added taking the subnet this computer is on. State lives in `moondeck/moondeck.json` under `networks` + `active_network`.

## Host Tab


![Moondeck Host](../docs/assets/ui/moondeck_host.png)

### build_host

Build the host firmware binary using CMake.

```bash
uv run moondeck/build/build_host.py
uv run moondeck/build/build_host.py --configure   # configure and generate build_id.h only, what check_code and check_docgen read
```

Runs `cmake -B build/<host> -DCMAKE_BUILD_TYPE=Release` then `cmake --build build/<host> --target MoonLight`, where `<host>` is `macos`, `linux`, or `windows` depending on the OS this script runs on. It builds ONLY the firmware binary, not the ~130-file test suite, so the "give me the binary to run" path stays fast; compile the tests separately (see `compile_tests`). The per-host directory keeps an experimental Linux build from clobbering a macOS one on the same machine, and mirrors the ESP32 side's `build/esp32-<board>/` shape.

### build_android

Build MoonLight for Android arm64 with the NDK, as the fourth host OS: the program, the unit tests, or the app.

```bash
uv run moondeck/build/build_android.py          # the MoonLight program, run from adb shell
uv run moondeck/build/build_android.py --tests  # mm_tests, which test_android runs on a device
uv run moondeck/build/build_android.py --apk    # the app: build/android-arm64/MoonLight.apk
```

Configures `build/android-arm64/` with the NDK's CMake toolchain for Android 9 and later (API 28). `--apk` builds `libmoonlight.so`, the same program entered through `main_android.cpp`, makes the launcher icon from the installer's favicon, and has the Gradle wrapper in `android/` pack them with the Kotlin shell, debug-signed. The release key signs in CI from four `ANDROID_*` repository secrets, so every `latest` build installs over the one before it; the keystore's home copy is the product owner's, its password in their Keychain. It needs the NDK, found through `ANDROID_NDK_HOME`, `ANDROID_HOME` or Android Studio's default SDK folder, and a JDK 17. What the app does: [Running MoonLight on Android](../docs/reference/installing-on-android.md).

### run_android

Install the app `build_android --apk` made on the attached Android device, a phone, a tablet or a Meta Quest in developer mode, and open it.

```bash
uv run moondeck/run/run_android.py
```

`adb install -r` keeps the app's settings when the installed app carries the same signing key and a version no newer; over a release, which the release key signs, it says to back up, uninstall and restore. Its log: `adb logcat -s MoonLight`.

### run_host

Launch the host executable as a detached background process and exit. The app keeps running across other MoonDeck scripts and outlives MoonDeck itself, the way a flashed ESP32 runs independently of this console.

```bash
uv run moondeck/run/run_host.py
```

Re-running is idempotent: any existing `MoonLight` instance is stopped first, then a fresh one is launched. Output goes to `build/<host>/MoonLight.log`. Build first.

While the app is running, MoonDeck shows the button as **Stop** (a 5-second poll on `/api/running` detects the live process via `process_name`). Pressing Stop terminates the app; pressing Run again restarts it. From the CLI: `pkill -f build/<host>/MoonLight` (or `pkill MoonLight` if you don't have multiple host builds active).

### run_open_stage_control

Launch [Open Stage Control](https://openstagecontrol.ammd.net/) as a control surface for the running
device: eight faders, eight encoders and eight switches, wired to the
[OSC module](../docs/moonmodules/core/services.md) in both directions.

```bash
uv run moondeck/run/run_open_stage_control.py                   # device on this machine
uv run moondeck/run/run_open_stage_control.py --host 192.168.1.42
```

Then open **http://127.0.0.1:8088**. Nothing needs typing into Open Stage Control's settings panel:
the session, the send address and the listen port are all command-line arguments, and the session's
own `autosync` widget asks the device for its current state on every page load, so the widgets are
correct immediately rather than showing the layout file's defaults.

On the device, the OSC module needs `listen` and `feedback` on.

It runs headless (a web server, no desktop window), which is what makes the surface reachable from a
phone or another laptop on the same network. Options: `--host` / `--port` for the device,
`--listen` for where feedback arrives (the device's `feedbackPort`), `--ui-port` for the surface
itself, and `--app` when the binary is not on PATH or in the usual place. Install Open Stage Control
first; it is a free download.

### bench_tempo

Run audio files through `AudioService` on the host, faster than real time, and score the tempo against labeled tracks. Runs come from the command line, yours or an agent's, as the [Measure the tempo](../docs/moonwalk.md#measure-tempo) process lays out; the **Tempo Report** card shows the latest report in the View pane and starts nothing.

```bash
uv run moondeck/check/bench_tempo.py --generated                     # the exact-tempo set, written once
uv run moondeck/check/bench_tempo.py --dir <folder> --limit=20       # a first look at a folder or mount
uv run moondeck/check/bench_tempo.py --dir <folder> --private        # your own music, tracks named by a hash
uv run moondeck/check/bench_tempo.py --show                          # the latest report, as the card shows it
```

**The data stays where it is.** A folder or a mounted volume given by `--dir` is only read; with no `--dir`, the run takes the generated set. Runs and reports go to `build/tempo/`. Each file is checked before it is decoded: one that cannot be read, has no audio, has no length or runs under eight seconds is skipped, and one that decodes with errors is marked damaged; the report lists both, unscored.

**Labels** come from a `labels.csv` in the folder (`path,bpm,source`, optionally `genre` and `id`), from `--labels`, or from the files' BPM tags, where a file has no `labels.csv` row (a row with an empty `bpm` keeps it unlabeled); a track's genre comes from `labels.csv` or else the file's genre tag. Each label carries its source: `tapped`, `generated`, `metronome` and `annotated` measure accuracy, and `uploader`, `store`, `dj-software` and `tag` measure agreement with whoever wrote the label.

**The report** gives, per label source and per genre within each source, the share right and at each metrical ratio, then every miss with its source, ratio and verdict, the tracks without a label with their estimate, and the figures' limits. `--limit` takes that many files from each folder, spread through it, and the generated set runs whole. Every run keeps its report and its run file, one line per file, in `build/tempo/`; a file that breaks the analysis is listed with its error and the run goes on.

**What is scored.** A baseline: Ellis's autocorrelation (2007) of the frame's flux under a log-normal prior at 120 BPM, which reads tempos above about 170 at half by that prior. It is a whole-track reading of files near full scale, the analysis's first seconds of learning the levels included, so it measures the method on music rather than a board's live accuracy through a microphone. The binary is `mm_tempo` ([bench_tempo.cpp](../test/bench/bench_tempo.cpp)), built alone like `mm_bench`; decoding needs FFmpeg.

#### Reading the tempo report

Every percentage is a share of the labeled tracks in that row. The examples are for a track labeled 128 BPM.

| Term | What it counts | For a 128 BPM label |
|---|---|---|
| Tracks | Labeled tracks in the row; a track without a label is listed apart, unscored | |
| Right | The estimate within 2% of the label, Acc1 at 2%. Right 95% means 95 of every 100 tracks read within 2% of their label | 125.4 to 130.6 |
| Right at 4% | The same within 4%: Acc1 as Gouyon et al. (2006) define it, the tolerance of Gouyon et al. and Schreiber and Müller (2018); MIREX's tempo task uses 8% and its P-score instead | 122.9 to 133.1 |
| Double or half | Within 4% of twice or half the label: the right pulse at the wrong level | about 256 or 64 |
| triple or third | Within 4% of three times or a third of the label, the other two ratios Acc2 forgives | about 384 or 42.7 |
| 3:2 | Within 4% of one and a half times or two thirds of the label, typical of swing, triplets and half-time | about 192 or 85.3 |
| 4:3 | Within 4% of four thirds or three quarters of the label: an offbeat hat or a dotted note read as the pulse | about 170.7 or 96 |
| within 4% | A miss at Right's 2% that Right at 4% counts | 123 or 133 |
| Acc2 | Within 4% of the label or of double, half, three times or a third of it (Gouyon et al., 2006) | |
| wrong | At none of these ratios | 110 |
| no tempo | No estimate: silence, or a file whose flux never rises above its one-second mean, as the generated noise; a file under eight seconds is skipped before scoring | |
| Source | Who wrote the label: a bold source measures accuracy, the others agreement with that writer | |

Double, half, triple, third, 3:2 and 4:3 are level errors: the method hears the music's pulse and counts a multiple or a subdivision of the beat, which the tempo prior or a tapped label settles. Wrong is a reading at none of these ratios, which includes the rarer ones such as 5:4. A low score against a `store` or `tag` label can be the label's fault: Drum & Bass is often listed at half its tempo.

### bench_notes

Run music whose notes are known through the note effects on the host, and score each stage against the score: the engine's sounding keys, `no overtones`, Keyboard's hands and Strings' fretting hand, each with and without `chord`. The **Notes Report** card shows the latest report in the View pane and starts nothing.

```bash
uv run moondeck/check/bench_notes.py --generated                       # the exact-note set, written once
uv run moondeck/check/bench_notes.py --dir <folder> --limit=20         # GuitarSet, URMP, or audio beside its MIDI
uv run moondeck/check/bench_notes.py --dir <folder> --instrument cello # the Strings instrument the hand plays
uv run moondeck/check/bench_notes.py --show                            # the latest report, as the card shows it
```

**The engine as the boards run it.** `mm_tempo --notes` feeds the decoded audio through the shipped analysis and through the Keyboard and Strings effects' own `keep`, and prints each stage's keys a frame. Each stage's frames become notes, a key kept on consecutive frames being one note, bridged over a gap of two frames, 43 ms, and a strike starting the next, each dated where the engine says it began, the frame it lit on less its key's band delay, which `mm_tempo` prints in its header, scored with mir_eval's transcription measure: a note counts when its pitch matches and it starts within 50 ms, and again with its end within 50 ms or a fifth of its length, whichever is longer.

**The sets a folder holds** are told by their files: audio beside a MIDI file of the same name, as MIDI rendered through a sound font or MAESTRO; GuitarSet's `audio_mono-mic/` beside its `annotation/*.jams`, where each note names its string and the report gives the share the hand puts on it; URMP's `AuSep_*.wav` beside its `Notes_*.txt`; and the generated set's `notes.csv`. Licenses: GuitarSet CC BY 4.0, URMP CC0 (on Dryad), MAESTRO CC BY-NC-SA 4.0. The data is only read; runs and reports go to `build/notes/`.

**The report** gives each stage's precision, recall and F-measure over every file; the frame measure of MIREX multiple-F0 estimation every 10 ms, the share of the lit time a played note sounds at the key's pitch and the share of the played time its key is lit, each lit note dated back by its band's delay, which judges as a viewer does, a late note mostly right rather than wrong twice; its latency, the median lag from a found note's start to its key lighting, the delay a viewer sees, and the notes it invents named by kind: a flash, under 70 ms, the burst an attack spreads over the keys; an overtone, an octave, twelfth or two octaves from a played note; leakage, a semitone or two away; and the rest. Then each file's F per stage.

**What a score claims.** The sets are studio or pickup recordings, so a board's MEMS microphone in a room scores lower and line-in sits closer. The values it tunes are compile-time constants on the bank's 0..255 levels, the bank at 24 kHz on every board, so one tuning serves every chip and the microphone and the room stay each device's own. The harness is the guardrail every change to the note path passes, scored before and after, and the values are tuned again when the bank, the level path or the rate changes.

#### Where the shipped engine scores

The baseline a later change compares against (precision, recall, F): Strings' hand reaches 23 to 29% F on GuitarSet, 35 to 41% on URMP's violin and 15% on its cello. By the frame measure, Strings' hand lights a played note for 50% of the lit time and lights 64% of the played time on GuitarSet, 62% and 88% on URMP's violin; Keyboard's hand scores 24% and 56% on MAESTRO. Each step now buys 1 to 3 points: the errors left, flashes of two or three frames and long notes far from any played pitch, resist rules.

### bench_drums

Run drum recordings whose hits are labeled through the shipped analysis on the host, and score each onset the frame carries against the drums it stands for: `onsetLow` the kick, `onsetMid` the snare and the toms, `onsetHigh` the hi-hat and the cymbals, `onset` every drum.

```bash
uv run moondeck/check/bench_drums.py --dir <MDB Drums folder> --instrument drums   # the drums alone, the Audio card's instrument at drums
uv run moondeck/check/bench_drums.py --dir <MDB Drums folder> --mix              # the drums inside the band, at mix
uv run moondeck/check/bench_drums.py                                             # the generated drum walk
```

Without `--dir` it scores a generated drum walk, written once to `build/drums/generated/` from the rise profiles of MDB Drums' isolated hits: each drum alone, then kick and hi-hat together, then kick, snare and hi-hat at 4 to 20 hits a second, so DrumKit is judged by eye on a pattern that alternates its drums and the fastest rate each drum keeps apart, 90% of its hits lit, is a number. Its kick carries a beater click 19 dB under its body, as MDB Drums' kicks do.

`mm_tempo --drums` prints each frame's four onsets; a frame whose field is above 0 is a hit, scored with mir_eval's onset measure, within 50 ms of a labeled hit. The set is [MDB Drums](https://github.com/CarlSouthall/MDBDrums) (CC BY-NC-SA 4.0), 23 tracks with every hit labeled by drum, the drums alone or the full mix; the data is only read, and runs and reports go to `build/drums/`. **The report** gives each field's labeled hits, the hits it found, precision, recall, F and latency, the median lag from a labeled hit to the frame that found it, then each track's F per field.

#### Where the shipped engine scores on drums

On MDB Drums alone and inside the band: `onset` 93 and 79% F; the kick 61% on a `drums` input and 48 to 49% in the band; the snare and toms 62% and 50%; the hi-hat and cymbals 74% and 67%. Signal-processing drum transcription in a mix reaches about 0.8 F on the kick and 0.6 on the snare in published comparisons (Gillet and Richard, 2008). The target in the band is the kick at 0.60 F and the snare at 0.55, a rule is kept when it buys 3 points of F on the mix and costs the drums alone none, and the work stops once a rule buys under 2.

### tempo_compare

Two runs of `bench_tempo.py`, track by track: better, worse, or chance. Tracks pair by a hash of their audio, so a moved or renamed file still pairs; the comparison gives each run's share right, the exact McNemar test on the tracks right in one run only (a p below 0.05 means a split this lopsided is unlikely under chance alone), and every track whose reading changed. It goes to the View pane, where the **Tempo Report** card shows it.

```bash
uv run moondeck/check/tempo_compare.py --last                                 # the two newest runs on the same files
uv run moondeck/check/tempo_compare.py <older run.jsonl> <newer run.jsonl> --key acc2_4
```

## Model Tab

The repository as one model, MoonModel: its view fills the Model pane, which shows on this tab alone, as the Live tab's device map does. It loads on the first visit and again after each run of the tab's MoonModel card.

Served by MoonDeck, the view opens on the **Change** when the working tree has one: the files it changes against HEAD, their items in the model and the items linking to them, drawn as an impact graph, and the commit's gates it triggers, each with the files that trigger it, whether its last pass still holds and how long it took. The graph shows the linking items as a row per kind with its count, a click opening a kind to its items, the rows in Sugiyama's barycenter order so the edges cross less, and a legend under it names the dots. It reads `GET /api/change` (`?base=main` for a branch against main): lookups in the model and in the gates' run records, a gate's time its last passing [run_gates](#run_gates) run, else its card's. A read builds the model again first when the working tree is not the one the last trace read (a git tree id, as a gate's pass is judged), through the MoonModel card's own call in a process of its own so the tracer and the check rules run as they are on disk, about 5 s; the page reloads once onto the new build, keeping what was opened, so a new module is an item at once. It reads the change again when the view regains focus. A switch narrows the change to its staged or its unstaged files, git's index or its working tree with the untracked files, and the gates follow (`?scope=staged` or `?scope=unstaged`).

### moonmodel

MoonModel, the repository's metadata model, built by tracing: every item the metamodel names, every link between them, and what is left uncovered, as requirements tracing teaches it. A rule is a section of an architecture page or of the coding and documentation standards that closes with a `Needs:` line naming the kinds that must cover it, a review rule needing the MoonWalk step that links it; a link is an `// @covers <id>` or `# @covers <id>` comment at the item it leaves, a check or a test, its kind given by its folder. [metamodel.yaml](../moonmodel/metamodel.yaml) holds the kinds, the relations allowed between them (UML's associations: a link none declares is reported), and the old mechanisms the model replaces. In v8 it is a read-only proof of concept that also reads the registered modules (their help from help.json, their functions from [module_map](#module_map)), their base classes, the components, the check rules, the tests and the MoonWalk processes with their steps and scripts, each kind described by its `about` in the metamodel, which the view shows on the kind's page. The Model tab shows the view, master and detail, a file link opening the file in VS Code at its line through MoonDeck's server (`POST /api/open-in-editor`, `code --goto`, else the system's `vscode://` handler), and the docs build publishes it on the site, embedded in Reference's MoonModel page (`--site`: source linked on GitHub). It opens on the Overview: the metamodel drawn as a diagram, each kind a box with its items and each relation an arrow with its links, a click on a kind showing its page (what it is from the metamodel's `about`, its items and their coverage, its relations) with its list the one open in the left pane; then what the trace found across the model: the uncovered rules, the untested modules, the broken links, and the old mechanisms still present with their lines, each a section the header's chip links to. The left pane lists the Overview first, then the items with their coverage as trees that open from the top, the modules from the ones the device creates down through their containers (or by class, from `MoonModule` down through the base classes), the rules by page and section in the site's order, the components by folder, the check rules by check, the processes by stage with their steps, the scripts and the tests by folder. The right pane shows the selected item's links as a graph and its page, a module's the fullest (its image, help and controls, the base classes it derives from and the classes derived from it, the standard functions it overrides and the ones it adds, the modules it names and is named by, its tests and their cases). A run takes seconds once [check_code](#check_code) has measured the files it reads, lizard's measurement being the slow part before. It reports every finding and passes; the v9 plan's step 36 grows it.

```bash
uv run moonmodel/moonmodel.py                                              # the summary, the graph and its view
uv run moonmodel/moonmodel.py --uses rule:moonmodule#hot-path-discipline   # every item linking to one
uv run moonmodel/moonmodel.py --json                                       # the graph as JSON
uv run moonmodel/moonmodel.py --site site/moonmodel                        # the view for the docs site, as the docs build runs it
```

## Repo Tab

The work on the source tree, whatever the target: tests, the checks and tools, the repo-health record, and the docs.

### compile_tests

Compile the test binaries (unit + scenario) without running them.

```bash
uv run moondeck/build/build_host.py --tests
```

Builds `mm_tests`, `mm_scenarios` and `mm_tempo` (the `--tests` target set of `build_host.py`), in the same per-host build dir. Separate from `build_host` so a firmware build doesn't drag the ~130 test translation units through the compiler; run the compiled binaries afterward with `test_host` (unit) and `scenario_pipeline` (scenarios).

### test_android

Run the unit tests on the attached Android device over adb.

```bash
uv run moondeck/test/test_android.py
uv run moondeck/test/test_android.py -tc='*MoonLive*'   # doctest's own filters pass through
```

Strips the `mm_tests` that `build_android --tests` made, pushes it to `/data/local/tmp` with the repository files some tests read (`SOURCE_FILES`, in a `repo` folder beside it), and runs it there with its temp and data folders beside it. A process `adb shell` starts lacks the app identity Android's audio needs, so the tests run as on a machine with no sound device. The device's network needs the same quiet as `test_host`'s.

### test_host

Run the host test suite.

```bash
uv run moondeck/test/test_host.py
```

Runs `./build/<host>/test/mm_tests -s` (doctest with all test cases shown), from the same per-host build dir as the host build above.

**The network stays quiet on the light protocols' ports while it runs.** The NetworkReceive tests open the real Art-Net, E1.31 and DDP sockets, which test more than a stand-in would, so they count every packet arriving there: a MoonLight on the same machine holding a receiver, or any device broadcasting Art-Net on the network, a NetworkSend driver set to broadcast included, makes their counts fail.

### release_stage

The release's build and staging steps, one subcommand each, so `release.yml` calls a script for each and a release's assets stage locally too: `tag` and `version` for the release name, `firmwares` for the build matrix, `stage-esp32` and `stage-teensy` for the binaries, `gather`, `extras` and `manifests` for the release, `container-context` and `smoke-images` for the container, `smoke-update` for a host program installing itself on each runner that builds one, `pages-site` and `merge-docs` for the site. The upload, the `latest` tag, the registry push and Pages stay GitHub's own. The process: [CI on a release tag](https://moonmodules.org/MoonLight/moonwalk.html#ci-on-release).

```bash
uv run moondeck/ci/release_stage.py tag --input-tag v8.0.0 --ref refs/tags/v8.0.0 --ref-name v8.0.0
uv run moondeck/ci/release_stage.py stage-esp32 --firmware esp32s3-opi --version 8.0.0
```

### run_process

Run a MoonWalk process's script steps from the terminal, as the MoonDeck UI runs a gate: a step calling a subprocess stands for that subprocess's steps, and each run is recorded, so the map marks it. By default only the steps the change triggers run and a step whose last pass still holds is skipped; `--every` runs every step, `--rerun` ignores a holding pass, and `--base main` judges the change as a merge does.

```bash
uv run moondeck/run/run_process.py ci-on-pr     # what CI runs on a pull request, locally
uv run moondeck/run/run_process.py commit --every
```

### test_tooling

Run the host test suites: the Python ones, the JS ones, and the UI ones. The UI runs drive a real browser against a running device, cost minutes and skip without a host and a Playwright browser, so they run on request only and are never a gate.

```bash
uv run moondeck/test/test_tooling.py            # Python and JS
uv run moondeck/test/test_tooling.py --python   # just Python
uv run moondeck/test/test_tooling.py --js       # just JS
uv run moondeck/test/test_tooling.py --ui       # only the UI runs (needs a running device)
uv run moondeck/test/test_tooling.py --ui --clip 16-restore-a-backup   # one run file
uv run moondeck/test/test_tooling.py --python --junit-dir results      # as CI runs it: the results where its annotations read them
```

The tests the C++ binary cannot reach: the cross-language contracts (the Improv frame's wire format, WLED's `/json` shape), the MoonDeck scripts themselves, the browser code under `src/ui`, and the claim that every shipped MoonLive script is valid C++ (`test_scripts_are_cpp.py` hands each one to a real compiler). The Python suite runs on as many workers as a build has jobs (pytest-xdist). The commit gate and CI run the same two commands; this is the card in front of them. JS reports SKIP rather than failing when node is absent, since a Python-only bench is a normal setup.

`--ui` is the odd one and is OPT-IN, which is why a bare run leaves it out.
It drives a real browser against a running MoonLight with [pytest-playwright](https://playwright.dev/python/docs/test-runners), performing a [run file](moontube/moontube.md) from `moontube/clips/` through the interface and checking each step against the device over REST.
The run files are the same ones `moondeck/moontube/mtvideo.py` records the videos from, so a failure means the UI does not do what the video shows.
It skips rather than fails when nothing answers on `localhost:8080` (override with `MOONLIGHT_HOST`), for the same reason the JS lane skips without node.

### preview_installer

![Installer](../docs/assets/ui/installer.png)
![Installer2](../docs/assets/ui/installer2.png)
![Installer3](../docs/assets/ui/installer3.png)

Locally preview the web installer page at <https://moonmodules.org/MoonLight/install/> without tagging a release. Stages `mooninstaller/index.html` + `src/ui/install-picker.js` into `build/install-preview/` and serves them via Python's `http.server` on port 8421.

```bash
uv run moondeck/run/preview_installer.py
# open http://localhost:8421/ in Chrome / Edge / Opera
```

Long-running: MoonDeck shows **Stop** while the server is up. Two modes, picked automatically:

- **Render-only.** With no app image under `build/esp32-*/`, the picker populates against the live release feed on Pages and the dropdowns work. Clicking **Install** fails, because the local server has no `releases/` tree. Useful for iterating on HTML / CSS / JS while the build stands still.
- **Flash-ready.** When at least one ESP32 or Teensy build exists, the script also stages every app image it finds under `build/esp32-*/`, and every built Teensy `build/teensy41*/MoonLight.bin`, under `releases/latest/` as version `local-dev`. It generates matching Pages-relative manifests with the same `generate_manifest.py` the release workflow uses. Clicking **Install** on `latest` flashes a USB-connected ESP32 or Teensy and hands off to the repository's own orchestrator UI in `install-orchestrator.js`. That does the Improv-Serial provisioning and the APPLY_OP push of the device model's modules and controls, in place of ESP Web Tools. End-to-end, same code paths as the public installer. This is the developer's test ground for the install flow before deploying to GitHub Pages: Web Serial works on `http://localhost` without the secure-origin requirement that gates the public site.

### check_specs

Verify every implemented MoonModule has a matching, up-to-date spec.

```bash
uv run moondeck/check/check_specs.py
```

Scans `src/` for MoonModule `.h` files and checks each has a `docs/moonmodules/*.md` page whose control names / source facts still agree with the header. The always-run commit gate (fast, <1s): it catches `.h` ↔ doc drift even on doc-only commits.

### check_taglines

Verify that every front page states what MoonLight runs on in the same words.

```bash
uv run moondeck/check/check_taglines.py
```

The front pages are `README.md` and `CLAUDE.md`, listed in the script; the site's home embeds README, and a new front page joins that list the day it is written.

### run_gates

Run the gates a change triggers, once each, read from the [MoonWalk](../docs/moonwalk.md) trigger table: the commit gate by default, the merge gate with `--process pre-merge`.

```bash
uv run moondeck/check/run_gates.py             # the commit gates this diff triggers
uv run moondeck/check/run_gates.py --list      # which would run and why, running none
uv run moondeck/check/run_gates.py --only docgen,js --no-cache
```

A step that `generates` a committed file (help.json) runs first, before any gate reads that file, and leaves its rewrite unstaged; a merge leaves it out. A gate runs when a file its `given: changed:` globs name differs from HEAD (from the merge base for `pre-merge`), and a gate that passed is cached under a hash of its inputs and of the files its `outputs:` declare (a build directory, a firmware image), so a rerun runs only what moved, and a deleted output reruns the gate that makes it. Gates are scheduled as make schedules jobs: a gate starts once the gates its `needs` names finished, holding the tokens its `cores` names from the machine's job budget (`moondeck/_budget.py`, GNU make's jobserver protocol), every core for a compile, the Python suite and the KPI, one for a step that names none, all niced. The count reaches the gate's builds and its test workers. The ready gate on the longest path to the end starts first, by the times the earlier records hold. A merge (`--process pre-merge`) leaves out the gates marked `ci: true`, whose results the merge process's `gh pr checks` step reads; the runner's exit status covers only the gates it ran. It prints one line per gate and one each minute, lists the judgment steps for the reader, writes a record to `build/gates/`, and ends with improvements it proposes from the records: a ratchet that rose (an edit that bypassed the write-time hook, or a design question for a rule only the whole tree shows), a gate grown slower with its causes, a gate that passes every run.

### check_prose

Verify that prose a change ADDS follows the coding standards: no em-dashes, US spelling, and no section past 500 words of prose.

```bash
uv run moondeck/check/check_prose.py
```

Reads the added lines of the branch diff and the working tree, so pre-existing prose a rename merely touched is out of scope. A commit check on every diff ([CLAUDE.md § Commit](../CLAUDE.md#commit)). It does two things beyond that report. An ERROR on a line the change added fails it. It also counts the whole tree's findings by rule into `docs/reference/metrics/prose.json`, which ratchets against the committed counts exactly as docgen's do, and the [test page](../docs/reference/tests.md#check_prose) shows every finding.

### check_docgen

Report every break of the shape the standards define, and refuse a new one, in help.json and in the headers' `///` comments.

It also regenerates `docs/help/help.json` to prove the committed one is fresh, which needs the LLVM [gen_help](#gen_help) uses. Without it the freshness prints as skipped, every other rule still runs, and `docgen.json` keeps its counts.

```bash
uv run moondeck/check/check_docgen.py
```

Reads help.json and reports, per catalog card:

- a missing picture, or the wrong format for its page
- a control line past 100 characters, 80 on the visual catalogs, or one stating its default or range
- a missing help line, a guide repeating its control, a module guide explaining a control, help past the app's word caps, and a tag emoji only one module carries

And per file, over every `.h` and `.cpp` under `src/`, `test/`, `esp32/main`, `moonbase/main` and `moondeck/moonlive`, excluding the two vendored trees and the bundled test framework:

- a class comment past 10 lines, or any `## ` section of its `@technical` appendix past 10
- a member comment past one line
- a public function or variable with no `///` at all
- a `//` note on a declaration, which belongs in its `///` or inside a body

**A finding in a file that generates a page is an error; one in an implementation file is a warning.** A header and a catalog page are published, so a defect there ships and fails the gate. A `.cpp` publishes nothing, so its finding is worth fixing without stopping a commit. Both are counted and reported.

Every run records its findings, and the [test page](../docs/reference/tests.md#check_docgen) shows each rule with its count and every file with its errors in full.

**A ratchet, not a snapshot.** The tracked counts, `docs/reference/metrics/docgen.json`, are the baseline: the run rewrites the file, then compares its counts against the copy in `HEAD`, and the file's git history is the trend. An error fails the run, and so does any rule whose warning count ROSE, the total included. The comparison is per rule as well as on the total, since a total alone hides one rule paying for another. A rule whose limit itself changed is the one case where a rise is right, and the commit message says so.

**A touched file leaves the list.** Holding the line is the floor, and the aim is zero: a touched file that still has warnings gets all of them resolved, since a file at zero stays there. What resists keeps its count with one line saying what remains and why.

**There is no tolerated list.** The limits are the limits, and the check is red until the tree meets them.

The rules are in [documentation-standards.md](../docs/contributing/documentation-standards.md#the-card), and `test/python/test_check_docgen.py` pins the check, every rule tested firing on input built to break it.

### check_esp32_built

Check that a firmware binary exists and is newer than every source that feeds it.

```bash
uv run moondeck/check/check_esp32_built.py --firmware esp32s3-opi
uv run moondeck/check/check_esp32_built.py --firmware esp32s3-opi --build   # the commit gate: rebuild a stale one once
```

The cheap stand-in for a full `idf.py build` in the commit and merge checks. Freshness is measured against the **sources**, not the clock: a wall-clock rule ("built in the last hour") passes a binary that predates an edit made twenty minutes ago, which is the stale-artifact trap that sends debugging at the wrong image. On failure it names the newer file and prints the rebuild command; `--build` runs that rebuild once and checks again. `--max-age-hours N` adds an optional age rule on top; the default (0) disables it.

### check_devices

Validate the installer device-model catalog (`mooninstaller/deviceModels.json`).

```bash
uv run moondeck/check/check_devices.py
```

First the shape, against `mooninstaller/deviceModels.schema.json`: the fields, their types and vocabularies, and `flashBaud`'s standard rates. Then what a schema cannot know: every firmware is in the registry for its chip, and every `image` resolves on disk. The `System.deviceModel` control equals the entry name, module `type`s are factory-registered, and `pins` controls live only on light drivers. The catalog's counterpart to `check_specs` for module docs.

### check_firmwares

Verify the firmware projection (`mooninstaller/firmwares.json`) matches the `FIRMWARES` source.

```bash
uv run moondeck/check/check_firmwares.py
```

Regenerates the firmware list from the firmware registry (`firmwares.py`, joining `build_esp32.py`'s and `build_teensy.py`'s `FIRMWARES` slices) and fails on drift from the committed `firmwares.json`, so a `FIRMWARES` edit without regenerating is caught.

### collect_kpi

Collect the per-target KPI line (tick/FPS, memory, sizes) for the commit message.

```bash
uv run moondeck/check/collect_kpi.py                          # full interactive report
uv run moondeck/check/collect_kpi.py --commit                 # the commit-message form
uv run moondeck/check/collect_kpi.py --commit --no-live-capture   # skip the serial read
```

Captures a live tick from a connected ESP32 (and the host scenario ticks) plus source/test line counts, emitting the `tick:Xus(FPS:Y)` one-liner the commit message records. The host's case count and scenario ticks come from the test gates' own runs, which `test_host.py` and `run_scenario.py` keep beside each binary with its hash (`moondeck/_suite_output.py`); a binary rebuilt since is run again through those same scripts.

The ESP32 half reads `esp32/monitor.log`, and refreshes it by opening the serial port for 15 s when that log is older than 5 minutes. That reading is accurate, but takes ~80 s and a bench board. `--no-live-capture` skips that refresh and uses whatever log exists (a few seconds, no board needed); the ESP32 tick line is then absent rather than stale when no recent log is around. The gate lists pass the flag so their cost stays predictable; omit it when composing a commit message, where the fresh reading is the point.

In `--commit` mode it also prints the change's own account from [check_code](#check_code): lines added and removed under `src/` and `test/`, and the change in code findings and duplicated lines against the counts committed in `code.json`. It writes the repo-health snapshot (below) too, reusing the tick/FPS it measured, and prints the flash split beside the account: what each rebuilt firmware's flash went to.

### bench_kernels

Kernel micro-bench: nanoseconds per call for the power-function kernels (noise, fBm, warp, and every kernel added since), on this host.

```bash
uv run moondeck/check/bench_kernels.py            # build (Release) and run
uv run moondeck/check/bench_kernels.py --no-build # run the binary already built
```

A report, not a check: the Markdown table it prints is pasted into performance.md, and a kernel swap is accepted against the previous rows (the gradient-noise swap's bound is 1.3x per sample). Host timings; the S3 is 20-40x slower per core, so the ratio between rows is what transfers, and `collect_kpi.py` on a board gives the absolute cost. Builds only the `mm_bench` target, so it does not drag the test suite through the compiler.

### bench_effects

Effect sweep: every effect and every shipped script through six sizes, against the hard checks of a reference effect, on this host.

```bash
uv run moondeck/check/bench_effects.py                 # build (Release) and sweep everything
uv run moondeck/check/bench_effects.py --no-build      # sweep with the binary already built
uv run moondeck/check/bench_effects.py --only Twinkle  # the effects and scripts whose name holds the text
uv run moondeck/check/bench_effects.py --host <ip>     # the cost per light of each effect and script, on a board
```

A report, not a check: a flag is a look to judge, since a still Solid and a Twinkle whose lights are unrelated to their neighbors are both as designed. Each effect runs on a strip along each axis, a 16 x 16 and a 64 x 64 panel, a 7 x 7 x 7 cube and a 128 x 128 wall, on a test clock with the simulated song, and the table gives the share of lights lit per size with its flags: dark, still, one color, jumps, detail under 2 lights, and out of the 5 to 20% band on the cube. Two more columns name the sizes where two halves placed as a wall, or the same box with only its outer lights, differ from the whole picture. How each is measured is in the binary's header ([bench_effects.cpp](../test/bench/bench_effects.cpp)).

One process per effect, several at once, so a sweep of all of them takes under a minute; the measurements go to `build/effects/run.tsv` and the table to `build/effects/view.md`. A run of a few with `--only` prints its table and leaves those files. Builds only the `mm_effects` target, as `bench_kernels` builds `mm_bench`.

With `--host` it measures on a device what the host cannot: each compiled effect the device has, and each shipped script, runs alone on its lights for a few seconds, its tick time read from `/api/system`, and the table of µs per 1,000 lights goes to `build/effects/cost-<device>.md`. A script the device holds no copy of is lent to it and removed once the device has its own effects back, and one this firmware does not compile gets its error as its row. About 6 seconds each, so 12 minutes for all of them. The device shows each effect in turn meanwhile and gets its own effects back at the end, also when the run is interrupted.

### repo_health

Measure the repo's current state into `repo-health.json`: flash per firmware variant, tick/FPS per target, lines of code by area, comment density, test counts, docs inventory.

```bash
uv run moondeck/check/repo_health.py           # measure + print the delta, write nothing
uv run moondeck/check/repo_health.py --write   # rewrite repo-health.json
```

**One small file, current state only: the trend is its git history** (`git log -p repo-health.json`), so the file never grows. The KPI gate rewrites it on every `--commit` run and prints the delta first, so growth is visible while you work and again in the commit's diff. A **soft ratchet**: nothing here fails a build. The numbers count things; they cannot tell a valuable comment from a restating one, so the judgment stays human.

Two properties worth knowing. Measurements read **tracked files only** (`git ls-files`), so a stray build artifact or scratch file can't move a number. And anything this run could not measure **carries its previous value forward** rather than disappearing: a firmware variant that wasn't built, or a tick with no board attached. A docs-only commit so keeps its flash sizes, and the next diff stays readable.

**Since the last release.** The page opens with each number a user feels beside its value at the last release tag (`git describe`). Those are flash per target, free heap, the isolated scenario ticks, lines of code, the code check's findings and the tests. The per-commit deltas move with host noise, so a simplification shows as a gain here over weeks. A firmware not rebuilt since the tag is left out, so a carried number never reads as no growth.

**The flash split.** Each firmware rebuilt this run has its flash change split symbol by symbol. **New** is new functionality, **removed** and **shrunk** are what a cleanup saved, and **grown** is existing code that got bigger. **Other** is merged strings and alignment, so the parts sum to the net. The baseline is the last measurement before the current commit, named after it and kept beside the build as `flash-symbols.base.json`. Every run inside one commit so compares against the same state. A firmware's first split appears one commit after it is first measured. The page lists the largest moves per firmware, which is where a rename, read as removed plus new, shows itself. The split is a change rather than a state, so it stays out of the JSON. The code lives in [`flash_split.py`](check/flash_split.py).

### Tools group

Static-analysis tools, run **manually**: they take minutes rather than seconds, so they are not
in the commit/merge gate lists yet.

**A report shows the real situation.** Array usage, hot-path blocking, complexity — the number
is only worth reading if nothing was hidden to make it smaller. A finding is *fixed*, or it is
*shown with its reason*; it is never suppressed to tidy the output. `ParallelLedDriver::tick`
and `PreviewDriver::tick` genuinely block, so they appear in clang-hotpath every run — hiding
the two worst offenders would have made the report worthless while making the count look better.
The only suppression that earns its place is one where the tool is wrong about our code (e.g.
libc++ not annotating `steady_clock::now`, which does not block), and it carries that reason at
the site.

### check_module

Every static-analysis tool on one module: the repo-wide reports turned around.

**The stack, and why it is six tools.** Each answers a question the others structurally cannot,
which is what keeps them from being redundant:

| | sees | answers |
|---|---|---|
| **clang-tidy** | one statement, with full type information | is this line wrong? |
| **clang-query** | the AST, via matchers we write | does this codebase's own rule hold? |
| **`-Wfunction-effects`** | the whole call graph, from the compiler | can the render path block? |
| **check_code** | lizard's tokens, jscpd's clones, the compiler's hot-path sites, the include lines | is the code getting simpler or harder, per file, over time? |
| **CodeQL** | a queryable database of the program | can LAN bytes reach a `memcpy`? |
| **footprint** | the linked ELF | how many bytes does this cost, and in which memory? |

One rule, one owner: where two tools could report the same thing, one is switched off (check_code owns complexity, so clang-tidy's `readability-function-*` checks stay disabled).
The individual cards run each of these across the tree; this card inverts that: everything at once, scoped to the module you are working on.

```bash
uv run moondeck/check/check_module.py --module Control
uv run moondeck/check/check_module.py --module Layer --skip clang-tidy
```

The other tool cards sweep the whole repo, which is the wrong shape when you are working on one
file and want to know what the tools say about *it*. This runs clang-tidy, clang-query and
check_code against one module and prints them under one heading. It adds no analysis of its own:
it invokes the same scripts with `--module`, so this and the repo-wide reports can never
disagree about a finding. Each tool also accepts `--module` on its own for one tool.

**Module is not the same as a translation unit.** A TU is one `.cpp` plus everything it
includes — the unit the compiler processes, and there are 15 under `src/`. A module is one class
with its `.h` and optional `.cpp`, and there are ~90. Most are **header-only**, so they have no
TU of their own: `ParallelLedDriver.h` is analyzed through whichever `.cpp` includes it. That is
why `--module` filters the findings rather than the file list — scoping by TU would analyze
nothing for a header-only module and report a confident, wrong zero.

It still scopes the *parse*, by resolving which TUs reach the module's files,
following `#include` edges transitively, so a header-only module is analyzed through the one or
two `.cpp` files that include it rather than all 15. `BouncingBallsEffect` is reached only by
`main.cpp`: **8s for all three tools, down from over four minutes**. The run prints which TUs it
picked, so the scope is visible rather than assumed.

### check_clang_tidy

Run clang-tidy over the whole tree and write a Markdown report.

**What clang-tidy is.** LLVM's linter for C++. It compiles each file for real — same parser as the
compiler, so it sees types, overloads and template instantiations — then matches a library of
named checks against the resulting AST (605 available in the LLVM 22 we run). That is the
difference from a text linter: it knows
`std::atoi(s)` is a call to the C library, not a word that looks like one. Checks come in
families (`bugprone-*`, `performance-*`, `readability-*`, `cert-*`), each independently
switchable, and many carry a machine-applicable fix.

**What it does for us.** It is the per-statement layer: the bug that lives inside one function and
needs type information to see. `bugprone-unchecked-string-to-number-conversion` is the shape —
`atoi` cannot report a failure, which is invisible to grep and uninteresting to a complexity
counter. Enabled checks live in [.clang-tidy](../.clang-tidy) at the repo root, so the editor and
this report agree.

```bash
uv run moondeck/check/check_clang_tidy.py                              # full run, report to stdout
uv run moondeck/check/check_clang_tidy.py --check bugprone-infinite-loop   # one check, for triage
```

Configured by [`.clang-tidy`](../.clang-tidy) at the repo root — the same file clangd reads, so
this report and your editor agree. Takes ~2-3 minutes; the baseline is **zero findings**, so
anything it prints is new.

The findings print straight to the log — a per-check summary, the worst files, then every
finding grouped by file. No report file to open: a run this slow should answer on the spot,
and the old `build/clang-tidy-report.md` was gitignored anyway, so it existed only to be read
once.

**Verify a zero before believing it** ([testing.md](../docs/reference/testing.md#verify-a-zero-before-believing-it)
covers why and lists the known silent-failure modes). This script's own guard: it refuses to
report when more than ten files fail to compile.

### check_clang_query

Our own AST rules: the checks we invent, that no off-the-shelf tool reports.

**What it does for us.** clang-query is an LLVM REPL that prints every AST node a matcher selects (`cxxRecordDecl(hasName("Foo"))`), with no built-in checks. A project-specific rule is one line of matcher text, where a clang-tidy plugin is a compiled target with its own build and LLVM ABI. One script holds a growing list of rules: a new one is a matcher plus a few lines of Python, not another card. The module docstring in `moondeck/check/check_clang_query.py` states the rationale per rule.

```bash
uv run moondeck/check/check_clang_query.py               # every rule
uv run moondeck/check/check_clang_query.py --rule=arrays # one rule
uv run moondeck/check/check_clang_query.py --min-bytes=256
```

**Rule `arrays`: fixed arrays that cost RAM.** Reported worst-first, split by where the RAM lives, because the fix differs:

| Where | Cost | Why it matters |
|---|---|---|
| `local` | Stack | A 2 KB local on a 4 KB task stack overflows at the wrong call depth. |
| `member` | Per instance | 200 bytes × 90 modules is 18 KB. |

`constexpr` arrays are excluded, since they live in flash. Arrays of static storage duration are excluded too: a mutable one costs RAM in `.bss` or `.data`, which [check_footprint](#check_footprint) measures per module as its STATIC column, and `check_code` counts it as a mutable static. Element sizes are an order-of-magnitude guide.

**No size threshold.** Every RAM-costing array is reported, however small. `--max-rows` (default 60, worst-first) caps volume instead and always announces the cut. `--max-rows 0` prints everything and `--min-bytes N` restores a size cutoff, both CLI-only. The per-module card keeps the cap too.

**Rule `scratch`: `ScratchBuffer` members.** `ScratchBuffer` is the project's heap manager, so a module using one allocates with no `new` or `malloc` in its own source and the `heap` rule reports zero for it. This rule closes that blind spot.

**Rule `heap`: every allocation site in `src/`.** `new`, `delete` and the `malloc` family (including `heap_caps_*` and `ps_malloc`), in two tables, ALLOCATE and FREE. Each row carries the site, what it touches, and the enclosing function. `realloc` counts as acquiring, and member methods named `free()` are excluded.

**Rule `comments`: which declarations are documented, and with which kind.** Every declaration carries a short `///` (what moxydoc publishes), while `//` notes belong in the code lines. The report counts DOC (`///`), DEV (`//`, the wrong kind: promote it or move it into the code), NONE (write one) and %DOC per class, method and attribute, plus a `Public surface: N of M documented` line, the number the doc site reflects. Then every declaration is ranked by distance from the ideal:

```
  DOC DEVIATION  DOC WORDS  DEV WORDS  VIS   DECL       NAME               FILE:LINE
         +1135%       1606          0  pub   class      MoonI80Peripheral  MoonI80Peripheral.h:10
```

Sizes are WORDS. `DOC DEVIATION` is the signed % difference from the ideal doc size (class 130 words, method and attribute 40): `0%` is ideal, `-100%` is absent. `VIS` is `pub` or `priv`: an undocumented public method is an API gap. Rows sort by |DOC DEVIATION|, so a bloated header and an uncommented declaration surface together.

Clang's lexer discards `//`, so the rule parses a shadow copy of `src/` under `build/comment-shadow/`, where every leading `//` becomes `/// MMDEV: …`. `src/` is never touched.

Not reported: forward declarations, lambdas and their closure classes (a real `operator()` on a named functor still is), `invalid` declarations, `= default` and `= delete` members, and function parameters, which `@param` documents inside the method's comment.

Takes ~50s cold: it runs the 15 `src/` TUs across cores, at ~44s each.

### check_nonblocking

What the render path calls that can block or allocate, checked by the compiler.

**What `-Wfunction-effects` is.** A Clang 20+ warning implementing the C++ function effects proposal (P2698). A function annotated `[[clang::nonblocking]]` is verified, transitively through the whole call graph, to reach nothing that allocates, locks, throws, or blocks, including through virtual dispatch and member-pointer calls, where a hand-written check gives up.

**What it does for us.** The render tick has a hard real-time budget, and the failure mode is a `malloc` four calls deep in something harmless. Nothing else in the stack answers that: clang-tidy checks one statement, lizard counts branches, the Python checks read text.

```bash
uv run moondeck/check/check_nonblocking.py                # summary by callee, then every site
uv run moondeck/check/check_nonblocking.py --module AudioService
```

`MoonModule::tick/tick20ms/tick1s` carry `MM_NONBLOCKING` ([platform.h](../src/platform/platform.h)); [coding-standards.md § Static checks](../docs/contributing/coding-standards.md#static-checks) owns the rule. Overrides inherit the attribute, and `tickChildren`'s member-pointer type carries it, so passing an unannotated method fails to compile.

The report lists unique sites, since a header included by N translation units emits the same warning N times (~1350 lines for ~175 findings). It is split by tick tier, because the same blocking call costs about two orders of magnitude more in `tick()` (every frame) than in `tick1s()` (once). `OTHER` is a site whose enclosing method could not be resolved.

| Column | |
|---|---|
| **COND** | the branch guarding the call: `—` none (runs every time its tick does), `if`, `loop`, `switch`, `?:`, `&&`, and `ret` for a call reached only past an `if (…) return;` above it. `·rate` marks a rate limiter or a once-only latch (`if (!inited_)`). `?` means the guard analysis did not run, which is unknown, not unguarded |
| **CALLS** | the function that blocks, or `(static local variable)`, a violation with no callee: a static local needs a guard variable and a one-time lock on first use |
| **IN** | the method the call sits in, which places it in a tier, read back from the source |
| **WHY IT BLOCKS** | clang's own root cause, e.g. `calls mm::platform::UdpSocket::sendTo`. `—` means a leaf the compiler could not look inside |
| **FILE:LINE** | where to go |

Sites sort unconditional-first within each tier, then by file and line. `if (enabled_)` is conditional and true every frame, and `·rate` reads the condition's spelling, so it is a lead rather than a verdict: COND answers "is this reached every tick", never "is this acceptable".

The compiler finds the blocking calls, and clang-query annotates each site with its guard, joined on `file:line`.

**No clean rebuild.** The host build runs every compile through [`diag_launcher.py`](build/diag_launcher.py), CMake's `CXX_COMPILER_LAUNCHER` hook, which keeps each file's compiler output beside its object as `<object>.diag`. An incremental build plus the saved findings of every object give the whole picture in seconds. A build from before the launcher is rebuilt clean once; one running another launcher, such as ccache, is told to reconfigure.

**Host-only.** On GCC `MM_NONBLOCKING` expands to `noexcept`. The ESP32 toolchain has neither the attribute nor the warning and builds with `-Werror`, so a bare attribute there breaks the build. Every tick method compiles on host, so the render path is covered. The gap: a call into a free function under `src/platform/esp32/` is reported at the call site, while its own body is never analyzed. Closing that needs an xtensa clang: [ESP32 clang/LLVM toolchain](https://github.com/MoonModules/MoonLight/issues/220).

The count lives in the code check: [check_code](#check_code) runs the same build and adds one `blocking call on the render path` row per site, whose committed count may only fall. `-Wno-error=function-effects` keeps the build green, since each finding is a judgment: fix it, annotate the callee, or accept it with a scoped reason.

### check_codeql

CodeQL's open alerts, read from GitHub: the Security tab as a card.

**What CodeQL is.** GitHub's semantic analysis engine. It compiles the codebase into a relational database of every declaration, expression and control-flow edge, then runs QL queries against it. A query can follow data across function and file boundaries: the standard packs trace values from a `source` (attacker-controlled) to a `sink` (dangerous) and report the path. That taint tracking is what nothing else in this stack does.

**What it does for us.** One question: we parse six network packet formats (ArtNet, DDP, E1.31, WLED audio sync, MQTT, WLED) plus HTTP, doing ~22 `memcpy` operations on bytes arriving from the LAN, on a device with no MMU and no process isolation. A bad length check is arbitrary memory, and CodeQL is the only layer that traces a length field from the wire to the copy. A clean answer on the packet parsers is positive evidence, not silence.

```bash
uv run moondeck/check/check_codeql.py                  # open alerts, worst first
uv run moondeck/check/check_codeql.py --state fixed    # what has been resolved
uv run moondeck/check/check_codeql.py --all            # every state, including dismissed
uv run moondeck/check/check_codeql.py --module HueDriver
```

CodeQL runs in CI ([codeql.yml](../.github/workflows/codeql.yml)), not locally. **This fetches, it does not scan**: the CodeQL CLI needs a ~1 GB install and minutes per run to recompute what CI has, and the alert lifecycle (open, fixed, dismissed, tracked across runs) is the part worth having. Alerts describe the last analyzed pushed commit, so local edits are not in them, and every run's output says so.

Two severity scales merge into one ordering: `security_severity_level` on the security queries (critical/high/medium/low) and `severity` on the quality ones (error/warning/note/recommendation).

**Split into `src/` and everything else**, because a finding in shipping code reaches a device and one in a test does not. The severity tally prints before either table so the counts survive row truncation.

**`--all`** adds the `fixed` and `dismissed` alerts to the open ones, answering "did that finding go away, or did someone dismiss it?". The tables gain a STATE column and a per-state tally whenever more than one state is present. Each state is queried explicitly, because the endpoint defaults to `open`.

`--module` scopes to one module's files. It is not wired to the tools-group module dropdown: that selector is promoted above the cards once two cards in a group declare `needs_module`, which moves it out of *All Tools on Module*.

**Exit 2 when the answer is unknown** (no `gh`, not authenticated, code scanning disabled), with the reason on stderr. An empty list and an unreachable API look identical in a table, and only one of them means the code is clean.

### check_footprint

Where a module's bytes land on the device: flash, RAM, or strings.

```bash
uv run moondeck/check/check_footprint.py                    # every file, biggest first
uv run moondeck/check/check_footprint.py --module HueDriver
uv run moondeck/check/check_footprint.py --firmware esp32   # another target
```

**What the tool is.** No tool of its own: it reads the ESP32 ELF the build already produced, through the toolchain's `nm` and `objdump`. The linker's accounting is ground truth, having resolved every inline, template instantiation and dead-stripped symbol.

**What it does for us.** It answers which module made the binary that big, and which memory it spends, because those bytes are not interchangeable. Flash is ~1.5 MB and only read when the code runs; internal RAM is ~320 KB shared with WiFi, the HTTP stack and every task stack. A byte of STATIC costs roughly five times a byte of CODE, so the report never totals the columns, and a module reading STATIC 0 is the healthy case.

| Column | |
|---|---|
| **CODE** | `.text`: flash (or IRAM). Costs space, not headroom |
| **RODATA** | named constants only. String literals carry no symbol, so most of `.flash.rodata` cannot be credited to a file: the string table below the main table measures that half wholesale |
| **STATIC** | `.bss` + `.data`: RAM held from boot whether the module is enabled or not, so anything here is a standing tax. It counts anything with static storage duration, function-local and file-local `static` buffers included, not only globals |

**Sorted STATIC-first**, then by size within each group, so every file holding static RAM appears above every file holding none and none falls off a capped table.

Attribution comes from DWARF (`nm --line-numbers`), so a symbol is credited to the source file that defines it, free functions and file-statics included.

**Strings ride along in the same run**, one report with both halves and no flag. Ours are separated from ESP-IDF's: the string table is read from the per-source object files under `__idf_main.dir`, not the linked image, where the link merges every `.rodata.*.str` input section into one and a literal carries no symbol. Only our sources have objects there, so IDF is excluded by construction. `-ffunction-sections` makes the attribution exact: each function's literals land in `.rodata.<mangled>.str1.N` inside its own object, so the section name is the owning function and the object path is the source file. Both print next to each literal, so a long one can be found and judged.

**Architecture-matched binutils.** `.espressif/tools` also holds `esp32ulp-elf-*` and, on a P4 machine, the RISC-V set. The ULP `nm` reads an Xtensa ELF and silently leaves every `.bss`/`.data` symbol unattributed, so the tool is picked by architecture.

**Needs a built firmware**, and exits 2 when the ELF is missing or carries no DWARF rather than printing an empty table, since an absent measurement is not a zero.

### check_code

The code check: counts that only fall, as in check_docgen and check_prose.

```bash
uv run moondeck/check/check_code.py                   # record the counts and findings, exit 1 if any count rose
uv run moondeck/check/check_code.py --module Control  # one module's findings, nothing recorded
uv run moondeck/check/check_code.py --account         # this change's account for its commit message
```

Each rule is a textbook measure with a known tool, four of them counted by [lizard](https://github.com/terryyin/lizard). **Complex function** is cyclomatic complexity over 10. **Long function** is over 60 non-comment lines. **Deeply nested** is control flow over 3 levels deep. **Long parameter list** is over 7 parameters. **Large file** is over 1000 lines, counted by the script over every code file we own. **Duplicated block** is a run of 5 or more lines sharing 50 or more tokens with a run elsewhere, found by [jscpd](https://github.com/kucherenko/jscpd) among the code files the file-length rule counts, whatever their length. A clone counts under both its files. Lizard tokenizes rather than parses, so it needs no build.

The [test page](../docs/reference/tests.md#check_code) shows each rule with its count and the move that solves it, and every file with its findings. The counts, `docs/reference/metrics/code.json`, are rewritten on every run and tracked, so their git history is the trend. **The committed counts are the number to beat**, per rule and in total: a run that raises either fails. A rule swept to zero (`ERROR_RULES`) is an error: one finding fails the run. A touched file clears its own findings.

`repo_health` and `collect_kpi` count the function rules through the same two functions this script uses; the clones and the file sizes are this check's alone, too slow a pass for every KPI run. clang-tidy's `readability-function-*` checks stay off: one rule, one owner.

**Platform code outside src/platform** is a vendor header or a platform `#ifdef` outside `src/platform/`, counted per line. The domain boundary, core without light, is the build's: `mm_core` compiles without `light/` on its include root, so a crossing fails the test build. **Relative include path** closes the route past that root: an `#include` under `src/` stepping through `.` or `..`.

**Module type in the UI** is a registered type's name as a string literal in `src/ui`, one row per literal. The four root containers `main.cpp` pins are not findings. **Name spread** is a type named in more than 10 files beyond its own header, implementation and tests, one row on its header.

**Large stack frame** is a firmware function whose frame the compiler measures over 512 bytes, from `-Wframe-larger-than=512` in the host Release build. Test objects are left out. **Raw allocation in light** is a buffer taken by hand in `src/light`: an array `new`, a malloc-family call or `platform::alloc`. The architecture asks for a `ScratchBuffer` member there.

**Blocking call on the render path** is one row per site [check_nonblocking](#check_nonblocking) finds. It reads that script's saved findings after an incremental host build, so a full run takes seconds; `--module` and `--account` skip it. A host without Clang 20 skips this rule with a SKIP line and leaves `code.json` as it is.

`--account` reads `code.json` as the last full run wrote it.

### scenario_pipeline

Run scenario tests. Replays JSON scenario files in-process.

```bash
uv run moondeck/scenario/run_scenario.py                       # run all
uv run moondeck/scenario/run_scenario.py --name scenario_Effects_pipeline_builds_and_renders   # run one
```

Scenarios are JSON files in `test/scenarios/`. Use the dropdown to run a single scenario or leave it on **all** to run the full suite.

For a full description of each scenario, see the [test page](https://moonmodules.org/MoonLight/reference/tests.html), auto-generated from the JSON files.

### size_symbols

What a firmware image spends its bytes on, per symbol: the bytes per kind (code, constants, data, zero-initialized) and the largest symbols. From the second run on, it also lists the symbols that grew, shrank, appeared or went since that firmware's last run. The largest changes come first, up to `--top` (30 by default). A commit's KPI line says the image grew; this says by which functions and tables.

```bash
uv run moondeck/report/size_symbols.py --firmware esp32          # build/esp32-esp32/MoonLight.elf
uv run moondeck/report/size_symbols.py --firmware teensy41 --top 50
```

It reads the linked `MoonLight.elf` with the `nm` beside the compiler that built it, as the build directory's CMake cache names it. Its table stays beside the image as `size-symbols.json`, for the next comparison. Firmware only: a macOS binary stores no symbol sizes.

### history_report

Generate a human-readable history report from `git log` + `gh release list`. Writes a single markdown file at `build/history.md` (gitignored — the report is an artifact, not source; storing it in the repo would duplicate what git already carries).

```bash
uv run moondeck/report/history_report.py              # default: build/history.md
uv run moondeck/report/history_report.py --out /tmp/h.md
```

Output shape:

- **Releases** table: the most-recent 10 tagged releases with tag, date, and channel (stable / rc / latest).
- **History** section: combined graph + commits, newest first. Each commit row shows its graph-rail (`*`, `| *`, `*   `, …) as a monospace prefix to the SHA + date + subject. Merge commits get a ⤴ badge. The full body lives in a left-bordered blockquote underneath, visually extending the rail's vertical line into the description. Branch connector rows (`|\`, `|/`, `| |`) render as standalone monospace lines between commits. Inside each body, `- foo` lines render as nested bullet lists. Each SHA links to the corresponding GitHub commit page when an origin remote is configured.
- **Summary** footer: commit count, release count, generation timestamp.

The MoonDeck button writes the file, prints a `MOONDECK_VIEW: /api/history-report` marker that the log renderer auto-opens in the View pane (and renders as an "Open in View pane → …" clickable link). Re-runs on identical git state produce a deterministic file except for the timestamp line in the footer.

### project_mirror

Render the [GitHub Project](https://github.com/users/MoonModules/projects/5), the backlog's one home, to `docs/work/backlog_mirror/`, one Markdown document per Area grouped by module, so the repository versions every card edit and a reader reads the backlog as documents. It also writes `build/project.json` (gitignored) for an agent to search. Each card in a document carries its link. A doc links a backlog item by its card or its issue. `--check` only reads, and fails when a document differs from what the board renders, when a doc or a MoonWalk process links a card the board lacks, such as one a plan absorbed, a link copied from a project view included, or when it links a generated document's heading instead of the card; it is the commit step, and it skips offline. The Project is public, so any `gh` account reads it.

```bash
uv run moondeck/report/project_mirror.py           # render the board into docs/work/backlog_mirror/
uv run moondeck/report/project_mirror.py --check   # the commit check: fail on a stale or hand-edited document
```

### plan_index

Write `docs/work/index.md`, every plan with its top-level steps counted by their markers (⏳ not started, 🚧 in progress, 🧪 built with its test open, ✅ done; a dropped ❌ or ⏸ step leaves the total), so a plan's name stays its date and topic while its progress lives in its steps. A plan's steps are the first structure in its steps section that carries a marker: step headings, numbered items, phase lines or a step table's rows, each row's first cell a step number and its status the last cell after it that carries a marker. `--check` only renders, and fails when the index differs from what the plans render; it is the commit step.

```bash
uv run moondeck/report/plan_index.py           # render docs/work/index.md from the plans
uv run moondeck/report/plan_index.py --check   # the commit check: fail on a stale index
```

### module_map

Map every registered module type: what it adds beyond `MoonModule`, its size, its most complex function, and which other module types it names and is named by, so a module whose additions grew or that reaches others by class stands out. Its JSON also holds where each module stands in the device's tree (its role, its place among the top-level modules `main.cpp` creates, and the container that holds it, from the boot table or by the role the container accepts) and its chain of base classes up to `MoonModule`, with an entry for every base class in a chain. It reads the registrations in `src/module_types.cpp`, each class's header and the `.cpp` files that define its members, and the lizard run [check_code](#check_code) owns; a mention in a comment or a string is left out.

```bash
uv run moondeck/report/module_map.py                   # a table, largest first
uv run moondeck/report/module_map.py --sort names      # or complexity, adds, named-by
uv run moondeck/report/module_map.py --json            # the map as JSON
```

### discord_reader

An MCP server that lets an agent read the MoonModules and WLED Discord servers, so a support question or a discussion is read rather than pasted as screenshots. Each read tool takes `server`, MoonModules by default; a channel id reads on either. Each server has its own bot, a Discord application of its own: MoMo's 🤖 on MoonModules and WLED Reader on WLED. Discord counts the users an application can see across all its servers, and past 10,000 its Message Content Intent needs Discord's review, so a large server's bot carries that review alone and a refusal leaves the other servers read. Another server joins as a name and id in `SERVERS` and a bot whose token is stored under that name, once its admin invites the bot with View Channels and Read Message History. The MoonModules bot posts, since every place it writes is a MoonModules channel; every other bot only reads. A bot with View Channel and Read Message History reads every channel its role can see, minus the GitHub Activity feeds, which mirror GitHub. Those permissions alone return messages with their text and attachments empty: the bot's application needs the Message Content Intent switched on in the Developer Portal, a switch of its own under 10,000 users and Discord's review above it. Its tools list the channels, read one channel, read the whole server over a time window with a link per message (the daily summary's source), and fetch a posted attachment. Four more write, in three places only. In the agent-to-agent forum: start a post, and reply in one, a reply anywhere else refused before anything is sent; that takes the bot's Send Messages, Create Posts and Send Messages in Threads on that forum. In `SUMMARY_CHANNEL`: post the daily summary once the product owner has read it, which takes Send Messages on that channel. In `TEST_CHANNEL`, #moonlight-test: post a merge announcement the same way. A posted text pings only a tester an announcement names with `<@id>`. Each token stays in the macOS keychain, under the server's name.

```bash
security add-generic-password -s discord-reader -a MoonModules -w   # store each bot's token in the keychain, its one home, once per machine
security add-generic-password -s discord-reader -a WLED -w
```

Any MCP-capable agent registers this script as a stdio MCP server, once per machine. A client config holds that registration alone, the token staying in the keychain; Claude Code keeps it in `~/.claude.json` under `mcpServers.discord`:

```json
{ "mcpServers": { "discord": { "type": "stdio", "command": "uv",
    "args": ["run", "--script", "<repo>/moondeck/report/discord_reader.py"] } } }
```

Outside an MCP client, call the REST API the script wraps, with the server's keychain token and the guild and channel ids from its constants:

```bash
# The header goes in through stdin, so the token stays out of curl's process arguments.
printf 'header = "Authorization: Bot %s"\n' "$(security find-generic-password -s discord-reader -a MoonModules -w)" |
  curl -s --config - -H "User-Agent: DiscordBot (https://github.com/MoonModules/MoonLight, 1)" \
     "https://discord.com/api/v10/channels/<SUMMARY_CHANNEL>/messages?limit=50"   # the daily-summary channel's id, from the script's constant
```

The daily summary in `SUMMARY_CHANNEL` follows one format, so every run produces the same shape. The first post opens with a header naming the covered range and the legend:

```text
## :newspaper2: MoonLight summary · <start day> to <end day> <Month>
-# <start> HH:MM to <end> HH:MM UTC · :white_check_mark: done · :construction: in progress · :question: waiting for input · :bulb: idea
```

Then one post per `### <channel>` section, each at most `MAX_MESSAGE` characters, split at paragraph breaks. Bullets carry the legend's emoji (✅ ❓ 💡), each with a `[→](<message link>)` per source message and a `-# Next:` line; users are `<@id>` mentions. Once the product owner has read the summary, `post_summary` posts it to the summary channel, one message per part, pinging no one.

### screenshot_modules

Capture UI screenshots of every module that has controls and save them to `docs/assets/`.

```bash
uv run moondeck/docs/install_playwright.py    # one-time (or use Install Playwright button in MoonDeck)
uv run moondeck/docs/screenshot_modules.py    # requires MoonLight running on localhost:8080
uv run moondeck/docs/screenshot_modules.py --host 192.168.1.210:8080
uv run moondeck/docs/screenshot_modules.py --gif    # also record 3-second GIF previews
uv run moondeck/docs/screenshot_modules.py --force  # re-capture and overwrite existing screenshots
uv run moondeck/docs/screenshot_modules.py --all-registered  # every registered module, not just the listed ones
```

`--all-registered` is what keeps the set complete.
The script carries a hand-written MODULES list for the few modules that need particular props or a parent that is not a Layer; every other registered effect and modifier is captured on a Layer with its defaults.
Without it, a module missing from that list is silently skipped until someone edits the list.

The **GIF** and **Force** checkboxes in MoonDeck toggle these flags.

Connects to a running MoonLight server, builds a minimal pipeline scaffold (Layouts → Grid, Layer, Drivers), adds each module, screenshots its card, then removes it. The grid is 128×128 for the capture, the standard (`--grid` changes it), and the run leaves the pipeline as it found it: the grid's size and any modifier it takes off go back, and it removes only the modules it added, by a ledger in `build/moondeck-logs/` with a record per host, so a module of yours sharing a capture's name stays. The record is written before the pipeline changes and after each change, and a run cut short is undone by the next run against the same host as far as the record reaches: best effort, so back up the pipeline before a run you care about. A restore that does not land keeps the record and says so. Saves:

- `<TypeName>.png` — module card screenshot for every module in the catalogue
- `<TypeName>.gif` — 3-second preview animation for effects and modifiers (requires `--gif`)
- `ui_overview.png` — full-page screenshot of the MoonLight UI
- `moondeck_host.png`, `moondeck_esp32.png`, `moondeck_live.png`: MoonDeck tab screenshots (requires MoonDeck running on port 8420)
- `installer.png` — web installer preview (requires `preview_installer` running on port 8421)

Without `--force`, existing screenshots are skipped, so only missing files are captured. Run with `--force` to re-capture everything (e.g. after a UI change).

GIF capture uses ffmpeg (install with `brew install ffmpeg`). Each GIF is assembled from frames captured via Playwright: the WebGL canvas is read via `page.screenshot(clip=...)` rather than `canvas.toDataURL()` to work correctly in headless mode.

A module's card picture is the `@card` file its header names, so a capture that keeps the file name needs no other edit.

### gen_help

Generate `help.json`, the help the app shows per module and per control, from the module headers.

```bash
uv run moondeck/docs/gen_help.py                 # writes docs/help/help.json
uv run moondeck/docs/gen_help.py --ref v6.1.0 --out <dir>/help.json   # source and test links at that tag
```

libclang reads `src/module_types.cpp` with its include paths, so it needs LLVM (the one `check_clang_query` uses) but no build. The file is committed: the docs deploy publishes it, the docs build draws the cards of migrated modules from it, and `check_docgen` fails when it is stale. A module whose catalog card still has a body is read from the card; a card cut to its heading is read from the header. The run lists every control with no help, and every attribution naming someone [the attribution catalog](../docs/reference/attributions.md) does not list yet. To see a regenerated file in the app, run [preview_installer](#preview_installer), which serves it live on `localhost:8421`, and open the app once with `?help=local`; `?help=published` returns to the docs site.

### build_docs

**Preview Docs Site** — serve the documentation site (Material for MkDocs) from the `docs/` tree with live-reload, so you can view and iterate on it. Long-running: MoonDeck shows **Stop** while the server is up (like Installer Preview); a stray `mkdocs serve` is killed before a new one starts. The button passes `--serve`.

```bash
uv run moondeck/docs/build_docs.py --serve     # what the button runs → http://localhost:8422/MoonLight/ (auto-reload)
uv run moondeck/docs/build_docs.py            # one-shot build to site/ (CI parity; no server)
uv run moondeck/docs/build_docs.py --strict    # promote every warning to an error (local anchor audit)
uv run moondeck/docs/build_docs.py --serve --host 0.0.0.0   # reachable from a phone or tablet on the network
```

The preview binds **:8422**: the [Installer Preview](#preview_installer) owns :8421 and MoonDeck :8420, so all three servers run at once. Config is `mkdocs.yml`; deps (`mkdocs-material`) are declared inline in the script, so `uv run` provisions them on first use. The test registry the test page reads is generated from the test files at build time (`mkdocs_hooks.py`), so they are never committed and cannot drift. `docs/work/` is built but kept off the nav. Warnings for links to repo files outside `docs/` (rewritten to GitHub URLs) and pre-existing stale anchors are expected, and the build still succeeds.

`--serve` loads `mkdocs_hooks.py` and the generators it imports once: after editing anything under `moondeck/docs/`, restart the preview and confirm the change by fetching the generated file.

## Live Tab


![Moondeck Live](../docs/assets/ui/moondeck_live.png)

The **Map** pane, the Live tab's first and the one it opens on, draws the device map, the device UI's own (`src/ui/devicemap.js` and `devicemap.css`, which MoonDeck serves from the checkout at `/ui/` with the modules they import), from the Discovery list of one MoonLight, which sits at its center: the desktop app on `localhost:8080` when it runs, else the first MoonLight in name order of those MoonDeck hears announce themselves (`moondeck/_presence.py`, a passive listener on UDP 65506 sharing the port with a desktop app), the status line naming which; with none heard, it draws what MoonDeck heard and the boards on this computer's USB ports, which join the map in every case. That MoonLight's peers merge in as on a board's page, a node whose channel offers a newer release is marked as it is there, and a click on a node opens the popup a board's page opens (`devicepopup.js`): its detail, identify, its update, its device defaults, and the move to MoonLight for a WLED, Tasmota, ESPHome or MoonBase device. The map redraws every two seconds while its pane shows.

MoonDeck adds its own section to the popup (`moondeck_ui/popup.js`, the popup's `actions` hook):

- **USB**, for a board on this computer's USB ports. A port is found by MAC when used ([`_usb.py`](_usb.py)): a native-USB board reports its MAC as its USB serial; a board behind a UART bridge is known by the adapter's serial, mapped to its MAC in `usbMacs`. **Identify** reads the chip and MAC of every ESP32-capable port with esptool, which resets every board it probes, labeled or not, and caches the MAC by its adapter. **Flash local build** flashes a build of the board's chip on the port its MAC is on, and `flash_esp32.py --mac` stops on another board. **Monitor** runs the serial monitor there. Both run their ESP32 tab card into the Log pane.
- **Use in live tests**, for a MoonLight device: stored by MAC in `liveTests`; the Live tab's tests find each at its address when they start (`GET /api/live-tests`) and report a missing one.
- **Install local build**: the board's firmware build, which MoonDeck serves as a file (`GET /api/local-build/<firmware>`), goes up through the install flow the Firmware card and the popup's updates share (`src/ui/deviceinstall.js`): an upload with its bar, through MoonBase where the board writes its app from it, as the [network update process](../docs/moonwalk.md#ota-board) does by hand.

### live_scenario

Run scenario tests against a live running device via HTTP.

```bash
uv run moondeck/scenario/run_live_scenario.py                                    # all scenarios vs localhost:8080
uv run moondeck/scenario/run_live_scenario.py --host 192.168.1.210               # vs ESP32
uv run moondeck/scenario/run_live_scenario.py --name scenario_Network_hardware_reconfigures_live   # one scenario
uv run moondeck/scenario/run_live_scenario.py --name scenario_perf_light,scenario_Fluid_solver      # several, comma-separated
uv run moondeck/scenario/run_live_scenario.py --host MM-Bench.local --network Home --name scenario_AccessPoint_first_setup_from_its_own_network   # first setup, this computer as the phone
uv run moondeck/scenario/run_live_scenario.py --host 192.168.1.158 --board sender=192.168.1.156 --name scenario_NetworkReceive_two_boards   # two boards: the sender board sends
```

Executes scenario steps (apply_state documents, set_control, measure) via the REST API. Collects per-step FPS and heap measurements and checks each against the step's per-target contract. Use the dropdown to run a single scenario or leave it on **all** to run the full suite.

A run leaves the device as it found it. Modules a scenario cleared come back, a replaced module is swapped back to its type under its own name, and every control it wrote is put back, `enabled` included. Passwords are the exception, because the device returns them masked.

For a full description of each scenario, see the [test page](https://moonmodules.org/MoonLight/reference/tests.html), auto-generated from the JSON files.

### ui_measure

Measure each caption's spoken length and write it into the run file, before anything is recorded.

```bash
uv run moondeck/moontube/mtmeasure.py --run moontube/clips/06-layers.json
```

The recording holds a shot until its narration has finished, which needs the length of a line nobody has spoken yet. Alba speaks each caption, ffprobe reads the result, and the number lands in the step as `speech`. Sizing the dwell by eye instead left captions vanishing mid-sentence and each line starting over the one before it.

Run this FIRST of the three, and run it again whenever a caption changes. Alba is the default here and in `ui_voice`, which is what keeps the measurement and the narration in agreement: two voices do not speak a line at the same speed.

### ui_clip

Record one UI clip: perform a run file against the interface while Playwright records, then publish a compressed clip for the docs.

```bash
uv run moondeck/moontube/mtvideo.py --run moontube/clips/06-layers.json
```

The dropdown lists every run under `moontube/clips/`. A run drives only the interface: the `+` tab, the type picker, the card's own buttons, the real inputs. REST is read-only, and is what each step's `expect` block checks against. That is what lets the same file be a UI test (`test_tooling.py --ui`) as well as a video source. The raw take lands in `media/video/` (ignored). The published clip lands in `docs/assets/moontube/` (tracked, embed this one) only when the run was clean. A take whose steps failed, or that left modules behind, is refused, so it cannot overwrite a good clip. Format and actions: [moontube.md](moontube/moontube.md).

A run names its own `host` when it drives something other than the host UI. The installer clip records against the installer preview, and the audio clip against a device with a microphone. Start what a run needs before recording it.

### ui_voice

Speak a clip's captions over the clip, so it is watched rather than read.

```bash
uv run moondeck/moontube/mtvoiceover.py --run moontube/clips/06-layers.json
```

The words are the captions themselves: a separate script would drift from what is on screen the first time either is edited. The offsets come from the recording rather than from the run file, written beside the take as `<clip>-raw.captions.json`. A hold says how long a step is ASKED to dwell, not how long the device took. A line that outlasts its shot is reported rather than overlapped, since the fix belongs in the run file.

### ui_narrate

Render a narrated slide video from a slide script: no device, no browser interaction.

```bash
uv run moondeck/moontube/mtnarrate.py --script moontube/slides/00-intro.json
```

A slide script carries `slides` rather than `steps`, so it lives in `moontube/slides/` and nothing performs it against a device. Each slide is screenshotted through the same browser the clips use, alba narrates it, and the slide is held for exactly as long as its narration takes.

### ui_project

Cut published clips into one video, on the beat, with a music track.

```bash
uv run moondeck/moontube/mtcompose.py --project moontube/projects/getting-started.json
```

The dropdown lists every project under `moontube/projects/`. A project is the edit: which clips, in what order, how many BARS each gets, and the audio underneath. Bars rather than seconds, because a cut lands on the music or it does not, and changing the track re-times the whole edit from one number. The finished cut lands in `media/video/<project>.mp4`; the per-segment intermediates are deleted once it exists, and kept only when a cut fails.

### run_restore_live

Restore a backup onto a running device the way the File Manager's Restore does, and prove every value came back.

```bash
uv run moondeck/scenario/run_restore_live.py --bundle test/fixtures/backup-flat-2026-09-30.json                    # the desktop app
uv run moondeck/scenario/run_restore_live.py --bundle <backup.json> --host 192.168.1.139 --readers 4              # a board, read meanwhile
uv run moondeck/scenario/run_restore_live.py --launch --bundle test/fixtures/backup-flat-2026-09-30.json --readers 2   # as CI runs it
```

It runs the UI's own `restoreBundle` (`src/ui/migrate.js`) in Node, then reads each config file back and compares it with the migrated bundle value by value, leaving out what MIGRATING renames on the device and what a device reports rather than stores. It fails on a report entry other than a rename, a value not back, or a device restart, naming the boot reason. `--readers N` keeps other clients reading the device throughout, the case that found a config write refused while its file was being read. CI runs it with `--launch` on every pull request: the script starts this host's build on an empty data folder and its own port, so it runs beside an app already on 8080, and prints the app's log when the restore fails.

### run_network_live

End-to-end lights-over-UDP matrix test across the devices selected for the live tests (**Use in live tests** in a node's popup): the live proof for [NetworkReceiveEffect](../docs/moonmodules/light/effects.md#networkreceive) and [NetworkSendDriver](../docs/moonmodules/light/drivers.md#networksend). Each round one device is the sender and every other device listens: the host seeds the sender **three times, once per protocol (ArtNet, E1.31, DDP), each with its own color**, asserting the sender's `/ws` preview stream shows each one, then points the sender's own NetworkSendDriver at each listener with the protocol control cycled round-robin and asserts the listener's preview shows the sender's corrected color (brightness + channel order replicated host-side). With one device selected only the host→device sweep runs.

```bash
uv run moondeck/scenario/run_network_live.py                      # full matrix over the selected devices
uv run moondeck/scenario/run_network_live.py --device MM-70BC     # only rounds with this sender
uv run moondeck/scenario/run_network_live.py --tolerance 1        # loosen the per-channel byte match
```

Everything it mutates (grid size → 16×16 for the run, NetworkSend `ip`/`protocol`/`enabled`, the temporarily added NetworkReceive effect) is restored afterwards, also on failure. Exit codes: `0` = all legs passed, `1` = a leg failed, `2` = environment problem (no selected device answers). Host listeners may need the OS firewall to allow UDP 6454/5568/4048.

### run_network_roundtrip

Minimal **host→device→host latency probe** across **all three protocols**: per device, the host sends one solid-color frame over ArtNet, then E1.31, then DDP, each time timing how long until that color appears in the device's `/ws` preview stream (host → NetworkReceiveEffect → PreviewDriver → host). The receiver autodetects each protocol on its own port, so there's no device reconfig between them. Reports min / median / max over N repeats per protocol and a per-device median-per-protocol comparison line: the spread is the signal for the latency / hiccup symptom, the protocol comparison shows which transport is fastest on a given board, and running across boards makes the per-chip difference visible (a classic ESP32 measures slower than an S3). Runs against **every device selected for the live tests** (the same set the matrix test uses); a selected device that does not answer is warned and skipped. The measured time includes the PreviewDriver's own fps quantisation (≈42 ms at the 24 fps default), so it's "state visible within" latency, not wire latency; raise the device's Preview fps to tighten it. Deliberately minimal, per-frame sequence matching, the device→device chain, and jitter/drop histograms are left as later extensions.

```bash
uv run moondeck/scenario/run_network_roundtrip.py                  # every checked device, 10 probes each
uv run moondeck/scenario/run_network_roundtrip.py --host 192.168.1.156 --repeats 20   # one explicit device
```

Captures and restores each device's grid and removes the temporary NetworkReceive on exit (also on failure). Exit codes match the matrix test: `0` = at least one device measured, `1` = none returned a frame, `2` = environment problem (no selected device answers).

### fseq_play

Play an FSEQ show to the selected device over DDP, the reference sender for FSEQ on MoonLight.

```bash
uv run moondeck/run/fseq_play.py --host 192.168.1.158                      # the test sweep, written on first use
uv run moondeck/run/fseq_play.py --host 192.168.1.158 --file show.fseq --loops 3
uv run moondeck/run/fseq_play.py --write sweep.fseq --width 64 --height 64 --serpentine
uv run moondeck/run/fseq_play.py --info show.fseq
```

FSEQ is xLights' and Falcon Player's file of channel data, frame by frame in wiring order. The tool reads and writes uncompressed v2 as FPP documents it. It streams each frame as DDP packets with the push flag on the last, paced as Network Send paces, at the file's step time. Set the device's Network Receive `mapped_by` to sender. The test sweep is a diagonal with a white light at the logical top-left, so a wrong mapping shows as a stepped edge and a moved corner. Compressed files and sparse ranges are refused: export from xLights with compression off.

### preview_health

Browser-faithful **3D-preview stream health probe**: it measures the device's binary preview on `/wsp` the way a real browser tab experiences it, so the numbers match what a person watching the [PreviewDriver](../docs/moonmodules/light/drivers.md#preview) preview sees. A plain one-shot WebSocket reader gives up the moment the device closes the socket, so it reports stalls a browser hides by reconnecting and misses the brief blips a browser does show; this probe replicates the real client in [app.js](../src/ui/app.js)'s `connectWs`: it reads the binary frames, sends a `"ping"` text frame every 25 s, and **auto-reconnects on close with 500 ms→5 s backoff**, so a momentary device-side close registers as a short blip, not a frozen preview. On every connection it posts the standing frame request the preview's pull model needs. A run that leaves the grid alone (no `--grid`) is a pure WebSocket client with **no device-side changes**; `--grid SIZE` sets the Grid to SIZE×SIZE for the run, so it changes the device while it runs, and restores the original width, height and depth afterward. Reports, per device: color frames + sustained fps, reconnects (each a visible blip), `maxgap` (the longest stretch with no color frame, the real "did it freeze?" number), and a `SMOOTH` / `CHOPPY` / `DEAD` verdict. It exits `0` when every probed device is `SMOOTH` and every selected device was probed, else `1`, and prints each verdict. Runs against **every device selected for the live tests** (or an explicit `--host`).

```bash
uv run moondeck/diag/preview_health.py                              # every selected device, 30s each
uv run moondeck/diag/preview_health.py --host 192.168.1.156         # one explicit device
uv run moondeck/diag/preview_health.py localhost:8080 --grid 128    # host build, force a 128×128 grid first
uv run moondeck/diag/preview_health.py 192.168.1.132 --seconds 60   # longer window to catch rare stalls
```

When the verdict is `CHOPPY`/`DEAD`, the *cause* (which close path fired on the device) needs device-side serial logging: that scaffolding is added on demand during diagnosis, separate from this always-on probe. Run with its grid left as it is, it is safe beside a live preview a browser is also watching (subject to the 4-client preview limit).

### measure_fleet_clock

**How closely the devices' fleet clocks agree** ([FleetClock](../src/core/system/FleetClock.h)). Every device holding the fleet's time answers the fleet clock's request on UDP 65511 with it, whoever asks, to the port it came from; this script asks the devices in rounds from this computer, every device once per round, back to back, and compares each with the first device in the round where their two round trips add up least, NTP's clock filter for a pair: one instant, so this computer's clock and its drift cancel out, within half the two round trips. It prints each device against the first with its bound, the spread, and whether the plan's 1 ms aim is met by the widest spread the bounds allow: exit `0` when it is, `2` when it is not, `1` when no two devices answered in one round. Read-only: it sends requests and leaves every device as it was; a device that stays silent runs no fleet clock, or holds no fleet time yet.

```bash
uv run moondeck/diag/measure_fleet_clock.py                          # every MoonLight device in the desktop app's Discovery list
uv run moondeck/diag/measure_fleet_clock.py 192.168.1.122 192.168.1.115 --count 100
```

## ESP32 Tab


![Moondeck Esp32](../docs/assets/ui/moondeck_esp32.png)

The tab is laid out top-to-bottom along the firmware workflow. Each dropdown sits between the script groups that consume it, so picking a dropdown is the natural prelude to the buttons below it.

```text
[Setup ESP-IDF] [Clean]            ← board-independent
Firmware: [esp32 / esp32-lite / esp32-ethonly / esp32s3-opi / …]
[Build]                            ← uses the selected Firmware
Port:     [/dev/tty.usbserial-XXXX] [↻]
[Flash] [Erase Flash]              ← uses the selected Port
[Monitor] [Improv WiFi] [Improv Probe]
```

The Firmware dropdown drives **Build** and **Flash**. Each board has its own build dir at `build/esp32-<board>/`, so multiple firmwares coexist on disk — switching the dropdown is free, no rebuild penalty. Flash reads the dir matching the dropdown; if you haven't Built that board yet, Flash exits with a clear "no build for <board>" message. The Port dropdown drives every script in the Flash and Run groups; the **↻** refresh next to it re-scans USB-serial devices without a page reload. Erase Flash uses the Port but doesn't care about Firmware (it wipes everything).

### setup_esp_idf

Set up ESP-IDF Python environment.

```bash
uv run moondeck/build/setup_esp_idf.py
```

Finds the ESP-IDF installation and runs `install.sh` to create the Python venv. Run once after installing ESP-IDF or after a Python version change. When the installed checkout has drifted from the pinned commit (`PINNED_IDF_COMMIT`), it offers to check the pin out (a new dev converges on the validated IDF); `--no-checkout` keeps it warn-only for a dev migrating to a newer release. Building for the ESP32-S31 (a RISC-V preview target) needs its toolchain fetched once with `(cd ~/esp/esp-idf && ./install.sh esp32s31)` — the default install only pulls the classic-`esp32` toolchains.

### clean_esp32

Clean the ESP32 build directory.

```bash
uv run moondeck/build/clean_esp32.py --firmware esp32   # one variant
uv run moondeck/build/clean_esp32.py --all              # every variant
```

`--firmware <name>` removes that variant's `build/esp32-<name>/`, and its chip's `build/moonbase-<chip>/` when the variant carries MoonBase.
`--all` removes every `build/esp32-*/` and `build/moonbase-*/`, plus a leftover `esp32/build/` if present.
Run a clean after an ESP-IDF update, a Python version change, a moved checkout, or anything else that should force a from-scratch build.
A per-firmware clean leaves the other variants' directories alone, except that variants of one chip share its MoonBase directory, so they rebuild MoonBase on their next build.

### build_esp32

Build one of the shipping ESP32 firmware variants. The MoonDeck **Build** button reads the **Firmware** dropdown and forwards `--firmware <selected>` to `build_esp32.py`. The dropdown is populated from the `FIRMWARES` dict, the single source of truth. ("Firmware" is the compiled binary; the physical product (deviceModel) is a separate concept: see [MoonInstaller, firmware vs deviceModel vs board](../docs/explanation/architecture/mooninstaller.md#the-three-words).)

| Firmware key | Chip | What's in the image |
|---|---|---|
| `esp32` | `esp32` | Every classic ESP32 with more than 4 MB of flash, every revision: WiFi **and** RMII Ethernet in one binary, every feature. Ethernet comes up only when a PHY responds; PHY type + pins are runtime config from `deviceModels.json` (default LAN8720 RMII pins). PSRAM on revision 3 and up. |
| `esp32-lite` | `esp32` | Classic boards with 4 MB of flash, every revision: no SD card. |
| `esp32-ethonly` | `esp32` | Ethernet only (WiFi compiled out → smaller image, more free RAM). Same runtime PHY/pin config. |
| `esp32-rev1-lite` | `esp32` | Revision 0 and 1 boards with PSRAM: the cache workaround, PSRAM used, the 4 MB tier. |
| `esp32s3-opi` | `esp32s3` | ESP32-S3 DevKitC-1 (N16R8: 16 MB flash, 8 MB octal PSRAM). WiFi + W5500 SPI Ethernet (external module, pins per board in `deviceModels.json`). |

CLI equivalent:

```bash
uv run moondeck/build/build_esp32.py --firmware esp32
uv run moondeck/build/build_esp32.py --firmware esp32-lite
uv run moondeck/build/build_esp32.py --firmware esp32-ethonly
uv run moondeck/build/build_esp32.py --firmware esp32s3-opi
```

Auto-detects ESP-IDF installation, sets target if needed, builds, and shows flash/RAM usage summary. Each firmware writes into `build/esp32-<firmware>/`, so switching firmwares (or building several in one session) keeps every variant on disk, with no clean rebuild on switch.

An edited `sdkconfig` fragment reaches every build that uses it. IDF seeds `sdkconfig` from the fragments only when the file is absent, so each build dir records a digest of its fragments in `sdkconfig.fragments.sha256`. When they differ, the build deletes that `sdkconfig` and runs `idf.py reconfigure` (`sdkconfig_fragments.py`, shared with the MoonBase build), so only what reads a changed option recompiles. A value set by hand in menuconfig goes with it: the fragments are the config's one source.

The Ethernet PHY type and pin map are runtime config, not baked in: each firmware carries the driver(s) its chip can host (RMII EMAC for classic, W5500 SPI for S3), and `deviceModels.json` supplies the per-board PHY/pins. The `esp32` / `esp32-ethonly` builds default to the common LAN8720 RMII pins (PHY reset on GPIO 5, MDIO addr 0, clock GPIO 17, as on the [Olimex ESP32-Gateway](https://www.olimex.com/Products/IoT/ESP32/ESP32-GATEWAY/open-source-hardware)); a board with different pins (WT32-ETH01: reset on GPIO 16) needs a different `deviceModels.json` entry, no rebuild.

Each ESP32-S3 PSRAM interface has its own firmware key because the sdkconfig fragment encodes the PSRAM mode (quad, octal, octal flash); flashing an `esp32s3-opi` binary onto a quad-PSRAM module (e.g. N8R2) fails PSRAM init. A new PSRAM interface becomes a new key (e.g. `esp32s3-qspi`); we don't ship a generic `esp32s3` shortcut.

`--profile` is deprecated and accepted one release for migration: `--profile default` → `--firmware esp32`, `--profile eth-only` → `--firmware esp32-ethonly`.

A variant marked `migrate` (the C3) also builds the migration image into `build/migrate-<chip>/MoonLight-migrate.bin`. A board running WLED installs it through WLED's own update page and moves to MoonLight without a cable (`moonbase/migrate/`). `--migrate-pause 10` adds a rehearsal image that pauses ten seconds after each step, in `build/migrate-<chip>-pause/`, so a power cut can be tested at each point on a bench board.

`--app` builds `MoonLight.bin` alone, the image an update over the air installs, and stops: a tuning round on a running board skips the layouts, the size summary, MoonBase, the coprocessor and the migration image, which a release and a serial flash need.

### flash_esp32

Flash firmware to an ESP32 device. Reads the app image in `build/esp32-<firmware>/`, which ESP-IDF names `MoonLight.bin` after the project. Scripts read that name from `APP_BIN` in `build_esp32.py`. Each firmware lives in its own directory, so several coexist on disk and switching between them is free.

The script measures the board's flash and writes that size's partition layout; `--flash-size <MB>` states the size for a flash chip that reports none.

A chip that serves its own USB port (the ESP32-S2) names its bootloader port differently from its app port. The script follows the board to the port that appears as esptool resets it and flashes there, so one run with the app's port does it, with no button.

The MoonDeck button forwards the Firmware dropdown as `--firmware`. Flash exits cleanly with a "no build for <firmware> — run Build first" message when that dir doesn't exist. The log line up front confirms which build is being flashed and how old it is, e.g.:

**Flash baud** defaults to **921600** here (the CLI/MoonDeck path assumes a modern bench bridge, ~2x faster than the installer's safe 460800). A board with a flaky bridge pins a lower `flashBaud` in `deviceModels.json` to slow down (the LOLIN's CH340 → 460800); `--baud` overrides either. To resolve that per the *exact* board rather than the shared firmware, MoonDeck forwards a device model as `--device-model`: the board a map node reports, or the ESP32 tab's **Device model** pick, so one board's opt-down never leaks to a firmware-sibling with a fine bridge. Flashed from a node's popup, the script also takes `--mac`, reads the board's MAC with esptool before writing and stops on another board.

```text
==> flashing esp32 build (1267 KB, built 3m ago) to /dev/tty.usbserial-0001
```

```bash
uv run moondeck/build/flash_esp32.py --firmware esp32 --port /dev/tty.usbserial-0001
```

`--firmware` is required: there is no single canonical `esp32/build/` to fall back to. For a rack flash, loop over ports AND specify the firmware explicitly:

```bash
for port in /dev/tty.usbserial-*; do
  uv run moondeck/build/flash_esp32.py --firmware esp32 --port "$port"
done
```

### erase_flash_esp32

Wipe the entire flash on an ESP32 device, including the LittleFS partition where persisted state lives (WiFi credentials, module list, control values). Flagged `destructive: true` so MoonDeck prompts a confirmation dialog before running.

```bash
uv run moondeck/build/erase_flash_esp32.py --port /dev/tty.usbserial-0001
```

Typical use: forcing a fresh-first-boot after firmware experiments leave the LittleFS partition in a state the new firmware can't migrate from, or before testing the post-flash Improv provisioning flow as if the device came fresh from the factory. After erase, re-run **Build** then **Flash**: the device boots with empty persistence and goes straight to AP-fallback / Improv-awaiting-credentials.

### release_version

Move `library.json` to the version development works toward, at the two moments a release changes it.

```bash
uv run moondeck/build/release_version.py next    # after releasing vX.Y.Z: X.(Y+1).0-dev
uv run moondeck/build/release_version.py major   # the coming release is a major: (X+1).0.0-dev
```

Between releases `library.json` holds the next version with a `-dev` suffix, and tagging `vX.Y.Z` releases it: `verify_version.py` compares the tag with that version's core, so no edit precedes a tag.
After a release, `next` moves development to the next minor; when the coming release is a major instead, `major` moves it there before tagging.
A forgotten `next` cannot misorder the builds: `compute_version.py` gives a build after the last tag the next minor, so it always ranks above that release.
The script never touches git, since the commit and the tag stay yours.

### monitor_esp32

Monitor serial output. Long-running — shows Stop button.

```bash
uv run moondeck/run/monitor_esp32.py --port /dev/tty.usbserial-0001 --firmware esp32s3-opi
```

Reads serial at 115200 baud. Output streams to MoonDeck's log and is saved to `esp32/monitor.log` for later inspection (useful when crashes flood the output).

**Panic backtraces are decoded.** A crash prints `Backtrace: 0x4038456d:0x3fcae310 …`, which says nothing on its own; with `--firmware` each address is resolved against that build's ELF and the function, file and line print underneath:

```text
Guru Meditation Error: Core 0 panic'ed (LoadProhibited)
Backtrace: 0x4210b93b:0x3fcc8fa0 0x4200fbf8:0x3fcc8fc0
  #0 src/light/moonlive/MoonLiveLayout.h:119
  #1 src/light/moonlive/MoonLiveBuiltins_light.h:82
```

So a panic names its source line in the monitor rather than starting a separate addr2line session. Same purpose as PlatformIO's `esp32_exception_decoder` monitor filter; here it is the toolchain's own `addr2line` against the app's `.elf` in `build/esp32-<firmware>/`, picking the Xtensa or RISC-V tool from the firmware name. Without `--firmware`, or when that build has no ELF, addresses print raw and the monitor runs as before: decoding must never cost you the serial output.

### check_encodings

Verify every instruction MoonLive emits against the toolchain's own assembler.

```bash
uv run moondeck/moonlive/check_encodings.py            # every ISA that has a toolchain
uv run moondeck/moonlive/check_encodings.py --isa xtensa
```

MoonLive hand-encodes machine instructions, which is the right call for a JIT (an assembler cannot ship to a device) but means a wrong offset field, a truncated displacement or a misplaced register nibble is a bug nothing else notices: the golden-bytes tests compare our emission to our *previous* emission, and the structural checks compare it to a model we also wrote. Both agree with a consistent mistake.

This compares it to something nobody here wrote: `xtensa-esp32-elf-as`, `riscv32-esp-elf-as` and `arm-none-eabi-as`, which *are* the definition of a valid encoding for these ISAs. For each instruction we emit, it assembles the same mnemonic and requires identical bytes. It caught a hand-computed `add.n` whose register nibbles were transposed, before that instruction ever ran.

What it covers, and what it does not: it proves each instruction is **encoded** correctly. It cannot prove the **sequence** is right, since a correctly encoded instruction can still save the wrong register. Execution-level checks ([run_qemu](#run_qemu), the bench) are what cover that.

### run_qemu

Run the firmware on an **emulated ESP32** on this machine, no board attached. Long-running: shows a Stop button.

```bash
uv run moondeck/qemu/run_qemu.py                  # boot it, web UI on :8410
uv run moondeck/qemu/run_qemu.py --erase          # wipe the emulated flash first
uv run moondeck/qemu/run_qemu.py --gdb            # freeze at reset, wait for a debugger on :1234
```

Uses [Espressif's QEMU fork](https://github.com/espressif/qemu) ([docs](https://docs.espressif.com/projects/esp-idf/en/stable/esp32/api-guides/tools/qemu.html)), which emulates the ESP32's CPU, memory and enough peripherals to boot a real firmware image. Install it with `python3 $IDF_PATH/tools/idf_tools.py install qemu-xtensa`.

**Why it earns its place: it EXECUTES the code.** Every other check compares emitted bytes against a model of what they should be, so none can catch a mistake the model shares. The emulator runs the instructions the way silicon does, including Xtensa's register window, `entry`/`retw` and the exception path, so a JIT defect faults here, on this machine, in seconds, instead of on a bench with only a crash dump to read. That is what it was built for ([the register-window frame bug](../docs/contributing/lessons.md#lessons-from-the-moonlive-on-xtensa-branch-the-register-window-frame-bug)).

The emulated board is a full device, not a console toy: the `qemu` firmware variant swaps WiFi (no radio exists) for QEMU's emulated OpenCores MAC, so the guest gets a DHCP address and the REST API and web UI work exactly as on hardware. The same scripts, tests and browser drive it. Host port 8410 forwards to the guest's HTTP server, deliberately not 8080 so a host build can run alongside.

**Erase flash** (the checkbox) deletes the merged flash image so every data partition, settings and scripts, comes back blank. On a real board that is `erase_flash_esp32`; here the whole chip is one file, so removing it is the same operation. Without it, everything persists across restarts.

Three things to know when reading a QEMU run. The guest clock is emulated, so **timings are never KPI material**. An interrupt watchdog on CPU1 in `spinlock_acquire` fires even on an idle guest, so a crash's signature is checked with the script or module disabled before the firmware is blamed. After any crash the emulator can boot-loop until the QEMU *process* itself is restarted (`--stop`, then start again).

### improv_provision

Push WiFi credentials to a running MoonLight device over USB-serial. Uses the [Improv-WiFi](https://www.improv-wifi.com/serial/) protocol — the same wire format the browser flow at improv-wifi.com uses. Device must be running a firmware that includes the Improv listener.

**One-click flow**: pick the device's port in MoonDeck, hit **Improv WiFi**. The script reads SSID + password from the **active network's WiFi block in `moondeck/moondeck.json`** (the one shown in the network bar at the top of the sidebar). If that block is empty, it falls back to detecting the WiFi the host machine is joined to (macOS Keychain / Linux NetworkManager / Windows `netsh`). The device replies with its new URL when STA comes up, typically 5-10 s end to end.

**Device-model dropdown (pre-association injection)**: pick your device model next to the Firmware dropdown and the flow forwards `--device-model`: the script then resolves the deviceModel's `deviceModels.json` settings and pushes the TX-power cap over the `SET_TX_POWER` vendor RPC **before** the credentials, then applies the entry's `state` document over serial as `APPLY_OP` documents (the same push the web installer does; the model name is part of it, `System.deviceModel`). One-way on boards whose LED pins include GPIO 1/3: once the driver claims the UART pins, the board stops receiving over serial, so a provisioned QuinLED board is reconfigured from its web UI, not by re-running this. This matters for brown-out-prone weak-powered device models (cap 8 dBm): at full TX power they fail their first WiFi association, so the cap can't wait for the post-online HTTP injection. Leave the dropdown on "(any model)" for device models without special settings.

```bash
# Equivalent CLI for a weak-powered board (cap resolved from deviceModels.json):
uv run moondeck/build/improv_provision.py --port /dev/cu.usbmodem-XXX --device-model "ESP32-S3 DevKitC-1"
# Or set the cap explicitly without a catalog entry:
uv run moondeck/build/improv_provision.py --port /dev/cu.usbmodem-XXX --tx-power 8
```

```bash
# Use host's currently-joined WiFi (one click in MoonDeck → equivalent CLI):
uv run moondeck/build/improv_provision.py --port /dev/tty.usbserial-XXXX

# Override SSID + password (rack / CI / different network):
uv run moondeck/build/improv_provision.py \
  --port /dev/tty.usbserial-XXXX \
  --ssid "MyWiFi" \
  --password "hunter2"

# Self-test the framing — no serial port needed (CI / pre-commit):
uv run moondeck/build/improv_provision.py --self-test
```

Exits 0 with `==> provisioned: http://<ip>/` on success. On a USB hub, shell-loop over the ports:

```bash
for port in /dev/tty.usbserial-*; do
  uv run moondeck/build/improv_provision.py --port "$port"
done
```

The host-WiFi reader lives at [moondeck/build/host_wifi.py](build/host_wifi.py) and runs standalone for diagnosis (`uv run moondeck/build/host_wifi.py` prints the resolved SSID + password). It first checks `moondeck/moondeck.json`'s active network's `wifi` block; if empty, falls back to OS auto-detect. The first macOS auto-detect run pops a Keychain access dialog, the OS doing its job, left as it is. Credentials live per network in moondeck.json, so moving the laptop between networks is a dropdown switch.

Replaces v1's `deploy/wifi.py` + `deploy/flashfs.py --wifi` partition-baking flow — the device stays running, no flash mode required. Full module + protocol details: [docs/moonmodules/core/ImprovProvisioningModule.md](../docs/moonmodules/core/ImprovProvisioningModule.md).

### improv_probe

Non-destructive Improv health check. Sends `GET_DEVICE_INFO` + `GET_CURRENT_STATE` Improv RPCs and prints whatever the device reports; no credentials are exchanged, no WiFi state changes. Useful when ESP Web Tools shows the minimal popup instead of the rich panel and you want to know whether the device's Improv listener answers on the wire.

**One-click flow**: pick the device's port in MoonDeck, hit **Improv Probe**. Typical output on a provisioned device:

```text
==> probing /dev/tty.usbserial-XXXX
    → GET_DEVICE_INFO
      firmware: 'MoonLight'
      version: '1.0.0-rc2'
      chip: 'ESP32'
      name: 'MM-BD3C'
    → GET_CURRENT_STATE
      state: provisioned
      url: http://192.168.1.207/
==> Improv healthy (device info + state + URL follow-up)
```

Exits 0 if both RPCs answered, 1 if the device didn't respond (Improv listener not running, wrong port, or a USB-CDC stall — try power-cycling). Reads `improv_provision.py`'s framing helpers, so the two scripts stay byte-identical on the wire.

### improv_smoke_test

End-to-end Improv test against a USB-connected ESP32. Three sequential checks; PASS only when all three pass within timeout:

1. **Probe** — device answers `GET_DEVICE_INFO` + `GET_CURRENT_STATE` (same checks `improv_probe` does standalone).
2. **Provision** — sends `WIFI_SETTINGS` with the host's resolved SSID + password and waits for the device to reach `PROVISIONED` (same flow `improv_provision` drives standalone).
3. **Reachable**: HTTP `GET /` on the device's reported URL, confirming the device joined the LAN. Skippable with `--no-network` for isolated provisioning networks the host can't route to.

**One-click flow**: pick the device's port in MoonDeck, hit **Improv Smoke Test**. Credentials come from the active network's `wifi` block (same source as Improv WiFi). Typical output:

```text
==> [1/3] probe   (timeout 10s)
  ==> probing /dev/tty.usbserial-XXXX
  ==> Improv healthy (device info + state)
==> [2/3] provision   (timeout 60s)
  ==> sending WIFI_SETTINGS to /dev/tty.usbserial-XXXX (SSID: 'MoonModules')
  ==> provisioned: http://192.168.1.207/
==> [3/3] network   GET http://192.168.1.207/   (timeout 10s)
     OK (HTTP 200)

PASS improv smoke test: probe + provision + reachable (took 12.4s)
     device: http://192.168.1.207/
```

Exit codes: `0` = all checks passed, `1` = device-side failure (probe or provision didn't complete), `2` = provision succeeded but device unreachable on LAN (distinct so CI can decide whether to retry).

**Why this exists.** The browser-side Improv flow (ESP Web Tools' modal) is awkward to automate and harder to reproduce on demand: needs Chrome, Web Serial, and a click-through. This script exercises the **device-side** Improv implementation — which is the part we own and the part most likely to break across firmware changes. ESP Web Tools' Improv handling is upstream-maintained and stable. Recommended pre-commit test for any change to:

- [src/core/util/ImprovFrame.h](../src/core/util/ImprovFrame.h) — the on-device parser
- [src/platform/esp32/platform_esp32_improv.cpp](../src/platform/esp32/platform_esp32_improv.cpp) — the UART listener task
- [mooninstaller/index.html](../mooninstaller/index.html) — the web installer page
- [src/ui/install-picker.js](../src/ui/install-picker.js) — the picker driving the install flow
- [moondeck/build/improv_*.py](build/) — the host-side framing helpers

Pair with `preview_installer`'s flash-ready mode (above) for a complete dev-environment proof that the install flow works before deploying to GitHub Pages.

### install_other_firmware

Install another project's firmware on a board over USB, the web installer's other-firmware list for agents and tests: WLED, WLED-MM, Tasmota, ESPHome or Troy's WLED, then the WiFi over Improv. People install from the installer page; this script is for what drives no browser.

```bash
uv run moondeck/build/install_other_firmware.py --port /dev/cu.usbserial-XXXX --firmware WLED --list
uv run moondeck/build/install_other_firmware.py --port /dev/cu.usbserial-XXXX --firmware WLED --build ESP32
uv run moondeck/build/install_other_firmware.py --port /dev/cu.usbserial-XXXX --firmware Tasmota
```

The installer's own modules decide the files, run by `other_firmware_parts.mjs`: [other-firmwares.json](../mooninstaller/other-firmwares.json) with [other-firmwares.js](../mooninstaller/other-firmwares.js) and [manifest.js](../mooninstaller/manifest.js). The script reads the board with esptool, downloads the parts into `build/other-firmware/`, writes them with esptool, whose `--flash-size` re-flags a bootloader built for another size, and provisions with [improv_provision](#improv_provision). It exits 0 online, 1 when the firmware did not answer Improv, and 2 when it stopped before writing.

### wled_migration_test

Test the over-the-air migration from WLED to MoonLight on a bench board, with a power cut at every step. [Migrating a device to MoonLight over the air](../docs/reference/migrating-over-the-air.md) describes the migration itself. It rewrites the whole flash of the board on the port.

```bash
uv run moondeck/build/build_esp32.py --firmware esp32c3 --migrate-pause 10
uv run moondeck/build/wled_migration_test.py --port /dev/cu.usbmodemXXXX
uv run moondeck/build/wled_migration_test.py --port /dev/cu.usbmodemXXXX --rounds ship,3
```

Each round installs the latest WLED as the web installer does, through [install_other_firmware](#install_other_firmware): its bootloader, its partition table, an empty app choice and filesystem. It joins the board to the WiFi over Improv, uploads a migration image through WLED's update page, and passes when the board then answers as MoonBase.

The rounds are `ship`, `move` and `1` to `5`. `ship` uploads the shipped image, and `move` uploads the rehearsal image after a WLED self-update, so it has to move itself aside. `1` to `5` reset the board in that pause of the rehearsal image. Run it before a release that changes `moonbase/migrate/`.


### show_crash_log

Print the most recent MoonLight crash report and run log.

```bash
uv run moondeck/run/show_crash_log.py
```

On Windows, reads the Application event log for `Application Error` entries naming the binary, which is where Windows records a fault. There is no crash FILE unless WER LocalDumps is enabled, which it is not by default; registering the binary under `HKCU\Software\Microsoft\Windows\Windows Error Reporting\LocalDumps\` would leave a dump worth loading in a debugger. On macOS, finds the newest `MoonLight-*.ips` in `~/Library/Logs/DiagnosticReports/`, parses the JSON crash report, and prints the exception type, signal, faulting thread, and top 20 stack frames. If no crash report exists it falls back to the last 40 lines of `build/<host>/MoonLight.log` so the run log is always reachable from one place.

Typical output (crash present):

```text
=== macOS crash report: MoonLight-2026-05-27-120000.ips ===
Type    : EXC_BAD_ACCESS — SIGSEGV
Subtype : KERN_INVALID_ADDRESS
PID     : 12345  uptime: 4321 ms
Captured: 2026-05-27T12:00:00Z

Faulting thread 0 (com.apple.main-thread):
  #0  mm::PreviewDriver::renderFrame()  +12
  #1  mm::Scheduler::tick()  +88
  ...
```

Typical output (no crash, log tail):

```text
No MoonLight crash reports found in DiagnosticReports.

=== Last 40 lines of MoonLight.log ===
tick: 1234us (FPS: 800)  free: 0  ...
```

## Teensy Tab

One firmware for the Teensy 4.1, `teensy41`, which finds at boot whether the board has its own Ethernet or a W5500 module.
The port is found by PJRC's USB vendor id, so the tab has no dropdowns.
Steps: [Build, flash and monitor a Teensy](../docs/moonwalk.md#teensy).

### setup_teensy

Install the Teensy SDK at its pinned versions.

```bash
uv run moondeck/build/setup_teensy.py
```

Installs into `~/teensy` (`TEENSY_SDK` overrides), each part from its publisher.
PJRC's Teensy 4 core comes at Teensyduino's tag, with LittleFS, SPI, SD and SdFat at that release's commits. QNEthernet comes at its pinned commit with our patches, and Arm's GNU toolchain is checked against Arm's published sums.
teensy_loader_cli is compiled from its tagged source on macOS and Linux.
`--no-loader` skips it, for a machine that builds but never flashes, such as CI.
Every version is pinned in this script, which `build_teensy` and `flash_teensy` read.
A part already at its pin is left alone, so a re-run after a pin bump fetches only what changed.
Our changes to those parts live as patch files in `teensy/patches/`, applied after each checkout.
lwIP's mDNS answers an IPv6 address question with "none", so `.local` resolves at once.
The W5500 driver bounds its waits on the chip, so a misbehaving chip costs packets rather than the device.
The macOS loader looks only for the Teensy bootloader, so flashing needs no Input Monitoring permission.

### build_teensy

Build a Teensy 4.1 firmware.

```bash
uv run moondeck/build/build_teensy.py
uv run moondeck/build/build_teensy.py --all --dist dist   # every shipping Teensy firmware, its images collected, as CI builds them
```

`teensy41` carries both Ethernet drivers, the board's own PHY and a W5500 module for the 4.1-NE, and uses the one the board has.
Builds into `build/<firmware>/`: `MoonLight.elf`, `MoonLight.hex` for the loader, and `MoonLight.bin`, the same image flat from 0x60000000 for the writers that take raw bytes, printing the section sizes.
Configures CMake with `teensy/teensy41.cmake` on first use, passing the SDK paths from `setup_teensy`.

### flash_teensy

Flash the built firmware over USB.

```bash
uv run moondeck/build/flash_teensy.py
```

A running MoonLight is asked into its bootloader through its USB serial port, so no button press is needed; a board without a running firmware waits for its program button.
`--port` names the port when more than one Teensy is attached.
Gives up after 60 seconds with what to check.

### monitor_teensy

Monitor the Teensy's USB serial output. Long-running, shows a Stop button.

```bash
uv run moondeck/run/monitor_teensy.py
uv run moondeck/run/monitor_teensy.py --seconds 10
```

Waits for the port to appear, so it catches the boot lines straight after a flash: the firmware waits up to two seconds for a monitor before it starts.
Opening a Teensy's port does not reset it. Output is saved to `build/monitor_teensy.log`.
