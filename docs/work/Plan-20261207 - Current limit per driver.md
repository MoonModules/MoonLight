# Plan: Current limit per driver

Plan of 2026-12-07, a Feature, for approval. **Goal: no output draws more than the supply feeding it can give. Each driver scales its output so that its lights at full white and full brightness stay within a current budget set on its card, and the brightness slider spans that safe range, computed from settings alone, at no cost per frame.** It lands before v8.0.0.

## Why

- **MM-StadBeest** (LightCrafter 16, 1,440 lights) crashed twice at brightness levels a user would reasonably try, and its feed carried about 26 W of heat at full white.
- **A Waveshare ESP32-S3-RGB-Matrix**, powered over USB as Waveshare sells it, browns out with a 1/16-scan panel at the lowest `minRefresh` above half brightness (Discord, 2026-12-07). Lowering `minRefresh` raises the duty from about a third to nearly all of the time, so the same brightness draws up to three times the current.
- **An Art-Net or DDP receiver** often has no limiter of its own, so the sender is the place to cap it.

## Decisions

- **Settings, not frames.** The limit is computed from the budget, the light count, the current per light and, on HUB75, the drive. It is never measured from the frames, so it costs nothing per frame and never moves during a show (product owner, 2026-12-07).
- **Per driver.** A budget belongs to the supply that feeds one output, so each driver carries its own and computes its own limit. A network output's budget is its receivers' supply (product owner, 2026-12-07).
- **The slider spans the safe range.** Brightness 255 is the most this setup can safely show, and every slider position scales within it, so the whole travel stays usable (product owner, 2026-12-07).
- **On by default**, at 2 A, which a USB supply of 2.5 A or more carries beside the board. `0` switches it off. Both controls are settings with defaults that the user changes on the card (product owner, 2026-12-07).

## The model

A driver's worst case is all its lights at full white and full brightness:

`worst = lights × lightCurrent × load`

- `lights` is its window's length.
- `lightCurrent` is one light at full white, as this driver sends it.
- `load` is 1 for a strip. For a HUB75 panel it is duty ÷ scan, since one row in `scan` is lit at a time, for the duty its drive reached.

The limit is `min(1, maxCurrent ÷ worst)`, and 1 when `maxCurrent` is 0.

The limit scales the emitted light after the curve, where the per-channel gain already lands, so the current follows it exactly whatever the curve. A value-dimming driver bakes it into its brightness table. A HUB75 driver multiplies its lit time by it. Brightness and the curve work within it as they do today, so 255 is the safe maximum and 128 about half of it.

The limit depends on the setup alone, so it is recomputed only when its inputs change: either control, the window or the light count, and a HUB75 drive reopening. A brightness change, the soft start and identify rebuild the table with the limit they find.

Two costs of simplicity:
- **The cap assumes full white.** Content that averages a quarter of full white is dimmed four times more than it needs to be. That is the price of reading settings instead of frames, and it is always on the safe side.
- **A heavy cap leaves an 8-bit table fewer levels.** At a 10% cap about 25 remain. A 16-bit output keeps its resolution.

## Steps

1. ⏳ **The default `lightCurrent`** from the WS2812B datasheet: its per-channel current times three, cited in the control's `@guide`. Higher is safer, since the cap acts sooner.
2. ⏳ **The limit in `Correction`.** `rebuildBrightness` takes the limit as a factor after the curve, beside the per-channel gain, in the 8-bit, 16-bit and gained tables. Test: every table entry scales by the limit, within one step of quantization; a limit of 1 leaves every table as it is today, byte for byte.
3. ⏳ **The controls and the formula in `DriverBase`.**
   - Two controls in the correction block: `maxCurrent` in mA (`int32_t`, default 2000, 0 off) and `lightCurrent` in mA (`uint16_t`, expert).
   - `limitsCurrent()`, true for every driver that lights something.
   - The limit computed from the model above when its inputs change, with `load()` a virtual function returning 1, and carried into every brightness rebuild.
   - The status while it caps: "full brightness is 23% of full white for 2.0 A".

   Tests:
   - A driver whose worst case passes its budget sends full white at full brightness at exactly the budget.
   - One within its budget is unchanged.
   - `maxCurrent` 0 leaves the output as it is today.
   - Brightness 128 under a cap sends half of what 255 sends, through the curve, so the slider spans the safe range.
   - A smaller window lifts the cap.
   - The soft start and identify keep the cap.
4. ⏳ **HUB75 reports its load.** `Hub75Output` gains `load()`: duty ÷ scan for the drive it opened. The bus output reads it from its geometry. An output that measures no duty reports 1 ÷ scan, as if it were fully lit. `Hub75Driver` returns it from `load()`, multiplies its lit time by the limit, and recomputes the limit when the drive reopens. Test: the same panel at two `minRefresh` settings caps at the duty each reached.
5. ⏳ **Drivers that light no LEDs opt out.** `HdmiDriver`, `NdiDriver`, `RtspDriver` and `HlsDriver` are screens and streams, and `HueDriver` drives mains bulbs through a bridge. `limitsCurrent()` is false on each, and their cards show neither control. `PreviewDriver` lights nothing already. Test: a screen driver's card has no `maxCurrent`.
6. ⏳ **Docs.**
   - The two controls in the drivers page's correction block, with what a budget is: the supply's rating less the board's own draw, per output.
   - A line in hub75-panels.md's Power section, which then points at the cap.
   - A MIGRATING entry in the v8.0.0 section, *re-set a control*: a driver whose lights at full white pass 2 A shows dimmer at every brightness until `maxCurrent` is set to its supply's rating, or to 0.
7. ⏳ **On the bench**, the product owner's eyes.
   - The Waveshare matrix on USB at the lowest `minRefresh` and full brightness stays up at the default budget, with its card naming the cap.
   - A strip board shows the cap in its status.
   - Raising `maxCurrent` lifts it on the next frame, and the slider still spans from dark to the new maximum.

## Absorbs

The estimate part of the card [A power budget the device knows about](https://github.com/users/MoonModules/projects/5?pane=issue&itemId=287080199). The card keeps its part on boards that measure their input voltage or current, the one part of power that reads hardware. Trimming it is the product owner's call.

## What it removes

No code goes. This fills a hole rather than replacing a mechanism. The top of the brightness slider stops being a power hazard on every output, and its whole travel stays usable, and the special case suggested on Discord, a warning for 1/16 scan at low refresh plus a 75% brightness cut, is never written.
