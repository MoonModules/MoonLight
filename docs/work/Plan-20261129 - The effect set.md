# Plan: The effect set

Plan of 2026-11-29, a Feature, approved the same day; rephrased on 2026-11-30 into a review of every effect and rewritten compact on 2026-12-23 (product owner). **Goal: a curated set of compiled effects and MoonLive scripts that look their best on a single light, a strip, a panel and a cube alike, each one unaware of the device and the layout, written in one syntax, and as fast on a big fixture as before.**

## The standard

A **reference effect** meets every point below (product owner, 2026-12-22). Step 22 takes each shipped effect as far toward one as it allows; one that falls short keeps its reason: per device by design (text, games, instruments), waiting for lockstep (Game of Life, the boids), waiting for one group-wide audio analysis (the audio effects), or too costly as a whole picture (Fluid). The catalog shows which are reference effects, and the definition moves to [moonlight.md](../explanation/architecture/moonlight.md) when the plan is done.

- **Unaware of the device**: drawn in whole-picture coordinates on fleet time, so SuperSync splits it as the whole. Region is the default footprint and Mirrored the opt-out. Random comes from a counter-based generator keyed on position and fleet time.
- **Unaware of the layout**: a function of a light's position and time, as a fragment shader or a Pixelblaze pattern is, with no `dimensions()` declaration and no branch per dimension: one algorithm covers a single light, a strip, a panel and a cube (product owner, 2026-12-23). It gives a defined result on every layout; the catalog says where it looks best. A look that belongs to each light (twinkle, flicker, strobe) varies along every axis; an effect born on a line names its form on a panel and a cube (a wipe is a plane sweep, a meteor a streak per column).
- **Reads no neighbor light**: its state belongs to the whole picture or to no light, so it colors each light from that light's position alone. The same effect then splits across devices without lockstep and runs on a layer that holds only its lights ([Layers that hold only their lights](Plan-20261223%20-%20Layers%20that%20hold%20only%20their%20lights.md)). An effect with state between lights (Fire2012's heat, Life, the wave equation, trail and fluid transport, blur) falls short by design, drawing into a coarse grid its lights sample.
- **Sized by the picture**: feature sizes relative to the picture, and a feature under 2 lights is dropped, the Nyquist limit.
- **Passes the hard checks** on every size of the sweep, **measured** on the classic and the C3, **pinned** by golden, behavior and split-equals-whole tests, and **documented** on its card.
- **SuperSync-enabled and writable as a script**: it carries the SuperSync tag, and the same effect can be written as a MoonLive script whose source reads as close to the compiled one as the two languages allow (the one syntax below). A direction to work toward rather than a gate (product owner, 2026-12-23): steps 11 to 15 close the gap.

**One set, judged from one light up**: a single light, then a strip, a panel and a cube, the gaps of each filled before the next (product owner, 2026-12-22).

- **A single light** reads every effect as a color over time; its own set is Candle, Strobe and Breathe, and a color chase for a DMX par rig.
- **A strip** is laid out `1 × N`, as 1D runs along y ([why](../explanation/architecture/moonlight.md#dimensionality)). A field effect on a strip reads as a moving gradient; a shape, sprite, text or game loses its picture. A path through the field (a line, circle or spiral of the strip's lights in the effect's space) brings a whole field to a strip, and SuperSync offsets make several strips one picture. A strip owner expects the WLED and FastLED classics: WLED marks 163 of 218 effects as 1D, MoonLight declared 2 of 80 compiled effects and 5 of 34 scripts (2026-12-22).
- **A cube** is seen through: a cube effect lights about 5 to 20% of its voxels as points, lines, planes and thin shells moving through all three axes, and a dense field shows as its isosurface. The product owner's eyes on the bench cubes judge the look.

**One syntax**: `tick()` once a frame and `light()` once a light, in both languages. A compiled effect uses `LightEffectBase`, whose `frame()` returns a `Frame` its static `light(p, f)` reads ([why](../../src/light/effects/LightEffectBase.h)); the names converge when scripts gain `light()` (step 12).

**As fast as before**: alone, the canvas's origin is 0 and the whole picture is the device's box. Each step is measured before and after on a device without SuperSync and on a 128x128 HUB75 panel, and stays only when it costs nothing measurable there. Effects that paint primitives keep painting them; effects with per-light state (heat maps, ripples, trails, automata) need lockstep.

## The review criteria

Each effect gets a row: **value** (keep, merge, move to the other home, drop, or -lite), **home** by the docs' rule ("Script first, always"; compiled for particle pools in 3D, N-body state, per-light state past the 64-byte arena, bulk audio internals, file and network input, sprites and games, or a measured per-light cost too high on a big fixture), **unaware of the layout**, **SuperSync** (ready, ready after one named change, or needing lockstep), **on a single light**, **on a strip**, **best on** with the smallest grid, **density**, **flash and RAM** on the classic ESP32. Columns to add from step 7: the hard checks per size, audio depth, cost per light, measured density, frame-rate independence, test coverage, palette or own colors, controls count, origin and license.

**The hard checks**, by a scenario sweep at 1x60, 60x1, 16x16, 64x64, 7x7x7 and 128x128, rule out a broken look: **alive** (changes, not all black or one color), **in band** (lit share and brightness, 5 to 20% on a cube), **not aliased** (no feature under 2 lights, from the spectrum), **smooth** (about one light a frame at default speed), **readable** (glyphs at least 5 lights tall), **split equals whole** (as `unit_GroupCanvas.cpp`), **sparse equals dense** (the same lights rendered on a hollow layout and on the full box agree).

## The review's verdicts

The Researcher review of 2026-11-30 judged all 80 compiled effects and 34 scripts from their code, nothing rendered; its per-effect tables are in git (`git show 660b4e558:"docs/work/Plan-20261129 - The effect set, on strips, panels and cubes.md"`). Step 7's measurements replace its judgments of best-on and density.

- **Merges**: ColorTrails into Trails (a flow mode), LavaLamp into Metaballs (a palette mode), MoonMan into SpriteFountain, PolarNoise into Aurora (its controls are a subset), Random and StarSky into Twinkle (step 5), Rings into Pulse, Spectrum into GEQ (its ballistics as GEQ's smoothing), Spiral or `octopus.mle` (one of them), WaterRipple into BeatRipples (crediting Hugo Elias); scripts crosshair into lines, random-pixel, sparkle and twinkle-stars into Twinkle, mh-wowi into mh-sweep, noise into compiled Noise.
- **Moves to script**: Ballpit (the script gains `tilt` and `drag`), DistortionWaves, Particles, Praxis, SdfShapes (as `metal.mle`), Sine (`plasma.mle` with z), StarField (as the 3D starfield), Trails. No script moves to C++.
- **Acted on in full**: 80 compiled effects become 63, the scripts go to 33, and up to 45,784 B of class flash is freed on every firmware.
- **-lite candidates**, class bytes on the classic: MoonFlock 11,854, Aurora 10,800, FixedPoint 10,210, FseqPlayer 10,175, SheetMusic 9,525, PolarNoise 9,277, Strings 9,271, AudioSpectrum 6,654, ColorTrails 6,396, Trails 6,065, Fluid 5,959, Swirl 5,557, RubiksCube 5,490, Nebula 5,022, Keyboard 4,084 (116,339 B); then the pixel-art and game tier, 33,518 B. Kept on -lite whatever their size: Rainbow, Solid, Lines, Plasma, Noise, Fire, Pulse, Rain, SphereMove, Ripples, Twinkle, BouncingBalls, Lissajous, GEQ, FreqMatrix, NoiseMeter, Text, NetworkReceive, Picture, MovingHead, DemoReel, GameOfLife.
- **Names shared** by a script and a compiled effect (Rain, Pulse, Ripples, Plasma, Noise, Lines, Aurora, Trails, Nebula, Fluid, Ballpit, Spectrum): the scripts are renamed.
- **Caveats**: the script and compiled Aurora, Trails and Nebula are "the same" by the docs, not by a frame comparison; Raymarch, Flock, MoonFlock and Swirl need an FPU, so the C3 cubes lack them; Swirl carries its own particle engine rather than `particles::` (2026-11-29); a script stand-in takes executable internal RAM, the region WiFi uses on the classic.

## Effects to add

- **The cube set**: rain with splashes (done), sweeping and rotating planes (done), helix and spiral, 3D starfield, metaballs as an isosurface, rotating wireframes, fireworks, boids and snakes in 3D, a 3D GEQ and a 3D waterfall.
- **The strip classics**, by WLED name: Twinklefox, Twinklecat and Colortwinkles, modes of Twinkle (31 of 98 owners in a sample of public WLED presets saved a twinkle), Glitter, Colorwaves, Pride 2015, Pacifica, Meteor, Wipe and Sweep, Running and Theater, Scanner (Larson, Sinelon), Juggle and Bpm (completing FastLED's DemoReel100 six), Candle and Fire Flicker, Popcorn, Drip, Lightning, Strobe and Blink, Dancing Shadows, Heartbeat, Gravimeter, DJ Light.
- **The WLED Particle System's 1D set**: DripDrop, Pinball, Sparkler, Hourglass, Spray, Balance, Chase, Starburst, Fireworks 1D, Fire 1D, and the audio GEQ 1D, Sonic Stream, Sonic Boom and Springy.
- **Panels, for the product owner to pick from**: WLED 2D (Matrix, DNA, Drift, Sun Radiation, Frizzles, Julia, Hiphotic, Black Hole, Sindots, Polar Lights, Crazy Bees, Akemi, Waving Cell, Plasma Ball, Waverly, Funky Plank, Puddles and the Freq family), the WLED Particle System's 2D set (Fire, Volcano, Vortex, Attractor, Galaxy, Waterfall, Impact, Spray), Stefan Petrick's Animartrix, Aurora's patterns (Attract, Bounce, Electric Mandala, Flowfield, Munch, Pendulum Wave, Radar, Spiro), Pixelblaze favorites (KITT, sparkfire, honeycomb, glitch bands, the 3D set), automata beyond Life (Wolfram rules, Brian's Brain, Langton's ant, Gray-Scott, falling sand), an analog clock and a countdown, Voronoi, marble, kaleidoscope, beat strobes and blinders for the stage.
- **Promotions** from `moonlive/projects/`: mandala, voronoi, spinning-squares, edge-comets and fire.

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

## Steps

In the order they build on each other: the measuring and the foundations first, so nothing is written twice; then the effects, judged from one light up. A step's number is its name.

### Done

1. ✅ **`light()` for compiled effects**: `LightEffectBase`, Plasma on it with its golden frame unchanged and its frame time matching the hand-written loop ([LightEffectBase.h](../../src/light/effects/LightEffectBase.h)).
2. ✅ **Rain with splashes**, the first `light()` effect, on the four cubes in SuperSync (2026-11-30).
3. ✅ **Planes**: sweep and rotate as one distance-to-a-plane formula, a slab on a cube, a line on a panel, a dot on a strip; split equals whole on nine boards and two stacked cubes (2026-11-30).
4. ✅ **Rotate on the fleet clock**, its angle from `FleetTime::msAt`, so the cubes turn together (2026-11-30).

### The reference

5. ⏳ **Twinkle, the reference sparkle and the default effect** in Pulse's place: Random and StarSky merged into one effect, each light's phase and period from `hashInt` of its position, as TwinkleFox does, so SuperSync splits it once step 8 makes positions whole-picture, so it reads no neighbor and a sparse layout equals a dense one. A mode is the brightness curve over a light's cycle: Random (on at full, then a fade), Twinklefox (TwinkleFox's fast attack and slower decay), Twinklecat (on at once, a slow fade), Colortwinkles (an even rise and fall). Density is the share of lights lit, so a 60-light strip shows as full a sky as a wall; the color is the active palette's at the light's hash, palettes and effects staying independent (product owner, 2026-12-23), and a floor is the brightness a light keeps between twinkles. StarSky's look stays as a documented setting: twinklefox, a low bpm, density near 10, floor near 40, and a new global Starlight palette after star colors by spectral class (Mitchell Charity, "What color is a star?", 2001): mostly white and blue-white, some pale yellow, a rare orange or red, each star keeping its color by its hash. Dissolve stays its own effect and Glitter a Rainbow control.
6. ⏳ **Lissajous, the reference line**, sparse on every layout where Plasma is dense (product owner, 2026-12-23): rebuilt on `light()` as one curve of three oscillators, x = sin(a·t + φx), y = sin(b·t), z = sin(c·t + φz), so a single light, a strip, a panel and a cube run the same algorithm. Each row of the longest axis inverts its oscillator (an arcsine over the row's edges) into the 2·b stretches of the curve in that row, each lit stretch a chord; `frame()` computes every row's chords once, and a light slab-tests its row's chords on the other two axes; an axis one light wide matches every value. A length control sets how much of the curve is lit, a dot up to the whole figure, and a light's place behind the head gives its trail brightness and its palette color, so it reads no neighbor and the layer's fade goes. Built 2026-12-23: 4.1 ms a frame on the S3 64 x 64 (Plasma 2.2 ms) and 0.7 ms on the classic 7 x 7 x 7 cube (Plasma 0.32 ms), 3.3 KB of chords at 64 x 64; waiting for the product owner's eyes on .127 and cube 1.

### Measure

7. ⏳ **Measure first**: the hard-check sweep, cost per light (µs per 1,000 lights, classic and C3) and lit share for every effect, filling the new columns.

### The foundations: unaware of the device

8. ⏳ **The draw API in whole-picture coordinates**, the canvas mapping and clipping, so no effect calls `cv.local()`.
9. ⏳ **Region by default, Mirrored the opt-out** for text, games, instruments and flat audio.
10. ⏳ **A counter-based `random()` by default**, a sequence random as the opt-in.
11. ⏳ **A script's size is the whole picture**: `width`, `height`, `depth` answer `cv.extent()`; scripts are Region by default.
12. ⏳ **`light()` for scripts**, called per light with `xPos`, `yPos`, `zPos` in whole-picture coordinates, as `MoonLiveModifier` does; index writers keep this device's buffer.
13. ⏳ **The coordinate builtins map and clip**: `setPaletteColor`, `setPaletteColorZ`, `line`, `circle`, `emitTrail` and the particle builtins.
14. ⏳ **The script's random is step 10's**: `random16` from it, `hash(a,b,c)` exposing it by key.
15. ⏳ **`line3` and a 3D pool**: `line` takes z; `particles::Pool` gains z.
16. ⏳ **Tests pin it**: every script and Region effect split across nine boards equals the whole; the big-fixture frame times recorded.

### The catalog cleaned up

17. ⏳ **The merges**, each keeping the absorbed look and attribution.
18. ⏳ **The moves to script**, where step 7's numbers allow.
19. ⏳ **Shared names** renamed on the script side.
20. ⏳ **The -lite set**: the candidates left out of the 4 MB firmware, the saving measured, checked on the Olimex first.

### The pass, from one light up

21. ⏳ **A fire for every layout**, the pass's first effect: Fire2012 generalized (heat per light rising along y and spreading in x and z; one heat byte a light, lockstep under SuperSync) against a stateless noise fire (as WLED's Firenoise), judged side by side on all four layouts; the better one becomes the reference fire. The noise fire meets every point of the standard; Fire2012 reads its neighbors' heat, so it falls short by design if its look wins.
22. ⏳ **One pass per effect**, every compiled effect and script: whole-picture coordinates on fleet time (steps 8 to 16), picture-relative sizes with the 2-light floor, its `dimensions()` removed, a line-born look given its panel and cube form, the hard checks passed, frame time before and after. With the last declaration, `dimensions()`, `Layer::extrude` and the layer's 1D-on-a-row warning go. Steps 23 to 29 are its parts.
23. ⏳ **A single light**: the "on a single light" column for every effect; Candle, Strobe, Breathe and a par rig's color chase named as its set.
24. ⏳ **The strip review**: the "on a strip" column judged from the code, then seen on a 300-light bench strip; the best looks lead a strip's picker.
25. ⏳ **Pulse in wall coordinates**.
26. ⏳ **The ready formula effects onto `light()`**: Tunnel, and Spiral and PolarNoise if their merges keep them compiled, once PolarLut centres on the whole picture.
27. ⏳ **Sparse fields given a real z**: Particles, StarField, Rings, Metaballs, Spiral, Fireworks, Flock, MoonFlock, BouncingBalls, those steps 17 and 18 leave compiled.
28. ⏳ **Dense fields thinned**: a threshold control giving Plasma, Noise and PolarNoise (in Aurora after step 17) an isosurface, as Aurora's `contrast` does.
29. ⏳ **Effects marked for what they suit**, by layout and smallest grid, so each picker leads with its best.

### New effects, from one light up

30. ⏳ **The strip classics** as scripts, each for every layout and judged on a strip first, in this order: Glitter as a Rainbow control, Colorwaves with Pride 2015, Meteor, Wipe and Sweep (maybe Planes' sweep), Running and Theater as shapes of `chase.mle`, Scanner, Candle and Fire Flicker, Strobe, Blink and Lightning, Juggle and Bpm, Gravimeter and DJ Light.
31. ⏳ **Particle effects judged on a strip first**, the WLED 1D set written fresh on `particles::Pool` for every layout. First what the pool needs on one axis, pinned by tests: walls at both ends, a sized sub-pixel splat, springs between neighbors. Script or compiled by the home rule.
32. ⏳ **A path through the field**: a layout or modifier laying a strip along a line, circle or spiral of a field's space.
33. ⏳ **Strips in SuperSync**: several strips as one picture by their offsets, with a split-equals-whole test along x.
34. ⏳ **The 2D, particle and automata gaps** the product owner picks from the list above.
35. ⏳ **The promotions** from `moonlive/projects/` into the catalog.
36. ⏳ **Helix and spiral**, rising, compiled `light()`.
37. ⏳ **3D starfield**, flying through, compiled `light()` on `hashInt`.
38. ⏳ **Metaballs as an isosurface**, compiled `light()` on squared distances.
39. ⏳ **Rotating wireframes** (cube, octahedron, expanding box) on the 3D `draw::line`.
40. ⏳ **Fireworks, boids and snakes in 3D**: the 3D pool, a z lane in `boids.h`, body history.
41. ⏳ **Audio on a cube**: a 3D GEQ (bars in x and z, height in y) and a 3D waterfall.

### Modifiers

42. ⏳ **Folds in wall coordinates**: Mirror, Multiply, Transpose and Region fold the whole picture, with a test of a size-changing modifier under a Region effect.
43. ⏳ **New modifiers**: Rotate in 3D (`LiveAffine` as 3x4); Shell (a cube's surface unfolded, the inside dark); Circle's axis mask (a strip revolved into a cylinder).
44. ⏳ **A live modifier pivots on the whole picture**: on a Region layer the turned coordinate goes to `light()` and the draw API before the effect, so four cubes turn as one; the post-render warp stays for Mirrored layers (2026-11-30).

### On the bench

45. ⏳ **The cube bench**, alongside steps 25 to 27 and 36 to 41: the four cubes (.157, .199, .200, .103, offsets 0, 7, 14, 21) run each new and fixed effect alone and in SuperSync; the product owner judges the look; frame time recorded on the C3.

## Backlog

- **Absorbed cards**: real z variation for 2D effects, DemoReel's 3D extrude test, BouncingBalls onto the particle kernel, and the MoonLive language steps 11 to 15 build.
- **Cited, staying where they are**: [Layers that hold only their lights](Plan-20261223%20-%20Layers%20that%20hold%20only%20their%20lights.md); Plan-20261109 steps 11 (Halo and Whole), 12 (hashed randomness) and 13 (lockstep); Plan-20261123, effects on the GPU; `docs/design/moonlive.md` and `docs/design/effects-power-functions-inventory.md`.
- **Dependencies of a reference effect**: deterministic lockstep (Plan-20261109 step 13), integer or fixed point since floats differ between chips (Life is integer already, Flock and MoonFlock need fixed-point boids); one group-wide audio analysis, every member applying the same [audio sync](../reference/audio-sync.md) frame at the same fleet time, with no plan or card yet.
- **Tempo, intensity and audio, one way for every reference effect** (product owner, 2026-12-23): speed (bpm) and intensity are global controls on the Control module, which every reference effect reads the same way, speed as a scale of its clock and intensity as the one amount its card names (Twinkle's density, Lissajous's length). It runs the same on slow and fast hardware, a slower device showing fewer frames of the same motion: the framerate test already holds every effect to it, and it becomes a point of the standard. It answers audio in some way: the global tempo follows `audioBpm()` and the beat phase of [Audio that answers the music](Plan-20261028%20-%20Audio%20that%20answers%20the%20music.md) step 6 while a beat runs, and intensity can follow the level.
- **Open questions**: WLED's two- and three-color effects against MoonLight's one palette; a uniform scale, as a zoom of whole-picture coordinates, taken up in step 22.
- **Open**: Rain's floor costs most of its 2.1 ms on the C3 (each column's splash ring computed once a frame would fix it); trail effects through the volume wait for Halo and Whole, Game of Life for lockstep; the 🗼 tag on three moving-head scripts is missing from the legend in `how-moonlight-works.md`; a cube preset set for the Control desk once the cube effects exist.
