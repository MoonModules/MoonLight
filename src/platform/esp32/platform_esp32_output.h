#pragma once
/// The P4 picture path the HDMI bridge and the JC8012 panel share: the PHY regulator, the scale engine and the frame the tick hands to the task.
///
/// The sequence lives here, and each driver calls it.
///
/// The PHY has one owner. The video seam records who holds it, and a second open is refused.

#if defined(CONFIG_IDF_TARGET_ESP32P4)

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>

#include "driver/ppa.h"
#include "esp_heap_caps.h"
#include "esp_ldo_regulator.h"
#include "esp_log.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "platform/esp32/platform_esp32_heap.h"   // allocCaps, freeCaps
#include "platform/hdmi_handover.h"               // FrameSlot
#include "platform/platform_tasks.h"              // TaskPriority

namespace mm::platform {

/// The frame the tick hands to the task, and the buffer the task grows for it.
struct OutputFrame {
    /// The slot between the tick and the task.
    FrameSlot& slot;
    /// The RGB888 bytes the task shows.
    uint8_t*& frame;
    /// The bytes `frame` can hold.
    size_t& cap;
    /// The size the tick asked the task to grow to.
    std::atomic<size_t>& want;
    /// The task that grows the buffer and shows the frame.
    TaskHandle_t task;
    /// The width of the frame last copied, in lights.
    uint16_t& width;
    /// The height of the frame last copied, in lights.
    uint16_t& height;
};

/// Channel 3 at 2.5 V is the P4 MIPI D-PHY supply. A second call returns the handle already held.
inline bool acquireDsiPhy(esp_ldo_channel_handle_t& ldo, const char* tag) {
    if (ldo) return true;
    esp_ldo_channel_config_t cfg = {};
    cfg.chan_id = 3;
    cfg.voltage_mv = 2500;
    if (esp_ldo_acquire_channel(&cfg, &ldo) == ESP_OK) return true;
    ESP_LOGE(tag, "DSI PHY power failed");
    return false;
}

/// The scale-rotate-mirror client, one per output, kept until that output closes.
inline bool registerSrm(ppa_client_handle_t& ppa) {
    if (ppa) return true;
    ppa_client_config_t cfg = {};
    cfg.oper_type = PPA_OPERATION_SRM;
    cfg.max_pending_trans_num = 1;
    return ppa_register_client(&cfg, &ppa) == ESP_OK;
}

/// The picture the tick handed over, as RGB888, filling its own width and height.
inline void ppaInRgb888(ppa_srm_oper_config_t& op, uint8_t* frame, uint16_t w, uint16_t h) {
    op.in.buffer = frame;
    op.in.pic_w = w;
    op.in.pic_h = h;
    op.in.block_w = w;
    op.in.block_h = h;
    op.in.srm_cm = PPA_SRM_COLOR_MODE_RGB888;
}

/// Grow the frame to the size the tick asked for. The tick is between frames, and the block is cache-line aligned for the PPA's DMA.
inline void growOutputFrame(OutputFrame out) {
    const size_t need = out.want.load(std::memory_order_relaxed);
    if (need <= out.cap || !out.slot.claimIdle()) return;
    freeCaps(out.frame);
    out.cap = (need + 127) & ~size_t(127);
    out.frame = static_cast<uint8_t*>(allocCaps(out.cap, MALLOC_CAP_SPIRAM | MALLOC_CAP_DMA, 128));
    if (!out.frame) out.cap = 0;   // the tick asks again; a smaller picture fits the buffer still held
    out.slot.release();
}

/// Copy one RGB888 frame into a slot the caller has claimed. A frame past the buffer asks the task to grow it and frees the slot.
inline bool copyOutputFrame(OutputFrame out, const uint8_t* rgb, uint16_t w, uint16_t h) {
    const size_t bytes = static_cast<size_t>(w) * h * 3;
    if (bytes > out.cap) {
        out.want.store(bytes, std::memory_order_relaxed);
        out.slot.release();
        if (out.task) xTaskNotifyGive(out.task);
        return false;
    }
    std::memcpy(out.frame, rgb, bytes);
    out.width = w;
    out.height = h;
    return true;
}

/// The output task, on core 1 at the picture priority, beside the rest of the output stage.
inline bool startOutputTask(TaskFunction_t fn, const char* name, TaskHandle_t& task, std::atomic<bool>& run, std::atomic<bool>& exited) {
    run.store(true);
    exited.store(false);
    if (xTaskCreatePinnedToCore(fn, name, 4096, nullptr, static_cast<UBaseType_t>(TaskPriority::Hdmi), &task,
                                portNUM_PROCESSORS > 1 ? 1 : tskNO_AFFINITY) != pdPASS) {
        run.store(false);
        exited.store(true);
        return false;
    }
    return true;
}

/// Ask the task to leave, and wait up to five seconds for it to finish the bring-up it is in.
inline bool waitTaskExit(std::atomic<bool>& run, std::atomic<bool>& exited, TaskHandle_t& task) {
    if (exited.load()) return true;
    run.store(false);
    if (task) xTaskNotifyGive(task);
    for (int i = 0; i < 500 && !exited.load(); i++) vTaskDelay(pdMS_TO_TICKS(10));
    if (!exited.load()) return false;
    task = nullptr;
    return true;
}

/// Free the frame, the scale client and the PHY supply. The slot stays claimed, so a late write finds it taken.
inline void releaseOutput(OutputFrame out, ppa_client_handle_t& ppa, esp_ldo_channel_handle_t& ldo) {
    while (!out.slot.claimUnlessWriting()) vTaskDelay(1);
    freeCaps(out.frame);
    out.frame = nullptr;
    out.cap = 0;
    if (ppa) { ppa_unregister_client(ppa); ppa = nullptr; }
    if (ldo) { esp_ldo_release_channel(ldo); ldo = nullptr; }
}

/// Register `fn` to run before a software restart.
inline void onceShutdown(bool& done, void (*fn)()) {
    if (!done) done = esp_register_shutdown_handler(fn) == ESP_OK;
}

}  // namespace mm::platform

#endif  // CONFIG_IDF_TARGET_ESP32P4
