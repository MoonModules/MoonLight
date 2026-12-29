# Plan: effects on the GPU

Plan of 2026-11-23, a Feature, for discussion. **Goal: a 1080p screen at full frame rate from a Linux board or a computer**, by computing a big layer's pixels where pixels are computed fastest.

## What exists

- **Every effect runs on the CPU, light by light**, the design that suits an ESP32 and tens of thousands of lights. Measured on a NanoPi R3S on 2026-11-23: 1920×1080 at 4 fps, 1280×720 at 10, 640×360 at 38, each one layer; about 120 ns a light a frame on one A55 core.
- **The boards MoonLight runs on carry GPUs**, each with a Mesa driver on Linux:

  | Board | GPU | Mesa driver | API |
  |--|--|--|--|
  | Pi 1 to 3, Zero 2 | VideoCore IV | vc4 | OpenGL ES 2.0 |
  | Pi 4 | VideoCore VI | v3d | OpenGL ES 3.1, Vulkan |
  | Pi 5 | VideoCore VII | v3d | OpenGL ES 3.1, Vulkan |
  | NanoPi R3S (RK3566), R5S (RK3568) | Mali-G52 | Panfrost | OpenGL ES 3.1 or newer, Vulkan in newer Mesa |
  | NanoPi R28S (RK3528) | Mali-450 | Lima | OpenGL ES 2.0 |
  | NanoPC-T4 (RK3399) | Mali-T860 MP4 | Panfrost | OpenGL ES 3.1 |

  Intel and AMD mini PCs and every Mac and Windows PC carry one too, which ANGLE reaches as OpenGL ES over Metal on macOS and Direct3D on Windows (step 2), so one shader source runs on all of them. Their CPUs already render on every core, through the render workers ([Parallelism](../explanation/architecture/moonmodule.md#parallelism)). projectM, which belrik's milk-ddp streams into MoonLight over DDP, renders Milkdrop presets on them at 60 fps, 128×128 on 40% of one NanoPi core.
- **An ESP32 has no shader GPU**; the P4's PPA is a 2D blitter. This plan is for the host platform alone.

## End state

- A **shader effect**: a fragment shader in GLSL ES runs once per light of its layer on the GPU, given the time, the layer's size, the audio frame's bands and the beat as uniforms, the shader world's textbook interface (Shadertoy's), so a shader written there ports with its uniforms renamed.
- The result reaches the layer like any effect's, so modifiers, the composite and every driver work as they do; a layer shown on HDMI alone can skip reading it back.
- Off-screen and without a desktop: EGL with GBM on Linux, as kmscube does, so a headless board renders on its GPU.

## Steps

1. ⏳ **A spike on the R3S**: EGL and GBM, no X, a plasma shader into a 1920×1080 texture, read back with `glReadPixels`; measure the frame rate and the readback's share. It decides whether readback is cheap enough for every driver or HDMI wants the direct path.
2. ⏳ **The platform seam**: `platform::gpu` opens a context and runs a fragment shader into a buffer the size of a layer; Linux through EGL, macOS and Windows through ANGLE's OpenGL ES; a board without one reports it and the effect shows its status.
3. ⏳ **ShaderEffect**: the shader source as a control or a file, the uniforms filled each frame, the output read into the layer. A unit test runs a constant-color shader on the host and checks the layer.
4. ⏳ **The direct path to HDMI**: a layer that only HDMI shows renders into the scanout buffer of HDMI scaled by the display controller, no readback.
5. ⏳ **A first catalog**: a handful of effects as shaders (plasma, noise, a tunnel), side by side with their CPU versions on the R3S, and the shader page in the docs.
6. ⏳ **One window for every desktop (added 2026-11-24).** The HDMI output shows through a window on Windows and macOS, each in its own platform code, and straight through the kernel on a Linux console; a Linux machine running a desktop has neither, since the desktop holds the display. The surface step 2 opens on a desktop is a window on all three, so the HDMI output takes that one: a Linux desktop gets its picture, with the same second-display rule and `ownScreen` switch, and the two window implementations of `platform_host_hdmi.cpp` and `platform_host_hdmi_mac.mm` come out.

## Dependencies

Noted 2026-12-28. No other plan waits for this one, and step 1's spike and step 6's window stand alone.

- **[The effect set](Plan-20261129%20-%20The%20effect%20set.md) gives the interface of steps 2, 3 and 5.** Its `light()` effect, a color from a light's position and time, is a fragment shader's shape, so the catalog of step 5 is its `light()` effects. A shader effect is a region effect: its uniforms carry the canvas's origin and whole extent (step 1 of [Core light](Plan-20261229%20-%20Core%20light,%20one%20picture%20on%20every%20light.md)) and the fleet time, so a screen in a SuperSync wall shows its part. Its counter-based random (Core light's step 3) needs the same hash in GLSL, integer operations OpenGL ES 3.0 has and 2.0 lacks.
- **A script compiled to GLSL**, the open question below, presumes step 5 of [Core light](Plan-20261229%20-%20Core%20light,%20one%20picture%20on%20every%20light.md), `light()` for scripts: a script written as one function per light is the one that can compile.
- **A hollow layer**, [Layers that hold only their lights](Plan-20261229%20-%20Core%20light,%20one%20picture%20on%20every%20light.md#layers-that-hold-only-their-lights), hands a shader a list of positions where a full layer hands it a rectangle: step 3's shader effect reads a light's position from a texture there.
- **Reading the previous frame**, the open question below, is a neighbor read: in a wall it needs Halo or Whole, [Core light](Plan-20261229%20-%20Core%20light,%20one%20picture%20on%20every%20light.md)'s step 11.

## Open questions

- The API: OpenGL ES through EGL and ANGLE is the widest reach today; Vulkan or WebGPU (wgpu-native) are the newer textbooks and heavier to start with.
- Whether MoonLive could compile a script to GLSL, so one effect runs on a light strip's CPU and a screen's GPU alike, or shaders stay their own kind of effect.
- How a shader reads the previous frame (a feedback texture, as Milkdrop and Shadertoy's buffers do) for trails and fades.

## What it removes

Step 6 removes the two per-platform HDMI windows for one; the rest adds a kind of effect and a platform seam, for the screens the CPU path cannot fill.
