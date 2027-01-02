# MoonLight

The light domain, and the larger half of the code: light values, layouts, layers, mapping, blending, effects, modifiers and the LED drivers. This is what a light show is built from, stacking a layout, then layers of effects and modifiers, then a driver.

The pipeline comes first, then each stage in the order light flows through it, and last what all of it costs in memory.

## The pipeline

Every pipeline module can be added, replaced or removed at runtime.

```mermaid
flowchart TB
    subgraph shared["<b>shared geometry</b> · read at prepare, never per frame"]
        direction LR
        grid["<b>GridLayout</b>"]
        layouts["<b>Layouts</b><br/><i>one instance</i>"]
        wheel["<b>WheelLayout</b>"]
        grid --- layouts --- wheel
    end

    effects["<b>Effects</b>"]
    shared -.->|"<i>lightCount · placeLights<br/>size the buffers, build the LUT</i>"| effects

    a["<b>Layer A</b><br/><i>effects · modifiers</i><br/><i>own buffer · own LUT</i>"]
    b["<b>Layer B</b><br/><i>effects · modifiers</i><br/><i>own buffer · own LUT</i>"]
    c["<b>Layer C</b><br/><i>effects · modifiers</i><br/><i>own buffer · own LUT</i>"]
    effects --> a & b & c

    blend["<b>Blend + Map</b>"]
    a & b & c --> blend

    drivers["<b>Drivers</b><br/><i>owns Correction: brightness,<br/>each driver its fixture</i>"]
    blend --> drivers

    led["<b>LED drivers</b><br/><i>WS2812 · RMT · Parlio</i><br/><i>apply Correction</i>"]
    net["<b>network drivers</b><br/><i>ArtNet · NetworkSend</i><br/><i>apply Correction</i>"]
    prev["<b>WebSocket drivers</b><br/><i>PreviewDriver</i><br/><i>raw buffer, no Correction</i>"]
    drivers --> led & net & prev

    led --> dma["DMA to the strip"]
    net --> udp["UDP packets"]
    prev --> sock["WebSocket"]

    classDef po fill:#2d3561,stroke:#7b88c9,color:#fff
    classDef agent fill:#3d2d61,stroke:#a07bc9,color:#fff
    classDef check fill:#1f4d3d,stroke:#5fb89a,color:#fff
    classDef gate fill:#4d3d1f,stroke:#c9a95f,color:#fff
    class layouts,effects,drivers po
    class grid,wheel,a,b,c agent
    class blend gate
    class led,net,prev check
    class dma,udp,sock gate
```

![A layout, a layer of effects, and the drivers that output it](../../assets/light/Effects.png)

**Data flow.** The pipeline instantiates both core data-exchange shapes ([data exchange between modules](moonmodule.md#data-exchange-between-modules)):

- *Shared-struct (pull):* `Drivers` hands every child driver a `Buffer*` (source) plus a `Correction*` (shared brightness/reorder/white), and `Layer` exposes its pixel buffer to `Drivers` directly on the identity-mapping fast path: each consumer holds a `const`-pointer and reads it per frame. The pointers are **rebound on every rebuild**: `Drivers::prepare()` re-resolves the active `Layer` and `passBufferToDrivers()` re-runs `setSourceBuffer()` on each child, `nullptr` when no Layer is enabled, and `setLayer()` with the fallback Layer, so a preview keeps its geometry while every Layer is disabled. Consumers re-read it each frame and tolerate a null ([robustness](moonmodule.md#robustness)), so a Layer add, delete or replace re-binds it live.
- *Push to a core sink:* `PreviewDriver` owns the preview wire format and pushes it to the HTTP server's `BinaryBroadcaster`: RGB per frame, and the positions the browser requests in chunks between frames, none for an identity layout. See [PreviewDriver](../../moonmodules/light/drivers.md#preview).

**Two WebSocket channels, by traffic class.** `/ws` carries the control plane (JSON state and patches) and `/wsp` the lossy binary preview, on separate TCP connections, so a small state message goes ahead of a large preview frame, the standard remedy for head-of-line blocking, with the caps and the drain in [HttpServerModule.h](../../../src/core/system/HttpServerModule.h). `BinaryBroadcaster` stays domain-neutral: it broadcasts opaque bytes and hands each inbound payload to the registered `ClientMessageSink`, so only the producer reads a `[0x51]` frame request or a `[0x52]` chunk request, and other bulky streams ride the same transport.

**Graceful degradation under backpressure.** The preview is a pull channel: the device serves the most conservative standing request and idles when none stands. Every `/wsp` message rides one resumable drain at each socket's TCP pace. A frame offered while the transport's turn left bytes of the previous one is dropped at the source and counted, so congestion costs preview frames while LED time and the connection stay whole; a send that moves no byte for 10 seconds closes the socket, and the browser reconnects. The browser reads those drops and silence as adaptive-bitrate players do: silence, a heavy window or two dirty ones in a row coarsen it a rung at a time down to 576 lights kept, clean windows refine it likewise, a failed refine doubles the wait, and a new layout starts at the previous stride capped at 8, and moves to the light count the link last carried once its first positions arrive. It keeps one position list per layout, filled in chunks between frames, and colors each light from a kept light near it, dark where none is, up to 1,048,576 lights, past which it draws a coarser sample and names the count. The rules and their tests: `src/ui/preview-adapt.js`.

**Naming.** `Layouts`, `Effects`, `Drivers` are classes, lowercase "layouts" or "drivers" the English plural, and singular "layout" one instance.

## 3D from the start

The system is natively 3D. Coordinates, effects, layouts, and mappings all operate in 3D space (x, y, z). 2D and 1D are the case where one or two dimensions have size 1. There is no separate 2D mode; everything is 3D, and lower dimensions fall out naturally.

Two numeric typedefs keep memory tight in LUT tables:

- **`nrOfLightsType`**: total light count, light indices, LUT destinations, `width * height * depth` products. `uint16_t` on devices without PSRAM (max 65 K), `uint32_t` with PSRAM (supports large hub75 panels). Selected at compile time via `platform_config.h`.
- **`lengthType`**: coordinates and dimensions. Always `int16_t` (max 32767 per axis, supports negatives for out-of-bounds effects).

For 12 K LEDs with a 1:1 LUT, the smaller `nrOfLightsType` on no-PSRAM devices saves 24 KB. All code uses the typedefs consistently to avoid casting.

## Layouts and Layout

**Layouts** (a MoonModule) is the top-level container for one or more layouts, defining the physical topology of the installation. It is shared by every layer: there is one Layouts describing the physical setup, and every layer renders into it. When a layout changes, every layer rebuilds its LUT.

A **layout** (a `LayoutBase` MoonModule, child of Layouts) defines the physical positions of lights in 3D space. It is a **coordinate iterator**: it yields `(physicalIndex, x, y, z)` for each light it defines. A layout does not own or build any mapping LUT.

Layouts cover both addressable LEDs and DMX fixtures. An LED-strip layout yields one coordinate per LED; a DMX-fixture layout yields one coordinate per fixture (a moving head is one point in 3D space).

Positions are computed algorithmically, not stored. Grid is the most commonly used layout, but any geometry works: spheres, rings, cones, spirals, arbitrary point clouds. Grid is full-density (every position maps to a light); a wheel is sparse (only spoke positions are mapped, gaps are unmapped).

Multiple layouts can live in one Layouts container. Each layout describes one light type: the model is one light type per layout (LED strips, or par lights), not mixed in a single Layouts.

Every layout carries placement: a position (x, y, z), a quarter-turn rotation and a mirror around its own box, so two layouts sit side by side rather than on top of each other. The Layouts container turns and mirrors the whole wall and gives it a shape (rectangle, circle or ellipse); a light outside the shape stays a gap in its wire place, so a driver still counts it. All of these are expert-mode controls, applied while the mapping is built, so a frame pays for none of it.

## Effects and Layer

**Effects** (a MoonModule) is the top-level container for one or more layers. Each layer renders independently into its own buffer, side by side on a computer's spare cores ([parallelism](moonmodule.md#parallelism)); the Drivers container composes those buffers downstream.

**Multi-layer composition.** The container composes more than one Layer's buffer into the shared output. Each enabled Layer renders into its own buffer, and the Drivers container's blend and map step composites them bottom to top in container order into the physical buffer. That is why it is a *blend* buffer in [Memory strategy](#memory-strategy). Each Layer carries a `blendMode` (alpha-over, additive, or one of the six W3C separable modes: multiply, screen, darken, lighten, difference, exclusion) and an `opacity`, inert parameters the Layer leaves to Drivers, which reads them and the container child order, and blends bottom→top. The bottom layer lies over black: a plain overwrite at full opacity, faded below it, and skipped at opacity 0 like any other. Each layer above blends onto the accumulated frame per its mode and opacity. With a single enabled Layer this is the degenerate case: a thin pass-through that hands the driver the Layer's buffer directly (no composite), byte-for-byte the single-layer pipeline. The blend math is integer-only per the hot-path rule (8-bit alpha-over `(src·α + dst·(255−α))/255`, additive sum-with-clamp, the separable modes a per-channel function mixed in by opacity); cost scales with the enabled-layer count.

A **Layer** (a MoonModule, child of Effects) owns:

- A **buffer**: the light data effects write into (logical space).
- A **mapping LUT**: built by the layer from the shared Layouts and the layer's static modifiers.
- **Effects** (ordered list): write light values into the buffer.
- **Modifiers** (ordered list): transform the LUT or light values.

A layer can have **multiple effects**. Each effect writes to the buffer sequentially in its listed order, overwriting or adding to the previous, so the effects stack (a base-color effect followed by a sparkle effect).

A layer applies **all its enabled static modifiers as a chain** during the mapping build (`Layer::rebuildLUT`): each modifier is a coordinate fold, and they compose in child order (M₁∘M₂∘…). A live modifier runs its pass every frame instead, after all effects, on the logical buffer the static mapping then carries to the lights, whatever its position among the children. Modifiers are **reorderable** in the UI, and order is meaningful among the static ones (a multiply-then-checkerboard mask differs from checkerboard-then-multiply). The fold contract (the three hooks, the physical→logical build, the live pass) is documented in [ModifierBase](../../../src/light/modifiers/ModifierBase.h).

Each layer references the shared Layouts. The layer builds its mapping by walking the Layouts container's **physical** coordinates and folding each through the static modifier chain to its logical cell. N physical lights folding onto one logical cell is the fan-out, as in a Multiply kaleidoscope, so the build never produces a fan-out overflow. Different layers in Effects can have different modifiers, producing different mappings from the same Layouts.

## Effects

Effects produce light colors. They write into the Layer's buffer, which represents a logical grid. The Layer determines the buffer's dimensions (width, height, depth) from the Layouts and its modifiers. Effects receive these logical dimensions and elapsed time (millis) as their rendering context. They compute light positions from the buffer index (such as `x = i % width`, `y = i / width`).

Effects use elapsed time for animation, not frame count. Animation speed becomes frame-rate independent: an effect looks the same at 30 fps and 60 fps. So the render loop runs uncapped rather than at a target frame rate: a cap would only lower quality below what the hardware reaches, the LED wire time already paces output, and the loop's own short sleep keeps the UI and network responsive. This is also what makes the cross-device clock sync work: a shared elapsed-time base means synced visuals across controllers (see [Multi-device sync](#multi-device-sync)).

Effects know nothing about hardware, protocols, physical LED layout, or mapping. They only see the logical grid the layer provides.

**Speed convention.** Effects with a speed control use BPM (beats per minute). `uint8_t`, default 60 (= 1 beat per second). Human-readable, musically meaningful, DMX-compatible. The effect converts BPM to animation rate internally using elapsed millis.

## Reference effects

A reference effect is an effect that meets every point below. It is the standard each other effect is brought to, as far as that effect allows, and the catalog marks a reference effect with ⭐.

- **Unaware of the device.** It draws in whole-picture coordinates on fleet time, so a wall of devices shows it as one picture ([Multi-device sync](#multi-device-sync)). Its random values come from a generator keyed on position and fleet time, so every device draws the same value for the same light.
- **Unaware of the layout.** One algorithm, a function of a light's position and the time, covers a single light, a strip, a panel and a cube, and gives a defined result on each.
- **Each device computes its own lights.** An effect meets this one of two ways. *Per light*: each light gets its color from its own position and the time alone, as Solid, Gradient, Twinkle, Lissajous and Noise do. *Whole in lockstep*: an effect that reads its neighbors, as Game of Life does, has every device compute the same whole simulation, from the same start and stepped on fleet time, and show its own part.
- **Sized by the picture.** Feature sizes are relative to the picture, and a feature under two lights is dropped, the Nyquist limit.
- **Checked, measured, pinned and documented.** It passes the review checks on every layout size, is measured on a board against its previous form, is pinned by golden, behavior and split-equals-whole tests, and is documented on its card.
- **SuperSync-enabled and writable as a script.** It carries 🧩, and the same effect can be written as a [MoonLive](../../moonmodules/light/moonlive.md) script that reads close to the compiled one. This point is a direction to work toward.

A reference effect that moves, or that lights a share of its lights, follows the Effects card's tempo or density and names which on its status line, so one value moves them all alike. Solid holds still and lights every light, so its card's own controls are all it has.

## Buffer persistence: the layer keeps what it drew

The Layer's buffer **persists** frame to frame: `Layer::tick()` does not clear it before running effects. It is zeroed once on allocation/resize, and once more in `Layer::prepare()` after `rebuildLUT()`, so a rebuild starts from black and persistence then holds between frames. Each effect owns its background:

- A **full-grid** effect (Plasma, Gradient, Fire, Noise) writes every pixel each frame.
- A **trail** effect calls `layer()->fadeToBlackBy(amt)` to decay the previous frame, so a comet leaves a fading tail.
- A **read-prior** effect (FreqMatrix scroll, Game-of-Life, a blur) reads last frame's pixels via `draw::get` / `draw::blur`; the persistence *is* its state.
- A **sparse** effect that wants a clean frame calls `draw::fill(buf, {0,0,0})` itself (such as RubiksCube).

Fade is a Layer operation. Effects register an amount, and the Layer keeps the MIN across them and applies one whole-buffer pass at the next frame's start. N fading effects therefore cost one pass rather than N, and never darken each other's fresh pixels.

Needs: test

## Dimensionality

Every effect declares its native dimensionality through `EffectBase::dimensions()`, returning `Dim::D1`, `Dim::D2`, or `Dim::D3` (default: "I iterate every axis the layer gives me"). The Layer uses this to **extrude** lower-dimensional output across the unused axes after each effect's `tick()`:

- **D1**: the effect writes only the column at `(x=0, z=0)`, **1D runs along Y**. Layer copies that column across every other x in z=0, then copies z=0 across every z.
- **D2**: the effect writes only the z=0 slice (the front `(x, y)` face). Layer copies z=0 across every z.
- **D3**: the effect writes every axis itself. Extrude is a one-comparison no-op.

D1 and D2 are **opt-in promises**: the framework fills the missing axes, so the effect skips iterating them. Any other effect stays D3 and iterates the whole buffer.

**Why 1D runs along Y, and the unified expand rule.** Linear algebra puts 1D along y: a vector is a column, and an n-by-1 matrix is the vector. FastLED and WLED index a strip along x instead. Along y, MoonLight gets four things:

- **One expand rule.** Each step up adds the next axis: 1D → 2D adds columns across X, 2D → 3D adds slices across Z.
- **One math.** A 1D effect is the first column of its 2D form, and a columnar 2D effect (fire, rain, a bar) is a correct 1D effect on a strip.
- **Gravity.** Y is the axis gravity runs along, so a rising, falling or bouncing effect means the same on a strip as on a panel.
- **Rings for free.** Circle and Block map the distance from a center to one column, so any 1D effect paints rings.

A 1D effect renders correctly on a `1 × N` grid (width 1, height N). On `N × 1` the extrude copies its first light across the row, and the layer's card says so. How a physical output (a strip, a row of [Hue lights](../../moonmodules/light/drivers.md#hue)) maps to `1 × N` is a layout concern.

Hot-path cost: extrude pays one comparison and returns for the D3 case. For D1/D2 on a layer whose unused axes are size 1 (a D2 effect on a 2D layer, a D1 effect on a 1D `1 × N` layer) the inner loops are guarded by `depth_ > 1` / `width_ > 1` and never run. Real `memcpy` work happens only for a D1 or D2 effect on a layer with more dimensions than the effect writes: exactly the case where you wanted the framework to do the duplication.

Each effect's `dimensions()` is a claim about which axes its loop iterates, not which axes its math could in principle vary along. A "D2 fire" can in future be promoted to D3 by adding z-aware heat propagation; until then declaring it D2 honestly describes what the loop does.

The `dim` int is also emitted in `/api/types` so the UI derives the dimensional emoji (📏/🟦/🧊) per module; modules don't put dimensional emoji in their own `tags()` strings.

Needs: test

## Robustness rules

**Effects run at every non-empty grid shape.** Modifiers can reshape the logical grid to any size, so an effect's `tick()` produces a correct result for any `(width, height, depth)` of at least one light, a 1×1, a strip, a tall column, a cube. The empty case is the Layer's: `Layer::tick()` skips the effect pass entirely when an extent is 0 or the buffer holds no lights, so that check lives in one place for all effects rather than at the top of each.

**The Layer decides whether a frame runs; the effect decides what it paints.** The modifier pass still runs when the effect pass is skipped: a beat-driven modifier advances its per-frame state through the empty interval, so the chain is in the right phase when the grid returns. An effect owns the checks about *itself*, and returns early for:

- **Its own resources**: `if (!heat_) return;`, a ScratchBuffer it allocated.
- **Its own controls and timing**: `if (speed == 0) return;`, a rate limiter, a divide-by-zero guard on a control value.
- **Producer input**: `if (!f) return;`, no audio frame to react to.

The test: *would the Layer know to skip this?* If yes (an empty grid, a disabled module), it belongs to the Layer. If no (this effect's buffer, this effect's control), it belongs to the effect.

**Effects render at every channel count.** An effect writes per channel, the way `draw::pixel` does (`if (write >= 1) …r; if (write >= 2) …g;`), so a light carries as much of the color as it has channels, RGB on three, R+G on two, R on one. Channels the effect doesn't set belong to the driver. Every light has at least one channel: `Layer::setChannelsPerLight` enforces that at the setter.

**Effects must animate at every tick rate.** An animation's phase is a function of the fleet time and its rate, not a sum of per-frame steps: `BeatPhase` (`math16.h`) holds `elapsed() * rate` and divides only where it is read, so a frame of a millisecond still moves it and every device of a wall reads one phase:

```cpp
phase_.advanceTo(elapsed(), bpm);
uint8_t t = static_cast<uint8_t>(phase_.phase(256));
```

Anything integrated frame by frame, a trail's push or a decay, steps by `frameMs()`, the frame's length on the local clock, which a fleet-clock step leaves alone. Animation speed depends on the rate and the clock alone, whatever the tick rate or the grid size.

**Everything that changes over time is driven by elapsed time, never by the frame count.** The rule above is one half of it, a phase that truncates to zero and freezes. The other half is the mirror image and as wrong: state advanced by a fixed amount *per frame* runs at whatever speed the hardware happens to render. The same gravity setting is an explosion on a host at 5,000 fps and a drift on an ESP32 at 470. This applies to every per-frame quantity, more than phase: a force, a velocity, a trail fade, a decay, a drop rate, a simulation step. The user sets a speed; the hardware must not get a vote.

**A faster device renders the same motion more smoothly, not more motion.** Quantising to a fixed 60 Hz and skipping the frames in between is wrong here: it discards the smoothness those extra frames were rendered for. Instead scale the work by the fraction of a reference frame that elapsed, so a device rendering ten times as fast takes ten steps a tenth the size: the same trajectory at ten times the resolution. `particles::FrameTime` is the shared implementation (8.8 fixed point, 256 = one reference frame, whose rate is the constructor's `referenceHz`, 60 by default). It carries the undivided numerator and divides late, for the same reason `BeatPhase` does. One unit is a fraction of a millisecond, so a remainder held in whole milliseconds cannot represent it and the truncated time, which differs by render rate, becomes a framerate dependency of its own.

The check is mechanical: **run the effect at two different framerates over the same span of simulated time and compare.** If the result differs, something is counting frames. `unit_Effects_framerate.cpp` runs exactly that sweep over every registered effect at 60 and 1200 fps.

**It applies to modifiers too, and to anything else on the tick path.** A modifier that scrolls, rotates or animates its fold is state advanced per call, so the same rule holds: a scroll driven by a per-tick increment moves at the render rate. Anything whose output changes between two ticks with identical inputs is animating and owes elapsed time; a modifier that only folds coordinates from its controls is a pure function and owes nothing.

**Where the machinery lives, and why it is not in the effects.** A trail fade is the case with the most callers, so it is the worked example: `Layer::fadeToBlackBy` takes a RATE per reference frame and the Layer scales it once, for every effect at once, and applies it once a reference frame has elapsed, as Echo's pass: each fade rounds every pixel down by up to a unit, so a fade on every frame of a fast render erases a trail by the rounding alone. An effect carrying that conversion itself drifts: a version that carries the fraction and a version that floors to 1 apply different decay at the same rate, which is the duplication the one-home rule exists to prevent. Every amount is a rate, with no exception: an effect that wants the buffer blank NOW calls `draw::fill`, since a clear is not a fast fade. Giving 255 a second meaning put a discontinuity in kind at the top of six user-facing fade sliders.

Two traps worth naming. A quantity already gated by wallclock must not ALSO be scaled: an effect that requests its fade only on stepping frames has the Layer scale each request again, throttling it twice. And a COMPOUNDING spatial operation is not a rate: `draw::blur` applied twice at half strength is not one blur at full strength, so the carry pattern that fits a fade does not transfer to it.

**An effect renders a pattern; it does not transform geometry.** When migrating or adding an effect, strip out anything that is a *modifier* (mirroring, tiling, rotation, scrolling/offset, a kaleidoscope fold, masking, any remap of *where* pixels land), and add it as a separate [modifier](#modifiers) instead. WLED (and other sources we port from) routinely fold these into the effect's own loop (a "mirror" checkbox, a "2D" rotation, a built-in pinwheel), because WLED has no modifier concept; we do. Keeping them out of the effect is what lets any effect compose with any modifier (the same RotateModifier rotates Fire, Noise, or a network-received frame) instead of every effect re-implementing its own half-baked mirror. The test: an effect's `tick()` should only *write colors into the logical buffer for its own coordinates*; if it's reading or rewriting positions to move/fold/duplicate the image, that behavior belongs in a modifier. (This is the light-domain face of *Complexity lives in core; domain modules stay simple*: geometry transforms are the modifier's job, shared once, not duplicated into every effect.)

Needs: test

## Modifiers

A modifier (MoonModule) lives inside a layer alongside its effects. Modifiers expose a virtual interface: the Layer calls modifier methods without knowing the concrete type (no `dynamic_cast`). A layer folds **all** its enabled static modifiers as a chain, in child order, each a coordinate fold composed into one mapping, and runs the live ones after the effects each frame (see [Effects and Layer](#effects-and-layer)).

A modifier is a coordinate transform, applied in one of two ways (the fold contract is in [ModifierBase](../../../src/light/modifiers/ModifierBase.h)):

- **Static** (`modifyLogicalSize` + `modifyLogical`): folded into the mapping during the cold-path build, so it costs nothing per frame (Region crop, Multiply tile/mirror, a mask).
- **Live** (`modifyLive`): a per-frame coordinate remap for animation (rotation), run only when an enabled modifier needs it, a static-only chain pays nothing.

**Dimensionality** for modifiers defaults to `Dim::D3` (assumed to work in all three axes unless declared otherwise). Unlike for effects, this is purely advisory: the Layer doesn't extrude modifier output. It exists so the UI can render the 📏/🟦/🧊 chip on the card. **MultiplyModifier** is D3 (it has independent multiplyX/Y/Z + mirrorX/Y/Z toggles).

## Mapping and blending

The blend+map step walks each layer in turn: reads each logical light, uses that layer's LUT to find the physical position(s), blends the color into the physical output buffer. This is where logical space meets physical space.

Each mapping LUT is a flat, contiguous lookup table allocated outside the hot path. It is built in `Layer::prepare()`. A Layout or Modifier control change rebuilds it, a Modifier's reaching its own layer alone, and so does adding, removing, replacing or moving a Modifier or Layout child. Both triggers flow through the same core mechanism: [Event triggering between modules](moonmodule.md#event-triggering-between-modules).

The LUT supports four mapping types:

- **1:1 identical**: logical index equals physical index. No table needed (`hasLUT()` returns false, `setIdentity()` mode). Grid without serpentine, no modifiers.
- **1:1 shuffled**: logical maps to one physical, but reordered. Table needed. Grid with serpentine.
- **1:0 unmapped**: logical light has no physical output. Table needed. Sparse layouts (wheel).
- **1:N multimap**: logical maps to multiple physical positions. Table needed (CSR format). Mirror / clone modifier.

Because mapping and blending happen in a single pass over each layer, there is no intermediate "mapped but unblended" buffer. The physical buffer is the only output-side allocation.

## Frames from outside

A stream of frames from outside the device ends as an effect in a layer, so it composes with effects, blend modes and modifiers. Streams come in two families, as TouchDesigner separates channel operators from texture operators and GStreamer types each output. Every source is a MoonModule, and each family has one place where its frames land.

| | Channel data | Pictures |
|---|---|---|
| A frame is | one value per light, in the order the sender chose | width × height pixels, RGB, top row first |
| Sources | [Network Receive](../../moonmodules/light/effects.md#networkreceive) (Art-Net, E1.31, DDP), the [FSEQ player](../../moonmodules/light/effects.md#fseqplayer) | the [Picture service](../../moonmodules/core/services.md#picture): a test pattern, USB capture |
| Lands in | `ChannelDataSink`, a member of each source effect | the [Picture effect](../../moonmodules/light/effects.md#picture), sampling per light |

**Channel data is a protocol family, not a decoder.** Universes, discovery, sync and priorities ride with it, and an FSEQ file is a recording of exactly that data, which is why Falcon Player plays FSEQ and sends sACN. So the FSEQ player is a sibling of Network Receive on one sink, rather than a decoder in a generic stream source.

**A sender maps its frame one of two ways.** Mapped by the receiver, it arrives row by row and the layer's mapping applies this board's wiring. Mapped by the sender, it arrives in wiring order, as xLights, FSEQ files, Falcon Player and [Network Send](../../moonmodules/light/drivers.md#networksend) send it. Copied into the layer by index, such a frame is mapped twice. Network Receive's `mapped_by` names which; an FSEQ frame is always mapped by the sender. On a plain grid without modifiers the two coincide. A sender-mapped frame takes the cheapest path its layer allows:

- **Alone on its layer**, one effect and no modifier: the drivers take the frame as it is, one copy on a gapless layout (`Layer::wiringSource`). A layout with gaps, a mask or a shape, takes the layer's positions instead, so the gaps stay dark.
- **Beside another effect or under a modifier**: a table built at prepare (`Layer::placeByLayout`) gives each logical cell the light the layout places at its position. The frame then blends, and a modifier transforms it. The placement reads the layout's positions because inverting the layer's mapping would cancel its static modifiers.

**A stream's consumer is an effect, not a modifier.** The textbook name is inverse mapping: compose every transform into one coordinate function and sample the source once per output pixel, as a GPU fragment shader or OpenCV's `remap` does. Each family builds a small table at prepare and does one gather per new frame into the layer buffer, and the layer's mapping does the rest. So no stage holds a frame of its own, and a stream effect carries no rotate, mirror or scroll: modifiers stay the one home for geometry. The decoded picture is the one full frame, an input the sampler reads.

**The picture side stays small enough for a microcontroller.** A decoder always delivers RGB888, so nothing negotiates formats, and the frame a source publishes (`PictureFrame`) is the pixels, the size and a generation. Area sampling averages in linear light, so a light shows the mean of the light in its rectangle rather than the mean of the bytes.

How to add a source of either family: [Adding a picture or channel-data source](../../reference/adding-a-stream-source.md).

## Drivers

**Drivers** (a MoonModule) is the top-level container for one or more drivers. It is the consumer side of the pipeline. The Drivers container owns a shared output buffer and performs blend+map from every layer's buffer into it each frame. Individual drivers then read from this buffer to push to hardware / network.

The shared output buffer is necessary when blend+map writes to arbitrary physical positions via the LUT: the output is not filled sequentially, so a driver cannot read chunk-by-chunk until the full buffer is populated. The single-layer, no-blend case needs none of it, whether the mapping is identity or a serpentine shuffle. There a driver fuses map, output correction and protocol encode into one pass straight into its own DMA buffer or packet, skipping the shared buffer.

Each driver (a MoonModule) speaks one protocol:

- **LED drivers**: WS2812 over RMT for a few strands, plus one DMA-driven parallel driver, [ParallelLedDriver](../../moonmodules/light/drivers.md#parallelled). Its `peripheral` control picks the backend the chip supports: `LCD-IDF` (esp_lcd on LCD_CAM, on the S3, P4 and S31) or `I2S-IDF` (the classic ESP32's I2S in i80 mode, its only route past 8 lanes), `LCD-MM` (our own GDMA chain on the shared LCD_CAM core, with the streaming ring for the 74HCT595 expander), `Parlio` (P4, S31), `SPI`, and `GPIO-DMA` on the Teensy. All are DMA-driven and behind the platform boundary. Which runs where: [Light outputs per platform](../../reference/hardware/light-outputs.md).
- **DMX / ArtNet**: sends DMX over UDP. Supports addressable LEDs and conventional DMX fixtures (pars, moving heads, dimmers).
- **Preview**: streams light data to the web UI via WebSocket.
- **Host output**: a computer drives lights over the network (Art-Net, sACN, DDP), receiving cards over raw Ethernet, a screen over HDMI or a window, and streams over HLS, RTSP or NDI.

Each driver child reads from the Drivers container's output buffer. Everything before the Drivers container is platform-independent.

**Output correction** turns logical RGB into the physical signal: **brightness** scaling, channel **reorder** (RGB→GRB via a *fixture profile*), and **white** derivation for RGBW. The Drivers container owns the global `brightness`. Each driver picks its own profile with its `fixture` control and corrects each light into its own buffer, so two strips on one device can be wired differently. A pixel output (screen, video stream, HUB75, panel card) takes each corrected light's first three channels, the profile passed through as set. Preview is exempt (it shows the raw logical buffer). The brightness LUT rebuilds on the cheap `onControlChanged` tier ([Event triggering](moonmodule.md#event-triggering-between-modules)), so the slider stays fluent.

**An effect drives a fixture's non-color channels through role setters.** A light is as wide as its fixture ([Buffer types](#buffer-types)), with color at offset 0 and the fixture's other roles wherever its fixture profile puts them. `setPan()`, `setTilt()` and `setZoom()` write those, and each is a **no-op when the fixture has no such channel**. One effect is therefore valid on a moving head and on a strip alike: on the strip the pan write does not land, and the effect paints color.

Two rules separate those channels from color, and both matter:

- **Brightness never scales them.** Brightness is a light-output setting; scaling pan by it would swing a moving head toward 0/0 as the rig dims.
- **They interpolate, and do not accumulate** (the rule; the combining half is not implemented, see below). A blend op that INTERPOLATES (opacity, a crossfade) is meaningful on any channel. On pan it is a genuine feature: the head sweeps smoothly from the old aim to the new one as a layer fades in. A blend op that COMBINES two values is meaningful only on emissive channels: additive accumulates, and the separable modes such as multiply and screen compute a new value. Summing two lights models two sources lighting one surface. Summing two aims models no real aim, points at none of the sources, and saturates at hard-over as soon as both layers are positioned. So an accumulating op should fall back to assignment on a motion channel, the topmost writer winning. **`blendMap` treats a light as opaque bytes and combines motion channels along with color.** It only bites with two enabled layers on a fixture that carries motion, and the fix is planned.

**DMX fixtures are addressed as a daisy chain of IDENTICAL fixtures**, the same model addressable LEDs already impose. A strip is N identical pixels at a fixed stride, and a DMX run is N identical fixtures at a fixed stride. One fixture profile describes one fixture, its channel count is the stride, and fixture *n* starts at `start + n x channelCount`. Twenty-five channels per fixture puts them at DMX 1, 26, 51, and so on, and the driver's `count` says how many are on the chain.

This is what makes a moving head reachable by the same pipeline as a pixel. The light domain produces one logical light per fixture, and the driver expands each into that fixture's channel block through the profile. It is also the cheapest thing to configure, since only the start address and the fixture type are needed, never a per-fixture address table.

The trade is deliberate: **a chain must be homogeneous**. Mixing fixture types on one universe, or leaving gaps between fixtures, has no expression in this model, and neither does a fixture whose address does not sit on the stride. Those need a per-fixture address map, which is the fixture-model work ([backlog](https://github.com/MoonModules/MoonLight/issues/219)). Until then, a mixed rig gives each fixture type its own driver instance with its own fixture profile, start address and count.

## Multicast and IGMP snooping

Four services send to more than one listener, each through `sendAddressed` in [Addressing](../../../src/core/util/Addressing.h), offering the modes its protocol allows under `addressing`, with `receivers` as its unicast list:

| | modes | why |
|---|---|---|
| Audio sync | multicast `239.0.0.2` for the MoonModules format and `239.0.0.1` for WLED's, or unicast to `receivers` | WLED's usermod sends and receives on its group, and the MoonModules format has its own, so a WLED device wakes only for packets it can read; unicast reaches a few MoonLight boards faster on WiFi |
| Device discovery | multicast `239.255.77.77` plus broadcast by default | WLED announces and listens on the discovery port by broadcast |
| OSC feedback | unicast to `receivers`, multicast, multicast plus broadcast | one desk driving several boards |
| Art-Net, E1.31, DDP output | unicast; E1.31 multicast; Art-Net broadcast | multicast is sACN's native mode, broadcast Art-Net's legacy one |

**Unicast to a list** is N separate copies, each retried by WiFi at full speed. It works on every network, and it is the cheapest way to reach a handful of known receivers. A receiver may be a name, resolved in the background so the render thread keeps its pace while DNS answers.

**A stream stays on-link.** Light and audio go only to receivers on the device's own networks (station, cable, access point), since one behind the gateway is almost always a stale address flooding the uplink. The card names a receiver it skips, and the Network card's `routedReceivers` lets a VPN peer or a bridged container through.

**Broadcast** reaches every device on the subnet, and each one takes the interrupt only to discard the packet: at LED frame rates, real work on every phone, laptop and printer on the LAN.

**Multicast** reaches only the devices that joined its group (via IGMP), but the saving depends on the switch. A switch with **IGMP snooping** learns which ports joined and forwards there in hardware; a plain switch floods every port, exactly like broadcast. WiFi sends multicast and broadcast alike at the lowest basic rate, far slower than a unicast frame.

Firmware cannot detect a snooping switch, so **multicast stays an opt-in here** and unicast is the portable default. It can detect a network that drops multicast altogether, with discovery as the probe: for two minutes after boot presence goes out both ways, each copy marked, and three broadcast copies in a row from one peer with no multicast copy between set a flag that a multicast copy from any peer clears. While it is set, presence and OSC feedback add a broadcast copy; a stream does not, since a copy per packet would load the whole LAN, and an E1.31 multicast output says so on its card.

A snooping router can also stop forwarding a group to one quiet station, so a socket that joined a group and hears no packet for 3 seconds joins again, at most every 3 seconds. The platform socket does this for every multicast receiver.

An E1.31 receiver joins one group per universe, and the network stack caps memberships at 16 on the ESP32 and 8 on the Teensy, shared by every socket. Network Receive's card names the universes multicast reaches and leaves the rest to unicast, and a service joining after the table is full says unicast only on its own card. The ESP32's built-in Ethernet MAC adds a filter of 8 address slots, which [the platform](https://github.com/MoonModules/MoonLight/blob/main/src/platform/esp32/platform_esp32.cpp) manages.

Network drivers pace frames with the `fps` control's non-blocking elapsed-time gate and space a frame's packets with `packet_gap`, sent from a task: [Network Send](../../../src/light/drivers/NetworkSendDriver.h).

## Multi-device sync

How lighting uses the core [multi-device runtime](mooncore.md#multi-device-runtime) (discovery + clock sync) to drive an installation spanning multiple controllers:

- **The same effect on every board.** [Shared controls](mooncore.md#multi-device-runtime) carry every change to a number, switch or choice of the show, an effect's, a modifier's and a layer's, with the tempo, the brightness and the palette, so several boards run one effect with one set of controls. A value a board held before it joined stays its own until it is changed on a member, and an effects preset brings a group to one look at once. A text, such as the Text effect's, stays on its device. This is the controls half of supersync; the clock is the other.
- **Synced visuals from the shared clock.** Effects animate off the fleet time ([Effects](#effects)), so a wall of controllers animates in lockstep regardless of each one's frame rate. This is the light-domain payoff of the core fleet clock.
- **One picture across a wall (SuperSync).** Each device places its own layout in the wall from its Layouts, its groups derive the wall from every member's place, and an effect that declares a region draws its part of the wall's one picture: every draw call takes a position in the whole picture, and the canvas maps it to the device's own lights and clips the rest. An axis an effect leaves to the layer's extrude, depth for a 2D effect, is the device's own along the wall, so each device repeats the picture's plane through its own depth. No pixels travel; each device computes its own lights.
- **Light distribution**: one device sending rendered light data to another uses the existing ArtNet / E1.31 / DDP standards, for a member that cannot compute its part. No bespoke protocol.

## What bounds a parallel driver

Three hardware limits decide how many lights one board can drive, and the driver architecture exists to respect them. The measurements behind each are in [performance.md](../../reference/performance.md#multi-pin-led-driving-all-three-peripherals-128128-grid).

**Parlio's single-shot transfer caps at 65,535 bytes in total, not per lane.** A light costs `channels x 24 x slotBytes`, so the ceiling is 897 lights per lane at 8 lanes RGB, and halves again at 16 lanes because a wider bus doubles the slot. Past it the driver reports the overflow and keeps running.

**The classic ESP32's I2S backend cannot DMA from PSRAM.** `esp_lcd_i80_alloc_draw_buffer` rejects external memory outright, so the frame buffer is internal DMA RAM only and the ceiling is 2,048 lights at 8 lanes. The S3's LCD_CAM allocates the same buffer from PSRAM and reaches 16,384, which is the single largest difference between the two backends.

**A contiguous block, not total memory, is what runs out.** The P4 has 33 MB of heap and a largest contiguous internal block of about 368 KB, and a single-shot DMA buffer needs one block, so Parlio caps at 4,096 lights long before its byte limit bites. Reaching the full grid needs the transfer split across bursts.

Each backend degrades rather than crashing: the init fails, the driver says so, and the render keeps running at full grid size while the output is capped.

## Memory strategy

All buffers are allocated as single contiguous blocks outside the hot path, at startup or when configuration changes (LED count, layout size, layer count). They are then reused every frame with zero allocations in steady state. Measured per-module timing and memory for each platform: [performance.md](../../reference/performance.md).

### Pay for what you use

A module holds heap **only for capabilities it is exercising**, the same zero-overhead principle C++ applies to abstractions ("you don't pay for what you don't use"). Concretely, for every module:

- **A module not in the tree costs nothing.** Modules are heap-allocated through `MoonModule::operator new` when added (via the factory or boot wiring), so a deviceModel that omits a module pays zero, not even its `classSize()`. This is the base case the rest of the rule extends inward.
- **A feature's buffer allocates on first use, not at `setup()`.** When a module *is* present but a given capability is dormant (a driver with no output attached, an MQTT client with HA discovery toggled off), that capability's buffer is `nullptr` until the code path that needs it runs. Allocating eagerly at `setup()` for a path that may never execute is the anti-pattern this rule forbids, it charges every instance for the worst case.
- **The allocation frees in `release()`** (and on the transition that makes the capability dormant again, a disable, a toggle-off), and is reported through `dynamicBytes()` so `/api/system` and the memory scenarios see the real ladder. `MoonModule::release()` reverse-recurses into children, so a subtree's memory unwinds bottom-up with no leak.

The result is a memory ladder that tracks configuration exactly: module-absent → 0; module-present-but-feature-off → the class instance; feature-active → `+dynamicBytes()`. The LED driver's output buffer and the MQTT module's discovery-config scratch are the worked examples; the rule governs every module. It matters most on a no-PSRAM ESP32, where the internal-heap reserve (`HEAP_RESERVE`) is the tightest constraint, so a buffer held but unused spends the reserve the render loop, WiFi, and HTTP depend on.

Needs: check, test

### Buffer types

- **Layer buffers**: one per active layer, holds the logical light data for one effect chain. Allocated in PSRAM when available. On memory-constrained devices, consumers may read from the layer buffer directly (no mapping, no blending, no physical buffer needed).
- **Physical buffer**: when present, holds the blended+mapped output. It is a *blend* buffer, needed only for compositing (>1 layer, or any alpha/additive blend); it is not what provides producer/consumer parallelism. Under the [two-core handover](moonmodule.md#parallelism), parallelism comes from the consumer's own working copy: the encoded DMA buffer for a clockless LED driver, or the kernel socket buffer for ArtNet. That decouples the producer filling the next Layer frame from the consumer transmitting the previous one.
- **Mapping LUT**: flat lookup table for logical→physical. Read-only during rendering. PSRAM is fine: sequential reads are cache-friendly.

All buffers are raw `uint8_t*` arrays sized `channelsPerLight * nrOfLights`. There is no pre-allocated per-channel array and no fixed channel layout. `channelsPerLight` is a runtime `uint8_t`, so 1 to 255, which means RGB, RGBW and multi-channel DMX fixtures all use the same code path and the buffer gets wider. Channel layout is configured via offsets (see MoonLight's [LightsHeader](https://github.com/ewowi/MoonLight/blob/main/src/MoonLight/Layers/LightsHeader.h) pattern).

Network input (ArtNet receive, WebSocket) is processed synchronously at a defined point in the frame loop. Zero extra buffers, no race conditions. The trade-off is up to one frame of latency (~16 ms at 60 fps), imperceptible for LEDs.

### Adaptive allocation

The system checks available heap before each allocation and degrades gracefully when memory is insufficient (allocate on demand with a cascade, rather than fixed buffers). A minimum reserve (`HEAP_RESERVE = 32 KB`) is kept for stack, HTTP, WiFi, and overhead.

A check at an allocation sees the heap of that moment, and the heap shrinks after it as other parts grow, such as a layout made larger under a playing GIF. Free heap in small pieces is short too, since a TLS record, an HTTP response and a WiFi burst each need one contiguous block (`MIN_FREE_BLOCK = 40 KB`). The Scheduler therefore watches the heap once a second: when it stays under the reserve, or its largest block under the minimum, for two seconds, it calls `onLowMemory()` on every module, and again every two seconds while it lasts, as Android's `onTrimMemory` does. Each module gives back what is optional and says so: the Picture service closes its GIF until the next change, a crossfade under way becomes a cut, the preview coarsens to leave the minimum block free, and Control stops reading the next look ahead.

- **Mapping LUT** is created unless the layer can copy straight through: no static modifier (a live one moves lights per frame), a dense layout in wire order (a grid whose rows all run one way) and no gap to keep dark. It takes one block where the heap has one that size; otherwise it is paged, and when the heap after the reserve cannot hold its whole pages, the layer falls back to identity.
- **Driver output buffer**, described under [Drivers](#drivers), exists only when the pipeline must write into physical space rather than hand a driver a layer's logical buffer directly. Two conditions trigger it: **two or more layers are enabled**, so they must be composited into one buffer, **or** a layer has a **mapping LUT** allocated, meaning logical and physical differ. Both also need the heap to be available. A single enabled layer with no LUT needs no output buffer: drivers read its buffer directly (the zero-copy fast path).

Needs: test

### Degradation cascade

When memory is short the pipeline steps down rather than failing to start, and each step is observable, so a device that cannot afford the full pipeline still shows something and says what it dropped. The steps, best to worst, are in [firmware variants](../../reference/hardware/firmware-variants.md#degradation-cascade).

### Invariants

Non-negotiable:

- Effects always write to their layer's logical buffer. Never to output, never to physical coordinates.
- Drivers always own the output path (blending, mapping, brightness correction, channel reordering).
- Layer buffer is mandatory: if it doesn't fit, reduce dimensions until it does ("at least see something").
- A light module's buffer is a `ScratchBuffer` member, which sizes it, reports it in `dynamicBytes()` and frees it in `release()`, so no allocation is held unreported or leaked. The [code check](../../reference/tests.md#check_code) counts each buffer still taken by hand, and that count only falls.

Needs: check, test

### Per-module reporting

Every MoonModule self-reports `classSize()` / `dynamicBytes()` / `tickTimeUs()` (a core base-class feature; see [MoonModules](moonmodule.md)). For the light pipeline specifically, memory scenarios use those numbers to verify that 1:1 pipelines allocate zero intermediate buffers and that the degradation cascade triggers at the right thresholds.

### Scaling to available memory

What each class of device can run is tabulated in [firmware variants](../../reference/hardware/firmware-variants.md#scaling-to-available-memory). The architecture does not assume PSRAM is present. Buffer counts and sizes are determined at runtime based on available memory and reallocated when configuration changes.

## The classes underneath

The light-domain machinery the catalog modules lean on that is no module itself, each linked to its header.

- **[Buffer](../../../src/light/layers/Buffer.h)**: the contiguous light data every effect writes and every driver reads.
- **[MappingLUT](../../../src/light/layers/MappingLUT.h)**: the table mapping each logical light to the physical lights it drives, one, none or many, with no table at all on the sequential identity fast path.
- **[Scripted palette](../../../src/light/moonlive/MoonLivePalette.h)**: a palette authored as code rather than stored as data.
- **[Script particle pool](../../../src/light/moonlive/MoonLiveParticles.h)**: one scripted module's particle pool, with the frame clock that makes the physics run evenly.
- **[Effect base](../../../src/light/effects/EffectBase.h)**: what every effect shares; the [effects catalog](../../moonmodules/light/effects.md) is built on it.
- **[Modifier base](../../../src/light/modifiers/ModifierBase.h)**: what every modifier shares; the [modifiers catalog](../../moonmodules/light/modifiers.md) is built on it.
- **[Driver base](../../../src/light/drivers/DriverBase.h)**: what every driver shares, the output correction and the source window; the [drivers catalog](../../moonmodules/light/drivers.md) is built on it.
- **[Layout base](../../../src/light/layouts/LayoutBase.h)**: what every layout shares; the [layouts catalog](../../moonmodules/light/layouts.md) is built on it.
- **[Slot encoder](../../../src/light/drivers/ParallelSlots.h)**: the WS2812 encode for parallel buses, the contract between a parallel driver and its peripheral.
- **[Pin list](../../../src/light/drivers/PinList.h)**: the light-domain half of pin and count list parsing for multi-output LED drivers.
- **[Parallel LED driver](../../moonmodules/light/drivers.md#parallelled)**: the driver every parallel peripheral plugs into.
