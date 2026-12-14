# Plan: v9, one architecture from the top down

Plan of 2026-12-14, a Restructure, end state picked by the product owner the same day: rules with enforcers. **Goal: a simpler MoonLight, easier to understand for users and developers alike, through one integrated architecture walked from the top down: everything is a MoonModule, then MoonCore, then the light pipeline stage by stage, then MoonLive. Every rule the architecture states has one home on an architecture page and names what enforces it, a check, a test, a MoonShine figure or the reviewer's judgment, so the code, the online help, the tests and scenarios, MoonWalk, the standards and MoonShine say the same thing, drift fails a check, and users and developers can see it.**

## Context

- **Where v9 comes from.** The product owner's post-v8 list (Discord, 2026-12-01): the Funkelfetisch fork's work, the effect set with its modifiers and layouts ([the effect-set plan](Plan-20261129%20-%20The%20effect%20set%2C%20on%20strips%2C%20panels%20and%20cubes.md), written for v9), user interaction and sensors, a full architecture walkthrough with code and docs aligned to it, and beat detection. v9 puts the walkthrough first and lets the rest ride on it.
- **What exists.** Ten architecture pages hold about 75 rule sections ([index](../explanation/architecture/index.md)). Nine files in `src`, `test` and `moondeck/check` cite one of them. MoonDeck's checks automate many rules (`check_code`'s boundaries and hot path, `check_nonblocking`, `check_docgen`, `check_specs`, `check_prose`), each with its rule in its own docstring rather than pointing at the architecture. No check covers the MoonModule lifecycle, a module family's test coverage, or MoonWalk's YAML against the code; MoonShine has no architecture page.
- **There is a lot of it.** Documentation and code have grown past what a person holds in mind (MoonShine's first purpose, 2026-11-24), and so have the gates: `check_docgen`, `check_prose` and `check_code` each carry rules of their own, and the [gates plan](Plan-20261117%20-%20Faster%20commit%20and%20merge%20gates.md) holds 25 open steps about running them faster. v9 asks first which of it is needed, then aligns what stays.
- **v8 is frozen to fixes**, so the effect-set plan's unbuilt v8 steps (4 to 8, 10, 39) move into v9 with it.

## The textbook

| Source | What it prescribes | Used for |
|--|--|--|
| C4 model (Simon Brown) | Read a system top down in zooms: system, containers, components, code | The walk order, and the zooms MoonShine already uses |
| Architecture fitness functions (Ford, Parsons, Kua, *Building Evolutionary Architectures*, 2017) | Each architectural characteristic has an automated check that guards it | A rule's enforcer |
| Requirements tracing (ISO/IEC/IEEE 29148; OpenFastTrace) | An item is declared where it lives, a link is declared at the item it leaves, one tracer builds the graph and reports what is uncovered | Step 36: the rules, their `Needs:` and the `@covers` tags |
| Strangler Fig (Fowler) | A new system grows beside the old and takes it over one piece at a time, each piece of the old deleted as the new takes it | Step 36's stages, each deleting the mechanism it replaces |
| Contract tests (Liskov substitution) | Every implementation of an interface passes the interface's own test | One lifecycle test over every module type |
| Levelization (Lakos, *Large-Scale C++ Software Design*, 1996); the acyclic dependencies principle (Martin) | Components depend on each other in levels, never in a cycle, and each can be tested and removed alone | Modules that come and go without a web |
| Extract class, replace conditional with a table (Fowler, *Refactoring*) | A class with two jobs splits; a long branch on a kind becomes a lookup | A module's additions kept textbook |

## The rule, its enforcers, and how a link looks

- **A rule is an architecture page's section**, its heading the anchor, worded so it can be checked, closing with one line: `Needs:` and the kinds that must cover it (`check`, `test`, later `figure` for a MoonShine figure and `judgment` for the reviewer).
- **An enforcer declares its link where it lives**: `// @covers rule:moonmodule#hot-path-discipline` above a test case or a check rule, `# @covers` in Python and YAML. The rule lists no enforcers, so each link has one home; the enforcers a rule has are read from the graph and shown.
- **One tracer reads both** ([moonmodel](../../moondeck/MoonDeck.md#moonmodel)) and reports a link to nothing, a link no relation of the metamodel declares, a rule a needed kind leaves uncovered, and a tag outside the metamodel's folders.

What this adds: one `Needs:` line per rule and one tag per enforcer. What it subtracts: a rule restated in a check's docstring and a test's comment gives way to the tag, so each rule has one wording.

## Simpler is measured

The walk subtracts before it aligns: a page, a section, a check rule or a code path that repeats another folds into it, and one that serves no reader or no rule goes. Measured at the start and at each stop's end, and expected to fall: the docs' pages and words, the code's lines and `check_code` counts, the number of check rules, and a commit round's gate time.

## The walk, per stop

Each stop reads its architecture page section by section against the code and, for each rule, settles six faces: the code, the online help (`@guide`, `@technical`, help.json), the tests and scenarios, the MoonWalk process that applies it, the standards that word it, and the MoonShine figure that shows it running. A drift is fixed in the step, or named as its own step here. Each stop ends with its subtractions measured (`check_code` counts and flash).

## Each module: what it adds, and what it needs

**What it adds.** `MoonModule` holds what every module shares: the lifecycle, controls, persistence, status and the figures. A module type adds only what its job needs beyond that, each addition a textbook construct named in its header with its one-line reason. An addition that grew a second job splits (extract class), and a long branch on a kind becomes a table.

**What it needs.** A module is as independent as it can be, so adding or removing one is one registration line in `src/module_types.cpp`. It reaches another module through the core's [data exchange](../explanation/architecture/moonmodule.md#data-exchange-between-modules) and [events](../explanation/architecture/moonmodule.md#event-triggering-between-modules), or through its container by role, and names no other concrete module type. Dependencies run in levels, core below light, a container above its children, and form no cycle.

**Measured 2026-12-14** by [module_map](../../moondeck/MoonDeck.md#module_map), over the 161 registered module types, comments and strings left out: the median module has 107 code lines, its most complex function scores 8, it adds no public function beyond its overrides, and it names no other module type.

### Modules that need focus

| Module | Measured | The question for its stop |
|--|--|--|
| HttpServerModule | 3,676 lines in 4 files; `routeRequest` complexity 106; 41 public additions; names 5 module types | A route table, each route's handler with the module it serves (step 10) |
| AudioService | named by 23 modules, through the static `AudioService::latestFrame` (45 calls) and `beatNow` | The audio frame as data the core exchanges, so an effect builds and runs with no audio service (step 10) |
| ControlModule | 1,042 lines; 49 public additions; named by 5 | Which additions are its own job, which belong to the modules it controls (step 10) |
| NetworkModule, MqttModule | name 5 and 3 module types; `syncAccessPoint` 22, `routePublish` 29 | Reached through events and data, not by class (step 10) |
| DevicesModule, DeviceGroup | 870 and 537 lines; each names the other | One job each, in one direction (step 10) |
| Layer | 48 public additions; named by 8 | Its public face is the canvas an effect draws on, the rest the container's (step 14) |
| MoonShineModule, PreviewDriver, PictureEffect | name 2 or 3 of Layer, Effects, Drivers, Layouts, PictureService | Reading the pipeline through the core rather than by class (steps 8, 15, 17) |
| ParallelLedDriver | 966 lines; `reinit` 38; 41 public additions | The card "split reinit and parseConfig" (step 17) |
| GameOfLifeEffect, SolidEffect, TetrixEffect, NebulaEffect, HumanSizedCubeLayout | one function of complexity 21 to 67 in a module of 48 to 346 lines | The long function split or tabled (steps 13, 15) |

## Steps

### The frame

36. 🚧 **v9 The metadata model, traced from where each fact lives**. Requirements tracing as OpenFastTrace teaches it, three parts and nothing else: the metamodel ([metamodel.yaml](../../moonmodel/metamodel.yaml): the kinds of item, where each lives, what each needs), items and links declared in place (a rule's `Needs:` line, an enforcer's `@covers` tag), and one tracer that builds the graph and its view, [moonmodel](../../moondeck/MoonDeck.md#moonmodel). **The view is the interface**: MoonDeck's MoonModel card opens it, the items with their coverage, the selected one's links drawn as a graph, the broken links, and the old mechanisms still present; every stage is tested by looking at it. **Built 2026-12-14, a read-only proof of concept in v8**: two rules of moonmodule.md, one covered by a check rule and a test, one left red; and every registered module with its page in the view (its help and controls, the standard functions it overrides and the ones it adds, the modules it names and is named by, its tests and their cases), read from the present declarations. Its first finding: 260 test links name a subject that is no module type (a base class, a core utility, the platform), so the metamodel needs a component kind below the module, C4's next zoom. The base classes came first: the modules show as their class tree, UML's generalization, from `MoonModule` down through 11 base classes, each module with its image; 22 test links now reach a base class. The component kind followed the same day: 247 components, each a header under `src/` with its `.cpp` that no module holds (Lakos' physical unit, C4's zoom below the module), linked by 1,040 `includes` links, the physical dependency graph; 233 of the 238 subjects now link, and 5 name no header (`InstallationId`, `MoonStatsReport`, `FirmwareUpdate` and the test helper `golden_frame` twice). The check rules followed: each of the 13 checks that record findings lists its rules with `rules()` (SARIF's reportingDescriptor, the textbook of ESLint's `meta` and `clang-tidy --list-checks`), 98 rules, the 5 `# @covers` tags in `check_code` landing on their rule; the other 93 name a standards page, which links nothing until the standards are rules (step 22), so step 21's list of orphans is that set. The left pane opens at the top: the 13 modules the device creates, each container holding what it wires or accepts (the Composite pattern, 148 links), the rules by page and section, the tests by folder; 21 of the 27 rules link to their enforcers through `@covers` tags. Until the v8 tag the model only reads and deletes nothing; from v9 on, each stage deletes what it replaces in the same commit. **The stages, Strangler Fig**: each moves one kind onto the model and deletes the mechanism it replaces in the same commit, and the metamodel's `legacy` list, shown in the view, names what is left. Tests: `@module`, `@also` and `@step` become `@covers`, and `gen_tests`' step coverage and gaps go (46 lines). Processes: MoonWalk's steps become items, and `gen_moonwalk`'s link and run checks go (89 lines). Modules: a registered type becomes an item, and `check_specs` goes whole (236 lines) with two of the four heading-slug functions, the tracer's Python-Markdown slugify the one left. Then the check rules and MoonDeck's cards. **The reduction, measured**: today 380 lines in five places resolve links and count coverage, each its own way, with four slug functions and three test tags; at the end one tracer under those 380 lines resolves every link, the view counted apart as the new capability. **No patchwork**: a stage lands only with its old mechanism deleted, the next starts only after, and the step is ✅ when the `legacy` list is empty; a stage that cannot delete its old part stops, and two in a row put the tracer itself before the product owner. Two ideas from low-code platforms (OutSystems' TrueChange): the impact of a change, every item linking to one (`--uses`, the view's left column); and links checked as they are written, the write-time hook running the tracer on the file just saved. Files, not a database: each fact keeps its home in the source and git diffs it; the model is the CASE tools' central repository with the direction reversed, generated from the code and never edited. The metamodel declares its relations too, UML's associations (11 today), and the Overview draws it as a diagram, each kind with its items and each relation with its links. Steps 1, 2, 3 and 5 are its content.
1. 🚧 **v9 Rules worded and footed.** Every rule section of the ten architecture pages closes with its `Needs:` line, and a MoonShine page joins them (the plan's mantra and its levels as rules). Sections that hold explanation, not a rule, carry none. **Footed 2026-12-14**: of the 78 sections, 27 state a rule (18 need a test, 5 a check, 4 both) and 51 explain; every rule needing a test has one already and 5 of the 9 needing a check do, and with the enforcers' `@covers` tags and the check rules' standards MoonModel shows 22 of 27 covered. Open, for the walk of each page: the lifecycle's states and boot phases sit in moonmodule.md's preamble, with no section to anchor a rule; "Lifecycle propagation to children" holds four other topics, "Dynamic over fixed-size" among them, a rule of its own; the quiesce contract is stated in both "Parallelism" and "Event triggering between modules", with no section of its own; seven sections marked explanation each carry one enforced rule; and some enforcers sit outside the kinds as defined: the core include root in `CMakeLists.txt` holds the domain boundary, and `gen_moonwalk` holds MoonWalk's step rules. The rules still uncovered: disabling releases resources, one script per task, MoonLive's domain seam and pay for what you use, each needing a check, and live reconfiguration, needing a test.
2. ⏳ **v9 The frame enforced**: the tracer fails a commit on a broken link and on a rule newly uncovered, its count of uncovered rules a ratchet that only falls; it runs among the gates of step 24.
3. ⏳ **v9 Every check cites its rules**: each rule in `check_code`, `check_nonblocking`, `check_docgen`, `check_clang_query`, `check_prose` and `check_specs` carries its `@covers` tag, and its docstring keeps only how it checks.
4. ⏳ **v9 The contract test**: one parametrized test creates every registered module type, applies every control live, disables it (its resources released), re-enables and destroys it, under ASan, enforcing the lifecycle, controls, persistence and disable rules of [moonmodule.md](../explanation/architecture/moonmodule.md). Absorbs the cards "A contract test releases every module type and serializes its controls" and "A contract test caps every current-limited driver".
5. 🚧 **v9 MoonWalk against the code**: every script, check and file a `moonwalk/*.yaml` step names exists, so a process cannot point at a tool that is gone; step 36's processes stage. **Read-only in v8, 2026-12-14**: the 77 processes and 518 steps are items, each step linked to the MoonDeck scripts it runs (78 links) or names in its text (9), 48 of the 127 scripts used, every link resolving. `gen_moonwalk` already refuses a run step naming a missing script, flag, scenario or repo path, so the model adds the view and the reverse question, which steps use a script; in v9 those checks move onto the model and go.

### The gates, revisited

21. ⏳ **v9 Every check rule enforces a stated rule.** Each rule of `check_docgen`, `check_prose`, `check_code`, `check_clang_query`, `check_nonblocking` and `check_specs` maps to an architecture or standards rule; a check rule that enforces none goes, and two that enforce one rule merge. Its caps and ratchets are re-judged for whether a reader gains from them, with [the gates plan's](Plan-20261117%20-%20Faster%20commit%20and%20merge%20gates.md#steps) steps 3 and 4. Mapped 2026-12-14: of 71 check rules, 46 stay, 13 merge (`check_clang_query`'s four into `check_code` and `check_docgen`, so that script leaves the gates; seven `check_docgen` names that are second findings of one sentence), 11 need their number worded in a standard, and 1 goes; 32 stated rules have no enforcer yet.
22. 🚧 **v9 The standards as rules with enforcers.** [coding-standards.md](../contributing/coding-standards.md) and [documentation-standards.md](../contributing/documentation-standards.md) take the same frame as the architecture pages: each rule a section, each section's enforcers named, so the standards and the checks have one wording between them. Their rules join step 36's metadata model as `rule:` entries beside the architecture's, the product owner's aim (2026-12-14): one model holding what the system is and how it is built. **Footed 2026-12-14, read-only**: 18 sections of the coding standards and 9 of the documentation standards state a rule, the rest explain. A rule only a reviewer can judge needs a `step`, the MoonWalk step whose text links it, which is where the pages say a rule is applied and reviewed. 70 of the 98 check rules' `standard` names a section, `check_docgen`'s 31 and `check_prose`'s 13 included; the inventories and the device, firmware and sanitizer rules name a page or nothing, and the 11 review rules are linked from the step that applies them (`write-module`, `commit-code`, `commit-scripts`, `document`, `live-verification`), so 49 of the 54 rules are covered; the 5 left are architecture rules waiting for their check or test (steps 3, 4 and 11). Open: five sections over 500 words, on these pages before the footing.
23. ✅ **v9 The gates plan's open steps re-judged** (2026-12-14): of [its](Plan-20261117%20-%20Faster%20commit%20and%20merge%20gates.md#steps) 27 open steps, 15 stay there, linked from steps 21 and 24, and 12 are closed there, six as built and six dropped with their reason.
24. ⏳ **v9 One gate list per stage**: the commit and merge gates in `13-document-commit.yaml` and `14-merge.yaml` are the rule register's enforcers grouped by trigger, and a commit round's gate time is recorded before and after. Its work is [the gates plan's](Plan-20261117%20-%20Faster%20commit%20and%20merge%20gates.md#steps) steps 5, 11, 15, 19, 26 to 29 and 32 to 36. **Scoped by the model** (regression test selection, as Bazel runs the targets a change affects): a module's scope is its files, the components it includes, the tests covering either, its docs page and its rules (step 36). A module's page in MoonModel runs that scope through [check_module](../../moondeck/MoonDeck.md#check_module), which already runs every tool on one module, and those tests, the inner loop while working. The commit gate runs on the changed files and everything that depends on them, read from the model's reverse links. The merge and release gates stay whole: ratchets on totals, flash size, the core/light boundary and the build are properties of the tree, and a prose rule reaches a module only through its `@covers` tags, so the full run catches a missing one.

### The documentation, top down

25. ⏳ **v9 Every page has its place in the top-down order**: the [documentation hierarchy](../contributing/documentation-standards.md#the-hierarchy) walked page by page, a user's path (install, first light, everyday use) and a developer's path (architecture, module, code) each read from the top, and a page that repeats another folded into it.

### MoonModule: everything is a module

6. ⏳ **v9 The walk of moonmodule.md**, all eleven sections. Absorbs "`applyControlValue` should say whether the value changed", "A control change reaches a driver at the frame boundary", "Hot path: move blocking work off the render callbacks" and "`ListSource` methods compile twice".
7. ⏳ **v9 Smaller controls**, the Funkelfetisch fork's 40-byte control descriptors with flags as bits (about 9 KB back on the classic), measured here and taken if it holds.
8. ⏳ **v9 Every module reports the same figures**: MoonShine's honest figures and balance sheets (its steps 2 and 3) and a pipeline's budget (its step 4) as part of the module contract.
26. 🚧 **v9 The module map, generated**: [module_map](../../moondeck/MoonDeck.md#module_map) lists every module type with what it adds beyond `MoonModule`, its size, its most complex function and the module types it names and is named by; the focus table above is its first run, and every stop reads it. Open: running it at each commit, which step 24 places among the gates.
27. ⏳ **v9 Independence enforced**: `check_code` ratchets the module types each module names, so the count only falls, and the contract test (step 4) creates every module type alone, with no sibling registered, so a module that needs another by class fails it. The rule lands in [moonmodule.md](../explanation/architecture/moonmodule.md) with these two as its enforcers.
9. 🚧 **v9 Migrations measured, then decided**: measured 2026-12-14 on the classic firmware. The browser's migration engine (`src/ui/migrate.js`, 794 lines, 78 dated entries since 2026-05, about half of them older than v7.0.0) costs about 6.6 KB of flash gzipped, of the UI's 100 KB; its tables are about 270 lines and the engine the rest, so dropping old entries saves a small share and the engine stays for any migration. The device's own conversions of a 6.0 config, the flat file to a state document and Network's settings onto their cards, cost about 2.5 KB and are the only migration the device runs. Open: the product owner's decision per migration. Holds the cards "Drop the migrations older than v8.0.0 in v9.0.0", "Remove the 6.0 network adoption" and "Remove the flat config conversion" until then.

### MoonCore

10. ⏳ **v9 The walk of mooncore.md.** One mechanism per job: "Effects and Drivers find their source one way, not two", "Playlist in core: one sequencer for FSEQ, effects and DemoReel", "Name lookups as non-blocking steps on every platform", "One board-preset helper for Ethernet and the SD card".
11. ⏳ **v9 The core/light boundary as a test**: the core builds and links alone (MoonCore under other apps, its steps 2 and 3), the fitness function for "the core is domain-neutral"; the rest of that plan rides later.
12. ⏳ **v9 The platform seam**: the `std::span` migration and MoonLive's core/platform layering (the two Restructure cards).

### MoonLight, stage by stage

13. ⏳ **v9 Layouts**: the walk of the layout sections of [moonlight.md](../explanation/architecture/moonlight.md); hollow layouts that hold their lights rather than their box (effect-set step 37, the 15 x 7 x 2.5 m club of 2026-12-07); a path through the field (31); a network receiver's light count from its layout, so `lightsPerReceiver` covers every receiver `receivers` takes (#291's follow-up).
14. ⏳ **v9 Layers, SuperSync by default**: effect-set steps 11 to 14, 16, 17, 19 and 40.
15. ⏳ **v9 Effects, the review acted on**: effect-set steps 22 to 29 and 39, the v8 cube effects 4 to 8 and their bench run 10, and the cards "The catalog sweep: every natural-motion effect onto the power functions", "BouncingBalls onto the particle kernel" and "FixedPoint fades outside the Layer's aggregation".
16. ⏳ **v9 Modifiers**: effect-set steps 20 and 21.
17. ⏳ **v9 Drivers**: the DriverBase cards ("An identity correction is one copy", the palette and profile lists sent once, ParallelLed's reinit split, the self-describing preview header, Hue on ScratchBuffer).

### MoonLive

18. ⏳ **v9 One syntax**: effect-set steps 15 and 18, and the one place [moonlive.md](../explanation/architecture/moonlive.md) says the lifecycle does not fit yet.

### What users and developers see

19. ⏳ **v9 The help shows the architecture**: a module's help page names its family and the rules it lives by, linked; `how-moonlight-works.md` follows the same top-down order.
20. ⏳ **v9 MoonShine shows the rules running**: the vitals (its step 5) read the rules that have a MoonShine figure, so a device shows which rule it is outside of.

### Flash on the small boards

**Measured 2026-12-14** on the C3 build of 2026-12-12: 2,492 KB of its 2,496 KB app slot, 4 KB free; `esp32-lite`, `esp32-rev1-lite` and `esp32s3-qspi-lite` at 95 to 96%. Of the image, 1,972 KB is code and 490 KB read-only data; MoonLight's own files account for about 1,030 KB, ESP-IDF and its libraries for most of the rest. About 200 KB is readable strings: printf formats 73 KB, names of controls, types and keys 35 KB, sentences (status, errors) 29 KB, assertion file paths 7 KB. The largest single items: the embedded UI 141 KB (the app bundle 100 KB gzipped), the TLS root certificate bundle 66 KB (all 200 roots), the MoonLive compiler 88 KB, mDNS 38 KB, IPv6 20 KB, WPA3 18 KB, WiFi Enterprise 16 KB, the HTTP parser 16 KB, `registerModuleTypes` 14 KB. Every idea below is measured on the C3 before it is taken, and MoonShine stays on every board.

28. ⏳ **v9 A flash budget per firmware, enforced**: [repo-health](../reference/metrics/repo-health.md) already shows each firmware's share of its slot; a ceiling per firmware (90% proposed) becomes a check, so a firmware nears its slot as a failed check rather than a failed build.
29. ⏳ **v9 ESP-IDF's settings for size, per firmware**, each the setting ESP-IDF documents for it:
    - the certificate bundle from all roots to the common set, or to the roots MoonLight's hosts use (up to about 60 KB), at the price of refusing a URL install from a host whose root is outside it;
    - WiFi Enterprise off where no board uses it (16 KB), and IPv6 and WPA3 judged per firmware (20 and 18 KB);
    - assertions silent, which drops their expressions and file paths; ESP-IDF's log ceiling at warning; error-name lookup off;
    - the TLS server off where nothing serves HTTPS (5 KB).
30. ⏳ **v9 Optimized for size, the hot path for speed**: `-Os` for the image and `-O2` kept for the render and output path by a per-file flag, the frame time measured before and after; on 1.9 MB of code, typically the largest single saving.
31. ⏳ **v9 Fewer strings**: MoonLight's own log lines behind a compile-time level, so a small firmware keeps warnings and errors; status texts and names judged for length; a string written twice shared once.
32. ⏳ **v9 A lighter UI image**: what the page rarely needs loads when it is needed, the MoonLive editor's syntax highlighting (14 KB) and the Backup migration (6.6 KB) first; and the question whether a small board serves its UI from the published site, with an embedded fallback for setup without internet.
33. ⏳ **v9 Code as data**: module registration as a table rather than 161 template instantiations (14 KB of code), and the template thunks of the card "`ListSource` methods compile twice" (8.6 KB).
34. ⏳ **v9 The -lite effect set**: the effect-set plan's merges, moves to script and -lite tier (steps 23 to 25 there, about 45 KB from the merges and moves and up to 116 KB from the tier), weighed against the MoonLive compiler they lean on.
35. ⏳ **v9 Partition sizes per chip**: the app slot against the filesystem's share on the 4 MB boards, the last lever, since presets and scripts live in the filesystem.

## Riding v9, outside the walk

Features that land on v9's branches when the product owner picks them, each in its own plan: the new effects (effect-set 30, 32 to 36, 38), input and sensors (Input mapping 3 to 5), beat detection (Audio that answers the music 6, Tempo evaluation harness 3 to 5), the Funkelfetisch fork's generic fixes (`new (std::nothrow)`, LittleFS saves in place, WiFi joining a mesh's strongest access point, the timer service with NTP and sunrise, which meets the DHCP NTP card), and the club on one P4.

## Subtractions

- The migrations step 9's measurement shows cost more than they carry, the product owner's call.
- Two mechanisms for one job, in core (step 10).
- 17 compiled effects merged or moved to script, up to about 45 KB of flash (step 15).
- A rule's second wording in a check or test (steps 3 and 4).
- The link and coverage checks in five places, 380 lines, with four heading-slug functions and three test tags, one tracer in their place (step 36).

## Verification

The measures of "Simpler is measured" fall at every stop. Each step lands with its enforcer green: `check_specs` on the frame, the contract test under `test_host.py` with ASan, `check_code` counts that fall, and the frame time of every touched effect on the bench (C3 cube, classic, P4 at 128x128) before and after. The product owner judges looks on the cubes and panels (CLAUDE.md, principle 4).

## Backlog

- The rest of MoonCore under other apps (steps 5 to 12) after step 11's boundary test.
- The remaining Restructure cards in Process and docs (the prose sweep, `check_docgen` on the clang AST, the one-line `//` cap).
