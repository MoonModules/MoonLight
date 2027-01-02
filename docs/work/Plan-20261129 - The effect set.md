# Plan: The effect set

Plan of 2026-11-29, a Feature, approved the same day; rephrased on 2026-11-30 into a review of every effect and rewritten compact on 2026-12-23 (product owner). Since 2026-12-29 (product owner) it holds the work on the shipped effects: the standard, the catalog and the pass. The mechanisms it built and the open core work are [Core light](Plan-20261229%20-%20Core%20light,%20one%20picture%20on%20every%20light.md), the effects and modifiers to add are [New effects and modifiers](Plan-20261229%20-%20New%20effects%20and%20modifiers.md), and each plan numbers its own steps from 1. **Goal: a curated set of compiled effects and MoonLive scripts that look their best on a single light, a strip, a panel and a cube alike, each one unaware of the device and the layout, written in one syntax, and as fast on a big fixture as before.**

## The standard

A **reference effect** meets every point below (product owner, 2026-12-22). Step 13 takes each shipped effect as far toward one as it allows; one that falls short keeps its reason: per device by design (text, games, instruments), waiting for lockstep (Game of Life, the boids), waiting for one group-wide audio analysis (the audio effects), or too costly as a whole picture (Fluid). The catalog shows which are reference effects, and the definition as the system holds it is in [moonlight.md](../explanation/architecture/moonlight.md#reference-effects).

- **Unaware of the device**: drawn in whole-picture coordinates on fleet time, so SuperSync splits it as the whole. Mirrored is the default footprint, and an effect declares region once its split-equals-whole test passes. Random comes from a counter-based generator keyed on position and fleet time.
- **Unaware of the layout**: a function of a light's position and time, as a fragment shader or a Pixelblaze pattern is, with no `dimensions()` declaration and no branch per dimension: one algorithm covers a single light, a strip, a panel and a cube (product owner, 2026-12-23). It gives a defined result on every layout; the catalog says where it looks best. A look that belongs to each light (twinkle, flicker, strobe) varies along every axis; an effect born on a line names its form on a panel and a cube (a wipe is a plane sweep, a meteor a streak per column).
- **Each device computes its own lights**: it needs no light of another device, one of two ways. *Per light*: its state belongs to the whole picture or to no light, so it colors each light from that light's position alone; it splits across devices with no lockstep and runs on a layer that holds only its lights ([Layers that hold only their lights](Plan-20261229%20-%20Core%20light,%20one%20picture%20on%20every%20light.md#layers-that-hold-only-their-lights)). *Whole in lockstep*: an effect with state between lights (Life, the boids) has every device simulate the whole picture from the same start on fleet time and show its own part (Core light's step 13). Until Halo or lockstep is built, such an effect (Fire2012's heat, Life, the wave equation, trail and fluid transport, blur) stays Mirrored or draws into a coarse grid its lights sample.
- **Sized by the picture**: feature sizes relative to the picture, and a feature under 2 lights is dropped, the Nyquist limit.
- **Passes the hard checks** on every size of the sweep, **measured** on a board against its previous form, and on the C3 when it computes in float (product owner, 2026-12-29), **pinned** by golden, behavior and split-equals-whole tests, and **documented** on its card.
- **SuperSync-enabled and writable as a script**: it carries the SuperSync tag, and the same effect can be written as a MoonLive script whose source reads as close to the compiled one as the two languages allow (the one syntax below). A direction to work toward rather than a gate (product owner, 2026-12-23): Core light's steps 4 to 8 close the gap.

**One set, judged from one light up**: a single light, then a strip, a panel and a cube, the gaps of each filled before the next (product owner, 2026-12-22).

- **A single light** reads every effect as a color over time; its own set is Candle, Strobe and Breathe, and a color chase for a DMX par rig.
- **A strip** is laid out `1 × N`, as 1D runs along y ([why](../explanation/architecture/moonlight.md#dimensionality)). A field effect on a strip reads as a moving gradient; a shape, sprite, text or game loses its picture. A path through the field (a line, circle or spiral of the strip's lights in the effect's space) brings a whole field to a strip, and SuperSync offsets make several strips one picture. A strip owner expects the WLED and FastLED classics: WLED marks 163 of 218 effects as 1D, MoonLight declared 2 of 80 compiled effects and 5 of 34 scripts (2026-12-22).
- **A cube** is seen through: a cube effect lights about 5 to 20% of its voxels as points, lines, planes and thin shells moving through all three axes, and a dense field shows as its isosurface. The product owner's eyes on the bench cubes judge the look.

**One syntax**: `tick()` once a frame and `light()` once a light, in both languages. A compiled effect uses `LightEffectBase`, whose `frame()` returns a `Frame` its static `light(p, f)` reads ([why](../../src/light/effects/LightEffectBase.h)); the names converge when scripts gain `light()` (Core light's step 5).

**As fast as before**: alone, the canvas's origin is 0 and the whole picture is the device's box. Each step is measured before and after on a device without SuperSync and on the largest HUB75 panel on the bench (64x64 today), and stays only when it costs nothing measurable there. Effects that paint primitives keep painting them; effects with per-light state (heat maps, ripples, trails, automata) need lockstep.

## The review criteria

Each effect gets a row: **value** (keep, merge, move to the other home, drop, or -lite), **home** by the docs' rule ("Script first, always"; compiled for particle pools in 3D, N-body state, per-light state past the 64-byte arena, bulk audio internals, file and network input, sprites and games, or a measured per-light cost too high on a big fixture), **unaware of the layout**, **SuperSync** (ready, ready after one named change, or needing lockstep), **on a single light**, **on a strip**, **best on** with the smallest grid, **density**, **flash and RAM** on the classic ESP32. Columns to add from step 7: the hard checks per size, audio depth, cost per light, measured density, frame-rate independence, test coverage, palette or own colors, controls count, origin and license.

**The hard checks**, by a scenario sweep at 1x60, 60x1, 16x16, 64x64, 7x7x7 and 128x128, rule out a broken look: **alive** (changes, not all black or one color), **in band** (lit share and brightness, 5 to 20% on a cube), **not aliased** (no feature under 2 lights, from the spectrum), **smooth** (about one light a frame at default speed), **readable** (glyphs at least 5 lights tall), **split equals whole** (as `unit_GroupCanvas.cpp`), **sparse equals dense** (the same lights rendered on a hollow layout and on the full box agree).

## The review's verdicts

The Researcher review of 2026-11-30 judged all 80 compiled effects and 34 scripts from their code, nothing rendered; its per-effect tables are in git (`git show 660b4e558:"docs/work/Plan-20261129 - The effect set, on strips, panels and cubes.md"`). Step 7's measurements replace its judgments of best-on and density.

- **Merges**: ColorTrails into Trails (a flow mode), LavaLamp into Metaballs (a palette mode), MoonMan into SpriteFountain, PolarNoise into Aurora (its controls are a subset), Random and StarSky into Twinkle (step 5), Rings into Pulse, Spectrum into GEQ (its ballistics as GEQ's smoothing), Spiral or `octopus.mle` (one of them), WaterRipple into BeatRipples (crediting Hugo Elias); scripts crosshair into lines, random-pixel, sparkle and twinkle-stars into Twinkle, mh-wowi into mh-sweep, noise into compiled Noise. DemoReel into the playlist's tag item (built 2026-12-30: a tag item steps through the effects carrying a tag, all effects among them); its removal is in [Repo-wide sweeps](Plan-20261230%20-%20Repo-wide%20sweeps.md).
- **Moves to script**: Ballpit (the script gains `tilt` and `drag`), DistortionWaves, Particles, Praxis, SdfShapes (as `metal.mle`), Sine (`plasma.mle` with z), StarField (as the 3D starfield), Trails. No script moves to C++.
- **Acted on in full**: 80 compiled effects become 63, the scripts go to 33, and up to 45,784 B of class flash is freed on every firmware.
- **-lite candidates**, class bytes on the classic: MoonFlock 11,854, Aurora 10,800, FixedPoint 10,210, FseqPlayer 10,175, SheetMusic 9,525, PolarNoise 9,277, Strings 9,271, AudioSpectrum 6,654, ColorTrails 6,396, Trails 6,065, Fluid 5,959, Swirl 5,557, RubiksCube 5,490, Nebula 5,022, Keyboard 4,084 (116,339 B); then the pixel-art and game tier, 33,518 B. Kept on -lite whatever their size: Rainbow, Solid, Lines, Plasma, Noise, Fire, Pulse, Rain, SphereMove, Ripples, Twinkle, BouncingBalls, Lissajous, GEQ, FreqMatrix, NoiseMeter, Text, NetworkReceive, Picture, MovingHead, DemoReel, GameOfLife.
- **Names shared** by a script and a compiled effect (Rain, Pulse, Ripples, Plasma, Noise, Lines, Aurora, Trails, Nebula, Fluid, Ballpit, Spectrum): the scripts are renamed.
- **Caveats**: the script and compiled Aurora, Trails and Nebula are "the same" by the docs, not by a frame comparison; Raymarch, Flock, MoonFlock and Swirl need an FPU, so the C3 cubes lack them; Swirl carries its own particle engine rather than `particles::` (2026-11-29); a script stand-in takes executable internal RAM, the region WiFi uses on the classic.

## The textbook

| Source | Used for |
|--|--|
| LED cube practice: sparse primitives through the volume | The cube set and the density target |
| OpenGL viewport and scissor; sort-first rendering (Molnar et al., 1994) | SuperSync in the canvas and the script runtime |
| Fragment shaders; Pixelblaze's mapper (normalized coordinates, the map unseen) | `light()`, and effects unaware of the layout, in fixed point since a C3 has no FPU |
| Nyquist-Shannon; mipmaps (Williams, 1983) | The 2-light floor |
| Counter-based random (Salmon et al., "Random123", 2011) | The default random |
| Affine transforms in homogeneous coordinates (Foley and van Dam) | Rotate in 3D |
| Cube mapping (Greene, 1986) | The shell modifier |
| Marching cubes and isosurfaces (Lorensen and Cline, 1987) | Dense fields shown sparse |
| Uniform directions on a sphere (Archimedes' hat-box theorem) | The round burst of New effects' step 15 |

## Dependencies

- **[Core light](Plan-20261229%20-%20Core%20light,%20one%20picture%20on%20every%20light.md) owns the foundation the three plans share**, its steps 1 to 9, done. Nothing here waits for a foundation step.
- **Step 13's pass** moves each effect's per-frame draws onto keys (Core light's step 12, hashed randomness) and leaves a neighbor-reading or simulating effect Mirrored, step 12's Fire2012 among them, until Halo and Whole (Core light's step 11) or lockstep (its step 13) is built.
- **Core light's step 24** removes `dimensions()` and the copy through the depth once step 13 has taken the last declaration.
- **A reference effect that simulates** needs deterministic lockstep (Core light's step 13) and integer or fixed point, since floats differ between chips (Life is integer already, Flock and MoonFlock need fixed-point boids). An audio effect needs one group-wide audio analysis, in Core light's backlog beside the global tempo and intensity every reference effect reads.
- **[New effects and modifiers](Plan-20261229%20-%20New%20effects%20and%20modifiers.md)** builds on the catalog and the pass: its cube effects come after step 16, as batch C3 before D3.
- **Cited, staying where they are**: Plan-20261123, effects on the GPU, whose shader effect takes the `light()` interface of Core light's steps 1 and 5; `docs/design/moonlive.md` and `docs/design/effects-power-functions-inventory.md`.

## Batches

The steps of the three plans are worked in batches (product owner, 2026-12-28): each batch is one topic and one pull request under 100 files, built on the host with its tests green, then flashed once and judged on the bench before the next batch starts. A batch's board session measures cost per light before and after with [bench_effects](../../moondeck/MoonDeck.md#bench_effects) `--host`.

| Batch | Plan | Steps | Its board session |
|--|--|--|--|
| A. Foundations, done | Core light | 1 to 9 | Cube 4 (C3) and the 64 x 64 panel (S3): cost per light against the numbers of step 7 here, Fire's look on the one generator, the cost of `light()` a light |
| W. One game across the cubes | Core light | 11 for Whole and 13 for lockstep, Game of Life first (product owner, 2026-12-28) | The four cubes as one 28 x 7 x 7 game for an hour, a cube restarted |
| B. The catalog cleaned up | The effect set | 8 to 11, a row of their tables at a time | Each row's new form beside the old one, compared by the product owner before the old one leaves; cost per light; the -lite saving on the Olimex |
| C1. The pass: pictures carried on own lights | The effect set | 12, and 13 for that group of the worklist in Core light's step 2 | The fire on a strip, a panel and a cube |
| C2. The pass: formulas on the device's size | The effect set | 13 for that group, with 14 and 15 | Two boards as one picture |
| C3. The pass: own moving objects | The effect set | 13 for that group, with 16 | Two boards as one picture; the cubes for the real z |
| C4. The pass: the audio state | The effect set | 13 for that group, with 17 | Two boards on one sound |
| C5. The pass: the review columns | The effect set | 18, 19 and 20, and 13 for the worklist's others | One light, the 300-light strip |
| D1. New effects for a strip | New effects | 1 to 4 | The 300-light strip, then several strips as one |
| D2. New effects for a panel | New effects | 5 and 6 | The 64 x 64 panel |
| D3. New effects for a cube | New effects | 7 to 12, with 13 | The four cubes, alone and in SuperSync |
| E. Modifiers | Core light, New effects | Core light's 16 and 17, then New effects' 14 | Two boards under each fold |
| F. Fireworks as a show | New effects | 15 | The largest panel on the bench |

Core light's step 10, the scramble, comes before B, since it moves every golden frame once. B comes before the C batches, so the pass touches what the merges keep. C3 comes before D3, which builds New effects' step 11 on its pool. Batch W comes after batch A, beside B, which shares no file with it; Halo follows there, and an effect that needs Halo, Whole or lockstep stays mirrored through the C batches until it has it.

## Steps

In the order they are worked: what is done, then the catalog a row at a time, then the pass over every shipped effect. A step of another plan is named with its plan.

### Done

1. ✅ **`light()` for compiled effects**: `LightEffectBase`, Plasma on it with its golden frame unchanged and its frame time matching the hand-written loop ([LightEffectBase.h](../../src/light/effects/LightEffectBase.h)).
2. ✅ **Rain with splashes**, the first `light()` effect, on the four cubes in SuperSync (2026-11-30).
3. ✅ **Planes**: sweep and rotate as one distance-to-a-plane formula, a slab on a cube, a line on a panel, a dot on a strip; split equals whole on nine boards and two stacked cubes (2026-11-30).
4. ✅ **Rotate on the fleet clock**, its angle from `FleetTime::msAt`, so the cubes turn together (2026-11-30).

### The reference

5. ✅ **Twinkle, the reference sparkle and the default effect** in Pulse's place: Random and StarSky merged into one effect, each light's phase and period from `hashInt` of its position, as TwinkleFox does, so SuperSync splits it once Core light's step 1 makes positions whole-picture, so it reads no neighbor and a sparse layout equals a dense one. A mode is the brightness curve over a light's cycle: Random (on at full, then a fade), Twinklefox (TwinkleFox's fast attack and slower decay), Twinklecat (on at once, a slow fade), Colortwinkles (an even rise and fall). Density is the share of lights lit, so a 60-light strip shows as full a sky as a wall; the color is the active palette's at the light's hash, palettes and effects staying independent (product owner, 2026-12-23), and a floor is the brightness a light keeps between twinkles. StarSky's look stays as a documented setting: twinklefox, a low bpm, density near 10, floor near 40, and a new global Starlight palette after star colors by spectral class (Mitchell Charity, "What color is a star?", 2001): mostly white and blue-white, some pale yellow, a rare orange or red, each star keeping its color by its hash. Dissolve stays its own effect and Glitter a Rainbow control.
6. ✅ **Lissajous, the reference line**, sparse on every layout where Plasma is dense (product owner, 2026-12-23): rebuilt on `light()` as one curve of three oscillators, x = sin(a·t + φx), y = sin(b·t), z = sin(c·t + φz), so a single light, a strip, a panel and a cube run the same algorithm. Each row of the longest axis inverts its oscillator (an arcsine over the row's edges) into the 2·b stretches of the curve in that row, each lit stretch a chord; `frame()` computes every row's chords once, and a light slab-tests its row's chords on the other two axes; an axis one light wide matches every value. A length control sets how much of the curve is lit, a dot up to the whole figure, and a light's place behind the head gives its trail brightness and its palette color, so it reads no neighbor and the layer's fade goes. Built 2026-12-23: 4.1 ms a frame on the S3 64 x 64 (Plasma 2.2 ms) and 0.7 ms on the classic 7 x 7 x 7 cube (Plasma 0.32 ms), 3.3 KB of chords at 64 x 64; judged good by the product owner on 2026-12-25.

### Measure

7. ✅ **Measure first**: the hard-check sweep, cost per light (µs per 1,000 lights, classic and C3) and lit share for every effect, filling the new columns. The host sweep is [bench_effects](../../moondeck/MoonDeck.md#bench_effects), built 2026-12-25: 114 effects and scripts through the six sizes in under a minute, with lit share, the alive, band, aliasing and smooth checks, split equals whole and sparse equals dense; readable is read from the code. Its first run: split equals whole holds for exactly the SuperSync-tagged effects, and sparse equals dense fails only for DemoReel and the scripts drawing by index (ballpit, ember, rain, random-pixel, sparkle). With `--host` it measures each compiled effect's cost on a board, each on a 7 x 7 x 7 cube of 343 lights (2026-12-25). On the classic Aurora costs 12.5 ms a frame, Nebula, MoonFlock, PolarNoise and Fluid 4 to 5 ms, Trails 3 ms, Ripples and Raymarch 2 ms, and 63 of 80 under 1 ms, Solid's 0.13 ms being the floor; a second run read a median 39% higher, so one run on the classic gives the order, not the number. On the C3 (8.1.0-dev.47, the `-Os` build, without MoonFlock, Flock, Swirl and Raymarch) the median effect costs what it costs on the classic, but the effects that compute in floating point with a square root or a sine cost several times more on the chip without a floating-point unit: Ripples 14.4 ms (6.9x), SphereMove 3.6 ms (5.6x), BouncingBalls 1.1 ms (3.9x); Aurora 10.3 ms, Fluid and Nebula 6 ms, PolarNoise 3.9 ms, Trails 2.7 ms, Lissajous 1.3 ms, Twinkle 0.29 ms, and 57 of 76 under 1 ms. Against 8.0.0-dev.338 on the same cube, where two runs agreed, the median effect costs 8% less, and the cube's own Planes runs at 84 frames a second where it ran at 85, a tick of 11.9 ms on both. FixedPoint varies between runs on both boards (0.3 to 2.9 ms). The C3 restarted once on its interrupt watchdog in one of three runs, under an effect the run did not name. The 34 scripts, lent to each board for the run (2026-12-26), all compile and run on both: 24 of 34 under 1 ms on the classic and 22 on the C3. A script beside its compiled namesake, classic then C3, in ms: aurora 12.7 and 14.4 against 12.5 and 10.3, nebula 6.5 and 8.9 against 5.1 and 5.7, trails 4.6 and 6.0 against 3.0 and 2.7, fluid 3.8 and 5.7 against 4.3 and 6.0, plasma 0.47 and 0.61 against 0.34 and 0.42, noise 0.53 and 0.58 against 1.1 and 1.8, ripples 0.72 and 1.0 against 2.1 and 14.4; a namesake is the same look by the docs, not by a frame comparison. A full `--host` run writes the row of every effect and script to `build/effects/cost-<device>.md`.

### The catalog cleaned up

8. ⏳ **The merges**, each keeping the absorbed look and attribution, a row of the table at a time.
9. ⏳ **The moves to script**, where step 7's numbers allow, a row at a time.
10. ⏳ **Shared names** renamed on the script side, a row at a time.
11. ⏳ **The -lite set**: the candidates left out of the 4 MB firmware, the saving measured, checked on the Olimex first, a row at a time.

**One row at a time** (product owner, 2026-12-29). Each row below is a judgment of its own: the new form is built beside the old one, both run on a board, the product owner compares them, and the old one leaves only on that verdict, with its migration entry. A row's status: ⏳ open, 🧪 built beside the old one and waiting for the comparison, ✅ decided and done, ❌ kept as it is.

A trial of all of steps 8 to 10 was built on the host on 2026-12-29, measured, and taken out again unjudged; its measurements are the tables' third column. Cost is µs a frame on the C3 cube (343 lights), flash is class bytes on esp32-lite.

**Step 8, compiled merges**

| Row | Merge | The trial found | Status |
|--|--|--|--|
| M1 | ColorTrails into Trails, as `field` shear or radial and `emitters` orbit, figure, border or all | Byte-identical to ColorTrails in 36 probes; 1,009 B saved; Trails 2,637 µs after against ColorTrails 1,575 before | ⏳ |
| M2 | LavaLamp into Metaballs, as `mode` lava | Done 2026-12-29: `mode` lava and `intensity` on Metaballs render the lamp's golden frame at `bpm` 8, `radius` 36, `count` 3 and `intensity` 199; the product owner compared the two, LavaLamp is removed, and a backup restores it as Metaballs in lava mode | ✅ |
| M3 | MoonMan into SpriteFountain, as `motion` cross | A new look (one MoonMan leading `rate` pairs of invaders); 2,531 B saved. MoonMan is built on Pacman and gains game logic later, which speaks for keeping it its own effect (product owner, 2026-12-29) | ⏳ |
| M4 | PolarNoise into Aurora, as `mode` field | PolarNoise's golden frame unchanged; 9,202 B saved | ⏳ |
| M5 | Rings into Pulse, as `mode` rings | A changed look: each ring starts at a place of its own; 1,394 B saved | ⏳ |
| M6 | Spectrum into GEQ, with `attack` and `release` | GEQ's `ripple` draws the peaks; 1,678 B saved | ⏳ |
| M7 | WaterRipple into BeatRipples, as `mode` height | The palette sets the colors; 1,844 B saved | ⏳ |
| M8 | Spiral or `octopus.mle`, one of them | Different looks; Spiral 113 µs, `octopus.mle` 1,064 µs; Spiral holds 1,967 B | ⏳ |

**Step 8, script merges**

| Row | Merge | The trial found | Status |
|--|--|--|--|
| S1 | `lines.mle` and `crosshair.mle` as one | `crosshair` with `spread` 0 draws the two lines alone, through `line()`, 398 µs | ⏳ |
| S2 | `random-pixel.mle` into `sparkle.mle` | | ⏳ |
| S3 | `mh-wowi.mle` into `mh-sweep.mle`, which gains `pan`, `tilt` and `zoom` | Wowi's sweep is formation 3 with both rates at 30 and both ranges near 40 | ⏳ |
| S4 | `noise.mle` into the compiled Noise | The script ran at 569 µs against Noise's 1,784, which speaks for keeping the script | ⏳ |

**Step 9, moves to script**: the twin script is written beside the compiled effect, and one of the two leaves on the verdict.

| Row | Compiled | Script twin | The trial found (compiled, script, class bytes) | Status |
|--|--|--|--|--|
| V1 | Ballpit | `ballpit.mle` with `tilt` and `drag`, on a new builtin `poolForce` | 1,332 µs, 756 µs before `tilt`, 2,511 B. The script draws about six points where the compiled pit piles sized balls; a twin needs a sized render in the script vocabulary | ⏳ |
| V2 | DistortionWaves | `distortion-waves.mle`, as `light()` | The same picture; 117 µs, 1,795 µs, 852 B | ⏳ |
| V3 | Particles | `particles.mle` | Streaks where the compiled one draws dots; 215 µs, 500 µs, 2,830 B | ⏳ |
| V4 | Praxis | `praxis.mle`, as `light()` | The same picture; 177 µs, 1,533 µs, 1,218 B | ⏳ |
| V5 | SdfShapes | `metal.mle`, shipped | Different looks; 302 µs, 2,689 µs, 1,849 B | ⏳ |
| V6 | Sine | a `light()` twin, replacing `plasma.mle` | The same picture; 108 µs, 1,798 µs, 778 B | ⏳ |
| V7 | StarField | `starfield.mle`, stateless and through a cube's depth | A close look; 125 µs, 506 µs, 1,697 B | ⏳ |
| V8 | Trails | `trails.mle`, shipped | Different looks; 2,637 µs, 5,449 µs, 6,274 B | ⏳ |

A formula as `light()` cost about 5 µs a light on the C3, 9 to 17 times its compiled twin, for under 2 KB of flash each (V2, V4, V6).

**Step 10, names**: the name each script would take (product owner's pick, 2026-12-29); a script on a device keeps running under its old name.

| Row | Script | Name | Note | Status |
|--|--|--|--|--|
| N1 | `rain.mle` | `drizzle.mle` | | ⏳ |
| N2 | `pulse.mle` | `beat-flash.mle` | The palette script `beat-flash.mlp` has the same base name | ⏳ |
| N3 | `ripples.mle` | `interference.mle` | | ⏳ |
| N4 | `plasma.mle` | `sine-waves.mle` | With V6 | ⏳ |
| N5 | `aurora.mle` | `curtains.mle` | | ⏳ |
| N6 | `trails.mle` | `drift.mle` | With V8 | ⏳ |
| N7 | `nebula.mle` | `cloud.mle` | | ⏳ |
| N8 | `fluid.mle` | `dye.mle` | | ⏳ |

**Step 11, the -lite set**: class bytes on the esp32-lite image of 2026-12-28, where all effects hold 281,029 B of 2,474,672 B. Every candidate is in the image until its row is decided.

| Row | Candidate | Bytes | Status |
|--|--|--|--|
| L1 | MoonFlock | 12,272 | ⏳ |
| L2 | Aurora | 10,929 | ⏳ |
| L3 | FixedPoint | 10,509 | ⏳ |
| L4 | SheetMusic | 10,050 | ⏳ |
| L5 | PolarNoise | 9,485 | ⏳ |
| L6 | Strings | 8,863 | ⏳ |
| L7 | AudioSpectrum | 7,183 | ⏳ |
| L8 | ColorTrails | 7,164 | ⏳ |
| L9 | Trails | 6,274 | ⏳ |
| L10 | FseqPlayer | 6,007 | ⏳ |
| L11 | Swirl | 5,838 | ⏳ |
| L12 | Fluid | 5,711 | ⏳ |
| L13 | Nebula | 5,289 | ⏳ |
| L14 | Keyboard | 4,191 | ⏳ |
| L15 | RubiksCube | 3,078 | ⏳ |
| L16 | Breakout | 4,197 | ⏳ |
| L17 | GEQ3D | 3,974 | ⏳ |
| L18 | FishTank | 3,773 | ⏳ |
| L19 | Raymarch | 3,681 | ⏳ |
| L20 | MoonMan | 3,638 | ⏳ |
| L21 | Pong | 3,465 | ⏳ |
| L22 | SpriteFountain | 3,173 | ⏳ |
| L23 | MoonInvaders | 3,134 | ⏳ |
| L24 | DrumKit | 2,982 | ⏳ |
| L25 | FlyingToasters | 2,966 | ⏳ |

### The pass, from one light up

12. ⏳ **A fire for every layout**, the pass's first effect: Fire2012 generalized (heat per light rising along y and spreading in x and z; one heat byte a light, lockstep under SuperSync) against a stateless noise fire (as WLED's Firenoise), judged side by side on all four layouts; the better one becomes the reference fire. The noise fire meets every point of the standard; Fire2012 reads its neighbors' heat, so it falls short by design if its look wins.
13. ⏳ **One pass per effect**, every compiled effect and script: whole-picture coordinates on fleet time (Core light's steps 1 to 9), picture-relative sizes with the 2-light floor, its `dimensions()` removed, a line-born look given its panel and cube form, the hard checks passed, frame time before and after. With the last declaration gone, [Core light](Plan-20261229%20-%20Core%20light,%20one%20picture%20on%20every%20light.md)'s step 24 removes `dimensions()` and the copy through the depth. Steps 14 to 20 are its parts.
14. ⏳ **The ready formula effects onto `light()`**: Tunnel, and Spiral and PolarNoise if their merges keep them compiled, once PolarLut centres on the whole picture.
15. ⏳ **Dense fields thinned**: a threshold control giving Plasma, Noise and PolarNoise (in Aurora after step 8) an isosurface, as Aurora's `contrast` does. Noise's is built (2026-12-30): Noise is a reference effect, the density its threshold, the tempo its motion, its scale a count of blobs across the picture.
16. ⏳ **Sparse fields given a real z**: Particles, StarField, Rings, Metaballs, Spiral, Fireworks, Flock, MoonFlock, BouncingBalls, those steps 8 and 9 leave compiled.
17. ⏳ **Pulse in wall coordinates**: a shell's origin and radius measured in the whole picture, its travel and width shares of the picture's diagonal, so one shell crosses every device of a wall. The drifting origin and the idle clock come from fleet time, so the members agree without sound; with sound every member needs the same audio frame, the group-wide analysis in Core light's backlog. It declares region once its split passes. Verified by: split equals whole on nine boards with `audioGain` 0, its golden frames, and two boards on one sound (batch C4).
18. ⏳ **A single light**: the "on a single light" column for every effect; Candle, Strobe, Breathe and a par rig's color chase named as its set.
19. ⏳ **The strip review**: the "on a strip" column judged from the code, then seen on a 300-light bench strip; the best looks lead a strip's picker.
20. ⏳ **Effects marked for what they suit**, by layout and smallest grid, so each picker leads with its best.

## Backlog

- **Absorbed cards**: real z variation for 2D effects, BouncingBalls onto the particle kernel, and the MoonLive language Core light's steps 4 to 8 built.
- **Open questions**: WLED's two- and three-color effects against MoonLight's one palette; a uniform scale, as a zoom of whole-picture coordinates, taken up in step 13.
- **Open**: Rain's floor costs most of its 2.1 ms on the C3 (each column's splash ring computed once a frame would fix it); trail effects through the volume wait for Halo and Whole, Game of Life for lockstep; the 🗼 tag on three moving-head scripts is missing from the legend in `how-moonlight-works.md`; a cube preset set for the Control desk once the cube effects exist.
