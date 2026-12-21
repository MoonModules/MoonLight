#pragma once

#include <cstdint>

namespace mm::moonlive {

/// Stream one light per call to save the 48 KB needed to stage a 16k fixture on the classic ESP32.
using AddLightFn = void (*)(void* ctx, uint16_t x, uint16_t y, uint16_t z);
/// Where beginPanel(cols, rows) declares the physical panel a scripted layout emits next.
using BeginPanelFn = void (*)(void* ctx, uint16_t cols, uint16_t rows);
/// Where nextPanel() closes the physical panel emitted so far.
using NextPanelFn = void (*)(void* ctx);

/// The addLight sink for one thread, installed by the binding around each run and keyed on the task handle, since `thread_local` dies on an ESP32 task lacking TLS. `gapFn` takes addGap, `panelFn` nextPanel() and `beginFn` beginPanel().
struct AddLightSink {
    /// Emit a light at its logical coordinates.
    AddLightFn fn = nullptr;
    /// Opaque state shared by the layout callbacks.
    void* ctx = nullptr;
    /// Reserve an unlit wire slot.
    AddLightFn gapFn = nullptr;
    /// Close the current physical panel.
    NextPanelFn panelFn = nullptr;
    /// Declare the dimensions of the next physical panel.
    BeginPanelFn beginFn = nullptr;
};

/// Where fade(amt) sends its request, forwarded to the layer, which applies one amount per frame, so the longest trail wins.
using FadeFn = void (*)(void* ctx, uint8_t amt);
struct FadeSink { FadeFn fn = nullptr; void* ctx = nullptr; };

/// Where setXYZ sends the coordinate a modifier folded.
using CoordFn = void (*)(void* ctx, uint32_t x, uint32_t y, uint32_t z);
struct CoordSink { CoordFn fn = nullptr; void* ctx = nullptr; };

}  // namespace mm::moonlive
