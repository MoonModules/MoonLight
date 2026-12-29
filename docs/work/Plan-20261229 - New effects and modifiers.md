# Plan: New effects and modifiers

Plan of 2026-12-29, a Feature, split by the product owner from [the effect set](Plan-20261129%20-%20The%20effect%20set.md) (planned 2026-11-29). **Goal: the effects a strip, a panel and a cube owner expects and the set lacks, each written for every layout and judged from one light up; the new modifiers; and Fireworks as a show.**

## Dependencies

- **The standard a new effect meets and the home rule** (script or compiled) are in [the effect set](Plan-20261129%20-%20The%20effect%20set.md#the-standard), and its batches order these steps: D1 to D3, E and F.
- **The canvas, the random and `light()`** these effects build on are [Core light](Plan-20261229%20-%20Core%20light,%20one%20picture%20on%20every%20light.md)'s steps 1 to 9, done. An effect that needs Halo, Whole or lockstep waits for its steps 11 and 13.
- **Step 11 comes after [the effect set](Plan-20261129%20-%20The%20effect%20set.md)'s step 16**, whose pool in depth it builds on, and it builds what Core light's step 8 left for the first effect that needs it: a burst over a sphere, and `wrap`, `attract` and `collide` in depth.
- **Step 14 comes after Core light's steps 16 and 17**, the modifier pipeline on the whole picture.

## Effects to add

- **The cube set**: rain with splashes (done), sweeping and rotating planes (done), helix and spiral, 3D starfield, metaballs as an isosurface, rotating wireframes, fireworks, boids and snakes in 3D, a 3D GEQ and a 3D waterfall.
- **The strip classics**, by WLED name: Twinklefox, Twinklecat and Colortwinkles, modes of Twinkle (31 of 98 owners in a sample of public WLED presets saved a twinkle), Glitter, Colorwaves, Pride 2015, Pacifica, Meteor, Wipe and Sweep, Running and Theater, Scanner (Larson, Sinelon), Juggle and Bpm (completing FastLED's DemoReel100 six), Candle and Fire Flicker, Popcorn, Drip, Lightning, Strobe and Blink, Dancing Shadows, Heartbeat, Gravimeter, DJ Light.
- **The WLED Particle System's 1D set**: DripDrop, Pinball, Sparkler, Hourglass, Spray, Balance, Chase, Starburst, Fireworks 1D, Fire 1D, and the audio GEQ 1D, Sonic Stream, Sonic Boom and Springy.
- **Panels, for the product owner to pick from**: WLED 2D (Matrix, DNA, Drift, Sun Radiation, Frizzles, Julia, Hiphotic, Black Hole, Sindots, Polar Lights, Crazy Bees, Akemi, Waving Cell, Plasma Ball, Waverly, Funky Plank, Puddles and the Freq family), the WLED Particle System's 2D set (Fire, Volcano, Vortex, Attractor, Galaxy, Waterfall, Impact, Spray), Stefan Petrick's Animartrix, Aurora's patterns (Attract, Bounce, Electric Mandala, Flowfield, Munch, Pendulum Wave, Radar, Spiro), Pixelblaze favorites (KITT, sparkfire, honeycomb, glitch bands, the 3D set), automata beyond Life (Wolfram rules, Brian's Brain, Langton's ant, Gray-Scott, falling sand), an analog clock and a countdown, Voronoi, marble, kaleidoscope, beat strobes and blinders for the stage.
- **Promotions** from `moonlive/projects/`: mandala, voronoi, spinning-squares, edge-comets and fire.

## Steps

In the order they are worked: a strip first, then a panel, a cube, the modifiers and Fireworks. A step of another plan is named with its plan. The forms, controls and verification lines of steps 3, 7 to 12 and 14 are proposals of 2026-12-29, the product owner's to change.

### New effects, from one light up

**Every new effect is verified the same way**: split equals whole on nine boards and two stacked cubes, the hard checks of the sweep on its six sizes (5 to 20% lit on a cube), a golden frame, a card, its frame time on the C3, and the product owner's eyes on the bench of its batch. A step names only what is its own.

1. ⏳ **The strip classics** as scripts, each for every layout and judged on a strip first, in this order: Glitter as a Rainbow control, Colorwaves with Pride 2015, Meteor, Wipe and Sweep (maybe Planes' sweep), Running and Theater as shapes of `chase.mle`, Scanner, Candle and Fire Flicker, Strobe, Blink and Lightning, Juggle and Bpm, Gravimeter and DJ Light.
2. ⏳ **Particle effects judged on a strip first**, the WLED 1D set written fresh on `particles::Pool` for every layout. First what the pool needs on one axis, pinned by tests: walls at both ends, a sized sub-pixel splat, springs between neighbors. Script or compiled by the home rule.
3. ⏳ **A path through the field**, as a modifier, since a layout says where the lights are and a modifier where in the picture they look: a strip's lights placed along a line, a circle or a spiral in a field's space, so a 2D or 3D field effect reads along the path. Controls: `path` (line, circle, spiral), `turns`, and the size of the picture the path lies in. Verified by: a mapping test (light n lands on the path's point n), a field effect on the 300-light strip, and a sparse layout equal to a dense one.
4. ⏳ **Strips in SuperSync**: several strips as one picture by their offsets, with a split-equals-whole test along x.
5. ⏳ **The 2D, particle and automata gaps** the product owner picks from the list above.
6. ⏳ **The promotions** from `moonlive/projects/` into the catalog.
7. ⏳ **Helix and spiral**, rising, compiled `light()`: strands winding round the picture's longest axis and climbing on fleet time, a light lit by its distance to the nearest strand at its height. A cube shows the helix, a panel a wave climbing, a strip dots running along it; `mode` spiral widens the radius along the axis into a cone. Controls: `mode`, `strands` (1 to 4), `turns`, `thickness` as a share of the picture, `speed`.
8. ⏳ **3D starfield**, flying through, compiled `light()` on `hashInt`: each star's lane and phase hashed from its number and its depth a function of fleet time, so no star has state and the field splits across devices. A panel shows the stars flying outward from its center, a strip from its middle. Controls: `count`, `speed`, `usePalette`. One starfield stays in the catalog: this step decides together with the effect set's row V7 and its step 16, which give StarField its z.
9. ⏳ **Metaballs as an isosurface**, compiled `light()` on squared distances: the balls orbit through the depth and a light is lit where the summed field crosses a threshold, so a cube shows the blobs' skins and stays see-through; a panel draws their outlines. A mode of Metaballs beside balls and lava (`mode` shell), with `threshold` for the skin's level and `shell` for its width.
10. ⏳ **Rotating wireframes** (cube, octahedron, expanding box) on the 3D `draw::line` (`line3`, Core light's step 8): the shape's corners turned on fleet time about the picture's center and joined by lines. A panel shows the shape's projection, a strip the lights its edges pass through. Controls: `shape`, `size`, `speed`, and the palette along each edge.
11. ⏳ **Fireworks, boids and snakes in 3D**, three effects given what only a volume has, after the effect set's step 16 gave the shipped Fireworks, Flock and MoonFlock a z as they are. Fireworks on the 3D pool, with what Core light's step 8 left for it (a burst over a sphere, `wrap`, `attract` and `collide` in depth), each pinned by a unit test; its show is step 15. Flock and MoonFlock on a z lane in `boids.h`. A snake as a head steering through the volume, its body the history of its places. Controls: each effect's own, the depth following the layout.
12. ⏳ **Audio on a cube**: a 3D GEQ (bars in x and z, height in y: bands along x, each row in z one moment older) and a 3D waterfall (Waterfall's rows scrolling through the depth, the level as brightness). The two shipped effects are 2D: GEQ3D draws a perspective on a panel and Waterfall scrolls along y. Alone on a cube they need nothing more; across devices they wait for the group-wide audio analysis in Core light's backlog. Controls: GEQ's and Waterfall's own.

### On the bench

13. ⏳ **The cube bench**, alongside the effect set's steps 14, 16 and 17 and steps 7 to 12 here: the four cubes (.157, .199, .200, .103, offsets 0, 7, 14, 21) run each new and fixed effect alone and in SuperSync; the product owner judges the look; frame time recorded on the C3.

### Modifiers

14. ⏳ **New modifiers**: Rotate in 3D (`LiveAffine` as 3x4, about each of the three axes); Shell (a cube's surface unfolded, the inside dark); Circle's axis mask (a strip revolved into a cylinder). Controls: a rate an axis on Rotate, `thickness` on Shell, `axis` on Circle. Verified by: a mapping test of a known light for each, and a Region effect under each split across nine boards, after Core light's steps 16 and 17.

### Fireworks as a show

15. ⏳ **Fireworks seen from below**, after a clip of 128 × 128 HUB75 faces playing firework footage ([#moonlight-dev, 2026-12-23](https://discord.com/channels/700041398778331156/1203994211301728296/1585418002025807933)): several shells live at once, in a spark pool sized to the picture and capped where memory is short (about 500 sparks, 10 KB, on 128 × 128); a burst's directions spread evenly over a sphere and flattened onto the picture, so a shell fills a disc, densest at its rim; each spark drawn as a short streak back along its velocity; a `style` control (peony, chrysanthemum with trails, ring) and a rim color from the palette; and a front view, shells bursting in place under low gravity and drag. Today's side view stays as a setting, and the effect set's step 16 and step 11 here give the same effect its z.
