# Plan: Layouts that describe panels

Plan of 2026-12-02, a Feature, agreed on Discord between the product owner and TheRiderMan, who builds it, with input from robwomp and belrik. **Goal: one layout model for strips, LED panels and HUB75 walls. The layout says the geometry, panels included; a driver holds only what its electronics define. Common shapes stay simple, different layouts combine by placement, and exotic shapes are MoonLive layouts.**

## Why

TheRiderMan's daisy-chained, U-looped, rotated and round-masked HUB75 walls showed three gaps:

- **The HUB75 driver repeats the layout.** `rows`, `cols` and `panelsPerLane` on the driver say what a Panels layout already says, and his ESP32 chain PR would copy them to a second backend.
- **Layouts do not combine in space.** The Layouts container chains its children's indices, but every child places its lights from (0, 0), so two Panel layouts overlap.
- **Nothing marks where a physical panel ends**, so a driver cannot tell one 128×64 panel from two 64×64 ones, and a MoonLive script cannot say it either.

His PanelMap layout answered all three for HUB75 alone, with a per-panel table and a shape selector. This plan answers them once, for every layout.

## The model: a layout builds lights in wire order

A layout emits its lights in the order the wire carries them, each with its position; the physical index is that order. Three calls on `CoordSink`, the builder every layout emits into, the same for C++ layouts and MoonLive layouts:

| Call | Meaning |
|--|--|
| `addLight(x, y, z)` | the next light on the wire, at this position |
| `addGap(x, y, z)` | the next slot on the wire, clocked but dark: a mask, a missing pixel, a dark column; it carries its real position |
| `nextPanel()` | the lights since the previous marker form one physical panel; on an empty run it does nothing |

## Three tiers

1. **Common shapes, precompiled, simple controls.** SingleRow, Grid, Ring, Cube and the rest stay as they are. **Panel** is one panel; **Panels** is a wall of identical panels, the order they follow across the wall set by the per-axis controls `wiringOrderP`, `X++P`, `Y++P` and `snakeP` (the system Panel and Cube use, which reaches 3D), and `rotateP` for U-looped stacks, in normal mode. Panel and Panels call `nextPanel()` between panels. A precompiled layout earns its place by being a shape many people build.
2. **Combining different layouts.** Each layout gets placement, in expert mode: a position (x, y, z), a rotation in 90° steps and a mirror. The Layouts container is a node of the same scene graph and gets the same for the whole wall, plus one `shape` select: rectangle, circle or ellipse, inscribed in the wall's box, its outside baked as gaps. No radius or other per-shape controls.
3. **Exotic shapes are MoonLive layouts**, using the same three calls; a large irregular wall is one script looping over its panels. The common ones ship as factory layouts in `moonlive/layouts/`, offered on every device, and get placement like any layout.

## Layout or driver

| Item | Home | Why |
|--|--|--|
| Wire order, positions, gaps | layout | generic geometry |
| Panel boundaries | layout | `nextPanel()` |
| A panel's light count, row length and rows | layout | the lights between markers; the row length is the panel's first straight run, the rows its count ÷ that; a WS2812 panel has rows too |
| Position, rotation, mirror, shape | layout and container | placement |
| `lanes`: parallel HUB75 ribbons | HUB75 driver | output assignment, as `ledsPerPin` is for strip drivers; hidden on the ESP32, which has one bus |
| `scan` | HUB75 driver | the panel's address lines, electronics: auto (half the panel rows) by default, with 1/4, 1/8, 1/16 and 1/32 for folded-scan panels, whose pixel order the layout describes |
| Pixel clock, latch blank, bit depth | HUB75 driver | electronics, as today |
| Equal panel sizes on a lane | HUB75 driver | a shift-register constraint, checked and reported |
| Color order | fixture profile | as today |

The PanelCard driver is unaffected: the receiving card does its own mapping and scan, so it reads the order and positions only (robwomp).

## Rules the spec holds

- A gap carries its real grid position, so the row-length inference works when a panel's first pixel is masked.
- `nextPanel()` on zero lights since the last marker does nothing, so a trailing marker or a card boundary makes no empty panel.
- The driver checks every row of a panel, not only the first, so a serpentine or a non-rectangular layout fed to HUB75 gets a clear status rather than a scan failure.
- A wall that declares no panels, and does not divide into whole panels, gets the hint "call `nextPanel()` between chained panels".
- Rotation turns a child around its own box, keeping its corner at its position: the container measures a transformed child's bounds in a first pass, as MoonLive layouts already run twice, so coordinates stay non-negative and nothing costs per frame.
- `lanes` must divide the panel count; otherwise the status says so.

## Prior art

mrcodetastic's ESP32-HUB75-MatrixPanel-DMA defines chain types for a virtual matrix (`ESP32-VirtualMatrixPanel-I2S-DMA.h`), one pattern for a whole wall of panels, zigzag variants included (belrik). Every pattern in its list is reachable with Panels' per-axis controls, which a test pins pattern by pattern.

## TheRiderMan's setups

| Setup | How |
|--|--|
| Two 128×64 panels stacked, U-looped on one ribbon | one Panels card, `rotateP` on |
| A wall of identical panels in a pattern | one Panels card, its per-axis panel walk |
| A few panels at mixed 0°/90°/180°/270° | one Panel layout per panel, each placed and rotated |
| A large irregular wall | one MoonLive script, `nextPanel()` between panels |
| A round or elliptical wall | the container's `shape`, or a script such as `stacked128_round.mll` |
| A mirrored wall | the container's mirror |
| A strip beside a panel | a SingleRow layout placed next to the Panel |

## Steps

Split where the topics split, not by size: one pull request for panel geometry (steps 1, 2 and 4), one for composition (step 3), or both in one. TheRiderMan's `rotateP` pull request stands on its own.

1. ✅ **`nextPanel()` in the builder**: a third `CoordSink` method; Panel and Panels emit it between panels; a MoonLive builtin of the same name; the Layouts container records each panel's light range, row length and rows, with the rules above. Tests: a Panels wall, a script with and without markers, a masked first pixel, a trailing marker.
2. ✅ **The HUB75 driver reads the layout**, on the ESP32 and the Pi: the panel geometry and chain from the layout's record, `lanes` (hidden on the ESP32) and `scan` (auto) on the driver; `rows`, `cols` and `panelsPerLane` go, with a MIGRATING entry. TheRiderMan's ESP32 chain work lands here. Tests: chains on one and three lanes, unequal panels on a lane, folded scan, a wall without markers.
3. ✅ **Placement and the container's whole-wall transform**: position, 90° rotation and mirror on every layout (expert mode), applied in the Layouts walk around each child's own box; the same on the container for the whole wall, plus `shape` (rectangle, circle, ellipse) baked as gaps. Tests: two placed Panels, a rotated Ring, a mirrored wall, a circle mask's gap count, a script placed beside a Grid.
4. ✅ **Factory layouts**: TheRiderMan's `stacked128.mll` and `stacked128_round.mll` rewritten on `nextPanel()`, in `moonlive/layouts/`.
5. ✅ **Wall patterns on Panels**: every pattern in mrcodetastic's list reached with the per-axis controls, pinned by a test per pattern, and taught on the Panels page by reading the walk off the wall. A named select would be a second way to set the same walk, stopping at 2D.

## Not in this plan

- A per-panel table layout (PanelMap): placement for a few panels and a script for many cover it.
- Strip drivers reading `nextPanel()` as pin boundaries: possible later, since a strip per pin is one physical unit after another, but `ledsPerPin` serves them today.
