# Plan: repo-wide sweeps

Plan of 2026-12-30, a Refactor, for approval (product owner). **Goal: the changes that reach across the whole repository and were postponed out of a feature branch each land sized so a reviewer reads every file: an effect's removal as a change of its own, the rename of "look" gradually.** A sweep is its own change: it gets its own review, and every hit is read before it is edited, since a blanket replace renames a symbol by accident.

## What is postponed

**"Look" becomes "effect preset"** (product owner, 2026-12-29 and 30). The code and the UI say preset; "look", a stage-lighting word for the picture on stage, came in as a second name with the playlist crossfade on 2026-12-22 and 23. Two names for one thing is the debt.

Sized on 2026-12-29: about 1,400 hits in some 270 files.

| Where | Files | Hits |
|--|--|--|
| `src` | 94 | 594 |
| `test` | 81 | 450 |
| `docs` | 55 | 269 |
| `moondeck` | 34 | 67 |
| `moonwalk` | 9 | 38 |

- About 130 hits are identifiers: `LookTransition` (26), `LookPlayer` (19), `lookNote_` (14), `LookByName` (13), `LookOnly`, `LookHead`, `LookRecorder`, `LookTypes`, `LookChunks`, `LookListener` and their members.
- About 200 hits are the verb ("looks like", "look at", "look up") and stay.
- Some names are on the wire between the members of a device group (`lookChunk`, `lookAdvert`, `kLookAddress`), so the members of a group move to the new build together.

**Rainbow goes, Gradient takes its place** (product owner, 2026-12-30). Gradient, the palette spread split from Solid, draws Rainbow's diagonal with one repeat on x and one on y, pinned by a test. Twinkle is the effect a fresh device starts with, so the default stays as it is.

Sized on 2026-12-30: about 50 files.

- About 25 unit test files use Rainbow as their stand-in effect, 179 hits with the scenarios.
- 12 recorded scenarios name it, and their recorded numbers move with the effect.
- The [build your own module](../tutorials/build-your-own-moonmodules.md) tutorial is written around it.
- The integrate process in MoonWalk and the API examples in `openapi.yaml` add a Rainbow and set its `speed`.
- `screenshot_modules.py` uses it as the bed under every modifier.
- Its pace differs: Rainbow turns once a beat at its own `speed` of 20, Gradient once in 8 beats of the Effects card's `tempo`, so a tempo of 160 matches it.

**DemoReel goes, the playlist's tag item takes its place** (product owner, 2026-12-30). A playlist item given a tag steps through the effects that carry it, each at its defaults, with the playlist's transitions and across a device group, which is what DemoReel did inside one effect.

Sized on 2026-12-30: 19 files, 37 hits.

- Its own footprint: the header, its line in `module_types.cpp`, its unit test with the CMake line, its golden frame line.
- Eight unit tests name it, the sweeps and the framerate test among them, each as a special case of an effect that holds other effects.
- `app.js` and its picker test place it in the effect picker.
- The power-functions pages and the attributions name it.
- The effect set's absorbed card, DemoReel's 3D extrude test, goes with it.

**A second pass for facts with two homes** is step 17 of [One home for every fact](Plan-20261230%20-%20One%20home%20for%20every%20fact.md), where it stays.

## Proposal: removing an effect as a small change

[The effect set](Plan-20261129%20-%20The%20effect%20set.md) removes effects one at a time, each after the product owner compared it, so a removal has to be a change of a handful of files, every time (product owner, 2026-12-30).

**Why a removal is a sweep today.** An effect is named in two kinds of places:

| Kind | Rainbow | Plasma | What it is |
|--|--|--|--|
| Its own footprint | 5 files | 5 files | the header, its line in `module_types.cpp`, its unit test with the CMake line, its line in the golden frames |
| A stand-in | about 48 files | about 12 files | a test, a scenario, a doc page, a script or a screenshot that needs *an* effect and picked this one |

The stand-in uses are the sweep. They grow with every test written, since any effect at hand gets picked.

**The rule that keeps it small: outside its own footprint, only a reference effect is named.** The reference effects (⭐ Solid, Gradient, Twinkle, Lissajous, Noise) are the ones the effect set keeps, so a name that points at one of them stays valid through every removal.

1. **Tests take their stand-in by what they need, from one header.** `test/unit/light/stand_in.h` names a reference effect per need (`StillEffect` for one that lights every light, `MovingEffect` for one that changes each frame, `DeepEffect` for one that draws in 3D), with its type name beside it for the tests that build a state document. Replacing a stand-in is then one line.
2. **Tests that cover every effect walk the registry.** The grid sweep, the framerate and the channel-count tests already do; a test that names five effects to mean "several" walks it too.
3. **Scenarios, the tutorial, the MoonWalk and API examples and the screenshot bed name a reference effect.**
4. **A check holds the rule, as a ratchet.** `check_code` counts the files that name an effect type outside that type's footprint where the type is other than a reference effect. The count is recorded as it stands and only falls, so today's stand-in uses move when their effect is removed or their file is touched, and new ones are refused.
5. **`effect_footprint.py <Type>` is the contract of a removal.** A MoonDeck script that lists where a type is named, split into its footprint and its stand-in uses. An effect is ready to remove when the second list is empty, and the removal is the first list.

**What one removal then touches:** the header, the registration line, its unit test and CMake line, its golden frame line, one retirement line in `migrate.js`, one line in the release's MIGRATING entry for retired effects, and the regenerated `help.json`.

**What it costs:** the header and the check, about a day. Rainbow's removal is the one sweep left, and it is the one that pays: its 25 test files move to the header's stand-ins, which is most of the stand-in uses in the tree. An effect like Plasma, with about 12, moves its uses in the change that removes it, each under 20 files.

**It removes:** the decision below on which effect stands in for Rainbow, which the header answers once for every effect.

## Decisions

- **The words**: "effect preset" in prose where the kind matters, "preset" where the sentence already says which; identifiers take `Preset` for `Look` (`PresetPlayer`, `PresetTransition`). Open: `PresetTransition` against the existing `Transition`, and a name for the group's pushed preset.
- **The rename goes gradually, with no sweep** (product owner, 2026-12-30). New text says "effect preset". A doc, a help line or a UI text takes the word when its file is touched for another reason, every hit read and the verb left alone. An identifier goes whole, in one small change, when work touches it: a symbol half renamed is two names in the code. The names on the wire stay until step 5, since a group's members move together.
- **Rainbow's stand-in in tests**: the reference effects, through `stand_in.h` as the proposal above describes, so the tree holds one copy of each effect and a later removal finds its stand-in uses already gone. Open: the proposal's approval.
- **A saved Rainbow**: `migrate.js` renames the type to Gradient with `xRepeat` and `yRepeat` at 1; its `speed` retires, the tempo being the Effects card's.

## Steps

Each step is one change under 100 files, so the reviewer bot reads all of it.

1. ✅ **DemoReel out**: its header and its test, the registration, the special cases in the sweeps and the worker test that named it, the picker test on Noise, the doc mentions, a retirement line in `migrate.js` with its test and a MIGRATING entry. A playlist's tag item is what plays the effects in turn; the name drawn over the effect and the palette picked per effect go with it. The two constructs DemoReel alone used go with it: an effect's own `applyPending` and `Palettes::request`, the crossfade's structural-work test now on a modifier's rebuild. The gates pass, and on a C3 cube and an S3 matrix the type is refused with `unknown type`, by `POST /api/modules` and by a state document, which names where; a modifier added and removed live rebuilds the mapping with no reset.
2. ⏳ **The stand-in header, the ratchet check and `effect_footprint.py`**, with the count of stand-in uses recorded as it stands. Waits for the proposal's approval.
3. 🧪 **Rainbow out of the product**: the header, its registration and its card images, the tutorial on the reader's own `MyRainbowEffect` with Sine named as the small real loop, the MoonWalk and API examples on Gradient's `xRepeat`, the screenshot bed on Gradient. `migrate.js` restores a saved Rainbow as a Gradient with `xRepeat` and `yRepeat` at 1, `zRepeat` at 0, the picture Rainbow extruded through a cube, and `minRGB` at 0, Rainbow drawing every palette entry, and retires its `speed`, with a test and a MIGRATING entry. Gradient differs in four ways the entry names: a turn takes 8 beats of the tempo, which tops out at Rainbow's `speed` 31, the colors travel the other way, a panel shows the palette twice from corner to corner, and a wall shows one palette across its devices. DemoReel's card images, left behind by step 1, went with it. The gates pass, a board refuses the type with `unknown type`, and Gradient adds, takes its `xRepeat` and goes again over the API on a C3 cube. Open: the product owner's look at Gradient on the bench, the lights being off for this test.
4. 🧪 **Rainbow out of the tests**: each test names Gradient directly, the stand-in header waiting with step 2. The core fixtures and tests take Gradient by name, the restore test its `xRepeat` where it read Rainbow's `speed`; the extrude test loses a case the Spiral case already pins, and the group canvas test takes a plain stub for the mirrored effect, every reference effect being a region one. Rainbow's own test and its golden line are gone. The twelve scenarios name Gradient: nine pass on the host inside their recorded ranges, so no recorded number moved, and three are live only. Host suite 4,788 of 4,788, JS 660, Python 1,057. The gates pass. Open: the three live scenarios on a board, which clear a board's layouts, effects and drivers to build their own.
5. ⏳ **The look's names on the wire** (`lookChunk`, `lookAdvert`, `kLookAddress`) take the new word in one change with a MIGRATING entry for a group's members, once the identifiers around them have moved.
6. ⏳ **Each later removal** is a change of its own in [the effect set](Plan-20261129%20-%20The%20effect%20set.md): `effect_footprint.py` first, its stand-in uses moved, then its footprint.

## Verification

The host suite, the JS and Python tests and the docs check per step; a grep for the retired type as the last check of its removal; the product owner looks at Gradient at one repeat on x and on y on the bench, Rainbow being out of the tree since step 3.
