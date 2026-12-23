# Plan: The effect set, on strips, panels and cubes

Plan of 2026-11-29, a Feature, approved the same day and rephrased on 2026-11-30 into a review of every effect (product owner). **Goal: a comprehensive, curated set of compiled effects and MoonLive scripts that look their best on a LED strip, a panel and a cube alike: each effect reviewed for its value, its home, its look on every layout, what it works best on and what it costs; the effects the set lacks added, from a single light and a strip up to a cube; scripts and compiled effects written in one syntax; and every effect drawing across devices in SuperSync without its code knowing, as fast on a big fixture as before.**

## Reference effects

A reference effect meets every standard of this plan (product owner, 2026-12-22). Step 44 takes each shipped effect as far toward one as it allows. One that falls short keeps its reason in the review table: per device by design (text, games, instruments), waiting for deterministic lockstep (Game of Life, the boids), waiting for one group-wide audio analysis (the audio effects), or too costly to run as a whole picture (Fluid). The catalog shows which are reference effects. The definition moves to [moonlight.md](../explanation/architecture/moonlight.md) when the plan is done.

- **Unaware of the device**: drawn in whole-picture coordinates on fleet time, so SuperSync splits it as the whole.
- **Unaware of the layout**: a function of position and time, with no `dimensions()` declaration, as [the next section](#every-effect-is-unaware-of-the-layout) says.
- **Sized by the picture**: its feature sizes relative to the picture, with the 2-light floor.
- **Passes [the hard checks](#the-review-criteria)** on every size of the sweep.
- **Measured**: its frame time on the classic and the C3.
- **Pinned by its tests**: golden, behavior, and split equals whole.
- **Documented**: its card.

## Every effect is unaware of the layout

Every effect we ship, compiled or MoonLive, is unaware of the layout and of the region it is projected on (product owner, 2026-12-22). It is a function of a light's position in the whole picture and of time, as a fragment shader is and a Pixelblaze pattern is, and its look follows from the lights it is given. SuperSync makes an effect unaware of the device the same way, so one pass per effect does both (step 44).

- **It runs on every layout; the catalog says where it looks its best.** Every effect gives a defined result on a single light, a strip, a panel and a cube, with no crash or blank from the shape. Text on a strip is a defined result, not a good look, and the review marks it so.
- **The set is one set, not 1D, 2D and 3D effects.** `dimensions()` is the worklist: an effect still declaring D1 or D2 computes its first column or front slice and leaves `Layer::extrude` to copy it, which is the layout awareness this removes. A look that belongs to each light (a twinkle, a flicker, a strobe) varies along every axis, so a panel twinkles light by light rather than row by row; an effect with lower-dimensional state has each light read its own spot in it, a lookup that costs what the copy did. Once no effect declares one, `dimensions()`, `Layer::extrude` and the layer's warning about a 1D effect on a row go, each effect's frame time measured before and after (step 44).
- **An effect born on a line names its form on a panel and a cube**: a wipe on a panel is a plane sweep, as Planes draws it, and a meteor a streak per column with its own phase.
- **Feature sizes follow the picture, with a floor of 2 lights.** Blob size, wavelength and stroke width are relative to the picture, so the look is the same at 16x16 and at 128x128. A feature under 2 lights is dropped rather than drawn, the Nyquist limit, so a small display loses detail instead of aliasing. The physical size and the viewing distance are the owner's to know, through one uniform scale control (an open question in the backlog).
- **Every shipped effect goes as far toward a [reference effect](#reference-effects) as it allows**, effect by effect in step 44.
- **The review runs from one light up**: each effect is judged on a single light, then a strip, a panel and a cube, and the gaps of each are filled before the next (product owner, 2026-12-22). v8.0.0 shipped the `light()` base, Rain, Planes and Rotate on the fleet clock, aimed at SuperSynced cubes; the rest follows this order.

## A single light is first-class

A bulb, a par or a lamp is one light: every effect reads on it as a color over time. The looks that suit a single light best are its own set: Candle, Strobe and Breathe, and for a DMX par rig a color chase.

## Strips are first-class

MoonLight suits the user with one LED strip as much as the one with a wall of cubes, so the set holds the best looks on a strip and every effect is judged on one. A strip owner expects the WLED and FastLED classics (twinkles above all, meteor, scanner, wipe, theater, Pride, Pacifica, the DemoReel100 six). WLED marks 163 of its 218 effects as working in 1D, ewowi/MoonLight had 41 of 86, and MoonLight declares 2 of 80 compiled effects and 5 of 34 scripts (2026-12-22).

- **A strip is a column**: 1D runs along y ([why](../explanation/architecture/moonlight.md#dimensionality)), so a strip is laid out `1 × N`, and on `N × 1` the layer's card warns that a 1D effect lights one color there.

- **An effect on a strip draws one line of its field**, the column at x=0 and z=0. A field effect (Plasma, Noise, Aurora, Rainbow) reads as a moving gradient and works; a shape, sprite, text or game effect loses its picture and does not.
- **The textbook way to bring a whole field to a strip is a path through its space**: the strip's lights placed along a line, a circle or a spiral in the effect's coordinates, which a layout or a modifier does, so the effect is unchanged.
- **Several strips are one picture the same way cubes are**: in SuperSync a strip's offset places it in the whole, so a row of strips on a fence or along a stage edge plays one long effect.

## The look on a cube: sparse, through the volume

A cube is seen through. A few lit voxels with dark space around them give depth and parallax; a filled volume hides its inside behind its outside and reads as a glowing block. So a cube effect lights about 5 to 20% of its voxels, as points, lines, planes and thin shells moving through all three axes; a dense effect earns its place as a thin surface, an isosurface of its field. The product owner's eyes on the bench cubes are the measure of "looks good" (CLAUDE.md, principle 4).

## The review criteria

Each effect answers these, in the table below:

- **Value**: keep, merge into another, move to the other home, or drop. A near-duplicate merges; a demo or test effect stays only where it serves testing; a unique look or a faithful port of a well-known effect (WLED, FastLED, Aurora, troyhacks) stays; a large effect with a niche look is a -lite candidate.
- **Home, script or compiled**, by the docs' rule: "Script first, always. Move to C++ when you need something the vocabulary does not have, or when the per-light cost is the problem" (`generative-effects.md:157`), and "the vocabulary follows the compiled modules" (`moonlive.md:82`). A stateless per-light formula of position and time is a script. Particle pools in 3D, N-body state, per-light state past the script's 64-byte arena, audio internals in bulk, file and network input, sprite and game logic, or a measured per-light cost too high on a big fixture, keep an effect compiled.
- **Unaware of the layout**: a function of whole-picture position and time, with no `dimensions()` declaration; feature sizes relative to the picture, with the 2-light floor.
- **SuperSync**: Region or Mirrored today, and ready (a pure function of position and time), ready after one named change, or needing lockstep.
- **On a single light**: a look over time, or one color that says nothing; and the best looks on a single light named as a set.
- **On a strip**: reads well along its line, or loses its picture; and the best looks on a strip named as a set.
- **Best on**: strip, small matrix, large matrix, cube or any, with the smallest grid it reads on.
- **Density**: sparse, medium or dense.
- **Flash and RAM**: class-attributed bytes on the classic ESP32 firmware (shared power functions not counted), and what it allocates per light; the large effects of low value on a 4 MB board are the -lite candidates.

**The hard checks**, measured by a scenario sweep that renders every effect at 1x60 and 60x1, 16x16, 64x64, 7x7x7 and 128x128. They rule out a broken look; the product owner's eyes judge a good one.

- **Alive**: the frame changes over time, and is not all black or all one color.
- **In band**: the lit share and the brightness stay inside a band, 5 to 20% lit on a cube.
- **Not aliased**: no feature narrower than 2 lights, measured from the frame's spectrum.
- **Smooth**: a feature moves at most about one light a frame at the default speed.
- **Readable**: text and glyphs at least 5 lights tall where the effect shows them.
- **Split equals whole**: rendered across devices, the picture equals the whole, as `unit_GroupCanvas.cpp` checks.

Criteria to add as columns, in this order: the hard checks per size; on a single light and on a strip (above, judged and then seen on one); audio depth (none, level, bands, onsets, notes); measured cost per light (µs per 1,000 lights on the classic and the C3); measured density (lit share off a rendered frame at 16x16 and 7x7x7); frame-rate independence; test coverage (golden, behavior, split-equals-whole); palette-driven or own colors; controls count; RAM per light and whether it degrades visibly; origin and license.

## The review

Researcher review of 2026-11-30: facts read from each header and script; Value, Best on and Density are judgments, nothing rendered. Columns as the criteria above.

### Compiled effects

| Effect | Kind | D | SuperSync | Best on | Density | Flash B / RAM | Value | Notes |
|--|--|--|--|--|--|--|--|--|
| AudioSpectrum | C++ | 2, extruded | Mirrored; blocked: audio state, hit timers | large matrix; readouts need rows | medium | 6,654 / none | keep (test): the audio test instrument, compares two engines | U. Third flat bar analyzer beside GEQ and Spectrum. -lite candidate |
| Aurora | C++ | 3 | Mirrored; nearly ready: eased peak/floor window is accumulated; PolarLut is device-centred | round fixture or large matrix; curtains need room | medium, `contrast` thins | 10,800 / PolarLut 2 to 4 B per light, declines when large | keep | G, U. `aurora.mle` is the same effect per generative-effects.md. One fbm per layer per light. -lite |
| Ballpit | C++ | 2, extruded | Mirrored; blocked: accumulated pool (spawn is hashed) | matrix; needs a floor | sparse | 2,373 / 40-ball pool, about 0.8 KB | move to script: `ballpit.mle` makes the same kernel calls | G. C++ adds `tilt` and `drag`; the script lacks them |
| BeatRipples | C++ | 2, extruded | Mirrored; blocked: audio state, wave field | matrix; wave needs area | medium | 3,077 / 4 B per light | keep, absorbing WaterRipple | U. Has idle `rain`, so it already is WaterRipple without sound |
| BeatSweep | C++ | 2, extruded | Mirrored; blocked: beat state per device (ready when the beat is a shared source) | strip or matrix; one moving bar | sparse | 1,591 / none | keep: troyhacks port, position computed from beat phase | U |
| Blurz | C++ | 2, extruded | Mirrored; blocked: Random8 member, audio state | strip; a strip in spirit | sparse | 1,974 / none | keep: WLED port | U |
| BouncingBalls | C++ | 2, extruded | Region; ready | matrix or strip per column | sparse | 2,031 / about 384 B per column (16 balls) | keep: WLED port, closed-form and wall-ready | G, U. RAM grows with width: 64 columns is about 25 KB |
| Breakout | C++ | 2, extruded | Mirrored; blocked: game state | large matrix; game needs a court | medium | 3,923 / none | keep: unique, well-known game with a player seat | U. -lite |
| ColorTrails | C++ | 3 (transport per slice) | Mirrored; blocked: accumulated planes, `frameMs` | large matrix; flow needs area | dense | 6,396 / 15 B per light plus 4 B per row and column | merge into Trails as a flow mode | U. Same emitters-into-a-flow idea as Trails, different flow (two shears). -lite |
| DemoReel | C++ | 3 (extrudes its child) | Mirrored; blocked: Random8 shuffle, hosted child | any; plays the library | follows child | 1,280 / none | keep (test): hands-free library sweep, backlog 3D extrude test | G, U |
| Dissolve | C++ | 2, extruded | Mirrored; ready (threshold is a hash of position) | any; transition look | dense | 1,273 / none | keep: unique, built to agree across devices | G. A script candidate once `hash` lands (plan step 8) |
| DistortionWaves | C++ | 2, extruded | Mirrored; ready | matrix; moire needs area | dense | 768 / none | move to script: two `sin8` and a palette read per light | G, U. WLED port, so the script should keep the name |
| DrumKit | C++ | 2, extruded | Mirrored; blocked: audio state | large matrix; picture of a kit | sparse | 2,885 / none | keep: recognizable instrument, drawn from hit ages | U. -lite |
| Echo | C++ | 2, extruded | Mirrored; blocked: feedback history | matrix; feedback needs area | medium | 1,678 / 3 B per light | keep: the one feedback effect, needs `sampleWrap` | G |
| Fire | C++ | 2, extruded | Mirrored; blocked: Random8 member, heat map | matrix or strip; rises from base | medium | 1,037 / 1 B per light | keep: Fire2012 port, per-light state | G, U |
| Fireworks | C++ | 2, extruded | Mirrored; blocked: accumulated pool (launch is hashed) | matrix; arcs need height | sparse | 3,319 / 120-spark pool, about 2.3 KB | keep; grows into the 3D one (plan step 22) | G |
| FishTank | C++ | 2, extruded | Mirrored; blocked: Random8, pool | large matrix; sprites 6 to 16 wide | sparse | 3,745 / 24-fish pool, about 0.5 KB | keep: sprites are compiled-only | G. -lite |
| FixedPoint | C++ | 2, extruded | Mirrored; blocked: walker and boid state, trail ring | matrix; sub-pixel shapes | sparse | 10,210 / none | drop from -lite; keep elsewhere as the sub-pixel draw demo | U. Eleven figures; its lissajous, boids and cube repeat Lissajous, Flock and VectorBalls. Third largest |
| FixedRectangle | C++ | 3 | Mirrored; ready (static box) | any; alignment aid | sparse to dense by box | 1,173 / none | keep (test): fixture alignment and painted region | G, U. 11 controls |
| Flock | C++ | 2, extruded | Mirrored; blocked: Random8, accumulated boids | matrix; flock needs room | sparse | 2,865 / 24 B per boid plus a 3 B per light trail | keep: Aurora Flock port; base of plan step 23 | U. FPU chips only (`MM_HEAVY_COMPUTE`) |
| Fluid | C++ | 3 (each slice its own medium) | Mirrored; blocked: solver state, `frameMs` | small matrix on P4 or host | dense | 5,959 / about 39 B per light on a panel | keep: the Stam solver has no script binding | G, U. Header says an S3 runs it on a small grid only. -lite |
| FlyingToasters | C++ | 2, extruded | Mirrored; blocked: Random8, pool | large matrix; needs 12 by 9 | sparse | 2,887 / 20-slot pool, about 0.4 KB | keep: port of After Dark and troyhacks | G. -lite |
| FreqMatrix | C++ | 1, extruded | Mirrored; blocked: audio state, scroll in buffer | strip; pitch as color | dense | 1,154 / none | keep: WLED port, the one 1D audio scroll | U |
| FreqSaws | C++ | 2, extruded | Mirrored; blocked: audio state, integrated phases | matrix; one saw per column | medium | 1,941 / none | keep: unique look | U |
| FseqPlayer | C++ | 3 (default, wiring order) | Mirrored; not applicable: plays a file | any; shows what xLights sent | follows file | 10,175 / 4 KB head, one frame, 12 KB of names, zlib blocks | keep: file I/O, C++ only | U. -lite: a 4 MB board has little room for sequences |
| GEQ | C++ | 2, extruded | Mirrored; blocked: audio state | matrix; bars | medium | 2,029 / one cell per column | keep, absorbing Spectrum | U. WLED GEQ port |
| GEQ3D | C++ | 2, extruded | Mirrored; blocked: audio state | large matrix; perspective lines | medium | 3,835 / none | keep: troyhacks port, unique look | U. -lite |
| GameOfLife | C++ | 3 | Mirrored; blocked: Random8, cell state; waits for lockstep | matrix or cube | medium | 8,036 / about 1.25 B per light | keep: the classic automaton in 2D and 3D | G, U. 13 controls. Heaviest measured effect on a wall (17.6 ms) |
| Keyboard | C++ | 2, extruded | Mirrored; blocked: audio notes | large matrix; 52 ivory keys | medium | 4,084 / none | keep: recognizable instrument | U. -lite |
| LavaLamp | C++ | 2, extruded | Mirrored; ready | matrix; blobs | medium | 836 / none | merge into Metaballs: same `blobField`, slower and palette-indexed | G |
| Lines | C++ | 3 | Region; ready | any; axis test pattern | sparse | 1,649 / none | keep (test): axis orientation and wall tests | W. `lines.mle` and `crosshair.mle` repeat it in 2D |
| Lissajous | C++ | 2, extruded | Region; ready | matrix; a curve | sparse | 926 / none | keep: WLED port, wall-ready | G, U. Plan step 27 gives it its volume |
| Metaballs | C++ | 2, extruded | Mirrored; ready | matrix; blobs | medium | 1,013 / none | keep, absorbing LavaLamp | G, U. Plan step 20 adds a scripted isosurface; `metal.mle` is the smooth-min cousin |
| MoonFlock | C++ | 2, extruded | Mirrored; blocked: Random8, boids, audio notes | large matrix; 79 boids | sparse | 11,854 / 79 boids, key state, 3 B per light trail | keep: unique; largest effect | U. FPU chips only. -lite: first candidate |
| MoonInvaders | C++ | 2, extruded | Mirrored; blocked: game state | large matrix; five ranks | medium | 2,707 / none | keep: unique game with a player | U. -lite |
| MoonMan | C++ | 2, extruded | Mirrored; blocked: Random8, pool | large matrix; sprites | sparse | 3,650 / 12-slot pool | merge into SpriteFountain: same cast, same pool and sprite path | G. A "cross" motion on the fountain would cover it |
| MovingHead | C++ | 3 (rig as 1 by N) | Mirrored; nearly ready: sweeps are BeatPhase, gobo roll hashed; beat decay is audio state | moving heads only | n/a (aims) | 2,363 / none | keep: the one rig instrument | U. `mh-sweep.mle` repeats its formations without color |
| Nebula | C++ | 3 (transport per slice) | Mirrored; blocked: accumulated planes | large matrix; cloud | dense | 5,022 / 15 B per light, up to 27 with `fieldScale` | keep: hot on large fixtures (curl plus fbm per light) | G. `nebula.mle` is the same effect. -lite |
| NetworkReceive | C++ | 3 | Mirrored; not applicable: shows what a sender sends | any | follows sender | 8,012 / 1.5 KB datagram, per-universe table | keep: network receive, C++ only | U. Not an effect to curate, a source |
| Noise | C++ | 3 | Mirrored; ready | any; the plain field | dense | 1,274 / none | keep: FastLED port, hot (51 ms at 16K on S3) | G, U. `noise.mle` is its 2D twin. Plan step 28 thins it |
| NoiseMeter | C++ | 1, extruded | Mirrored; blocked: audio level, accumulated phases | strip; VU bar | medium | 918 / none | keep: WLED port, cheap | U |
| PaintBrush | C++ | 3 | Region; blocked for content: audio state | matrix or cube; 3D lines | sparse | 2,115 / none | keep: troyhacks port, already 3D and Region | U. Good cube effect as it stands |
| Particles | C++ | 2, extruded | Mirrored; blocked: Random8, pool, trail | matrix | sparse | 2,607 / 64 particles plus 3 B per light trail | move to script: drift, bounce and fade are all in the vocabulary | U. Judgment; the script pool is the same kernel. Plan step 27 gives it its volume, which needs the 3D pool first |
| Picture | C++ | 2, extruded | Mirrored; not applicable: shows a picture | matrix | follows picture | 2,980 / ranges per row and column, 6 B per cell while smoothing | keep: needs the Picture service, C++ only | U |
| Plasma | C++ | 3 | Region; ready | any; rolling blobs | dense | 1,098 / none | keep: the first `light()` effect, the model for the rest | G, U. Plan step 28 thins it. `plasma.mle` is a different formula |
| PolarNoise | C++ | 3 | Mirrored; ready apart from a device-centred PolarLut | round fixture or matrix | dense | 9,277 / PolarLut 2 to 4 B per light | merge into Aurora: its seven controls are a subset of Aurora's nine | G. Judgment: formulas not proven equal (warp8 plus kaleido against layered fbm8). -lite |
| Pong | C++ | 2, extruded | Mirrored; blocked: game state | large matrix; score needs 32 by 18 | sparse | 3,293 / none | keep: unique game with two player seats | U. -lite |
| Praxis | C++ | 2, extruded | Mirrored; ready | matrix | dense | 1,068 / none | move to script: one integer formula per light | G, U. 7 controls for one pattern |
| Pulse | C++ | 3 | Mirrored; blocked: audio state, `frameMs`; plan step 25 makes it wall-ready | any: fronts, ring, sphere | sparse | 2,489 / none | keep, absorbing Rings: the boot effect, works in 1D, 2D, 3D | S. Its idle clock already fires shells without sound |
| RadialSpectrum | C++ | 3 | Mirrored; blocked: audio history | round fixture or cube; shells | medium | 3,789 / 2.5 KB inline, PolarLut 2 to 4 B per light | keep: unique, real 3D audio | G |
| Rain | C++ | 3 | Region; ready | cube; drops through the volume | sparse | 1,422 / none | keep: first cube effect, verified on four cubes | U. `rain.mle` is the 2D particle version |
| Rainbow | C++ | 2, extruded | Mirrored; ready | any | dense | 638 / none | keep (test): the default, named in 26 test files | G, U. Smallest effect |
| Random | C++ | 3 | Mirrored; blocked: Random8 member (plan step 25) | any; cube-friendly | sparse | 798 / none | merge into StarSky, or drop for `sparkle.mle` | U. Same look as `sparkle.mle` and `random-pixel.mle` |
| Raymarch | C++ | 2, extruded | Region; ready | small matrix on a fast chip | dense | 3,661 / none | keep: the one ray-marched scene, FPU chips only | W. Per-pixel float. -lite |
| Rings | C++ | 2, extruded | Mirrored; blocked: Random8, `frameMs`-grown radius | matrix | sparse | 1,641 / none | merge into Pulse: expanding rings from wandering centers | G. Measured among the heaviest per light (dist per ring per light) |
| Ripples | C++ | 3 | Region; ready | cube or deep layout; a surface | sparse | 1,080 / none | keep: wall-ready 3D surface | W. Collapses to one row on a flat layout. `ripples.mle` is a different look under the same name |
| RubiksCube | C++ | 3 | Mirrored; blocked: Random8, move state | cube; made for it | dense (solid faces) | 5,490 / none (384 B inline) | keep: unique, native 3D | G, U. Dense on a cube, so the inside is hidden. -lite on non-cube boards |
| SdfShapes | C++ | 2, extruded | Mirrored; ready | matrix | medium | 1,722 / none | move to script: `metal.mle` is this look with `smin` | G. The box SDF is compiled-only today, so the script has blobs only |
| SheetMusic | C++ | 2, extruded | Mirrored; blocked: audio notes, note list | large matrix; staff needs rows | sparse | 9,525 / 32 B per column | keep: unique, recognizable | U. -lite |
| Sine | C++ | 3 | Mirrored; ready | cube; one sine per axis | dense | 722 / none | move to script: three `sin8` per light | G, U. `plasma.mle` already draws RGB sines along x and y |
| Soap | C++ | 2, extruded | Mirrored; blocked: accumulated film | large matrix; a stress test | dense | 3,865 / 4 B per light plus a line | keep: WLED port, hot by design | U |
| Solid | C++ | 3 | Mirrored; ready | any | dense | 2,221 / 256 B | keep (test): base fill, RGBW and palette band checks | G, U. 8 controls |
| Spectrum | C++ | 2, extruded | Mirrored; blocked: audio state | matrix; bars | medium | 2,188 / 2 B per column | merge into GEQ: same bars, its ballistics become GEQ's smoothing | S only: no test names it |
| SphereMove | C++ | 3 | Region; ready | cube; a hollow shell | sparse | 1,127 / none | keep: wall-ready cube effect | G, U, W |
| Spiral | C++ | 2, extruded | Mirrored; ready apart from a device-centred PolarLut | round fixture or matrix | dense | 1,925 / PolarLut 2 to 4 B per light | merge with `octopus.mle`, keep one | G. C++ is faster on a large panel (table), the script free in flash |
| SpriteFountain | C++ | 2, extruded | Mirrored; blocked: pool, audio | large matrix; sprites | sparse | 2,932 / 192-slot pool, about 3.6 KB | keep, absorbing MoonMan | U (SpriteCast). -lite |
| StarField | C++ | 2, extruded | Mirrored; blocked: Random8, star table | matrix; plan makes it a 3D script | sparse | 1,605 / 4 KB (255 stars) | move to script as the 3D starfield (plan step 19) | G, U. A star is hashable by index and time |
| StarSky | C++ | 3 | Mirrored; blocked: Random8 member (plan step 25) | any; cube-friendly | sparse | 2,026 / about 6 B per star | keep, absorbing Random | G, U |
| Strings | C++ | 2, extruded | Mirrored; blocked: audio notes, hand state | large matrix; fretboard | sparse | 9,271 / none | keep: unique, four real instruments | U. -lite |
| Swirl | C++ | 2, extruded | Mirrored; blocked: pool, LFOs, audio | matrix; five emitters by five fields | sparse to medium | 5,557 / 24 B per particle, trail, depth | keep: unique engine, FPU chips only | U. `swirl.h` engine is extra flash not counted. 10 controls plus mod slots. -lite |
| Tetrix | C++ | 2, extruded | Mirrored; blocked: Random8, per-column state | matrix or strips | medium | 2,518 / 24 B per column plus 1 B per light | keep: WLED port | G, U |
| Text | C++ | 2, extruded | Mirrored by design (plan step 29) | matrix | sparse | 6,541 / font file up to 32 KB, 2 KB of names | keep: text and clock, compiled-only | G, U. 11 controls |
| Trails | C++ | 3 (transport per slice) | Mirrored; blocked: accumulated planes | large matrix | medium | 6,065 / 15 B per light | move to script: `trails.mle` is the same effect through whole-plane host calls | G, U. The script has no per-light loop, so the per-light cost argument does not hold here |
| Truchet | C++ | 2, extruded | Region; ready | matrix; a maze of arcs | medium | 1,520 / none | keep; a script once `hash` exists | G, W |
| Tunnel | C++ | 3 | Mirrored; ready apart from a device-centred PolarLut | round fixture or matrix | dense | 3,863 / PolarLut 2 to 4 B per light | keep: unique look (1/r mapping) | G |
| VectorBalls | C++ | 2, extruded | Mirrored; ready (rotation from BeatPhase) | matrix; cube after a D3 port | sparse | 1,886 / none | keep: a demoscene classic; natural cube candidate | S only: no test names it. Needs `disc`, compiled-only |
| VuMeters | C++ | 3 | Mirrored; blocked: needle physics, audio | matrix; sixteen needles | sparse | 2,650 / none | keep: unique (needles with mass) | G |
| WaterRipple | C++ | 2, extruded | Mirrored; blocked: wave field (drops are hashed) | matrix | medium | 2,143 / 4 B per light | merge into BeatRipples: same wave equation, drops without sound | G. Hugo Elias's algorithm; keep the attribution on the merged effect |
| Waterfall | C++ | 2, extruded | Mirrored; blocked: audio, history in buffer | matrix; spectrogram | dense | 1,026 / none | keep: the one spectrogram | U |
| Wave | C++ | 2, extruded | Mirrored; nearly ready: curve is BeatPhase, trail is accumulated | matrix; scope trace | sparse | 1,230 / 3 B per light | keep: six waveforms, cheap | G, U. The curve alone is a script formula; the trail is `fade` |

### MoonLive effect scripts

All scripts: Kind script, no flash, Mirrored today. RAM is the script's code block (under 16 KB, typically tens to hundreds of bytes) plus a 116-byte arena; a `pool(n)` or `trail(1)` adds what the same kernel costs a compiled effect.

| Effect | Kind | D | SuperSync | Best on | Density | Flash B / RAM | Value | Notes |
|--|--|--|--|--|--|--|--|--|
| audio/glow | script | 1, extruded | Mirrored; blocked: audio state, eased members | any; whole rig as one light | dense | 0 / arena | keep: unique, no compiled twin | 4 controls |
| audio/pulse | script | 1, extruded | Mirrored; blocked: audio beat, `lit` member | any; whole rig flashes | dense | 0 / arena | keep; rename, it shares a name with compiled Pulse | Different look from Pulse (flash, not shells) |
| audio/spectrum | script | 2, extruded | Mirrored; blocked: audio | matrix or strip | medium | 0 / arena | keep as the -lite stand-in for GEQ and Spectrum | Sixteen bands, no ballistics. Duplicates GEQ |
| basics/breathe | script | 1, extruded | Mirrored; ready | any | dense | 0 / arena | keep: unique, the simplest ambient | |
| basics/chase | script | 3 (by index) | Mirrored; ready in itself, but addresses by index, which stays per device (plan step 7) | strip; a running band | sparse | 0 / arena | keep: the daily strip effect, no compiled twin | Sparse on a cube but follows wiring order, not space |
| basics/crosshair | script | 2, extruded | Mirrored; ready | matrix | sparse | 0 / arena | merge into basics/lines | Teaches user functions; the tutorial value could move to lines |
| basics/dot | script | 2, extruded | Mirrored; ready | tubes or matrix | sparse | 0 / arena | keep (test): one light per column, a mapping check | |
| basics/gradient | script | 3 (by index) | Mirrored; ready, index-addressed | any | dense | 0 / arena | keep (test): the smallest picture, no controls | |
| basics/hub75-test | script | 2, extruded | Mirrored; ready | HUB75 panel | sparse | 0 / arena | keep (test): panel mapping check | |
| basics/lines | script | 2, extruded | Mirrored; ready | matrix | sparse | 0 / arena | keep (test), absorbing crosshair | Duplicates compiled Lines in 2D; pinned in the Xtensa codegen test |
| basics/ramp | script | 2, extruded | Mirrored; ready | HUB75 panel | dense | 0 / arena | keep (test): bit-plane fault finder | |
| basics/random-pixel | script | 1 (by index) | Mirrored; blocked: `random16`, one process-wide generator | any | sparse | 0 / arena | merge into basics/sparkle | Writes only indices 0 to 255. Its comment calls it the shipped default; I did not trace that in the source |
| basics/sparkle | script | 3 (by index) | Mirrored; blocked: `random16` (plan step 17 fixes it) | any; cube-friendly | sparse | 0 / arena | keep, absorbing random-pixel and compiled Random | The one sparse D3 script today |
| moving-heads/mh-aim | script | 1 | Mirrored; ready (sliders only) | moving heads | n/a | 0 / arena | keep (test): manual aim, pinned in unit_MoonLiveMotion | R |
| moving-heads/mh-ambient | script | 1 | Mirrored; blocked: audio | moving heads | n/a | 0 / arena | keep: unique audio lift | Tag is 🗼, which the legend does not list |
| moving-heads/mh-sweep | script | 1 | Mirrored; ready | moving heads | n/a | 0 / arena | keep: the scripted formations example | R. Duplicates MovingHead's formations, motion only |
| moving-heads/mh-troy | script | 1 | Mirrored; blocked: audio | moving heads | n/a | 0 / arena | keep: a named user look with gobo and zoom on bass | Tag 🗼 |
| moving-heads/mh-wowi | script | 1 | Mirrored; ready | moving heads | n/a | 0 / arena | merge into mh-sweep as its "cross" formation with a center | Same alternate-heads mirror as mh-sweep formation 3. Tag 🗼 |
| particles/ballpit | script | 2, extruded | Mirrored; blocked: pool, `random16` | matrix | sparse | 0 / 64-particle pool | keep, as the home of Ballpit | Duplicates compiled Ballpit |
| particles/balls | script | 2, extruded | Mirrored; ready (beatsin paths) | matrix | sparse | 0 / arena | keep: unique shaded discs on closed-form paths | Draws a disc by a 21 by 21 loop per ball, since `disc` is compiled-only |
| particles/comet-trail | script | 2, extruded | Mirrored; blocked: pool | matrix | sparse | 0 / 400-particle pool | keep: unique | |
| particles/ember | script | 1 | Mirrored; blocked: `random16`, heat array | strip of 16 | medium | 0 / arena (16-byte array) | keep (test): the array example; too small to be the fire | Fixed at 16 cells. Not a duplicate of Fire in practice |
| particles/fountain | script | 2, extruded | Mirrored; blocked: pool | matrix | sparse | 0 / 300-particle pool | keep: pinned in unit_MoonLiveParticles | R |
| particles/rain | script | 2, extruded | Mirrored; blocked: pool, `random16` | matrix | sparse | 0 / 400-particle pool | keep; rename, it shares a name with compiled Rain | Has wind, which compiled Rain lacks; compiled Rain is the 3D, wall-ready one |
| shaders/fluid | script | 3 (transport per slice) | Mirrored; blocked: trail plane | matrix | medium | 0 / trail plane, about 15 B per light | keep: a fluid look without the solver | Not the Stam solver, as generative-effects.md says |
| shaders/fractal | script | 2, extruded | Mirrored; ready | matrix | dense | 0 / arena | keep: unique, no compiled twin | Pinned in compiler and Xtensa tests |
| shaders/metal | script | 2, extruded | Mirrored; ready | matrix | medium | 0 / arena | keep, as the home of SdfShapes' look | Pinned in compiler and RISC-V tests |
| shaders/nebula | script | 3 (transport per slice) | Mirrored; blocked: trail plane, eased window | matrix | dense | 0 / trail plane | keep: the -lite stand-in for Nebula | Per-light `fbm3` loop, eased by `fieldRate` |
| shaders/trails | script | 3 (transport per slice) | Mirrored; blocked: trail plane | matrix | medium | 0 / trail plane | keep, as the home of Trails | No per-light loop in the script |
| waves/aurora | script | 3 | Mirrored; ready (no eased window, unlike the compiled one) | matrix or round fixture | medium | 0 / arena | keep: the -lite stand-in for Aurora | Three `warp3` per light: slow on a large panel |
| waves/noise | script | 2, extruded | Mirrored; ready | matrix | dense | 0 / arena | merge into compiled Noise, or keep as the noise tutorial | Duplicates Noise in 2D; pinned in the compiler test |
| waves/octopus | script | 2, extruded | Mirrored; ready | round fixture or matrix | dense | 0 / arena | keep, one of octopus and Spiral | Near-duplicate of Spiral; the WLED name people know |
| waves/plasma | script | 2, extruded | Mirrored; ready | matrix | dense | 0 / arena | keep, absorbing compiled Sine (add z) | RGB sines, not the palette plasma; pinned in device codegen |
| waves/ripples | script | 2, extruded | Mirrored; ready | matrix | dense | 0 / arena | keep; rename, it shares a name with compiled Ripples | Interference of two ring sources: closer to a plasma than to Ripples |


### Findings

Judgments throughout; "keep (test)" is counted under keep.

| Verdict | C++ (80) | Scripts (34) |
|--|--:|--:|
| keep | 62, of which 6 keep (test) | 30, of which 7 keep (test) |
| merge into another | 9 | 4 |
| move to script | 8 | - |
| move to C++ | - | 0 |
| drop outright | 0 | 0 |
| drop from -lite only | 1 (FixedPoint) | - |

- **C++ merges (9)**: ColorTrails into Trails, LavaLamp into Metaballs, MoonMan into SpriteFountain, PolarNoise into Aurora, Random into StarSky, Rings into Pulse, Spectrum into GEQ, Spiral with `octopus.mle`, WaterRipple into BeatRipples.
- **C++ moves to script (8)**: Ballpit, DistortionWaves, Particles, Praxis, SdfShapes, Sine, StarField, Trails. Four have their script already (`ballpit`, `metal`, `plasma`, `trails`).
- **Script merges (4)**: crosshair into lines, random-pixel into sparkle, mh-wowi into mh-sweep, noise into compiled Noise.
- **No script moves to C++**: none needs vocabulary it lacks, and none was measured as too slow.
- Acted on in full, the compiled catalog goes from 80 to 63 and the scripts stay at 34 (4 merged away, 4 new from the moves: DistortionWaves, Particles, Praxis, StarField), with up to 45,784 B of class flash freed on every firmware: merges 28,854 B, moves 16,930 B, less what the absorbing effects grow.


#### -lite candidates

The largest effects whose value on a 4 MB classic board is low, by my judgment: they want a large matrix, a PSRAM-sized grid, storage a 4 MB board lacks, or have a script that covers them. Bytes are class-attributed, so the real saving is larger where a shared kernel loses its last user (boids and swirl, the fluid solver, the note and hand analysis readers, the sprite art).

| Effect | Bytes | Why low on 4 MB |
|--|--:|--|
| MoonFlock | 11,854 | 79 float boids plus note analysis; wants a large matrix |
| Aurora | 10,800 | `aurora.mle` is the same effect |
| FixedPoint | 10,210 | a demo reel of the draw functions |
| FseqPlayer | 10,175 | sequences need storage a 4 MB board barely has |
| SheetMusic | 9,525 | needs a tall, wide matrix and the notes analysis |
| PolarNoise | 9,277 | Aurora's cousin; `aurora.mle` covers the family |
| Strings | 9,271 | large matrix and notes analysis |
| AudioSpectrum | 6,654 | a test instrument; `spectrum.mle` or GEQ draws bars |
| ColorTrails | 6,396 | 15 B per light; `trails.mle` covers the family |
| Trails | 6,065 | `trails.mle` is the same effect |
| Fluid | 5,959 | about 39 B per light; the header sizes it for P4 and host |
| Swirl | 5,557 | plus the swirl engine; a large-matrix effect |
| RubiksCube | 5,490 | a cube effect; keep it on cube builds |
| Nebula | 5,022 | `nebula.mle` is the same effect |
| Keyboard | 4,084 | large matrix and notes analysis |
| **Top 15 total** | **116,339** | about 114 KB |

A second tier, the pixel-art and game set, each wanting a large matrix: Breakout 3,923, GEQ3D 3,835, FishTank 3,745, Raymarch 3,661, MoonMan 3,650, Pong 3,293, SpriteFountain 2,932, FlyingToasters 2,887, DrumKit 2,885, MoonInvaders 2,707, together 33,518 B. Both tiers: 149,857 B, 56% of all effect flash.

What I would keep on -lite whatever its size: Rainbow, Solid, Lines, Plasma, Noise, Fire, Pulse, Rain, SphereMove, Ripples, StarSky, BouncingBalls, Lissajous, GEQ, FreqMatrix, NoiseMeter, Text, NetworkReceive, Picture, MovingHead, DemoReel, GameOfLife. One caveat on the mechanism: a script stand-in costs code RAM in executable internal memory, the region WiFi also uses on the classic (performance.md), so a script-heavy -lite should be checked on the Olimex before the compiled twin goes.


- **Swirl does not use the particle power functions** (Anjin, 2026-11-29): it carries its own particle simulation in its swirl engine, so moving it onto `particles::` would shrink it and give the other particle effects its modulation; part of step 23's merges, measured first (step 22).

#### Duplicates

| Group | What they share | Keep |
|--|--|--|
| GEQ, Spectrum, AudioSpectrum, `audio/spectrum.mle` | flat band bars; Spectrum's mapping follows WLED's GEQ by its own comment | GEQ (with Spectrum's ballistics), AudioSpectrum as the test instrument, the script for -lite |
| Metaballs, LavaLamp | the same `draw::blobField`, by both class comments | Metaballs with a palette mode |
| WaterRipple, BeatRipples | the same wave equation; BeatRipples already has idle rain | BeatRipples, crediting Hugo Elias |
| Rings, Pulse | expanding rings from moving centers; Pulse also works in 1D and 3D | Pulse |
| Aurora, PolarNoise, `waves/aurora.mle` | polar noise by Stefan Petrick; PolarNoise's controls are a subset of Aurora's | Aurora compiled where panels are large, the script on -lite |
| Trails, `shaders/trails.mle` | the same effect, per generative-effects.md | the script |
| Trails, ColorTrails | emitters into a flow that carries and fades | one effect with two flows |
| Nebula, `shaders/nebula.mle` | the same effect, per generative-effects.md | both: compiled for large fixtures, script for -lite |
| Fluid, `shaders/fluid.mle` | a look only: the script has no solver | both |
| Ballpit, `particles/ballpit.mle` | the same particle kernel calls | the script, after it gains `tilt` and `drag` |
| Noise, `waves/noise.mle` | palette-indexed gradient noise | compiled Noise (hot per light); the script as a tutorial at most |
| Spiral, `waves/octopus.mle` | hue from angle plus radius, rotating | one of them; Spiral if large round fixtures matter |
| Sine, `waves/plasma.mle` | one RGB sine per axis | the script, with z added |
| SdfShapes, `shaders/metal.mle` | shapes melted by a smooth minimum | the script |
| Lines, `basics/lines.mle`, `basics/crosshair.mle` | sweeping axis lines | compiled Lines (3D, Region) and one script |
| Random, `basics/sparkle.mle`, `basics/random-pixel.mle`, StarSky | random lights that fade | StarSky and `sparkle.mle` |
| Rain, `particles/rain.mle` | name only: one is a 3D function of column and time, one a 2D pool with wind | both, the script renamed |
| Pulse, `audio/pulse.mle`; Ripples, `waves/ripples.mle` | name only | both, the scripts renamed |
| MovingHead, `mh-sweep.mle`, `mh-wowi.mle`, `mh-troy.mle` | pan and tilt sweeps by formation | MovingHead, mh-sweep (absorbing mh-wowi), mh-troy |
| MoonMan, SpriteFountain, FlyingToasters, FishTank | pool plus `draw::sprite`, differing in cast and motion | FlyingToasters and FishTank for their own art; MoonMan's cast is already in SpriteFountain |
| Flock, MoonFlock, FixedPoint's boids figure | Reynolds boids in `boids.h` | Flock and MoonFlock; the figure goes with FixedPoint |
| Lissajous, FixedPoint's lissajous figure, `comet-trail.mle` | a point on a Lissajous path | Lissajous and comet-trail (it adds sparks) |

Names that collide between a script class and a compiled class (`PlasmaEffect`, `NoiseEffect`, `RainEffect`, `PulseEffect`, `RipplesEffect`, `LinesEffect`, `AuroraEffect`, `TrailsEffect`, `NebulaEffect`, `FluidEffect`, `BallpitEffect`, `SpectrumEffect`): harmless to the compiler, confusing in a picker that shows both.


#### Caveats

- "Same effect" for the script and compiled pairs of Aurora, Trails and Nebula is the documentation's statement, not a frame comparison; the PolarNoise into Aurora merge rests on the control overlap.
- Raymarch, Flock, MoonFlock and Swirl compile only where the CPU has an FPU, so the C3 cubes lack them.
- Every "move to script" waits for the per-light cost measurement (step 22).

## Effects to add

**The cube set**, sparse and SuperSync-ready: rain with splashes (done), sweeping and rotating planes, helix and spiral, 3D starfield, metaballs as an isosurface, rotating wireframes, fireworks in 3D, boids in 3D, snakes.

**The catalog's gaps**, names from the projects MoonLight draws on:

Beyond the planned cube set (rain, planes, helix, starfield, isosurface metaballs, wireframes, fireworks 3D, boids 3D, snakes). The WLED 1D names are checked against upstream WLED's `FX.cpp` (2026-12-22); the others are from memory of those projects.

**WLED 1D classics a strip owner expects**, by their WLED names: Twinklefox, Twinklecat and Colortwinkles (the most saved family: 31 of 98 owners in a sample of public `presets.json` files saved a twinkle), Glitter, Colorwaves, Pride 2015, Pacifica, Meteor, Wipe and Sweep, Running and Theater, Scanner and Scanner Dual (Larson, Cylon), Sinelon, Juggle, Bpm, Candle and Fire Flicker, Popcorn, Drip, Lightning, Strobe and Blink, Breathe, Dancing Shadows, Android, Heartbeat, Chunchun, Gravimeter, DJ Light.

**FastLED's DemoReel100 six**: rainbow, rainbow with glitter, confetti, sinelon, juggle and bpm.

**WLED 2D**: Matrix (digital rain), DNA and DNA Spiral, Drift and Drift Rose, Sun Radiation, Frizzles, Squared Swirl, Julia (the Mandelbrot is in `fractal.mle`), Hiphotic, Black Hole, Colored Bursts, Sindots, Polar Lights, Crazy Bees, Ghost Rider, Blobs, Scrolling Text is covered, Akemi, Waving Cell, Pulser, Plasma Ball, Flow Stripe, Waverly, Funky Plank, Swirl (WLED's audio one), Gravcenter and Gravimeter, Juggles, Matripix, Midnoise, Pixels and Pixelwave, Plasmoid, Puddles and Puddlepeak, Ripple Peak, Rocktaves, DJ Light, Freqmap, Freqpixels, Freqwave.

**WLED Particle System** (Damian Schneider), by its names in upstream `FX.cpp` (2026-12-22):
- **2D**, beyond Fireworks and Ballpit: PS Fire, Volcano, Vortex, Attractor, Blobs, Galaxy, Waterfall, Box, Impact, Spray, Fuzzy Noise, Ghost Rider, GEQ 2D and GEQ Nova.
- **1D**, a strip's own particle set: PS DripDrop, Pinball, Dancing Shadows, Fireworks 1D, Sparkler, Hourglass, Spray 1D, 1D Balance, Chase, Starburst and Fire 1D, and the audio ones GEQ 1D, Sonic Stream, Sonic Boom and Springy.

**FastLED and Aurora canon**: TwinkleFox, Pride and Pacifica (above), Fire2012 with palette is covered, XY-matrix "Animartrix" set by Stefan Petrick (only Aurora, PolarNoise and the trail family draw from it; about fifty more exist), Aurora's Attract, Bounce, Cube, Electric Mandala, Flowfield, Incremental Drift, Munch, Pendulum Wave, Radar, Spin, Spiro, Swirl, Wave. Flock is the one Aurora pattern ported.

**Pixelblaze favorites**: KITT, color twinkles, sparkfire, block reflections, fast pulse, honeycomb, spin cycle, cube fire 3D, rainbow melt, glitch bands, static random colors, Hue blobs, and the 3D set (cube fire, pulse 3D, color bands 3D, sinusoidal 3D, spotlights).

**By kind, what is thin**:
- Plain strips: no meteor, scanner, wipe, twinkle or theater chase, compiled or scripted. All are stateless or near-stateless formulas of index and time, so scripts by the rule.
- Cellular automata: only GameOfLife. Missing: Wolfram elementary rules (1D), Brian's Brain, Langton's ant, reaction-diffusion (Gray-Scott), falling sand.
- Clocks and information: only Text's clock tokens. Missing: an analog clock (FixedPoint has a hand-drawn one as a figure), a countdown, a weather or sunrise look.
- Voronoi and cellular noise (hpwit's `voronoi.mle` lives under projects, not in the catalog), domain-warped marble, kaleidoscope as an effect, moire rotation.
- Audio on a cube: RadialSpectrum, Pulse and PaintBrush are the three with real depth; a 3D GEQ (bars in x and z, height in y) and a 3D waterfall are the obvious two.
- Beat-synced strobe and blinder looks for stage use, and a color-chase for DMX par rigs.
- Promotion from `moonlive/projects/`: mandala, voronoi, spinning-squares, twinkle-stars, edge-comets and fire are general looks that sit in a project folder.


## One syntax for scripts and compiled effects

Both follow one model: `tick()` once a frame for what a frame computes, `light(p)` once a light for its color from its place in the whole picture, a fragment shader on the lights. A compiled effect reaches it through `LightEffectBase<Derived>` (CRTP, so `light()` inlines into the loop, the code a hand-written loop compiles to); a script defines `light()` and the runtime calls it. A sweeping plane, the whole effect body, the same in both:

```cpp
int level;                                  // this frame's height, set once per frame
void tick() { level = triangle8(time(speed)) * (height - 1) / 255; }
RGB light() {                               // once per light, whole-picture coordinates
  if (abs(yPos - level) < thickness) return paletteRGB(yPos * 255 / height, 255);
  return 0;                                 // dark: the cube stays see-through
}
```

The compiled form names its per-frame hook `frame()`, which returns the frame's values as a `Frame` struct, a shader's uniforms, and its `light(p, f)` is static and reads only those: a member read per light reloads from memory on every light. The names converge when the script side is built (step 15), toward whichever the two sides can share.

## SuperSync for every effect, unaware

An effect draws the whole picture in whole-picture coordinates; the canvas, the script runtime and the modifiers map it to this device and clip. Region is every effect's default and Mirrored the opt-out, for effects meant per device (text, games, instruments). Randomness comes from a counter-based generator keyed on position and fleet time (Salmon et al., "Random123", 2011), the same on every device. An effect whose state accumulates frame by frame (Game of Life, boids, trails) needs lockstep or a whole-picture simulation (Plan-20261109, step 13).

**Every effect is SuperSync-aware; a formula effect is a `light()`.** Aware means drawing in whole-picture coordinates through the canvas, on fleet time, with random from `hashInt`; an effect drawing lines or particles that way SuperSyncs without `light()`. `light()` is the form for a color that is a function of position and this frame's values, where it makes SuperSync correct by construction. Effects that paint primitives stay painting them, since asking every light whether a particle covers it costs lights times particles; effects with per-light state (heat maps, ripples, trails, automata) need lockstep instead.

**It costs nothing alone, and stays as fast on a big fixture.** Without SuperSync the canvas's origin is 0 and the whole picture is the device's own box, so the mapping subtracts zero. Each step lands with its frame time measured before and after, on a device without SuperSync and on a big fixture (a 128x128 HUB75 panel), and stays only when it costs nothing measurable there.

## The textbook

| Source | What it prescribes | Used for |
|--|--|--|
| LED cube practice (8x8x8 builders, the cube demo canon) | Sparse primitives moving through the volume | The cube set and the density target |
| OpenGL's viewport and scissor; sort-first parallel rendering (Molnar et al., 1994) | Draw in one coordinate space, map to each tile's window, clip | SuperSync in the canvas and the script runtime |
| Fragment shaders (the GLSL model) | A color as a function of position, called per pixel | `light()` in both languages |
| Pixelblaze's mapper | A pattern renders from coordinates normalized to 0..1 and never sees the map | Every effect unaware of the layout; here as integer coordinates and the picture's extent, in fixed point, since a C3 has no FPU |
| Nyquist-Shannon sampling; band-limiting as mipmaps do it (Williams, 1983) | A feature narrower than two samples aliases, so detail below it is dropped | The 2-light floor |
| Counter-based random generators (Salmon et al., 2011) | A random value is a hash of a key and a counter | The default random |
| Affine transforms in homogeneous coordinates (Foley and van Dam) | A 3x4 matrix rotates in 3D; backward mapping samples per output voxel | Rotate in 3D |
| Cube mapping (Greene, 1986) | A cube's surface unfolds to six faces of a 2D image | The shell modifier |
| Marching cubes and isosurfaces (Lorensen and Cline, 1987) | A field's level set is a thin surface | Dense fields shown sparse |

## Steps

In the review order of [Every effect is unaware of the layout](#every-effect-is-unaware-of-the-layout): a single light, a strip, a panel, a cube. Step 44's pass and the modifier steps serve every layout and are taken effect by effect. Numbers are kept, so a step's number is its name.

### A single light and strips

41. ⏳ **A single light**: the "on a single light" column filled for every effect, and the effects a bulb or a par wants, Candle, Strobe and Breathe, named as its set; a DMX par rig's color chase with them.
30. ⏳ **The strip review**: every effect's "on a strip" column filled, judged from the code and then seen on a 300-light strip on the bench; the best looks on a strip named in the catalog, so a strip's picker leads with them.
42. ⏳ **StarSky's density follows the light count**, so a 60-light strip shows a sky full of stars where its defaults light one.
34. ⏳ **The strip classics**, as scripts, the first of the new effects since a strip is the most common fixture. Each is written for every layout and judged on a strip first, so Twinklefox twinkles light by light on a panel and a cube too. In this order: Twinklefox with Twinklecat as a mode (the most saved twinkle: 31 of 98 owners' WLED presets hold a twinkle, Twinklefox alone 64 of 1,907 presets); Glitter, which Rainbow gains as a control; Colorwaves with Pride 2015; Meteor; Wipe and Sweep, which may be Planes' sweep; Running and Theater as shapes of `chase.mle`; Scanner, covering Larson and Sinelon; Candle and Fire Flicker; Strobe, Blink and Lightning; Juggle and Bpm, which complete the DemoReel100 six; Gravimeter and DJ Light.
43. ⏳ **Particle effects, judged on a strip first**, after the WLED Particle System's 1D set and written fresh on `particles::Pool` for every layout: on a strip the particles run along y, where gravity already runs, and on a panel the same effect fills the area, on a cube the volume once step 18's 3D pool lands. Drips, pinball, sparklers, an hourglass, fireworks and starbursts, a chase, fire, and the audio ones (a GEQ, a sonic stream and boom, springs). First what the pool needs when a layout has one axis, named and pinned by tests: collisions and walls at its two ends, a sub-pixel splat with a size, and springs between neighbors. Each effect is a script where the particle builtins cover it, compiled where it needs what they lack, by the home rule.
31. ⏳ **A path through the field**: a layout or modifier that lays a strip along a line, circle or spiral in a 2D or 3D effect's space, so field effects reach a strip in full rather than as one row.
32. ⏳ **Strips in SuperSync**: several strips as one picture by their offsets, with a split-equals-whole test along x.

### The review acted on

22. ⏳ **Measure first**: the sweep of the hard checks over its sizes, with cost per light (µs per 1,000 lights, classic and C3) and lit share off a rendered frame, for every effect; the new review columns filled from it.
23. ⏳ **The merges**, each keeping the absorbed effect's look and attribution: ColorTrails into Trails, LavaLamp into Metaballs, MoonMan into SpriteFountain, PolarNoise into Aurora, Random into StarSky, Rings into Pulse, Spectrum into GEQ, Spiral or `octopus.mle`, WaterRipple into BeatRipples; scripts crosshair into lines, random-pixel into sparkle, mh-wowi into mh-sweep, noise into compiled Noise.
24. ⏳ **The moves to script**, where step 22's numbers allow: Ballpit, DistortionWaves, Particles, Praxis, SdfShapes, Sine, StarField, Trails.
25. ⏳ **The -lite set**: the low-value large effects left out of the 4 MB firmware, the saving measured, checked on the Olimex first, since a script stand-in takes executable internal RAM.
26. ⏳ **Names that collide** between a script and a compiled effect (Rain, Pulse, Ripples and nine more) renamed on the script side.
28. ⏳ **Dense fields thinned**: a threshold control turning a field into its isosurface on Plasma, Noise and PolarNoise, as Aurora's `contrast` does.
29. ⏳ **Effects marked for what they suit**, by the layouts they look best on and the smallest grid, so a cube's picker leads with what suits it.

### Panels

35. ⏳ **The 2D and particle gaps**, picked by the product owner from the gap list, and the automata beyond Life (Wolfram rules, Brian's Brain, Langton's ant, reaction-diffusion, falling sand).
38. ⏳ **Promotions from `moonlive/projects/`**: mandala, voronoi, spinning-squares, twinkle-stars, edge-comets and fire into the catalog.

### Cubes

1. ✅ **`light()` for compiled effects** (`LightEffectBase`, Plasma moved onto it, its golden frame unchanged). Plasma before and after, 12 readings each, in µs:

    | Where | Size | Before | `light()` on members | `light(p, f)` on a `Frame` |
    |--|--|--|--|--|
    | Host | 128x128 | 223-250 | 201-233 | |
    | P4 | 128x128 | 4227-4556 | 5035-5268 | 4183-4329 |
    | P4 | 7x7x7 | 102-116 | 115-123 | 103-111 |
    | Classic | 64x64 | 2198-3518 | 2625-3575 | 2482-2904 |
    | Classic | 7x7x7 | 390-573 | 460-655 | 405-621 |

    The first form read the frame's values from members, and the boards reloaded them on every light (23 loads a light against 10 in the P4 disassembly): a byte written to the lights may alias any byte member, and GCC's restrict on the output only disambiguates against other restrict pointers. With the values in a local `Frame` and `light()` static, the loop matches the hand-written one.
2. ✅ **Rain with splashes**, the first `light()` effect, on the four cubes in SuperSync (product owner, 2026-11-30).
3. ✅ **Sweeping and rotating planes** as a compiled `light()` effect: Planes, one distance-to-a-plane formula for `sweep` along an axis and `rotate` around it, a slab on a cube, a line on a panel, a dot on a strip; split-equals-whole on nine boards and on two stacked cubes. On the four cubes in SuperSync (product owner, 2026-11-30).
4. ⏳ **Helix and spiral**, rising, as a compiled `light()` effect.
5. ⏳ **3D starfield**, flying through, as a compiled `light()` effect on `hashInt`.
6. ⏳ **Metaballs as an isosurface**, a thin shell of a field, as a compiled `light()` effect on squared distances.
7. ⏳ **Rotating wireframes** (cube, octahedron, expanding box) as a compiled effect on `draw::line`, which is 3D.
8. ⏳ **Wall-ready fixes, one change each**: StarSky and Random draw from `hashInt` rather than a `Random8` member; Pulse draws in wall coordinates.
9. ✅ **Rotate on the fleet clock,** its angle a function of fleet time rather than an accumulated `millis()` phase, so the cubes turn together; fleet milliseconds have one home, `FleetTime::msAt`, which Layer and the hybrid logical clock read too. On the four cubes, set by one preset (product owner, 2026-11-30).
10. ⏳ **On the bench**: the four cubes (.157, .199, .200, .103, offsets 0, 7, 14, 21) run each new and fixed effect alone and in SuperSync; the product owner judges the look, and each effect's frame time is recorded on the C3, the slowest cube.
39. ⏳ **The ready compiled formula effects onto `light()`**: Tunnel, and Spiral and PolarNoise if their merges keep them compiled, once their PolarLut is centred on the whole picture rather than the device; each keeps its golden frame.
27. ⏳ **Sparse fields given their volume**: Particles, StarField, Rings, Metaballs, Spiral, Fireworks, Flock and MoonFlock, BouncingBalls, Lissajous, each a real z rather than an extruded prism.
33. ⏳ **Fireworks, boids and snakes in 3D** (compiled: the 3D pool, a z lane in `boids.h`, body history).
36. ⏳ **Audio on a cube**: a 3D GEQ (bars in x and z, height in y) and a 3D waterfall.

### Big hollow fixtures

37. ⏳ **A hollow layout visits only its lights.** A 128x128x128 cube of six panels is a box of 2,097,152 logical lights with 96,776 on its faces; the layout is defined as it is built, its faces, and the Layer recognizes it as hollow, so effects, modifiers and `light()` run over the lights that exist rather than every voxel of the box (a contributor's next build, 2026-11-29; StarLight mapped three sides for 2D effects and skipped the unmapped center for 3D). Its frame time on a 128³ box measured against the same lights as a flat layout.
    - **Storage, too: the buffer holds the lights, not the box.** Today a layer's buffer is its whole box, so a room of strips on three walls and a ceiling, 15 x 7 x 2.5 m at 60 LEDs per meter, is a box of 900 x 420 x 150 = 56,700,000 cells for about 15,000 lights: 170 MB at 3 bytes a cell against a P4's 32 MB of PSRAM (Discord, 2026-12-07). A hollow layer holds one color and one position per light, so memory and frame time follow the light count at any box size.
    - **Effects by what they read.** An effect that colors a light from its position, `light()` and the SDF draws, runs over the positions unchanged. An effect that reads its neighbors (blur, Fire, Life) needs a grid: on a hollow layer it draws into a coarse box that the lights sample, or is marked as unsuited to one.
    - **Today's workaround, written into the layouts page**: place the lights at a coarser unit than one LED, such as 10 cm a cell in a MoonLive layout with `along()` as `backlight.mll` uses it, so the room is a box of 150 x 70 x 25 = 262,500 cells, 0.8 MB, with six LEDs a cell.
    - Measured: memory and frame time of the room above, as a hollow layer and at the 10 cm workaround.

### Unaware of the device and the layout, in both languages

44. ⏳ **One pass per effect: unaware of the device and the layout.** Every compiled effect and shipped script, one by one: drawn in whole-picture coordinates on fleet time, with steps 11 to 19 as the means; its feature sizes relative to the picture, with the 2-light floor; its `dimensions()` declaration removed; a look born on a line given its form on a panel and a cube. When the last declaration goes, `dimensions()`, `Layer::extrude` and the layer's warning about a 1D effect on a row go with it. Each effect passes the hard checks on every size of the sweep, its frame time measured before and after; one that falls short of a reference effect has its reason in the review table.
45. ⏳ **A fire for every layout**, the pass's first effect. Two candidates, built and judged side by side on a single light, a strip, a panel and a cube by the product owner: Fire2012 generalized, heat per light rising along y and spreading to its neighbors in x and z (a flicker on one light, Fire2012 on a strip, today's Fire on a panel, a volume on a cube; one heat byte per light, the coarse grid of step 37 on a big hollow fixture, lockstep under SuperSync); and a stateless noise fire, 3D noise drifting up and fading with height, as WLED's Firenoise, which needs no lockstep. The one judged better becomes the reference fire; the other merges into it or goes.
11. ⏳ **The draw API in whole-picture coordinates.** The `draw::` functions take whole-picture coordinates and the canvas maps and clips inside them, so an effect drawing in `tick()` never calls `cv.local()`; the nine Region effects drop theirs.
12. ⏳ **Region by default, Mirrored the opt-out,** for text, games, instruments and flat audio effects.
13. ⏳ **A counter-based `random()` by default,** keyed on position and fleet time; a sequence-style random stays as an explicit opt-in.
14. ⏳ **A script's size is the whole picture.** `width`, `height` and `depth` answer `cv.extent()`; a script is Region by default, as every effect is.
15. ⏳ **A per-light entry for scripts.** A script may define `light()`, called once for each light of this device with `xPos`, `yPos` and `zPos` in whole-picture coordinates, as `MoonLiveModifier` already does; its return is the light's color. `tick()` stays for per-frame work and particle scripts; the index writers keep addressing this device's own buffer, mirrored.
16. ⏳ **The coordinate builtins map and clip**: `setPaletteColor`, `setPaletteColorZ`, `line`, `circle`, `emitTrail` and the particle builtins take whole-picture coordinates through the canvas.
17. ⏳ **The script's random is the same source**: `random16` draws from step 13's generator, and `hash(a,b,c)` exposes it by key.
18. ⏳ **`line3` and a 3D pool**: `line` takes z, onto `draw::line`; `particles::Pool` gains z, so `emit` and fireworks reach 3D.
19. ⏳ **Tests pin it**: every script and every Region effect renders split across nine boards equal to the whole, as `unit_GroupCanvas.cpp` does; the big-fixture frame times of section "SuperSync for every effect" recorded.

### Modifiers

20. ⏳ **Folds in wall coordinates**: Mirror, Multiply, Transpose and Region fold the whole picture under SuperSync, with a test of a size-changing modifier under a Region effect, which no test covers today.
21. ⏳ **New modifiers**: Rotate in 3D (`LiveAffine` widened to 3x4); Shell (a cube's surface unfolded to a 2D picture, the inside dark); Circle's axis mask (a strip revolved into a cylinder as well as a sphere).
40. ⏳ **A live modifier pivots on the whole picture.** Rotate turns each device around its own box's center, since it warps the device's rendered buffer, and the lights a whole-picture turn reads lie on the other devices' parts. On a Region layer the live map moves before the effect instead: the canvas hands `light()` and the draw API the turned coordinate, the textbook coordinate transform, so four cubes turn as one 28-wide picture around its middle; the post-render warp stays for Mirrored layers (product owner, 2026-11-30).

## Backlog

**Absorbed from the Project:** "Add real z-axis variation to 2D effects" (its list of z-aware effects is stale), "DemoReel: a 3D test for the hosted D1/D2 extrude", "BouncingBalls onto the particle kernel", and from the MoonLive cards the parts of "The next language steps, in order" that steps 14 to 18 build.

**Cited, staying where they are:** Plan-20261109 steps 11 (footprint, Halo and Whole), 12 (hashed randomness) and 13 (lockstep); Plan-20261123 "Effects on the GPU", for compiling scripts to GLSL; `docs/design/moonlive.md` and `docs/design/effects-power-functions-inventory.md`.

**Dependencies of a reference effect:**
- **Deterministic lockstep** (Plan-20261109, step 13): a simulation's state the same on every member, from the counter-based random and the fleet frame count, in integer or fixed point, since floats differ between chips. Each member simulates the whole picture, or swaps border cells (the halo, step 11.3 there). Game of Life is integer already; Flock and MoonFlock need fixed-point boids.
- **One group-wide audio analysis**: audio sync sends the whole frame between MoonLight boards ([Audio sync format](../reference/audio-sync.md)); a reference audio effect also needs every member, the sender included, to apply the same frame at the same fleet time, which is to check against the packet and has no plan or card yet.

**Open questions for the product owner:**
- WLED's two- and three-color effects (warm white over dim blue), against MoonLight's one device-wide palette.
- Uniform scale, speed and intensity controls on every effect, as a WLED user expects; scale is the owner's say on physical size and viewing distance. Taken up effect by effect during step 44's pass (product owner, 2026-12-22); scale as a zoom of whole-picture coordinates and speed as a scale of the effect's clock would give every effect both with no code of its own.

**Open:**
- Rain's floor costs most of its 2.1 ms a frame on the C3: each floor light checks the splash rings of the columns within three lights; computing each column's ring once a frame would make it cheaper.
- Trail effects through the volume (Trails, Nebula, Fluid, ColorTrails travel across their slice) wait for Halo and Whole (Plan-20261109, step 11.3); GameOfLife waits for lockstep (step 13).
- The tag 🗼 on three moving-head scripts is missing from the legend in `how-moonlight-works.md`.
- A cube preset set for the Control desk once the cube effects exist.
