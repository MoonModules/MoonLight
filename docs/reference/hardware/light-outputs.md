# Light outputs per platform

Every way MoonLight gets light out of a device, on every platform it runs on. The matrix says what exists where; the tables below say what each output drives, how MoonLight uses it and where it stops. The pages linked in each row hold the wiring and the measurements.

## What runs where

| Output | ESP32 classic | S3 | C3 | P4 | S31 | Teensy 4.1 | Pi 5 | Pi 3/4 | Linux | macOS | Windows | Android |
|---|---|---|---|---|---|---|---|---|---|---|---|---|
| RMT (strands) | 8 | 4 | 2 | 4 | 4 | | | | | | | |
| LEDC PWM (bulbs, analog strips) | 16 | 8 | 6 | 8 | 8 | | | | | | | |
| Parallel strands `I2S-IDF` | 16 | | | | | | | | | | | |
| Parallel strands `LCD-IDF`, `LCD-MM` | | 16 | | 16 | 16 | | | | | | | |
| Parallel strands `Parlio` | | | | 16 | 16 | | | | | | | |
| Parallel strands `SPI` | 4 | 8 | | 8 | 8 | | | | | | | |
| Parallel strands `GPIO-DMA` | | | | | | 16 | | | | | | |
| HUB75 panels | | LCD_CAM | | LCD_CAM, Parlio | LCD_CAM, Parlio | | PIO | GPIO | | | | |
| Receiving cards (raw Ethernet) | | yes¹ | | yes | yes | | yes | yes | yes | yes | yes | |
| HDMI | | | | yes | | | yes | yes | yes | window | window | |
| HLS, RTSP | | | | yes | | | yes | yes | yes | yes | yes | |
| NDI | | | | | | | yes | yes | yes | yes | yes | |
| Art-Net, sACN, DDP, Hue, preview | yes | yes | yes | yes | yes | yes² | yes | yes | yes | yes | yes | yes |

Numbers are strands or channels. ¹ The `esp32s3-qspi`, `esp32s3-opi` and `esp32s3-opi-oflash` firmwares, through a W5500. ² Hue has no HTTP client behind it on the Teensy yet. A Pi runs the Linux build, so everything in the Linux column holds there too. On a computer the strand and PWM drivers are previews in developer mode.

DMX fixtures go through an Art-Net or sACN node, and a Pi reaches WS2812 strands over the network.

## Strands: WS2812, SK6812, WS2811

| Output | How MoonLight uses it | Where it stops |
|---|---|---|
| **RMT** ([RMT LED](../../moonmodules/light/drivers.md#rmtled)) | The simple default for a few strands and the only strand output on a C3: one self-timed strand per channel, the refill in MoonLight's own high-priority interrupt on the classic, the S2 and the C3 | Internal RAM only; no expander (no clock line); on the classic the IR receiver shares the 8 channels, so one memory block stays back |
| **`I2S-IDF`** | Parallel strands on the classic ESP32, esp_lcd on I2S instance 1, leaving instance 0 for a PDM microphone | The frame fits the largest internal block less 16 KB; no expander |
| **`LCD-IDF`** | The reference and scale path on LCD_CAM: esp_lcd owns the DMA, a whole frame per transfer, double buffered | One contiguous block per frame; through an expander about 96 lights a strand |
| **`LCD-MM`** | MoonLight's own GDMA chain on the shared LCD_CAM core; with a '595 expander it streams through a ring of small internal buffers, so a frame is bounded by the strand count rather than one block | Single buffered; the ring runs only with the expander |
| **`Parlio`** | The parallel unit of the P4 and the S31: no clock pin, the frame from PSRAM, double buffered | 65,535 bytes a transfer, about 897 lights a lane at 8 lanes |
| **`SPI`** | One to four strands per host, or eight on an octal host, immune to interrupt delays | Internal RAM only, 72 bytes a light row; not built on the C3 |
| **`GPIO-DMA`** (Teensy) | A timer paces one eDMA channel writing slots into the GPIO port: 16 lanes on fixed pins | One buffer, no expander; the frame bounded by heap |

Every strand output holds at most 2,048 lights a strand. Choosing and wiring: [LED drivers](led-drivers.md).

## Panels and fixtures

| Output | How MoonLight uses it | Where it stops |
|---|---|---|
| **LEDC PWM** ([PWM Light](../../moonmodules/light/drivers.md#pwm-light)) | Bulbs and analog strips: one timer per driver, one channel per pin, 11 to 16 bits | The channel count per chip in the matrix |
| **HUB75 on LCD_CAM** | One circular DMA chain on the shared LCD_CAM core scans the frame forever with no CPU; up to 8 bits | The frame in internal RAM, one frame buffer |
| **HUB75 on Parlio** | The unit loops the frame itself | 65,535 bytes, so a large wall is an LCD_CAM job; up to 6 bits |
| **HUB75 on a Pi 5 (PIO)** | MoonLight's own RP1 PIO engine clocks three lanes | Group access to `/dev/pio0`, a supported kernel |
| **HUB75 on a Pi 3/4 (GPIO)** | A realtime CPU loop with the PWM block timing OE | `/dev/mem` rights and realtime priority |
| **Receiving cards** ([Panel Card](../../moonmodules/light/drivers.md#panelcard)) | Raw Ethernet frames to ColorLight cards: `esp_eth` on a board, AF_PACKET on Linux, BPF on macOS, Npcap on Windows | Gigabit for a big wall (only the S31 among boards); about 60 fps on most cards |
| **Art-Net, sACN, DDP** ([Network Send](../../moonmodules/light/drivers.md#networksend)) | UDP to controllers and DMX nodes, paced from a task | 50 fps cap by default |
| **Hue** | HTTP to a bridge | 32 bulbs, one command per 500 ms |

HUB75 details: [HUB75 panels](hub75-panels.md). Receiving cards: [Panel cards](panel-cards.md).

## Screens and streams

| Output | How MoonLight uses it | Where it stops |
|---|---|---|
| **HDMI** | The P4 through MIPI-DSI and an LT8912B; DRM/KMS on Linux; a full-screen window on macOS and Windows | Linux needs the `video` group and a free screen |
| **HLS, RTSP** | The P4's H.264 block; `ffmpeg` on a computer | One encoder, so they exclude each other; RTSP one viewer |
| **NDI** | The NDI runtime, loaded when present | Computers only |
| **Preview** | A point list to the browser over its own WebSocket, while someone watches | |

Players and encoders per system: [Watching the output](../watching-the-output.md).
