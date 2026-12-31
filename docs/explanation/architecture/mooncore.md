# MoonCore

The domain-neutral runtime: the platform abstraction, the services that bridge to hardware, and how several devices behave as one system. It knows nothing about lights, which is what lets [MoonLight](moonlight.md) stay simple on top of it.

The runtime is described from the outside in: what a service is, how several devices behave as one, how a device is named, and last the platform layer every one of them calls through.

```mermaid
flowchart TB
    q{"does the module consume<br/>the light output buffer?"}
    drv["driver<br/>lives in the light domain"]
    svc["service<br/>lives here, in core"]

    q -->|"yes"| drv
    q -->|"no"| svc

    subgraph core["MoonCore · knows nothing about lights"]
        direction TB
        services["Services<br/>user-added: gyro, mic, relay"]
        system["System<br/>wired by code: identity, network"]
        multi["multi-device<br/>discovery, and a shared clock"]
    end

    plat["platform abstraction<br/>time · memory · allocExec<br/>sockets · scheduling"]
    hw["ESP32 · Teensy · host"]

    svc --> services
    services --> plat
    system --> plat
    multi --> plat
    drv -.->|"reaches hardware<br/>the same way"| plat
    plat --> hw

    classDef ask fill:#2d3561,stroke:#7b88c9,color:#fff
    classDef light fill:#4d3d1f,stroke:#c9a95f,color:#fff
    classDef neutral fill:#1f4d3d,stroke:#5fb89a,color:#fff
    classDef seam fill:#3d2d61,stroke:#a07bc9,color:#fff
    class q ask
    class drv light
    class svc,services,system,multi neutral
    class plat,hw seam
```

One question sorts every module, and it is about the data relationship rather than the connector: a DMX sender speaks over a UART and is still a driver, because it sends the rendered buffer. Everything below the seam is reached only through the platform layer, which is why the same tree runs on a board and on a laptop.

## Services

A **service** is a MoonModule (role `ModuleRole::Service`) that bridges to the outside world (hardware or network) *independently of the light pipeline*. Examples: a gyro/IMU over I²C, a microphone over I²S, a relay or GPIO toggled out, a status push to Home Assistant. Services are **domain-neutral and live in core**; the platform transport they use (I²C, UART, GPIO) is itself a domain-neutral platform primitive.

> *"Service" here means a user-added capability bridge, not the ESP32's own on-chip peripherals (LCD_CAM, SPI, PARLIO, RMT). Those on-chip blocks are how **drivers** clock data out to LEDs, reached through the [platform layer](#platform-abstraction).*

The defining line is the **data relationship, not the connector**: *does the module consume the light output buffer?* If yes it's a **driver** (ArtNet, DMX, SPI-LED all consume the buffer, differing only in transport; a DMX sender uses a UART/RS-485 transport but is a driver because it sends the rendered buffer). If no, it's a **service**.

Services are **user-add/deletable children of the `Services` container**, the core-domain twin of the light pipeline's `Effects`/`Drivers`: a top-level container holding user-added children of one role. The firmware is identical whether or not the hardware is wired. The user adds the module when they solder a gyro on and removes it later, reusing the generic child add, replace, delete and persistence machinery; `Services` declares `acceptsChildRoles("service")`. Fixed device infrastructure lives under **System** instead, wired by code rather than user-added: identity, network, the inspection tool Tasks, and the board's I2C bus. That is the System/Services split. Direction is per-module, not a role: a service may read (gyro), write (relay), or both, so one `Service` role spans the category. Each is a header-only or `.h`+`.cpp` core module under `src/core/`, reaches hardware only through a domain-neutral platform primitive (`platform::i2c*`, `platform::audioMic*`, …), and gets a spec in `docs/moonmodules/core/services.md` (enforced by `check_specs.py`). Most poll in `tick20ms` or `tick1s`. The exception is a service whose data an effect consumes *every frame*: [AudioService](../../moonmodules/core/services.md#audio) reads and analyzes its microphone on an audio task, and its `tick()` hands the effects the newest frame; a board without tasks analyzes in `tick()`, inside the render budget.

**An effect reads a service's data** through the shared-struct pull pattern from [Data exchange](moonmodule.md#data-exchange-between-modules), with no new mechanism. The service owns a small POD struct overwritten in place each poll or tick, and the consuming effect holds a `const` pointer to it. The first concrete case is audio: AudioService produces an `AudioFrame` (level + 16-band spectrum + peak) that [AudioSpectrumEffect](../../moonmodules/light/effects.md) and the other audio effects consume. It reaches the frame through a static `AudioService::latestFrame()` rather than a boot-time setter. That variation exists because an audio effect can be added through the UI *after* boot and must still find the one live mic (a setter only wired the boot instance). The active mic registers itself in `setup()` and clears the pointer in `release()`, so add/remove in any order returns either the live frame or a static silent one, never null. A service that only *displays* its readings (the gyro today) skips the consumer side entirely.

## A lossy channel drops at the source

On a lossy stream, drop at the source and let TCP pace the rest. Write only what the socket takes now, skip the frame when the previous one has not drained, report the skip to the receiver as its one honest congestion signal once the transport's turn left bytes of the previous frame (a frame that only waits for that turn is no congestion), and close only on a real error, a FIN, or a send that stands still for the channel's stall budget. Where clients share one frame the budget is short (the slow-consumer rule), as a stopped client holds the next frame from all of them.

Treating a slow socket as a fault is the trap: it converts ordinary congestion into disconnects, disconnects into re-primed state, and re-primed state into more congestion. Every give-up budget must bound *lack of progress* rather than elapsed total, or a slow-but-healthy transfer is truncated.

Needs: test

## Multi-device runtime

Four domain-neutral services let several controllers act as one installation. They're core because they hold no light-specific part; any domain spanning multiple devices uses the same four.

- **Discovery**: devices find each other by presence packets on a multicast group and the broadcast address WLED listens on. `NetworkModule` starts the mDNS responder under the device name, and each module announces its own service on it: `HttpServerModule` announces `_http._tcp` with `mm=1` and `_wled._tcp` with the MAC on the port it serves, so service browsers and MoonLightning list a board on 80 and a computer on 8080. The WLED apps and Home Assistant connect on 80 whatever the announcement says, so they reach a computer only while it serves on 80. Live.
- **Device groups**: a group made on one device is held by every member it names and edited from any of them ([DeviceGroup.h](../../../src/core/system/DeviceGroup.h), [DeviceGroupSync.h](../../../src/core/system/DeviceGroupSync.h)): the name a last-writer-wins register, the members a last-writer-wins element set, every part stamped by a hybrid logical clock ([Hlc.h](../../../src/core/util/Hlc.h)), carried as OSC on one multicast address and repeated by Trickle. A deletion wins and leaves a marker. Live.
- **Shared controls**: a group's members are replicas of one look and follow each other by membership alone ([SharedControls.h](../../../src/core/system/SharedControls.h)): a value an effects preset may set, changed on a card, a desk, the API or a script, travels by name with its value and stamp, the newest stamp winning on every member, and an effects preset travels whole, in chunks every member takes from the group's multicast and repairs on request, applying at the fleet time it carries. Only what an effects preset may set crosses. [OSC](../../moonmodules/core/services.md#osc) stays for a console or a show controller, which a group's name in its `receivers` reaches. Live.
- **Fleet clock**: one time base for every device on the network, NTP's four-timestamp exchange with the lowest live device as the reference ([FleetClock.h](../../../src/core/system/FleetClock.h), [ClockSync.h](../../../src/core/util/ClockSync.h)), so boards with the same controls render the same moment and a group's changes apply together. Live.

### Messages between devices

Each kind of message rides the protocol the textbook gives it, and only the rules on top are designed:

| Kind | Loss | Protocol |
|--|--|--|
| Streams: light, audio, video | acceptable, the latest wins | Art-Net, DDP, E1.31, the MoonLight audio sync format, each its own |
| Group state: preset, controls, clock, roles | repaired by the next send, a preset's missing chunks on request | OSC on one well-known multicast address |
| Requests: summary, flows, identify, firmware | must arrive | REST over TCP, every peer answering cross-origin |
| Discovery | acceptable | presence, ArtPoll, SSDP, mDNS |

**State, not commands.** A group's state is published as absolute values on a change and then repeated, first within 60 ms, inside the 100 ms its members wait to apply the change, so a lost packet is repaired by the next repeat and a member that joins or reboots catches up. The Control card's slots are the interface for what drives a device from outside, a desk or a console; a group shares the state itself. Applying a value twice leaves the state as it was, so a swarm needs no acknowledgements and a value costs one multicast send, a preset one per chunk. REST serves what is no state: an update, identify, reading a peer.

**No forwarding, and coalescing.** A value received from the group is applied and stays there, so no loop forms; a device's repeats carry every value its group holds, whoever wrote it, which is how a member that joins later hears a value whose writer is offline. The values are read every 20 ms, so a slider drag publishes at most 50 times a second, the latest value winning.

**Listen always, ask on demand.** Listening costs the packets that arrive anyway and stays on. Asking costs traffic: ArtPoll and SSDP probes and the REST reads of peers run only while something reads them, a Devices card open in a browser or a module that needs them, the pull model [Demand](../../../src/core/module/Demand.h) follows.

**Each device reports only itself.** A board on a switched network sees broadcast, the multicast groups it joins and its own unicast, and traffic between two others stays out of its view, so every device reports its own flows and the page merges what its peers report. **Swarm scale:** hundreds of devices share one network, so every cost grows linearly at most: a device hears one presence packet per peer a period, a group change goes out once by multicast, and the page reads peers with a bounded number of requests in flight.

What the synced clock is *for* is a domain question; the light domain's use of it (synced animation across a wall) is in [Multi-device sync](moonlight.md#multi-device-sync).

Needs: test

## Device name: one identity, every network name derives from it

A device has **one** network name, `deviceName`, and every name it presents on the network is that exact string. That covers the mDNS name (`<deviceName>.local` on a board, the instance a service browser lists on a computer), the SoftAP SSID shown as the captive portal when unprovisioned, and the DHCP hostname the router's client list shows. They are not three settings that happen to match, there is a single source and the others *read* it, so a device shows one identity everywhere and the three stay in step.

- **Sole owner: `SystemModule`.** `deviceName` is a control on `SystemModule` (default `MM-XXXX` from the MAC). It is the only place the name is stored or edited. Every consumer reads `SystemModule::deviceName()`; no other module holds a name of its own. `NetworkModule` reads it for the mDNS / AP / DHCP names; `main.cpp` reads it for the `MM_DEVICE=<name>.local` boot-serial token the [web installer](../../mooninstaller/README.md) uses to offer a clickable `.local` link, the name `platform::mdnsHostName` gives: the device name on a board, the machine's own on a computer, whose responder keeps its host name. So the name a device advertises comes from one accessor, the one place to read it.
- **Always a valid hostname.** Because all three uses are DNS/SSID names, `deviceName` must satisfy the RFC-1123 label rules (`[A-Za-z0-9-]`, no spaces, no leading/trailing hyphen). `SystemModule` enforces this at the source: it runs `mm::sanitizeHostname()` (in `core/Control.h`) on the value in `setup()` and every `tick1s()`, coercing whatever the user typed or persistence restored (`"My Living Room!"` → `"My-Living-Room"`) and falling back to the MAC-derived `MM-XXXX` if the result is empty. Sanitising *at the owner* means every consumer is correct for free, no per-consumer validation, no chance a raw name reaches mDNS. (`unit_sanitizeHostname` pins the rule.)
- **Follows a live rename.** Renaming the device re-advertises immediately, no reboot, the [live-reconfiguration](moonmodule.md#live-reconfiguration-every-change-applies-on-the-next-frame) rule applied to identity. `NetworkModule::syncMdns()` (called each `tick1s()`) compares the current name to the last-registered one and re-registers mDNS when it changed, so within a tick a board answers at `<new-name>.local` and a computer's services carry the new name at its own host name.

**A machine-facing identity that an external system binds to is never the editable name.** An MQTT topic prefix, a Home Assistant discovery `unique_id`, an API key path: anything a foreign system keys off must derive from an immutable hardware id such as the MAC or chip-id, as in `MoonLight/<last6-of-MAC>`. A live `deviceName` rename would otherwise repoint every topic silently and orphan the peer's config. The human-readable name rides a *separate*, published-but-non-identifying field (WLED, Tasmota, ESPHome, and HA discovery all anchor identity this way). `deviceName` above is the network-presentation identity (mDNS / AP / DHCP, where the name *is* the address); an external-integration identity is the opposite case and stays decoupled from it.

Needs: test

## Web UI

![UI overview](../../assets/ui/ui_overview.png)

The UI is a handful of hand-maintained files: `index.html`, `app.js`, `style.css`, plus two focused ES modules `app.js` imports (`preview3d.js` for the WebGL 3D preview, `install-picker.js` shared with the web installer). No frameworks, no build tools, no npm. Served directly by the embedded HTTP server.

The UI is **MoonModule-driven**. It contains no hard-coded knowledge of specific effects, layouts, or drivers. It queries the system for the current MoonModule tree (layers, effects, modifiers, layouts, drivers, each with their controls) and renders generically:

- Each MoonModule shows as a card with its name and declared controls.
- Controls are auto-rendered by type (slider, toggle, color picker, text input, dropdown).
- Modules can be switched (change which effect a layer uses) and linked (assign a layout to a layer).

Adding a new MoonModule with controls inside an existing container needs **zero changes** to the UI files; a new top-level card takes its place in the nav's `NAV_GROUPS`, and one a preset captures, listed in ControlModule's `kCapturable`, takes its hue in `ROLE_HUE` and its emoji in `help.js`. This extends to the tree-mutation affordances: which modules accept children (and of what role) comes from each type's `acceptsChildRoles()`, and whether a module can be deleted/replaced, or added at all, comes from its `userEditable()`: a type the user may not remove is one the firmware wires once, so the picker leaves it out and a document creates none. Both are declared on the C++ side and reported in `/api/types` + `/api/state`. The UI hardcodes no list of "which types are containers" or "which roles are editable"; a new container type or a fixed child is a one-line C++ override.

The light domain plugs into the UI at three points. **A fixed top-level tree**: Layouts, Effects and Drivers are pinned in `main.cpp`, so root reorder is disabled while child reorder works by drag-and-drop. **A binary WebSocket preview channel**, [PreviewDriver](../../moonmodules/light/drivers.md#preview), sending the lights' positions in `0x03` chunks the browser asks one at a time, plus per-frame `0x02` RGB point lists, so sparse layouts preview at their real positions. **Per-role emoji for the chip filter**, where the `ROLE_EMOJI` map in `help.js` is the single source of truth. Full UI spec: [docs/moonmodules/core/ui.md](../../moonmodules/core/ui.md).

Needs: check

## Platform abstraction

Only abstract what you need:

- **Time**: `millis()`, `micros()`. Monotonic, microsecond resolution. (`esp_timer` / `std::chrono`)
- **Memory**: `alloc(size)`, `free(ptr)`. Prefers PSRAM on ESP32, falls back to regular heap; `allocInternal(size)` where only internal RAM will do (see [Internal RAM](#internal-ram)). `freeHeap()`, `maxAllocBlock()` for diagnostics. (`heap_caps_malloc` / `std::malloc`)
- **Executable memory**: `allocExec(size)` / `freeExec(ptr, size)` allocate memory the CPU can *fetch and execute* from, and `writeExec(dst, src, len)` copies emitted machine code into it safely. Used by the MoonLive live-script engine (below) to place the native code it compiles. All the W^X and instruction-cache quirks live behind these three functions. On ESP32 that is IRAM via `MALLOC_CAP_EXEC`, with 32-bit-aligned stores and a cache sync so the core fetches fresh code. On POSIX hosts it is an `mmap` `PROT_EXEC` page, with `MAP_JIT` and a write-protect toggle on macOS-arm64. On Windows it is a `VirtualAlloc` `PAGE_EXECUTE_READWRITE` page plus `FlushInstructionCache`. (`heap_caps_malloc(MALLOC_CAP_EXEC)` / `mmap` / `VirtualAlloc`)
- **Networking**: `UdpSocket` for ArtNet send. `TcpConnection` / `TcpServer` for HTTP + WebSocket; `TcpConnection::writeSome` is a non-blocking partial write (returns bytes written, 0 = would-block) so a backpressured browser can't stall the render loop. (lwIP sockets / BSD sockets)
- **Scheduling**: `yield()` (cooperative yield to OS/RTOS), `delayMs(ms)` (blocking sleep, off-path only), `delayUs(us)` (a microsecond busy-wait, only for sub-millisecond hardware timing a driver owns, such as the WS2812 300 µs inter-frame latch in `RmtLedDriver`), and `reboot()`. General pacing uses the non-blocking `millis()` gate instead. (`vTaskDelay` / `esp_rom_delay_us` / `esp_restart` on ESP32; `std::this_thread::sleep_for` on the host, where `reboot()` starts the program again: in place by `execv`, by a new process on Windows)
- **Platform config**: `platform_config.h` per platform: compile-time constants like `hasPsram` and `hasWiFi`. Each platform provides its own version; `types.h` includes it without `#ifdef`. Core code branches on these via `if constexpr` (such as NetworkModule drops its WiFi cascade when `hasWiFi` is false), so the dead branch is removed from the binary with no `#ifdef` outside `src/platform/`.

Abstractions are added when a concrete implementation needs them, not pre-designed.

### Internal RAM

On an ESP32 internal RAM is the scarce memory. WiFi, lwIP, the task stacks and every DMA buffer need it, while a board with PSRAM has megabytes of the other kind. **Whatever can live in PSRAM does.** Internal RAM is kept for what cannot leave it:

- **What a DMA engine reads**, the LED drivers' buffers.
- **What a cache-safe interrupt reads.** PSRAM sits behind the flash cache, and a flash write on either core switches that cache off, even in the middle of an interrupt on the other core. So the interrupt's data comes from `platform::allocInternal`, and an object it reads inherits `platform::InternalRamObject`, whose `new` places it there. `ParallelLedDriver` and `MoonI80Peripheral` are the examples; the LCD-MM ring refuses to run when what its refill reads fell back to PSRAM, rather than fault at the next save.
- **The code and stacks of those paths.**

Everything else asks for PSRAM first: a module through `MoonModule`'s `operator new`, a buffer through `platform::alloc`, a plain `malloc` through `CONFIG_SPIRAM_MALLOC_ALWAYSINTERNAL=0`. WiFi, lwIP and TLS do so through their options in `esp32/sdkconfig.defaults`, where each option carries its reason.

**The floor.** `platform::internalFreeFloor()` is the internal RAM a board keeps free for WiFi, HTTP and the UI: 40 KB where the network stack queues into PSRAM, leaving internal RAM to WiFi's receive buffers, and 100 KB where the network shares internal RAM. What would take the rest respects it. LCD-MM's `ringAuto` sizes its ring by the lead the wire needs and stops at the floor, and a HUB75 frame runs one plane shallower at a time until it fits above it. The HTTP server measures its sends in the pool lwIP queues them into, PSRAM where it has it, so a slow client waits rather than draining the board. `scenario_RAM_floor` holds the floor with the UI open on the S3 and the P4.

**A board whose RAM is all internal** runs the same calls, which fall back to internal RAM. Its network buffers then share that RAM, so it holds the 100 KB floor against what would take the rest, a HUB75 frame or an update's TLS, and the send back-pressure keeps an open UI on a weak link from exhausting it. The measurements are in [performance.md](../../reference/performance.md#internal-ram).

Needs: test

### The platform boundary

**Platform boundary (hard rule).** All `#ifdef`, `#if defined`, platform-specific `#include`s, and hardware API calls live exclusively in `src/platform/`. Everything outside `src/platform/` compiles on every target without modification. Compile-time platform branching uses `if constexpr` on `platform_config.h` flags, never a preprocessor `#ifdef`. **Domain boundary.** A file in `src/core` includes nothing from `src/light`: core declares an interface, and the light domain implements and registers it.

The platform boundary is a rule of [the code check](../../reference/tests.md#check_code), at zero, and a crossing raises the count the ratchet refuses. The domain boundary is the build's: core compiles through an include root that holds no `light/`, every core header on its own. A crossing fails the test build on macOS, Linux and CI. The platform library compiles through the same root, so a platform file that includes light fails the host build too. An include path names its header from `src/` rather than through `..`, a rule of the code check, so that root is the only way in. `LightOutput` is the domain boundary's shape: the light domain's `Drivers` implements it, and the WLED shim, MQTT and MoonStats read the device shape and the palettes through it.

Needs: check

### The host platform

**One host platform, four operating systems.** macOS, Windows, Linux and Android build the same `src/platform/host/`, each a `host-<os>-<arch>` program. Android compiles it with the NDK and runs it inside a small Kotlin app (`android/`): a foreground service enters it through `main_android.cpp`, as `main_host.cpp` enters it elsewhere, and lends it Android's service discovery as its mDNS responder (`host_mdns.h`). The other three lend the system's own responder from one `platform_host_mdns_<system>.cpp` each: dns_sd on macOS, `DnsServiceRegister` on Windows, avahi-daemon through Avahi's client library on Linux, opened at runtime so a box lacking Avahi runs unannounced and the Network card names the reason. Each difference Bionic forces is a guard on `__ANDROID__` beside the `__APPLE__` and `_WIN32` ones, carrying its reason; the steps are [Running MoonLight on Android](../../reference/installing-on-android.md).

**A host updates itself as a board does**, through the same routes, Firmware card and release assets: the new program lands beside the running one, vetted as a program for this system and processor, and a restart runs it with the old kept as `MoonLight.prev` ([platform_host_update.cpp](../../../src/platform/host/platform_host_update.cpp)). A container is its host's to replace, and a program in a folder it cannot write is installed by hand; `/api/system`'s `update` says which as `self`, `container` or `manual`. The Linux service's rollback: [the service](../../reference/installing-on-linux.md#the-service).

**The host build runs everything (hard rule).** Every module, effect and driver in the repo
links and runs on the host, the platform layer has no silicon behind the call. Where a peripheral is absent the host *emulates* it rather than declaring itself incapable: the parallel WS2812 buses are backed by heap buffers, `lcdLanes` / `parlioLanes` / `rmtTxChannels` report a real chip's counts, and `hasLcdCam` is true. Code excluded from the host binary is code that cannot be unit-tested and cannot be seen by any AST-based check. It only ever runs where it is hardest to debug, which is what the LED drivers were until they were linked here.

A capability flag therefore answers *"can this build exercise the path?"*, not *"is this real hardware?"*. Where a flag must mean the latter (`hasLcdCam` gating the pin expander), that is a deliberate, commented exception. Timing, wire protocol and pin state are NOT emulated: they need silicon, and faking them would let a self-test report on hardware it never touched.

Needs: test
