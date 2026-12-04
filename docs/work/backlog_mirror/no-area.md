# Backlog: No area

Generated from [the Project](https://github.com/users/MoonModules/projects/5) by `moondeck/report/project_mirror.py`: edit the cards, not this file.

## Across modules

### Coding standards: an extracted hot-path function stays inline

[Card](https://github.com/users/MoonModules/projects/5?pane=issue&itemId=300204509)

One sentence in the hot path section of docs/contributing/coding-standards.md: a function extracted from a per-light loop, to satisfy the complex-function rule, stays inline in the same header, and the target's `-O2 -S` shows no call left; where one is, `[[gnu::always_inline]]` on that helper. The section already teaches the probe ("A host benchmark ranks nothing for Xtensa"); this names the refactor as a time to run it. From the product owner, 2026-11-10, for the next commit.

### Render-path sweep: blocking-call findings (198) down

[Card](https://github.com/users/MoonModules/projects/5?pane=issue&itemId=300209744)

The code check's "blocking call on the render path" counts call sites the compiler cannot prove nonblocking: 198 on 2026-11-10. A sweep, its own change: (1) mark the leaf platform functions that provably never block (platform::freeHeap, getMacAddress, Scheduler::elapsed and their kind) MM_NONBLOCKING, which drops the unproven-but-harmless findings; (2) list what remains, the real network and file work on the render task (HttpServerModule's serveConnections, drainSends and pushStateToWebSockets in tick20ms/tick1s; Discovery's sockets in tick1s, the mDNS browse and the added-IP probe among them), and move it to its own task, as the encode worker is for drivers. From the product owner, 2026-11-10.

### The P4's parallel transpose in the BitScrambler: measure its share of a frame first (troyhacks, 2026-11-30)

[Card](https://github.com/users/MoonModules/projects/5?pane=issue&itemId=323768247)

What: the P4's parallel LED drivers (LCD/I80 and PARLIO) transpose each lane group's bits on the CPU, an 8x8 bit-matrix transpose written with the pulse slots straight into the DMA buffer; `ParallelSlots.h` names it the render loop's measured hot spot. The P4's BitScrambler (`esp_driver_bitscrambler`, also on the C5 and S31) shuffles bits on the DMA path and could do that transpose in hardware.
Why: the CPU time the transpose takes goes back to effects, most at large lane counts. Asked by troyhacks on Discord.
What it takes: first time the transpose on a P4 at a large lane count; a small share of the frame ends the card, since the S3 and the classic keep the CPU path and the P4 would carry a second path in the platform layer. Then whether a BitScrambler program produces the pulse slots as well as the bit planes, or a cheaper CPU pass remains.

### Windows host: the device key file owner-only

[Card](https://github.com/users/MoonModules/projects/5?pane=issue&itemId=328645302)

On Windows the host's device key `<data folder>.key` (src/platform/host/platform_host.cpp, makeKeyFile) is created with the folder's inherited permissions; POSIX creates it 0600. In the default %LOCALAPPDATA% that is private to the user; a shared MM_DATA_DIR on Windows exposes it to other local accounts. Fix: create it with an owner-only security descriptor (CreateFileW with SECURITY_ATTRIBUTES, D:P(A;;FA;;;OW)), verified on a Windows machine. From CodeRabbit on PR #286 (finding 19).
