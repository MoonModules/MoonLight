# Plan: a live sound-reactive show on a projection dome

Plan of 2026-12-16, a Feature, for approval. **Goal: MoonLight plays sound-reactive effects live on a projection dome, the picture following the music with no delay an audience notices.**

## What is known

- **The venue**: a 23 m dome, an Evans & Sutherland ESX system, and five Christie D4K40 RGB laser projectors (4096×2160 each) blended into one picture. ESX warps and blends for the five projectors itself and carries ESXLive, a real-time engine for live events ([InPark](https://www.inparkmagazine.com/omniversum-esx/), [E&S](https://es.com/news/installations/5944), [AV Interactive](https://avinteractive.com/markets/cinema/es-installs-esx-giant-dome-cinema-at-omniversum-22-09-2020)).
- **Fulldome content is a domemaster**: a square fisheye picture whose inscribed circle is the dome, the zenith at its center and the horizon at its edge, typically 4096×4096 and up to 8192×8192. The circle is π/4 of the square, the corners stay dark.
- **Unpublished, so asked of the venue (step 2)**: which live inputs ESX takes, at what resolution and frame rate; whether it places a flat live picture on the dome or takes only a domemaster; and the delay from its input to the projectors. Cosm, which now sells the same maker's Digistar, promises "video input up to 8K, low latency" with no number ([Cosm](https://tech.cosm.com/digistar/flexible-immersive-programming)); Christie publishes no input lag for the D4K40 ([datasheet](https://christiedigital.com:443/globalassets/resources/public/christie-d4k40-rgb-datasheet.pdf)). Live sets in a dome assume a domemaster input ([FulldomeFever](https://fulldomefever.com/live/index.html)).
- **The delay budget**: an audience notices a picture later than its sound past about 45 ms ([ITU-R BT.1359](https://www.itu.int/rec/R-REC-BT.1359)), three frames at 60 fps, for the whole chain. Reported elsewhere, not measured here: an SDI capture card about 60 ms ([Resolume forum](https://resolume.com/forum/viewtopic.php?t=20608)), NDI about 90 ms and unsteady ([vMix forum](https://forums.vmix.com/posts/t23882-NDI-Latency-and-Adjustments)), NDI|HX 80 to 200 ms ([Datavideo](https://datavideo.com/global/article/650/ndi-hx-12g-sdi-and-hdmi-streaming-and-cable-infrastructure-planning)). So the live path is a cable, HDMI or SDI, into the venue's capture; NDI, RTSP and HLS stay out.

## What exists

- **Sound in on a computer**: the host's audio input ([platform_host_audio.cpp](../../src/platform/host/platform_host_audio.cpp)) feeds `AudioService`, whose `onset`, bands and beat the sound-reactive effects read ([BeatRipplesEffect](../../src/light/effects/BeatRipplesEffect.h), [PulseEffect](../../src/light/effects/PulseEffect.h), [RadialSpectrumEffect](../../src/light/effects/RadialSpectrumEffect.h)).
- **Picture out on a computer**: [HdmiDriver](../../src/light/drivers/HdmiDriver.h) shows the layer on a Mac or PC display output, scaled to the screen by the OS ([HDMI scaled by the display controller](Plan-20261123%20-%20HDMI%20scaled%20by%20the%20display%20controller.md), step 4); a capture input sees it as any monitor would.
- **The identity fast path**: a plain grid needs no mapping table ([MappingLUT](../../src/light/layers/MappingLUT.h)), and a mapped layout costs one table lookup a light a frame, the table built once.
- **The light count**: 32-bit on a computer, while GridLayout caps its size at 3840 by 2160, so a square grid reaches 2160×2160 and a 4096×4096 domemaster needs the cap raised. On the CPU every light costs its effect's work each frame, so the grid is the lever (step 1).

## End state

- A computer with MoonLight, sound in from the venue's mixer, HDMI or SDI out into ESX's live input at 60 fps.
- A grid sized to the render rate, scaled up by the output to the input's resolution.
- The picture on the dome in the form ESX takes: a flat picture ESX places, or a domemaster MoonLight draws (step 4).
- The whole chain's delay measured on site and inside the budget.

## The routes

Three ways to the dome's live input, chosen at the rehearsal (step 5) on the venue's answers and the measured delay:

| Route | The chain | Gains | Costs |
|--|--|--|--|
| **MoonLight alone** | MoonLight → HDMI or SDI → ESX | One program, the shortest chain, MoonLight's own effects | About 1024² live on the CPU until the [GPU plan](Plan-20261123%20-%20Effects%20on%20the%20GPU.md); the domemaster from step 4 |
| **MoonLight into Resolume** | MoonLight → NDI on the same computer → Resolume Arena → HDMI or SDI → ESX | Resolume makes the domemaster on the GPU and warps it; MoonLight's effects stay the content | NDI's delay inside the 45 ms budget, measured by the clap test; a second program and its license |
| **Resolume alone** | Resolume Arena → HDMI or SDI → ESX | A 4096×4096 domemaster at 60 fps today, circular clips, sound reaction from its own FFT | MoonLight's effects leave the show; the reference that MoonLight's route is held against |

Resolume renders on the GPU, sells circular domemaster footage and maps its output onto surfaces; fulldome VJs add [Blendy Dome VJ](https://blendydomevj.com/?p=2) for the fisheye and the blend. Resolume documents no dome workflow of its own; forum users report dome gigs with it ([one output dome](https://resolume.com/forum/viewtopic.php?p=45290), [a planetarium mapped in Arena](https://resolume.com/forum/viewtopic.php?p=69222), [domemaster experience](https://www.resolume.com/forum/viewtopic.php?p=84578)). MoonLight sends no Syphon, only [NDI](../../src/light/drivers/NdiDriver.h), so the middle route crosses NDI even on one computer.

## Sensors beyond sound

The show reads more than the music: how the band moves, and what the audience does with a gamepad in their hands. Both enter the way the [input mapping plan](Plan-20260901%20-%20Input%20mapping%20and%20scripted%20sensors.md#two-paths-into-the-light-domain-not-one) lays down for every sensor, two paths from one service:

- **A stream** an effect reads every frame, a published frame pulled the way effects pull `AudioService`'s `AudioFrame`: a distance, a depth image, a pad's stick.
- **Events** through the `InputMapping` rows onto the Control card or any control: a threshold crossed, a button pressed.

**The band's movement.** Sensors by what they see, each a service publishing its frame:

| Sensor | Sees | Seam | Where it stands |
|--|--|--|--|
| IMU (MPU6050) on a drumstick, a guitar's headstock or a dancer | Swing, tilt, a hit's force | I2C on a small board on the performer, its frame sent over WiFi | Input mapping plan, step 4; the frame between devices is that plan's open network analysis |
| ToF zone grid (VL53L8CX) | An 8×8 depth image up to about 4 m: where a performer stands and moves | I2C or SPI | Input mapping plan, step 4b |
| mmWave radar (LD2450) | Up to three people's positions on the stage, through smoke and in the dark | UART, a seam no step builds yet | New |
| A camera on the computer | Motion in the picture by frame differencing, the textbook measure of activity | The computer's video in | New; [the video in plan](Plan-20261024%20-%20Video%20in%2C%20LED%20walls%20out.md)'s capture |
| PIR (HC-SR501) | Someone is there | GPIO level | Shipped, input mapping plan step 6 |

**The audience's gamepads.** An 8BitDo Zero 2 is a keychain-sized Bluetooth gamepad, a D-pad and eight buttons, that pairs with a computer as a standard gamepad. The show runs on a computer, so the [gamepad plan](Plan-20261001%20-%20Gamepads%20and%20MIDI%20desks.md)'s browser source on the desktop app's `localhost` page reaches the pads with no workaround: the W3C Gamepad API, Bluetooth paired with the Mac. That plan maps a pad onto Control card rows, one person at a time per control (`PlayerSeat`). An audience is many pads at once, so the pads also publish a frame, every connected pad's buttons and axes by pad index, which an effect reads to give each pad its own sprite, region or color on the dome. How many pads one computer holds is measured, not assumed: macOS's Bluetooth and the browser's pad slots each set a limit.

**Sensors as modulation sources.** With the modulation matrix in the [backlog](#backlog), a sensor's value is one more source beside an audio band, the beat and an LFO, so any control of any effect follows a drummer's swing or the crowd's pads without code in the effect.

## Steps

1. ✅ **The render rate on the Mac (2026-12-16).** An Apple M2 (4 performance and 4 efficiency cores, 8 GB), build 8.1.0-dev.2, one layer on an identity grid, every core rendering, the audio service's simulated music, preview off, HdmiDriver on with no monitor. The frame rate, with the Effects time beside it, as the median of eight readings:

    | Grid | Lights | Pulse | BeatRipples | RadialSpectrum |
    |--|--|--|--|--|
    | 1024×1024 | 1.0M | 70 fps, 14.0 ms | 133 fps, 7.4 ms | 362 fps, 2.7 ms |
    | 2048×2048 | 4.2M | 16 fps, 59 ms | 30 fps, 33 ms | 74 fps, 10.8 ms |
    | 3840×2160 | 8.3M | 8 fps, 115 ms | 14 fps, 68 ms | 39 fps, 19 ms |

    The cost is linear in the lights: about 14 ns a light a frame for Pulse, 7 to 8 for BeatRipples, 2.5 for RadialSpectrum, so 60 fps holds up to about 1100², 1450² and 2500². Every effect holds 1024×1024, the stop rule's floor, so the live show runs on the CPU at that grid scaled up; 4096×4096 at 60 fps needs 2 to 14 times this, the [GPU plan](Plan-20261123%20-%20Effects%20on%20the%20GPU.md)'s, not a faster CPU. Scaling to a 4K output, measured the same day with BeatRipples on an LG monitor taken over at 3840×2160 60 Hz, against HdmiDriver off:

    | Grid | Render fps, off → on | HdmiDriver tick | MoonLight's CPU, off → on |
    |--|--|--|--|
    | 1024×1024 | 141 → 135 | 1.4 ms | 140% → 267% |
    | 2048×2048 | 30.5 → 28.5 | 16.9 ms | 172% → 288% |

    The scaler costs about 1.2 of the M2's cores at either grid, as its work follows the screen, and takes little from the render while cores are free. It runs on the CPU until the [HDMI plan](Plan-20261123%20-%20HDMI%20scaled%20by%20the%20display%20controller.md)'s step 4 hands it to the window server. The picture on the screen looked smooth at both grids (product owner). Open: why the tick grows twelvefold for four times the lights.
2. ⏳ **The venue's answers** (product owner): the live inputs with their resolution and frame rate, flat or domemaster, ESX's input-to-projector delay, whether visiting VJs have fed ESX from Resolume, and a rehearsal slot. They decide step 4 and the cable.
3. ⏳ **MoonLight's own delay, measured at home**, and with Resolume behind NDI for the middle route. The clap test: an effect that lights the whole layer on `onset`, a clap in front of the microphone, a phone filming hands and screen together at 240 fps; the frames between clap and flash are MoonLight's share, sound in to HDMI out. An existing effect that flashes the whole layer serves; otherwise a small one. Stop rule: within one frame at 60 fps above the display's own lag, else the frame's path from `AudioService` to the output is examined.
4. ⏳ **The domemaster layout**, only when step 2 says ESX takes a domemaster and a plain grid on the dome does not look right. The textbook remap: a logical grid in azimuth by elevation, each domemaster pixel taking the light at its angle by the azimuthal equidistant projection, the corners outside the circle unmapped. Effects then wrap around the horizon without a seam, and one table built at mapping time is the whole cost. A plain grid sent as the domemaster is tried first, at the rehearsal, since radial effects already read as a dome.
5. ⏳ **The rehearsal on the dome** (product owner, on site): the clap test over the whole chain, the picture judged by eye, the route, the grid and the effects chosen for the show.
6. ⏳ **Audience gamepads on the Mac.** Two 8BitDo Zero 2 pads paired with the Mac, read through the gamepad plan's browser source on `localhost`, published as a frame by pad index; an effect gives each pad its own sprite on the dome picture. Then the count: pads added until one drops or lags, the limit recorded with what set it.
7. ⏳ **One band-motion sensor in the show.** The first sensor whose seam the input mapping plan has built (the IMU, step 4), its frame read by an effect and a threshold driving a control, both on the dome picture; the ToF grid, the radar and the camera follow as their seams land.
8. ⏳ **Sensors as modulation sources**, once the modulation matrix is built: a sensor value and a pad's axis selectable as sources beside the audio's.
9. ⏳ **Document**: projecting on a dome, the cable, the grid, the delay measured, on the page that owns showing the output as video ([watching the output](../reference/watching-the-output.md)), and the render rates in [performance](../reference/performance.md).

## Backlog

- 4096×4096 at 60 fps live, which needs the [GPU plan](Plan-20261123%20-%20Effects%20on%20the%20GPU.md) and GridLayout's size cap raised past 3840 by 2160.
- SDI out from a computer, through a capture-and-playback card, when the venue takes SDI only.
- A recorded show: the same effects rendered to a domemaster file the venue plays as a film, for a performance without a live link.

The standards of live video on projection displays, checked against eight programs on 2026-12-16 (Resolume Arena, VDMX, TouchDesigner, MadMapper, Millumin, disguise, Pixera, Watchout, from their documentation): a construct is **industry standard** when most of them implement it or it is a published specification they share, **common** when several do. These make MoonLight suited to domes and projection beyond this show:

- **Shader effects in ISF**, common and a published specification. The [Interactive Shader Format](https://isf.video/) is a GLSL fragment shader with a JSON header declaring its inputs, their types and ranges; VDMX and Millumin read it natively, MadMapper, Resolume and TouchDesigner in part or through an add-on, and the media servers list none ([integrations](https://isf.video/integrations/)). Its inputs map onto MoonLight's controls one to one, so an ISF shader becomes an effect with its controls generated. The interface of the [GPU plan](Plan-20261123%20-%20Effects%20on%20the%20GPU.md)'s shader effect.
- **Mesh warping and soft-edge blending**, industry standard (seven of eight). Each projector's picture drawn through a warp mesh onto its part of the surface, with a gamma-corrected ramp where two overlap; for domes and walls whose venue has no media server doing it, on the GPU. Camera calibration is common at the media-server tier and reads a calibration vendor's files (VIOSO, Scalable Display) rather than solving its own. A fisheye or dome mode of its own is found only in disguise and TouchDesigner, so step 4's domemaster rests on the fulldome format, not on the tools.
- **GPU texture sharing on one computer and NDI**, industry standard: NDI in all eight, Syphon or Spout in seven. [Syphon](https://syphon.github.io/) on macOS and [Spout](https://spout.zeal.co/) on Windows share frames between programs without a copy through the CPU or a network stack. [NdiDriver](../../src/light/drivers/NdiDriver.h) chose NDI for crossing machines with a latency difference "far below one frame" at LED-wall pixel counts; at domemaster sizes on one computer the difference is the frame, so both stand beside NDI.
- **Modulation of any control**, industry standard in the live tools: Resolume, VDMX, TouchDesigner and disguise let any parameter follow an audio band, the tempo or another source, system-wide rather than per effect. The modulation matrix, the synthesizer's textbook construct: any control follows a source, an audio band, the beat, an envelope or an LFO, with a depth. A core construct every effect gains without code of its own, where [SwirlEffect](../../src/light/effects/SwirlEffect.h) carries its own three modulation slots today; Swirl's then move onto it.
- **GPU-decoded video playback in HAP**, industry standard (seven of eight, an open specification). The [HAP codec](https://hap.video/) stores frames as GPU texture compression, so a 4K domemaster loops with the CPU idle. With the [video in plan](Plan-20261024%20-%20Video%20in%2C%20LED%20walls%20out.md).
- **Timecode, LTC and MIDI timecode**, industry standard (all eight): a show's picture locked to the music's playback and to the other departments' systems. Ableton Link, the open protocol music and video programs on one network share tempo and beat phase with, is common (the four live tools, none of the media servers).
- **A timeline with a cue list and transitions between cues**, industry standard outside Resolume: a show as an ordered list of looks, each with its fade, fired by hand, by timecode or by OSC.

Industry standard and already in MoonLight: OSC control, DMX and Art-Net out, and video in from a capture device.

## What it removes

Nothing yet: it uses the drivers, the audio input and the mapping that exist. Step 4 adds one layout, and only when the dome asks for it.
