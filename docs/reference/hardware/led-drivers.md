# Choosing and wiring an LED driver

Addressable LEDs (WS2812B, SK6812, WS2811) go out through one of two drivers: [RMT LED](../../moonmodules/light/drivers.md#rmtled) for a few strands, and [Parallel LED](../../moonmodules/light/drivers.md#parallelled) for many. Both read the same shared buffer, so switching between them, or between Parallel LED's peripherals, is a change on the Drivers card with no reflash. The steps to add one, set its pins, count and brightness and test the wire are the process [Set up a driver or service for the hardware](../../moonwalk.md#driver-setup); the reference behind them follows.

**A light is one addressable pixel**: one set of color channels the driver writes, however many LED dies share it. A COB strip with 800 dies a meter and one chip for every 25 is 32 lights a meter, so `count`, the layout and the current budget count 32, and `lightCurrent` is one segment's draw with every LED at full.

## Which one

| Want | Use |
|---|---|
| A few strands, any ESP32 | **RMT LED**, the simple default |
| Many strands, up to 16 | Parallel LED on **`LCD-IDF`** (or `I2S-IDF` on the classic ESP32), the proven scale path |
| Up to 16 strands on a **P4** or **S31** | Parallel LED on **`Parlio`**, which needs no clock pin |
| More strands than you have GPIOs, through a 74HCT595 expander, bounded by the strand count rather than one DMA buffer | Parallel LED on **`LCD-MM`** |
| Up to 16 strands on a **Teensy 4.1** | Parallel LED on **`GPIO-DMA`**, the one peripheral there |
| A few strands with RAM to spare, immune to interrupt delays | Parallel LED on **`SPI`**, 72 bytes of internal RAM per light row across the strands, where RMT takes 3 a light |

Start with `LCD-IDF`. Choose `LCD-MM` when you hit that limit. It drives the same pins the same way, and with the expander streams the frame through a ring instead of holding it whole.

## Where each one runs

Which chip has which output, with the strand count per peripheral: [Light outputs per platform](light-outputs.md).

RMT LED cannot drive an expander: each channel emits its own self-timed stream with no clock line, and a '595 needs a shift clock.

## Several drivers side by side

Any mix of drivers runs at once on different pins. RMT LED drivers share the chip's RMT channels, one a strand, and split its transmit memory over every strand on the board, again on every change of strands, so a status LED and a strip each get their share; a strand past the channels names its pin. Parallel LED on `SPI` takes the next free SPI host. A peripheral the chip has one of (LCD_CAM, I2S, Parlio, or the MIPI PHY behind DSI and HDMI) serves one driver: a second idles with "peripheral already in use by another driver" and starts once the first is turned off, in the same change.

## Two limits

A strand holds at most **2,048 lights**, on every peripheral. On the classic ESP32 the `I2S-IDF` DMA cannot reach PSRAM, so the whole frame must also fit internal RAM. Past either limit the driver idles with a status rather than crashing.

A frame takes the longest strand's wire time, about 30 µs a light, whatever the lane count: 256 lights a strand is about 7.5 ms and 1,024 about 30 ms. More strands of fewer lights is how a wall gets its frame rate, and `frameTime` on the card reports that floor.

## Lane, pin, strand

A lane is one bus data line, a strand is one chain of LEDs. Wired directly, one pin is one lane is one strand. Through an expander, each data pin feeds one '595 and fans out to 8 strands, so 8 data pins reach the driver's ceiling of 64 strands.

## Wiring a 74HCT595 pin expander

On an S3, P4 or S31 with `LCD-IDF` or `LCD-MM` as the `peripheral`, `pinExpander` on and `latchPin` set, each data pin drives one register and its 8 outputs drive 8 strands.

A rig costs its data pins plus two GPIOs: the shift clock on `clockPin` and the latch on `latchPin`, shared by every register. The clock is the peripheral's own pixel clock and costs no DMA bytes; the latch rides as a bit in every bus word.

The expander buys pins, not memory: the register is serial-in, so the DMA frame grows eightfold, about 1.1 KB per light. `LCD-IDF` holds the whole frame, which past about 96 lights per strand falls to PSRAM too slow for the expander's clock. `LCD-MM` streams the frame and drives 128 reliably.

## Sizing the LCD-MM ring

`LCD-MM` streams the frame through a ring of small buffers in internal RAM, refilled from an interrupt as the wire drains each one. The refill encodes faster than the wire drains, so the ring only absorbs the moments the interrupt is held off, up to about 1.1 ms. What prevents a lost frame is the ring's lead over the wire in rows, not its number of buffers. On a 3,840-light expander rig, 45 rows ran clean and 40 lost frames.

`ringAuto` cuts the ring into 3-row buffers and takes enough for 54 rows of lead. It stops at the internal RAM floor (40 KB on a board whose network uses PSRAM, 100 KB elsewhere), and the status says when that cuts it short. With it off, `ringRows` and `ringBufs` are yours to set, at about 600 bytes a row on an 8-pin expander.

`ringSnapshot` copies each frame into internal RAM before the ring sends it, 3 bytes per RGB light (11.5 KB for 3,840 lights). Off, the ring reads the live frame, and refuses where that frame is in PSRAM. A flash save on the other core switches PSRAM off in the middle of a refill.

`ringDbg` shows the ring's counters once a second. `ab` and `ml` say whether the depth holds.

| Field | Meaning |
|---|---|
| `sn`, `lv` | where the snapshot and the live frame live: `I` internal RAM, `P` PSRAM |
| `sl/bf` | slices per frame, over buffers |
| `co`, `cr` | refills deferred while the flash cache was off, and their longest run |
| `ab` | stalls abandoned, each a lost frame: 0 on a healthy ring |
| `dn`, `ld` | frames done, and the last drain |
| `lt` | slices refilled after their drain began; the lead prevents it, so it stays 0 even while frames are lost |
| `tx` | the frame's wire time, in µs |
| `ipb`, `ci` | DMA items per buffer, and consumed |
| `tn`, `de` | the chain terminator, and descriptor errors |
| `enc`, `ea` | the slowest and the average refill, in µs |
| `sg`, `se` | gather and emit cycles per row |
| `tw`, `ts`, `tp` | the tick's wait, snapshot and prime, in µs |
| `gap@` | the longest gap between refills within a frame in µs, and the slice it ended at |
| `ml` | the fewest slices the refill stayed ahead of the drain |
| `c` | the core the refill runs on |

## Testing the wire with the loopback

`loopbackTest` (every peripheral but SPI, which has no bus self-test and says so in the status field; its intrusive loopback still works) sends a known pattern out of a strand and reads it back through a jumper to `loopbackRxPin`, with its verdict in the status field. A `PASS` means the chip and the peripheral are clean, so flicker that remains is [signal integrity](../troubleshooting.md#stray-pixels-or-wrong-colors-on-lights-that-should-be-off).

Wired directly, jumper a data GPIO straight to `loopbackRxPin`.

Through a '595, the data GPIO carries the serial stream rather than pixel data, so the jumper comes from a register **output**. Strand S sits on data pin S / 8's register at position S % 8. A '595 shifts MSB first, so the strand appears on output Q(7 - S % 8), and strand 0 is Q7. Set `loopbackStrand` to the strand you tapped, or walk it from 0 upward until the test passes. No continuity check runs in shift mode, so a mis-wired jumper shows as a bit failure rather than "jumper not detected".

!!! warning "The '595 runs at 5 V"
    An ESP32 GPIO is not 5 V tolerant, and a 5 V signal can damage it. Put a level shifter or a divider between the register output and the GPIO: 1 kOhm from the output to the GPIO, 2 kOhm from the GPIO to ground.

## Timing for 12 V WS2811

RMT LED's `timing` defaults to 800 kHz, which most strips take. A 12 V WS2811 in low-speed mode needs `400kHz WS2811`; `custom` exposes the three bit timings for anything else.
