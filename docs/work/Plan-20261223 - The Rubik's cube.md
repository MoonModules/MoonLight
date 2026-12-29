# Plan: the Rubik's cube

Plan of 2026-12-23, a Feature, for approval (product owner). **Goal: the Rubik's cube effect reads as a real cube on a 7 x 7 x 7 LED cube and looks like one on a cube of six 64 x 64 HUB75 panels, animates every turn so a sequence shows how it moves the sides, plays at random, scrambles and solves itself by the beginner's method, and takes turns and whole algorithms by hand; a panel, a strip and a single light each show a defined picture of the same cube.**

## What exists

[RubiksCubeEffect.h](../../src/light/effects/RubiksCubeEffect.h), 300 lines, by Brandon502:

- **The model** is six `8 x 8` face arrays with six rotate functions and three helpers (`rotateRow`, `rotateColumn`, `rotateFaceLayer`), each indexing its own neighbors; `cubeSize` 1 to 8 sets the order.
- **The picture** fills every voxel with the color of the nearest outer face, a solid. On a see-through LED cube the inner voxels show through the faces.
- **A turn is instant**: the cube jumps from one pose to the next.
- **The solve plays the scramble backwards** from a stored list of up to 100 moves, so it never shows a method.
- **On a panel** it shows the front face, since every light sits on the front plane.
- Tests: four (paints, six colors only, no turn at speed 0, a 0 x 0 x 0 grid) and a golden.

## End state

- **One model for every order**: a sticker is a position and a normal in integer cube coordinates, and one function turns a slice: it rotates by 90 degrees every sticker whose coordinate along the axis lies in the slice. Singmaster notation names the turns: `U D L R F B`, and the whole-cube turns `x y z`, each plain, prime (`'`) or doubled (`2`).
- **Drawn as a cube map**: a light's direction from the cube's center selects the face by its major axis and the place on that face, the OpenGL cube map selection (OpenGL 4.6 spec, 8.13). A sticker is `s = floor(L / n)` lights wide, `L` the shortest side, so every sticker is the same size; the cube of `n * s` lights is centered and the planes left over stay dark (product owner, 2026-12-23): order 3 on a 7 x 7 x 7 is a 6 x 6 x 6 cube of 2 x 2 stickers with the far plane of each axis dark, on an 8 x 8 x 8 it is centered with a dark plane on each side, and order 7 on 7 lights is one light a sticker. An axis shorter than the cube shows the cube's near side.
- **Animated turns**: during a turn, a light in the turning slice is rotated back by the turn's current angle before the lookup, the inverse mapping a textbook rotation uses, so the slice sweeps through its quarter turn. A sequence plays turn by turn, each one animated, so `R U R' U'` shows four sweeps.
- **Sticker gaps**: a dark line between stickers, the black plastic, where a sticker is at least 4 lights wide; on a 64 x 64 face a sticker of order 3 is 21 lights with a 2-light line.
- **Three modes**: random turns; scramble, then solve by the beginner's method stage by stage, then hold; manual, where a select picks a turn or an algorithm and a button plays it, and buttons scramble, play the next stage of the solve and play the whole solve.
- **Each light is a function of its position and the cube's state**: the effect is a `light()` effect, reading no neighbor.

## How it will look

- **On the 7 x 7 x 7 cube** it reads as a Rubik's cube, not as a realistic one. A face shows its nine stickers as 2 x 2 blocks with no line between them, one plane of each axis dark, and the 24 edge lights of the cube are shared by two faces, so each shows one of its two stickers. The six colors and a turn are clear; a quarter turn on 7 lights is a coarse sweep of a few steps, which still shows which slice moves and which way. Order 3 is the right order there; order 7, one light a sticker, shows the stickers but hides the moves.
- **On the 64 x 64 HUB75 cube** it looks like the toy: 21-light stickers with dark lines, and a turn sweeps the top face round in its plane and slides the band of side stickers around the four side panels. The slice's corners cannot stick out of the box and the dark core never shows, since the lights are the box's surface: a turn there is the sliding band, the honest picture on a fixed shell. The box is 64 x 64 x 64 = 262,144 cells for 24,576 lights, which [Layers that hold only their lights](Plan-20261229%20-%20Core%20light,%20one%20picture%20on%20every%20light.md#layers-that-hold-only-their-lights) shrinks; the effect's cost per light is a lookup and, in the turning slice, one rotation.

## The beginner's method

Layer by layer, white first and on the bottom from stage 2, as the Rubik's official solution guide teaches it. Seven algorithms and one finishing turn; the rest is setup turns of `U` and whole-cube turns `y`.

| Stage | Goal | Algorithm | Applied |
|--|--|--|--|
| 1 | White cross | daisy by single turns, then `F2` | each white edge around the yellow center turns over its matching center, then `F2` brings it down |
| 2 | White corners | `R U R' U'` | a white corner above its slot, front right: 1, 3 or 5 times until it sits |
| 3a | Middle edge to the right | `U R U' R' U' F' U F` | the edge's front color matches the front center |
| 3b | Middle edge to the left | `U' L' U L U F U' F'` | the same, toward the left |
| 4 | Yellow cross | `F R U R' U' F'` | from a dot, an L at back left, or a horizontal line |
| 5 | Yellow edges in place | `R U R' U R U2 R' U` | swaps the front and left yellow edges |
| 6 | Yellow corners in place | `U R U' L' U R' U' L` | cycles three corners, keeping the front right one |
| 7 | Yellow corners turned | `R' D' R D` | 2 or 4 times on the front right corner, then `U` to the next; the lower layers look scrambled until the last corner |
| | Finish | `U`, `U'` or `U2` | the top layer aligned |

The manual select holds the 18 face turns and the 3 whole-cube turns, each plain, prime and doubled (27), and the 8 named sequences above. The slice turns `M E S` stay out: the beginner's method uses none.

## Decisions

The product owner took every recommendation (2026-12-23): any order, equal stickers sized to the light count, with the solver for order 3; the shell on a cube; on a panel the cube as a 3D object with the net as a second view, the net's middle row on a strip, its front center on a single light; SuperSync later, step 8.

## The code each step costs

Lean first (product owner, 2026-12-23): each step's lines are estimated before it is built and measured after, and a step whose count outgrows its estimate by half stops for a decision. Today's file is 300 lines and 5,490 bytes on the classic.

| Step | Adds | Removes | Recommendation |
|--|--|--|--|
| 1 The model | ~70: the face table, one turn, the coordinate conversion, the parser | ~110: six rotate functions, three helpers, the member-function table | build: net smaller |
| 2 The picture | ~35: cube-map lookup, sampling, the shell | ~30: the nearest-face projection | build |
| 3 Animation and gaps | ~30: slice membership, the inverse rotation, the gap test | none | build: the moves are the point |
| 4 The solver | ~110: one iterative-deepening search over each stage's sequences and `U` turns, the stages as data (goal stickers, allowed sequences) | ~25: the stored scramble and its playback | build the staged search; a hand-written piece finder per stage is 300 to 500 lines |
| 5 Any 3D effect on a panel | ~170: the volume and its render in the Layer, the projection modifier | the backlog line | build before the modes (product owner, 2026-12-23) |
| 6 Modes and controls | ~45: the mode select, the move and sequence select, four buttons | the `randomTurning` toggle | build |
| 7 The net and the lower dimensions | ~25: the net mapping | none | build |
| 8 SuperSync | ~15 here, the fleet clock and controls traveling with SuperSync elsewhere | none | later, once a SuperSync cube rig wants it |
| Slices `M E S`, order 2 solved, larger orders solved | ~10, ~40, ~400 | | leave out |

**The solver as a search** is the lean one: the beginner's method is a list of stages, each a set of stickers that must sit on their centers and the sequences that may move them, and one search tries `U` turns, whole-cube `y` turns and those sequences, deepening one move at a time, until the stage's stickers sit. Each piece is a short search (one edge of the cross, one corner, one middle edge), a few thousand nodes, so it runs between two turns on the classic; step 4 measures it, and a stage that takes longer than a frame splits across frames. Thistlethwaite's algorithm solves the cube in stages the same way, each stage a search with its own moves.

## Steps

1. ✅ **The model** (2026-12-23): stickers as positions and normals, one turn function, Singmaster parsing of a sequence. Measured: the header went from 300 to 299 lines with the parser and `solved()` added, and the golden stayed the same. Tests: every turn four times is the identity, `R U R' U'` six times is the identity, `R U R' U R U2 R'` six times is the identity, a whole-cube turn moves the centers. Removes the six rotate functions and the three helpers.
2. 🧪 **The picture** (2026-12-23, on .156 and .127 for the product owner's eyes; the header at 328 lines, 29 more against an estimated 5 more: the technical section, the Frame struct, and two helpers the complexity check asks for): the cube-map lookup and the sticker sampling, the shell on a cube, as a `light()` effect on `LightEffectBase`. Tests: order 3 on 7 lights is 2 x 2 stickers with the far planes dark, order 3 on 8 lights is centered, order 7 on 7 is one light each, the interior is dark, the six colors only. Removes the nearest-face projection.
3. 🧪 **Animated turns and gaps** (2026-12-23, on .156 and .127 for the product owner's eyes; the header at 403 lines, 75 more against an estimated 30: the technical section, and a light that follows its face through the turn, which an edge light needs to land on the right sticker): the inverse rotation of the turning slice, the turn's length from `turnsPerSecond`, and the sticker gaps. Tests: a 64-light face of order 3 has its dark lines, at a quarter of the turn's time the slice is part way, at its end the pose equals the instant turn.
4. 🧪 **The solver** (2026-12-23), the beginner's method on order 3 as the staged search above, one piece at a time, in [RubiksCube.h](../../src/light/effects/RubiksCube.h) with the model. Tests: 1,000 seeded scrambles all end solved, the longest in 243 turns, under the bound of 300; the down cross, once built, stays through every later plan; nothing to plan for a solved cube or another order. Measured on the host over the 1,000 solves: 17,280 plans, 56 µs a plan on average and 1.7 ms at worst, the longest plan 127 characters. The solver is 254 lines against an estimated 110, the stage table, the search and the piece finder each larger than guessed; the effect lost the stored scramble, its reverse playback and the scramble's whole-cube turns, so the centers stay put and the solve starts from the white down face. Removes the stored scramble and its reverse playback. The effect holds 1,760 bytes on a board, from 2,888 after the solver's two memory savings.
5. 🧪 **Any 3D effect on a panel** (2026-12-23, on .127 and judged good by the product owner): the [Projection modifier](../../src/light/modifiers/ProjectionModifier.h), render to texture. A projecting modifier gives the effects a volume of its own size, 16³ by default (12 KB, so it fits a board without PSRAM), and every frame renders the volume into the layer's frame, which the other modifiers fold and map as before; the modifier knows nothing of the effect. An orthographic camera casts one ray per panel light, clipped to the cube by Kay–Kajiya slabs stepped along each row and walked light to light by Amanatides–Woo, the first lit light its color, dimmed by `depth`; `pitch` tilts it and `spin` circles it on the fleet clock. A volume that does not fit pauses the projection with a status and the effects draw the frame. Tests: the effects see the volume while the frame stays the panel, switched off they see the panel again, an empty volume leaves the panel dark, the center light lands on the center, a full cube sits centered inside the panel with its far edge dimmer, a Rubik's cube shows at least three colors. Measured on .127, 64 x 64 from 16³: the projection went 27 ms (half-light march in 64 bits), 10 ms (32 bits), 8.5 ms (Amanatides–Woo), 7.5 ms (the incremental clip); on the host the same render takes 35 µs at every cube size, and switching HUB75 off leaves it at 7.5 ms, so the rest is not the arithmetic, the hypothesis being the reads from the volume in PSRAM, a measurement left for when a larger panel needs the speed. Lines: the Layer's volume and canvas about 75 and the modifier 211, about 285 against an estimated 170, the design having moved from a live gather and a shared camera to render to texture, and the tests 128. Left out: the Rubik's slab turn swinging out of the box, since the cube fills the volume and has no room to swing.
6. ⏳ **The modes and controls**: a mode select (random, scramble and solve, manual), the move select, and the buttons play, scramble, next stage and solve. Tests: each button's effect on the cube, a mode change mid-turn finishing the turn.
7. ⏳ **The net and the lower dimensions**: a `view` select adds the net beside the projection modifier's 3D view, the net showing all 54 stickers to follow a solve; a strip shows the net's middle row and a single light its front center. Tests: the net shows each sticker of order 3 once, a strip its equator ring, a single light a face color.
8. ⏳ **SuperSync** as the decisions above settle it. Tests: split across nine boards equals the whole, a device joining mid-cycle shows the same pose.
9. ⏳ **On the bench**: the 7 x 7 x 7 cube and the 64 x 64 HUB75 cube in all three modes, a panel and a strip; the product owner judges the look; flash and frame time on the classic recorded against today's 5,490 bytes.

## Verification

The tests named per step, the golden re-recorded once with its reason, and the product owner's eyes on the 7 x 7 x 7 and the 64 x 64 HUB75 cubes.

## Backlog

- **Turns from a gamepad or a MIDI desk**, through [Gamepads and MIDI desks](Plan-20261001%20-%20Gamepads%20and%20MIDI%20desks.md).
- **Order 2 solved** by stages 2, 6 and 7 of the same method, and larger orders by reduction.
- **A three-panel cube as a true 3D layout.** The cube3x64 layout of PR #299 places its three 64x64 panels on a flat 128x128 corner view, which the projection fits on the top face and stretches by about 22% on the sides. A 3D layout placing each light on its real face of a 64³ box fits every 3D effect exactly, with no projection. It waits on a Layer that holds only a box's lit faces: the dense box takes about 0.8 MB of buffer and 1 MB of mapping, more than a MatrixPortal S3's 2 MB PSRAM leaves (product owner, 2026-12-23).
