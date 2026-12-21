#pragma once

#include <cstdint>

namespace mm::moonlive {

/// Where addLight sends each light, one call per light and nothing stored, since staging a 16k fixture needs 48 KB the classic lacks.
using AddLightFn = void (*)(void* ctx, uint16_t x, uint16_t y, uint16_t z);
/// Optional physical panel declarations and boundaries for a scripted layout.
using BeginPanelFn = void (*)(void*, uint16_t, uint16_t);
using NextPanelFn = void (*)(void* ctx);

/// The addLight sink for one thread, installed by the binding around each run and keyed on the task handle, since `thread_local` dies on an ESP32 task lacking TLS. `gapFn` takes addGap and `panelFn` takes nextPanel().
struct AddLightSink {
    AddLightFn fn = nullptr;
    void* ctx = nullptr;
    AddLightFn gapFn = nullptr;
    NextPanelFn panelFn = nullptr;
    BeginPanelFn beginFn = nullptr;
};

/// Where fade(amt) sends its request, forwarded to the layer, which applies one amount per frame, so the longest trail wins.
using FadeFn = void (*)(void* ctx, uint8_t amt);
struct FadeSink { FadeFn fn = nullptr; void* ctx = nullptr; };

/// Where setXYZ sends the coordinate a modifier folded.
using CoordFn = void (*)(void* ctx, uint32_t x, uint32_t y, uint32_t z);
struct CoordSink { CoordFn fn = nullptr; void* ctx = nullptr; };

}  // namespace mm::moonlive
