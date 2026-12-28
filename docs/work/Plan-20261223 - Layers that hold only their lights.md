# Plan: Layers that hold only their lights

Plan of 2026-12-23, a Feature, split from [the effect-set plan](Plan-20261129%20-%20The%20effect%20set.md) by the product owner. **Goal: a layer's memory and frame time follow its light count, not its bounding box, so a hollow cube or a room of strips runs on the board that drives its lights.**

## Why

A layer's buffer is its whole box. A 128³ cube of six panels is 2,097,152 cells for 96,776 lights. A room of strips on three walls and a ceiling, 15 x 7 x 2.5 m at 60 LEDs a meter, is a box of 900 x 420 x 150 = 56,700,000 cells, 170 MB at 3 bytes a cell, for about 15,000 lights, against a P4's 32 MB of PSRAM (Discord, 2026-12-07). StarLight mapped three sides for 2D effects and skipped the unmapped center for 3D (a contributor's next build, 2026-11-29).

## The shape

- **A hollow layer holds one color and one position per light**, from the layout as it is built: its faces, its strips.
- **Effects run over the positions.** An effect that reads no neighbor light, a reference effect of the effect-set plan, runs unchanged: `light()`, the SDF draws and primitives painted in coordinates. An effect with state between lights (blur, Fire2012, Life, ripples, trails) draws into a coarse box the lights sample, or is marked unsuited to a hollow layer.
- **Modifiers** map a light's position as they map a cell's.

## Dependencies

Noted 2026-12-28. Steps 1 and 2 stand alone; no other plan waits for this one.

- **Step 3 comes after [the effect set](Plan-20261129%20-%20The%20effect%20set.md)'s steps 8 to 16.** Its step 8 gives the one place where a position becomes a place in the buffer, `Canvas::offsetOf`, which a hollow layer answers from its lights instead of a box; `eachLight` walks the lights. Its step 22 removes `dimensions()` and the copy through the depth, which a hollow layer has no planes for, and every effect it brings to the standard runs here unchanged.
- **Step 4 shares one construct with [the devices plan](Plan-20261109%20-%20Devices,%20groups%20and%20the%20network%20map.md)'s Halo and Whole** (its step 11): an effect drawing into a canvas that is not its lights' buffer, core bringing the result to the lights. There the canvas is larger than the lights, here coarser; built once, for both.

## Steps

1. ⏳ **The workaround on the layouts page**: lights placed at a coarser unit than one LED, such as 10 cm a cell with `along()` as `backlight.mll` does, so the room is 150 x 70 x 25 = 262,500 cells, 0.8 MB, six LEDs a cell.
2. ⏳ **Measure first**: memory and frame time of the 128³ cube and the room at full size where they fit, at the 10 cm workaround, and of the same lights as a flat layout.
3. ⏳ **The Layer recognizes a hollow layout** and holds a buffer of its lights with their positions; `light()` and the draw API visit only those lights.
4. ⏳ **Neighbor-reading effects on a hollow layer**: the coarse box they draw into and their lights sample, or the unsuited mark on their card.
5. ⏳ **Tests pin it**: sparse equals dense for every effect that reads no neighbor, and memory following the light count at any box size.
6. ⏳ **On the bench**: the room and the cube measured against step 2.
