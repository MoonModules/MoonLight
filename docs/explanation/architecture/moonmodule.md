# MoonModule

The one building block. Every effect, modifier, layout, driver and service is a MoonModule: the same base class, the same lifecycle, and controls each module declares for itself. That uniformity is why the interface renders any module with no per-module code, and why a new capability is a new file rather than a new framework.

The lifecycle comes first, then what a module exposes and persists, then how modules reach each other, and last the two rules every module is held to: robustness and the hot path.

```mermaid
flowchart TB
    subgraph boot["boot · Scheduler::setup, five phases in order"]
        direction TB
        p1["1 · defineControls<br/>bind each name to a member variable"]
        p2["2 · load<br/>persisted values land in those variables"]
        p3["3 · setup<br/>the module's own init, values already in place"]
        p4["4 · applyState<br/>build the derived state, or release it"]
        p5["5 · reapply values<br/>for controls only a prepare could declare"]
        p1 --> p2 --> p3 --> p4 --> p5
    end

    subgraph run["run · every frame, until something changes"]
        direction TB
        t1["tick<br/>per frame, hot path"]
        t2["tick20ms<br/>periodic work"]
        t3["tick1s<br/>housekeeping"]
    end

    subgraph change["a control changes · three tiers, cheapest first"]
        direction TB
        c1["onControlChanged<br/>this module only, in place"]
        c2{"affectsPrepare?"}
        c3["prepareTree<br/>every module rebuilds its derived state"]
        c1 --> c2
        c2 -->|"yes: the shape changed"| c3
        c2 -->|"no: a value moved"| c1
    end

    subgraph gone["release · reverse order, two passes"]
        direction TB
        r1["release<br/>every module, siblings still alive"]
        r2["deleteTree<br/>then the memory goes"]
        r1 --> r2
    end

    boot --> run
    run --> change
    change -->|"applyState routes each node"| run
    run --> gone

    classDef phase fill:#1f4d3d,stroke:#5fb89a,color:#fff
    classDef hot fill:#4d3d1f,stroke:#c9a95f,color:#fff
    classDef cold fill:#2d3561,stroke:#7b88c9,color:#fff
    classDef teardown fill:#3d2d61,stroke:#a07bc9,color:#fff
    class p1,p2,p3,p4,p5 phase
    class t1,t2,t3 hot
    class c1,c2,c3 cold
    class r1,r2 teardown
```

Four states, and the arrows are the only way between them. Boot runs its five phases once, in that order, because each depends on the one before. A control cannot take a persisted value before it is bound, and a buffer cannot size itself before the value that sizes it has arrived. After that the module ticks until something changes, and a change re-enters the build phase rather than taking a path of its own. Teardown reverses the order so a module's `release` still sees live siblings.

## What counts as a module

The core building block is a **[MoonModule](../../../src/core/module/MoonModule.h)**. Everything is a MoonModule: effects, modifiers, layouts and drivers, system infrastructure such as the HTTP server, WiFi and OTA updates, and [services](mooncore.md#services) bridging to hardware and the network. The core itself is minimal: MoonModule base, buffer management, a [Scheduler](../../../src/core/module/Scheduler.h).

This means:

- Every MoonModule shares the same class structure, lifecycle (`setup`, `tick`, `release`), and controls. Learn the pattern once, apply it everywhere.
- System services get controls for free: HTTP port, WiFi SSID, mDNS hostname are all configurable through the same UI as effect parameters.
- Capabilities are modular: no WiFi? don't load the WiFi MoonModule. No `#ifdef`s needed.
- System MoonModules that listen (HTTP, WebSocket) poll in their `tick()`, the standard pattern for embedded servers.
- The scheduler handles init-order dependencies between system MoonModules (such as WiFi before HTTP, HTTP before WebSocket).

Modules can be added, replaced, reordered, or removed at runtime. On removal (release), all allocated resources are cleaned up.

## Lifecycle propagation to children

A MoonModule that owns children gets the standard lifecycle methods propagated to them automatically:

- `setup()` and `release()`: chain into children. Teardown reverse-iterates so children clean up before the parent does.
- `tick()`, `tick20ms()`, `tick1s()`: tick each child under the same gate the Scheduler applies to top-level modules, `!respectsEnabled() || enabled()`. Modules that opted out of the enabled gate keep ticking; the rest tick only when enabled. Per-child timing accumulates into the child's own `tickTimeUs()`.
- `defineControls()` and `prepare()`: chain into children.
- `onLowMemory()`: reaches the children under the same gate; a module holding optional memory overrides it ([adaptive allocation](moonlight.md#adaptive-allocation)).

Leaf modules (no children) pay one predicted-not-taken branch per call, sub-nanosecond. When a container overrides one of these methods to add its own work, the chain-to-base convention (parent-before vs child-before per callback) lives in [coding-standards.md § Override-and-chain convention](../../contributing/coding-standards.md#override-and-chain-convention).

**ModuleFactory** is a static registry mapping type names (strings) to create functions. The HTTP API uses it to create modules at runtime (`POST /api/modules {"type":"NoiseEffect"}`); the main pipeline in `main.cpp` constructs modules directly. Registration captures `sizeof(T)` for memory reporting:

```cpp
ModuleFactory::registerType<NoiseEffect>("NoiseEffect");
```

ModuleFactory is core infrastructure ([`src/core/util/ModuleFactory.h`](../../../src/core/util/ModuleFactory.h)), not itself a MoonModule.

**Dynamic over fixed-size: allocate on a change, never per frame.** Children, module lists, control sets, discovered devices, anything structural, grow from the heap when the structure changes: at setup, at prepare, at an edit, at a new member. Fixed-size arrays impose arbitrary limits, waste memory on instances that don't use the full capacity, and cost memory on instances that need none (such as leaf modules with zero children). Growth doubles one contiguous block (`ScratchBuffer::ensure`), so N items cost about log₂ N allocations and fragmentation stays bounded. Every growth checks the heap's reserve first (`platform::fitsWithReserve`) and degrades visibly when it does not fit, never crashing and never taking the memory the lights, WiFi and HTTP need. The frame only reads and writes what is allocated: the hot path iterates these arrays with the same pointer arithmetic as a fixed array, no performance difference.

**Self-reporting.** Every MoonModule reports its own footprint and cost: `classSize()` (the `sizeof` of the class instance, captured at registration), `dynamicBytes()` (heap allocated during `prepare`), and `tickTimeUs()` (average time its `tick` took, accumulated per tick). These surface in `/api/system`, console output, and scenario tests: the same numbers for an effect, a driver, or a system service, because they're a base-class feature, not a light-domain one. A module on the network also reports its use of it, `reportNetworkUse()`: the services it offers and the traffic it exchanges with each peer, from the counters it keeps for its status line, which Discovery draws as the map's edges.

Each MoonModule has two documentation surfaces under `docs/moonmodules/`. An end-user **summary page** gives it one table row in its group's page, and the **header** carries the technical reference in its `///` comments. See [documentation-standards § Module pages](../../contributing/documentation-standards.md#module-pages) for the full model.

Needs: test

## Disabling a module releases its resources

`applyState()` is the sole resource-lifecycle router: it calls `prepare()` on an effectively-enabled node and `release()` otherwise, recursing the tree so each child is routed by its own effective-enabled state. A module's `prepare()` therefore contains no `enabled()` check. It builds, and core decides whether to build or tear down.

`effectivelyEnabled()` walks the parent chain, so a disabled parent releases its whole subtree: a disabled Layer frees its effects' heap. An ancestor that does not respect enabling, such as Network or HttpServer, stays neutral and never forces a child on.

This is what makes the pin map truthful. A freed pin is genuinely reusable, because releasing it is one primitive in core rather than bookkeeping each module has to remember.

Needs: check, test

## Controls

Every MoonModule exposes **[controls](../../../src/core/module/Control.h)**: runtime-configurable parameters visible in the web UI. A grid layout exposes width, height, depth. An ArtNet driver exposes destination IP and universe. A fire effect exposes speed, cooling, sparking.

Controls bind to MoonModule member variables. The variable's default is the control's default. The hot path reads the variable directly, no function call. When a control value changes, the system notifies the owning MoonModule for cold-path reactions: recompute a derived table, re-size a buffer, re-bind a socket (the three-tier mechanism is [Event triggering between modules](#event-triggering-between-modules)).

Controls are dynamic: when a value changes, the control set can be rebuilt. A select control that picks a mode can show/hide other controls based on the choice.

Prefer `uint8_t` (0–255) for slider controls. Minimises per-control memory, aligns with DMX channel values, keeps the UI range manageable.

Controls are the bridge between the [web UI](../../moonmodules/core/ui.md) and the running module tree: the UI renders a control from what the MoonModule declares, and a value the user changes there writes straight back into the module's member variable. The exact control types (slider, toggle, color picker, text input, dropdown) are defined in the [UI spec](../../moonmodules/core/ui.md#control-types). The principle: modules declare what they need, the UI renders it.

## Persistence

Control values and each module's `enabled` flag are persisted to flash so settings survive a reboot. The mechanism lives in [FilesystemModule](../../moonmodules/core/system.md#filesystem):

- **Storage**: one file per top-level module under `/.config/<TypeName>.json`, holding that module's [state document](../../reference/integrating.md#setting-everything-at-once), the shape a preset and `PATCH /api/state` carry, with the module's secrets in it since the file never leaves the device. Children are keyed by name, so a file applies through the same engine as every other document, as a stored file: a type this build lacks and a key no control matches are skipped and logged, and a value clamps to its control's bounds.
- **Lifecycle**: the five phases the diagram above draws, read from persistence's side. `defineControls` binds every module's control set. The load hook then applies each file, creating children with their controls bound and setting values twice around a `rebuildControls`, so a control set that depends on a value (a driver's `peripheral`) restores. Each module's own `setup()` runs with the values already in place, and `applyState` sizes the buffers. The fifth phase sets the controls a MoonLive script declares as it compiles, which the load held until then. Modules themselves know nothing about persistence; they bind their variables.
- **Save trigger**: `Scheduler::setControl` marks the target module dirty on every successful control mutation, except a live one. A live write is to a control declared live, or one a service script makes, which drives a value rather than configures it. A live state document first saves every configured change that waits, unless an earlier live document triggered a save within the debounce window (2 s): then the live value lands in the pending save and a reboot restores it until a device script writing the value overwrites it. FilesystemModule debounces 2 s in `tick1s()`, walks the tree, and writes any subtree holding a dirty descendant, with an atomic write-and-rename.
- **Conditional controls**: every conditional control is always bound; the module sets a `hidden` flag (`controls_.setHidden(i, …)`) to tell the UI not to render it. The load path can therefore find persisted values regardless of that state.
- **Code-wired children survive a stale file**: some children aren't created by the user; `main.cpp`'s boot wiring attaches them (`ImprovProvisioningModule` under `NetworkModule`; `NetworkSendDriver`, `PreviewDriver` under their parents). Each such child calls `markWiredByCode()` after `addChild()`, a one-bit flag meaning *"the code put me here, not a file or a user."* A stored document lists its children exactly, so an older file, written before such a child existed, would drop it on load; the flag keeps it, and its type where the file names another. Every other child follows the file's tree exactly, so a delete in the UI holds.

Persistence reaches the Scheduler through a **function-pointer hook**, `setLoadAllHook`, which the load phase calls when set. FilesystemModule registers its load routine there at startup, so the Scheduler never names FilesystemModule: no circular dependency, persistence stays optional, and a null hook means defaults only.

Needs: test

## Parallelism

The model is **producers and consumers**: effects produce, drivers consume.

**The render↔output split.** `Drivers` owns one switch, `multicore`, on by default. When it engages, a **core-1 task runs the whole output stage**, meaning every driver's `tick()`. The LED encode, the ArtNet packet build and the preview frame build all leave the render core, while **core 0** renders the next frame and services HTTP, WiFi and WebSocket. A frame therefore costs `max(render, output)` instead of `render + output`. The container owns the mechanism (the handoff buffer, the task, the frame boundary), so there is one split, not one per driver.

The hand-off is a **single shared output buffer plus a frame boundary** rather than a held lock. Core 0 waits on an atomic `encodeDone_` before overwriting the buffer, so the cheap composite is the only serialization point and the two heavy stages, render and encode, overlap. It is allocate-and-degrade: the split engages only when a driver exists *and* the handoff buffer allocates, else every driver runs inline on core 0. A worker 500 ms late drops the split too, and `Drivers` re-engages it on a 1-to-64-second back-off.

**The layers side by side.** `Effects` hands a frame's layers to a [WorkerPool](../../../src/core/util/WorkerPool.h), one worker per spare core beside the render loop, so a frame costs about its slowest layer: on a NanoPi R3S, four layers went from 39 to 75 fps. A layer's shared state is per thread (MoonLive's sinks, a particle pool's seed) or applied between frames on the render loop (a requested palette, a modifier's rebuild, a demo reel's effect swap, each through `applyPending`). `Effects` joins its workers once a frame, the one wait on the render loop. An ESP32 renders on the render loop alone, its second core carrying the output stage.

Two contracts make it safe against a live, mutating tree, and both live in **core** so no module has to remember them:

- **`MoonModule::quiesce()`**, core calls it before every structural mutation (`addChild`, `removeChild`, `replaceChildAt`, `moveChildTo`) and before `setEnabled` switches a module. Each frees or reallocates memory the worker may be walking, or stops a module it may be ticking. See [Controls](#controls) above.
- **`BinaryBroadcaster::tryAcquireSend()` / `releaseSend()`**, the WebSocket sender has **two producers on two cores** once the split engages. Core 0 runs the transport's own `tick20ms` drain, the 1 Hz state push and connect/disconnect; core 1 runs the offloaded `PreviewDriver`, which arms a frame and streams its list chunks. A producer holds the lease for its whole message, a multi-call stream (`begin`/`push`/`end`) included, so no other core's write lands between its parts. It is **try-acquire**: the hot-path rule forbids a thread waiting on a peer. Whoever loses the race **skips its slot**: one preview frame, where a blocked encode thread would stall the LEDs.

A socket write offloads its CPU half; the send itself, ~100 µs a frame, runs in lwIP's task.

Which buffers play the double-buffer role is covered in [Memory strategy](moonlight.md#memory-strategy).

## Data exchange between modules

When one module produces data another module reads on the hot path, the pattern is the same throughout the codebase. Two shapes, both core-defined and domain-neutral:

**Shared-struct (pull).** The reader holds a pointer to the producer's data and reads it when it needs it.

- The **producer owns a small POD struct** as a member, overwritten in place each tick. No allocation per frame.
- A **plain-data header** declares the struct. Both producer and consumer include it; neither needs to know the other's class.
- The producer exposes the struct via a `const`-returning getter (or a `setX(const Foo*)` setter on the consumer).
- The **consumer holds a `const Foo*`** received once at wiring time in `main.cpp`, and reads it on the hot path each frame.

No registry, no subscription, no event bus. The consumer reads the latest value when it needs it; if the producer wrote nothing this tick, the consumer sees the previous value (acceptable for the kinds of data this exchanges: small state structs, periodic captures). This pull pattern is lock-free **for a small POD struct overwritten in place**. A reader on another core might catch a half-updated struct, but that is one slightly-inconsistent read of a few fields, and it self-corrects on the next tick. For the gyro and sensor data this carries it is visually harmless, and cheaper than a lock. That tolerance stops at a large frame buffer the consumer copies out wholesale, such as an LED DMA buffer or an ArtNet packet. There a half-written read is a visible glitch, so that hand-off uses the two-core double-buffer swap from [Parallelism](#parallelism), not this lock-free pull.

**Push through a domain-neutral sink.** When the producer should hand bytes to a generic core service rather than expose a struct, the core defines a narrow interface and the producer pushes to it. The producer owns the data and its wire format; the core sink (the interface's implementer) knows only "take these bytes and do my generic job"; it has zero knowledge of what the bytes mean or which domain produced them. `BinaryBroadcaster` (`HttpServerModule` implements it: "broadcast these bytes to all WebSocket clients") is the example; the producer side lives in the light domain (see [The pipeline](moonlight.md#the-pipeline)).

Both shapes extend to any future producer/consumer pair (a sensor owning a state struct read through a `const Foo*`; a module pushing bytes to a core sink). Neither is pub/sub: with one producer per data kind and a consumer that wants that specific data, a registry and listener lifecycles buy nothing.

## Event triggering between modules

A control changes, or the module tree is mutated (a child added, deleted, replaced, moved), and other modules may need to react. Three tiers, cheapest first, so each change costs only what it has to:

1. **`onControlChanged(controlName)`**: runs on every control change but `enabled`, which goes straight to a rebuild, and only on the module whose own control changed. A cheap, in-place reaction: recompute a small derived table, re-bind a socket. Default no-op.
2. **`affectsPrepare(controlName)`**: a gate, default `false`. A module returns `true` only for a control that changes the size or shape of its derived state. When `true`, the framework runs the rebuild. How far the rebuild reaches is `prepareScope()`: the whole tree by default, the module's container for a modifier, whose mapping belongs to its layer alone.
3. **`prepare()`**: the module (re)builds its derived state (buffers, tables) for the current control values. Reached via `Scheduler::prepareTree()`, the coordinator-driven sweep that walks every module's `prepare`.

A rebuild runs at the next frame boundary. Up to four scopes are pending per frame, and a fifth widens the rebuild to the tree. After a scoped rebuild every module of the tree still gets `onTreePrepared()`. A module reading what the scope reshaped then prepares itself again when that changed, as `Drivers` does with the first layer's shape, and a driver refused hardware a later sibling held claims it again once that sibling released it. `Scheduler::prepareTree()` fires from three triggers: an `enabled` change, a tier-2 gate whose scope is the tree, and any tree mutation. The add, delete, replace and move handlers request it for the next frame, a move only when the order changed. Each module's `prepare` is idempotent, so over-rebuilding costs work, plus a dark tick on an RMT strip it reinitializes.

**`quiesce()`, the structural path's thread guard.** A module may hand work to another thread: `Drivers` ticks its Driver children on a core-1 task, see [Parallelism](#parallelism). That makes a *structural* mutation dangerous, and switching a module on or off with it. `addChild` reallocates the child array a worker may be walking, and `removeChild` is followed by the caller's `release()` and `deleteTree()`, which frees a module a worker may be inside `tick()` on. So `MoonModule` declares `virtual void quiesce()` (default no-op) and **core calls it on the parent before every child-array mutation** (`addChild` / `removeChild` / `replaceChildAt`); a module owning a worker overrides it to park that worker. The prepare path takes the same rule: `Scheduler::prepareTree`, `prepareSubtrees` and `release` quiesce every module before the first `applyState()`, and `Drivers::quiesce` also drains each enabled driver, whose refill interrupt may read the source buffer. Deleting a driver from the UI mid-encode is therefore safe by construction, not by handler discipline.

This is the recognized layout/prepare-pass pattern (JUCE `prepareToPlay`, UIKit `layoutSubviews`, gated by per-object metadata like WPF's `AffectsMeasure`, here `affectsPrepare`). The light domain consumes it for the mapping rebuild ([Mapping and blending](moonlight.md#mapping-and-blending)); the mechanism itself is core.

Needs: test

## Live reconfiguration: every change applies on the next frame

**Every MoonModule reconfigures live the instant a control changes.** No configuration change needs a restart. This falls out of the three tiers. Most LED-controller firmware requires a reboot to change a pin map, a strand length or a protocol.

A pin, leds-per-pin, protocol or mic-rate edit flows control-write to `onControlChanged` at tier 1, and when it changes shape, on to `prepare()` at tier 3. That rebuilds the derived state that changed, and nothing else: an LED driver re-targets its RMT or DMA onto the new GPIOs, an audio module re-inits I²S, an effect re-sizes, the Layer rebuilds its LUT. The render loop reads the result on the next tick. This holds for every module type because the rebuild chain is core, and it composes with the [robustness rule](#robustness): any change, any order, keeps the device running. Only a *firmware* OTA flash needs a power cycle, the same physical boundary the robustness rule draws.

A module that must notify one specific other module of an event, rather than publish data for polling or change its own controls, makes a direct method call to a known consumer. `ImprovProvisioningModule::tick1s` calls `networkModule_->setWifiCredentials(...)` when credentials arrive over UART. No event bus; the producer holds a pointer to the consumer set at wiring time (`main.cpp`). Pub/sub becomes the right pattern only when there are multiple unknown subscribers per event; MoonLight has none today.

Needs: test

## Robustness

A running device must tolerate **any sequence of UI actions or API calls** (add, delete, replace, move, or reconfigure any module in any order, at any grid size) and keep running. Degraded or idle is an acceptable outcome; a crash, a hang, or a boot loop is not. This is a defining strongpoint: the device is something an end user can poke at freely without bricking it.

The contract is bounded to **what the software accepts as input**. Power loss, a malformed OTA image, a brown-out, or electrical faults are out of scope; the firmware can't intercept those. Everything that arrives through the HTTP API, the WebSocket, or the UI is in scope.

Why this needs stating as its own guarantee: the mutation-driven rebuild above ([Event triggering](#event-triggering-between-modules)) means a single API call can free and rebuild a large slice of the module tree mid-render. The hazard is **stale references**: a module holding a pointer to something that was torn down. The two patterns that keep it safe:

- **Resolve links at `prepare`, don't cache them across mutations.** A module that depends on another (a `Drivers` reading the active `Layer`, a `Layer` reading its `Layouts`) re-resolves that link from the tree at every rebuild rather than pinning a pointer once at wiring time. When the dependency is gone, the link resolves to null, not to freed memory.
- **Tolerate null at the point of use.** Every consumer of a resolved link null-checks it and falls back to an idle state (no buffer, zero lights, nothing sent) rather than dereferencing. A driver with no Layer sends nothing; a Layer with no Layouts reports zero lights. Idle, not crashed.

The enforcement is the test framework, not discipline alone (see the [Robustness principle](../../CLAUDE.md#principles)). When a sequence is found that crashes or wedges the device, the fix is **incomplete until a test reproduces that sequence**, so the same break can't return. Worked example: deleting the last Layer once left `Drivers` holding a dangling pointer to the freed Layer; `PreviewDriver` then read it and panicked (`LoadProhibited`), and because the tree persists, the device boot-looped. The fix made `Drivers` clear its drivers' Layer pointers to null when no Layer is active, and a regression test (`unit_PreviewDriver`, "tolerates the active Layer being deleted") drives a Layer delete + rebuild and asserts the driver ends up null, not dangling. The scenario layer adds the same coverage end-to-end: `clear_children` lets a scenario clear a container and rebuild its own pipeline from any starting tree, so the delete/rebuild path is exercised on real hardware, more than in unit tests.

Needs: test

## Hot path discipline

The render loop (`Scheduler::tick` and everything it calls: every effect, modifier, driver, layout) is the hot path. It runs roughly 50–10000 times per second depending on light count and CPU performance. Code there obeys three rules:

- **No heap allocations.** `new`, `malloc`, `push_back`, `std::string` constructors, `make_unique`, `make_shared`: none of them on the hot path. Heap fragmentation on a long-running ESP32 kills throughput in minutes. Allocate on a change, never per frame ([dynamic over fixed-size](#lifecycle-propagation-to-children)); the loop only reads and writes pre-sized buffers.
- **No blocking.** No `delay`, no `sleep`, no `mutex.lock()`. If a mutex is unavoidable, use `try_lock` and skip the work this tick. Blocking the render task means a visible glitch on the LEDs.
- **Integer math preferred over `float` in per-light work.** ESP32's FPU is single-precision and not as cheap as integer ALU; per-light float compounds fast. Use fixed-point or scaled integer math where the visual difference doesn't justify the cost.

**Memory layout** is the corollary: allocate buffers as single contiguous blocks outside the hot path. Never allocate many small scattered objects in a loop; fragmentation catches up even off-path. On ESP32 with PSRAM, use `heap_caps_malloc(..., MALLOC_CAP_SPIRAM)` for large buffers; the `platform::alloc` wrapper does this automatically.

**Network input** follows the same discipline: process synchronously at a defined point in the frame loop. Async input with staging buffers is allowed when memory is plentiful (host, PSRAM-rich ESP32), but the default is synchronous to keep the loop's worst case predictable.

**Data over objects.** The hot path is designed around plain contiguous data: flat buffers one stage writes and the next stage reads, no per-element objects, no virtual calls per light. The module tree is the one deliberate class hierarchy, because uniform polymorphism is what lets the UI render any module generically, see [Web UI](mooncore.md#web-ui). Off the hot path a proven adapter interface is fine, such as `ListSource`, the textbook data-source shape behind UITableView and Qt's `QAbstractItemModel`.

**The sub-hot path is a hot path too.** `tick20ms()` and `tick1s()` run inline on the render thread between two frames, so any code on a timer is on the hot path the moment it fires. A heavy periodic step shows as a stutter at that tick's cadence, a 1 Hz hitch for `tick1s`. Periodic work is therefore *cheap per firing* (bounded, no O(tree) serialize of unchanging data), *amortized* across ticks (drain a chunk per tick, like the preview/state resumable sender), or *gated on a real change signal* so the common case is near-zero. Never re-serialize data that doesn't change: the canonical example is the WS control `optionSets`, emitted once per list and referenced by `optionsRef` rather than re-inlined every `tick1s` (which would be a ~20 KB/s serialize spike on the render thread). The KPI tick timing is the guard; a spike at a tick's cadence is the tell.

Needs: check, test
