# Plan: Current limit per driver

Plan of 2026-12-07, a Feature, for approval. **Goal: no output draws more than the supply feeding it can give. Each driver holds its brightness at the level where its lights at full white stay within a current budget set on its card, computed from settings alone, at no cost per frame.** It lands before v8.0.0.

## Why

- **MM-StadBeest** (LightCrafter 16, 1,440 lights) crashed twice at brightness levels a user would reasonably try, and its feed carried about 26 W of heat at full white.
- **A Waveshare ESP32-S3-RGB-Matrix**, powered over USB as Waveshare sells it, browns out with a 1/16-scan panel at the lowest `minRefresh` above half brightness (Discord, 2026-12-07). Lowering `minRefresh` raises the duty from about a third to nearly all of the time, so the same brightness draws up to three times the current.
- **An Art-Net or DDP receiver** often has no limiter of its own, so the sender is the place to cap it.

## Decisions

- **Settings, not frames.** The limit is computed from the budget, the light count, the current per light and, on HUB75, the drive. It is never measured from the frames, so it costs nothing per frame and never moves during a show (product owner, 2026-12-07).
- **Per driver.** A budget belongs to the supply that feeds one output, so each driver carries its own and computes its own limit. Network outputs and panel cards start at 0, no budget, since their receivers and panels take their own supply (product owner, 2026-12-11).
- **A brightness ceiling.** Below the level the budget carries the slider acts as with no budget, and above it brightness holds, so an effect keeps its contrast and a budget change above the brightness in use changes no light. It replaced the first design, where the limit scaled every slider position (product owner, 2026-12-11).
- **On by default**, at 2 A, which a USB supply of 2.5 A or more carries beside the board. `0` switches it off. Both controls are settings with defaults that the user changes on the card (product owner, 2026-12-07).
- **A board's own supply in its device model.** A board sold with a bigger supply sets `maxCurrent` in its `deviceModels.json` entry, in the `state` it already patches its drivers with, so no new mechanism carries it (product owner, 2026-12-09).
- **A floor, then fewer lights.** The cap goes no lower than 10% of full white, which keeps about 25 levels in an 8-bit table. A budget too small for every light at that floor lights the first lights in wire order, as many as it carries, and sends black to the rest, with a status warning that names the count. A wall too big for its budget shows light and the reason rather than going dark (product owner, 2026-12-09).
- **Idle current first.** An addressable LED draws current while black, about 1 mA for a WS2812B. The budget pays for it before any light: a black light past `litLights` still draws it, and a supply too small for every light dark says so (product owner, 2026-12-09).
- **HUB75 by its scan and its duty.** A panel's load is duty ÷ scan: one row in its scan is lit, for the share of time its drive measured, so a pixel is counted at 24 mA, a 64x64 1/32-scan panel's measured peak (product owner, 2026-12-12, replacing scan alone of 2026-12-09).

## The model

The lights draw their idle current whatever they show, so the budget pays it first:

`available = maxCurrent − lights × idleCurrent`

A driver's worst case is all its lights at full white and full brightness, above that idle draw:

`worst = lights × lightCurrent × load`

- `lights` is its window's length.
- `idleCurrent` is one light while black: 1 mA for an addressable LED, 0 for a HUB75 panel, whose driver chips draw per chip rather than per light.
- `lightCurrent` is one light at full white, as this driver sends it, above its idle draw.
- `load` is 1 for a strip. For a HUB75 panel it is duty ÷ scan, since one row in `scan` is lit at a time, for the drive's duty; for a panel card 2 ÷ the layout's panel rows.

The limit is `min(1, available ÷ worst)`, and 1 when `maxCurrent` is 0.

Below the floor of 0.1 the limit stays at 0.1, and the budget lights fewer lights instead:

`litLights = available ÷ (lightCurrent × 0.1 × load)`

The first `litLights` in the window light, and the rest get black. The status then reads "93 of 1,440 lights lit: 2.0 A carries no more at the 10% minimum. Set maxCurrent to your supply's rating."

When `available` is 0 or less, the budget cannot be the supply's rating, since the lights draw their idle current whatever they show and the setup runs today. The floor count is then computed from `maxCurrent` alone, `litLights = maxCurrent ÷ (lightCurrent × 0.1 × load)`, and the status shows an error: "maxCurrent 2.0 A is below these lights' idle draw of 12.3 A: set it to your supply's rating." A large wall at the default lights its first lights rather than none.

The limit becomes a brightness ceiling: `Correction::brightnessCeiling()` finds the highest brightness whose full white, after the curve, stays within the limit. A value-dimming driver bakes `min(brightness, ceiling)` into its brightness table, and a HUB75 driver holds its lit time at the ceiling. The table is rebaked only when the held level moves or full white passes the limit's top.

The limit depends on the setup alone, so it is recomputed only when its inputs change: either control, the window, the light count, or a HUB75 panel's scan. A brightness change, the soft start and identify rebuild the table with the limit they find.

The costs of simplicity:
- **The cap assumes full white.** Content that averages a quarter of full white is dimmed four times more than it needs to be. That is the price of reading settings instead of frames, and it is always on the safe side.
- **A heavy cap leaves an 8-bit table fewer levels.** At the 10% floor about 25 remain. A 16-bit output keeps its resolution.
- **Past the floor, part of the output stays dark.** The first lights in wire order show the effect, and the rest wait for a budget that carries them.
- **A HUB75 panel is capped as if fully lit.** Its drive lights a row for a third of the time at a high `minRefresh` and nearly all of it at the lowest, so at a high `minRefresh` the cap dims about three times more than the current needs.

## Steps

1. ✅ **The default `lightCurrent` and the idle current** from a WS2812's measured draw, 42 mA at full white and 1 mA black, under the datasheet's per-channel current times three (bench, 2026-12-11), cited in the `@guide`. Higher is safer, since the cap acts sooner.
2. ✅ **The limit in `Correction`.** `rebuildBrightness` holds the brightness at the limit's ceiling before the curve, in the 8-bit, 16-bit and gained tables. Test: at or below the ceiling every table is as an unlimited one, above it every table holds at the ceiling's; a limit of 1 leaves every table as it is, byte for byte.
3. ✅ **The controls and the formula in `DriverBase`.**
   - Two controls in the correction block: `maxCurrent` in mA (`int32_t`, default 2000, 0 off) and `lightCurrent` in mA (`uint16_t`, expert).
   - `limitsCurrent()`, true for every driver that lights something.
   - The limit computed from the model above when its inputs change, with `load()` a virtual function returning 1 and `idleCurrent()` one returning 1 mA, and carried into every brightness rebuild.
   - The status while it caps: "brightness stops at 186 for 2.0 A", ending the driver's own line, and composed again when a curve change moves the ceiling.
   - The floor: below it, `litLights` from the model, and the warning naming the count. `litLights()` is the driver's answer: every driver that writes its own frame (RMT, parallel, panel card, PWM, network send and HUB75) corrects its first `litLights()` lights and zero-fills the rest of its frame, since a shorter window would leave the tail latched on its last frame.
   - A board whose supply is known sets `maxCurrent` in its `deviceModels.json` entry, beside its driver's pins.

   Tests:
   - A driver whose worst case passes its budget sends full white at full brightness at exactly the budget.
   - One within its budget is unchanged.
   - `maxCurrent` 0 leaves the output as it is today.
   - Brightness 128 under a cap sends half of what 255 sends, through the curve, so the slider spans the safe range.
   - A smaller window lifts the cap.
   - The idle draw comes off the budget first: the same lights at a budget a little above their idle draw light only a few; at one below it they light the floor count from the budget alone, and the status shows the error naming their idle draw.
   - A budget too small for every light at the floor lights the first `litLights` at 10% of full white, the rest black, the total within the budget, and the status names the count.
   - Raising the budget past the floor lights every light again.
   - A device model's `maxCurrent` lands on the driver it installs.
   - The soft start and identify keep the cap.
4. ✅ **HUB75 reports its load.** `Hub75Driver` returns duty ÷ scan from `load()` (duty since 2026-12-12), read from its panel settings, and 0 from `idleCurrent()`, and holds its lit time at the limit's ceiling. Test: a 1/16-scan panel's worst case is a sixteenth of a strip's with the same light count, and a 1/32-scan panel's a thirty-second.
5. ✅ **Drivers that light no LEDs opt out.** `HdmiDriver`, `DsiDriver`, `NdiDriver`, `RtspDriver` and `HlsDriver` are screens and streams, with `limitsCurrent()` false on each; `HueDriver` drives mains bulbs through a bridge and carries no correction block, so the budget's controls never reach it. Their cards show neither control. `PreviewDriver` lights nothing already. Test: a screen driver's card has no `maxCurrent`.
6. ✅ **Docs.**
   - The two controls in the drivers page's correction block, with what a budget is: the supply's rating less the board's own draw, per output.
   - A line in hub75-panels.md's Power section, which then points at the cap.
   - A MIGRATING entry in the v7.1.0 section, the one in progress, *re-set a control*: on a driver whose lights at full white pass 2 A brightness stops rising at the level 2 A carries, and one past the floor lights only its first lights, until `maxCurrent` is set to its supply's rating, or to 0.
7. ✅ **On the bench**, the product owner's eyes.
   - The Waveshare matrix on USB at the lowest `minRefresh` and full brightness stays up at the default budget, with its card naming the cap.
   - A strip board shows the cap in its status.
   - A large wall at the default budget lights its first lights, with the count in its status.
   - Raising `maxCurrent` lifts the ceiling on the next frame, and the slider acts as with no budget up to it.

## Absorbs

The estimate part of the card [A power budget the device knows about](https://github.com/users/MoonModules/projects/5?pane=issue&itemId=287080199). The card keeps its part on boards that measure their input voltage or current, the one part of power that reads hardware. Trimming it is the product owner's call.

## What it removes

No code goes. This fills a hole rather than replacing a mechanism. The top of the brightness slider stops being a power hazard on every output, and its whole travel stays usable, and the special case suggested on Discord, a warning for 1/16 scan at low refresh plus a 75% brightness cut, is never written.
