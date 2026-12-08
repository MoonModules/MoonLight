#include "platform/platform.h"

#if defined(CONFIG_IDF_TARGET_ESP32P4)

/// A MIPI-DSI panel on the P4, from the table in platform_video.h: the scan, the lanes and the clocks come from the selected entry.
///
/// JD9365 v1 is the first entry, the Guition JC8012 table for batches below 2624. The same PHY the HDMI bridge uses. A second open is refused, and the status names the holder.
///
/// @attribution Espressif, ESPHome, Guition

#include <algorithm>
#include <atomic>
#include <cstring>

#include "driver/gpio.h"
#include "driver/ppa.h"
#include "esp_attr.h"   // IRAM_ATTR, the scan-restart callback runs from the DMA interrupt
#include "esp_cache.h"
#include "esp_lcd_mipi_dsi.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_ops.h"
#include "esp_ldo_regulator.h"
#include "esp_log.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "platform/esp32/platform_esp32_heap.h"   // allocCaps, freeCaps
#include "platform/esp32/platform_esp32_output.h"   // the PHY, the scale client and the frame handover shared with HDMI
#include "platform/hdmi_handover.h"                 // FrameSlot, the same handover the HDMI output uses

namespace mm::platform {

namespace {

const char* const TAG = "dsi";

constexpr uint8_t kCmdPixelFormat = 0x3A;
constexpr uint8_t kPixRgb565 = 0x55;
constexpr uint8_t kPixRgb888 = 0x77;
constexpr uint8_t kCmdMadctl = 0x36;
constexpr uint8_t kCmdInvertOff = 0x20;
constexpr uint8_t kCmdSleepOut = 0x11;
constexpr uint8_t kCmdDisplayOn = 0x29;
constexpr uint32_t kResetHighMs = 10;
constexpr uint32_t kResetLowMs = 10;
constexpr uint32_t kSleepOutWaitMs = 120;   // the controller ignores sleep-out until this long after reset
constexpr uint32_t kCommandGapMs = 10;
constexpr uint32_t kRetryMs = 2000;

/// The JD9365 table ESPHome publishes for the JC8012P4A1, batches below 2624, as command, length, parameters. `sendTail` adds the pixel format, so one table serves both depths.
constexpr uint8_t kJd9365Commands[] = {
    0xe0, 0x01, 0x00, 0xe1, 0x01, 0x93, 0xe2, 0x01, 0x65, 0xe3, 0x01, 0xf8,
    0x80, 0x01, 0x01, 0xe0, 0x01, 0x01, 0x00, 0x01, 0x00, 0x01, 0x01, 0x39,
    0x03, 0x01, 0x10, 0x04, 0x01, 0x41, 0x0c, 0x01, 0x74, 0x17, 0x01, 0x00,
    0x18, 0x01, 0xd7, 0x19, 0x01, 0x00, 0x1a, 0x01, 0x00, 0x1b, 0x01, 0xd7,
    0x1c, 0x01, 0x00, 0x24, 0x01, 0xfe, 0x35, 0x01, 0x26, 0x37, 0x01, 0x69,
    0x38, 0x01, 0x05, 0x39, 0x01, 0x06, 0x3a, 0x01, 0x08, 0x3c, 0x01, 0x78,
    0x3d, 0x01, 0xff, 0x3e, 0x01, 0xff, 0x3f, 0x01, 0xff, 0x40, 0x01, 0x06,
    0x41, 0x01, 0xa0, 0x43, 0x01, 0x14, 0x44, 0x01, 0x0b, 0x45, 0x01, 0x30,
    0x4b, 0x01, 0x04, 0x55, 0x01, 0x02, 0x57, 0x01, 0x89, 0x59, 0x01, 0x0a,
    0x5a, 0x01, 0x28, 0x5b, 0x01, 0x15, 0x5d, 0x01, 0x50, 0x5e, 0x01, 0x37,
    0x5f, 0x01, 0x29, 0x60, 0x01, 0x1e, 0x61, 0x01, 0x1d, 0x62, 0x01, 0x12,
    0x63, 0x01, 0x1a, 0x64, 0x01, 0x08, 0x65, 0x01, 0x25, 0x66, 0x01, 0x26,
    0x67, 0x01, 0x28, 0x68, 0x01, 0x49, 0x69, 0x01, 0x3a, 0x6a, 0x01, 0x43,
    0x6b, 0x01, 0x3a, 0x6c, 0x01, 0x3b, 0x6d, 0x01, 0x32, 0x6e, 0x01, 0x1f,
    0x6f, 0x01, 0x0e, 0x70, 0x01, 0x50, 0x71, 0x01, 0x37, 0x72, 0x01, 0x29,
    0x73, 0x01, 0x1e, 0x74, 0x01, 0x1d, 0x75, 0x01, 0x12, 0x76, 0x01, 0x1a,
    0x77, 0x01, 0x08, 0x78, 0x01, 0x25, 0x79, 0x01, 0x26, 0x7a, 0x01, 0x28,
    0x7b, 0x01, 0x49, 0x7c, 0x01, 0x3a, 0x7d, 0x01, 0x43, 0x7e, 0x01, 0x3a,
    0x7f, 0x01, 0x3b, 0x80, 0x01, 0x32, 0x81, 0x01, 0x1f, 0x82, 0x01, 0x0e,
    0xe0, 0x01, 0x02, 0x00, 0x01, 0x1f, 0x01, 0x01, 0x1f, 0x02, 0x01, 0x52,
    0x03, 0x01, 0x51, 0x04, 0x01, 0x50, 0x05, 0x01, 0x4b, 0x06, 0x01, 0x4a,
    0x07, 0x01, 0x49, 0x08, 0x01, 0x48, 0x09, 0x01, 0x47, 0x0a, 0x01, 0x46,
    0x0b, 0x01, 0x45, 0x0c, 0x01, 0x44, 0x0d, 0x01, 0x40, 0x0e, 0x01, 0x41,
    0x0f, 0x01, 0x1f, 0x10, 0x01, 0x1f, 0x11, 0x01, 0x1f, 0x12, 0x01, 0x1f,
    0x13, 0x01, 0x1f, 0x14, 0x01, 0x1f, 0x15, 0x01, 0x1f, 0x16, 0x01, 0x1f,
    0x17, 0x01, 0x1f, 0x18, 0x01, 0x52, 0x19, 0x01, 0x51, 0x1a, 0x01, 0x50,
    0x1b, 0x01, 0x4b, 0x1c, 0x01, 0x4a, 0x1d, 0x01, 0x49, 0x1e, 0x01, 0x48,
    0x1f, 0x01, 0x47, 0x20, 0x01, 0x46, 0x21, 0x01, 0x45, 0x22, 0x01, 0x44,
    0x23, 0x01, 0x40, 0x24, 0x01, 0x41, 0x25, 0x01, 0x1f, 0x26, 0x01, 0x1f,
    0x27, 0x01, 0x1f, 0x28, 0x01, 0x1f, 0x29, 0x01, 0x1f, 0x2a, 0x01, 0x1f,
    0x2b, 0x01, 0x1f, 0x2c, 0x01, 0x1f, 0x2d, 0x01, 0x1f, 0x2e, 0x01, 0x52,
    0x2f, 0x01, 0x40, 0x30, 0x01, 0x41, 0x31, 0x01, 0x48, 0x32, 0x01, 0x49,
    0x33, 0x01, 0x4a, 0x34, 0x01, 0x4b, 0x35, 0x01, 0x44, 0x36, 0x01, 0x45,
    0x37, 0x01, 0x46, 0x38, 0x01, 0x47, 0x39, 0x01, 0x51, 0x3a, 0x01, 0x50,
    0x3b, 0x01, 0x1f, 0x3c, 0x01, 0x1f, 0x3d, 0x01, 0x1f, 0x3e, 0x01, 0x1f,
    0x3f, 0x01, 0x1f, 0x40, 0x01, 0x1f, 0x41, 0x01, 0x1f, 0x42, 0x01, 0x1f,
    0x43, 0x01, 0x1f, 0x44, 0x01, 0x52, 0x45, 0x01, 0x40, 0x46, 0x01, 0x41,
    0x47, 0x01, 0x48, 0x48, 0x01, 0x49, 0x49, 0x01, 0x4a, 0x4a, 0x01, 0x4b,
    0x4b, 0x01, 0x44, 0x4c, 0x01, 0x45, 0x4d, 0x01, 0x46, 0x4e, 0x01, 0x47,
    0x4f, 0x01, 0x51, 0x50, 0x01, 0x50, 0x51, 0x01, 0x1f, 0x52, 0x01, 0x1f,
    0x53, 0x01, 0x1f, 0x54, 0x01, 0x1f, 0x55, 0x01, 0x1f, 0x56, 0x01, 0x1f,
    0x57, 0x01, 0x1f, 0x58, 0x01, 0x40, 0x59, 0x01, 0x00, 0x5a, 0x01, 0x00,
    0x5b, 0x01, 0x10, 0x5c, 0x01, 0x05, 0x5d, 0x01, 0x50, 0x5e, 0x01, 0x01,
    0x5f, 0x01, 0x02, 0x60, 0x01, 0x50, 0x61, 0x01, 0x06, 0x62, 0x01, 0x04,
    0x63, 0x01, 0x03, 0x64, 0x01, 0x64, 0x65, 0x01, 0x65, 0x66, 0x01, 0x0b,
    0x67, 0x01, 0x73, 0x68, 0x01, 0x07, 0x69, 0x01, 0x06, 0x6a, 0x01, 0x64,
    0x6b, 0x01, 0x08, 0x6c, 0x01, 0x00, 0x6d, 0x01, 0x32, 0x6e, 0x01, 0x08,
    0xe0, 0x01, 0x04, 0x2c, 0x01, 0x6b, 0x35, 0x01, 0x08, 0x37, 0x01, 0x00,
    0xe0, 0x01, 0x00,
};

struct Panel {
    esp_ldo_channel_handle_t ldo = nullptr;
    esp_lcd_dsi_bus_handle_t bus = nullptr;
    esp_lcd_panel_io_handle_t io = nullptr;
    esp_lcd_panel_handle_t dpi = nullptr;
    ppa_client_handle_t ppa = nullptr;
    uint8_t* fb[2] = {};   // the scan reads one while the scale engine writes the other
    uint8_t scan = 0;      // the buffer the DMA was last pointed at
    bool handed = false;   // a frame has been given to the scan, so the next write waits until the DMA has left its buffer
    bool restartsKnown = false;   // the interrupt reports each restart, and the wait reads that count
    std::atomic<uint32_t> restarts{0};   // DMA restarts, counted from the scan interrupt
    uint32_t restartsAtHand = 0;
    size_t fbBytes = 0;
    uint8_t format = static_cast<uint8_t>(DsiFormat::Rgb565);
    uint8_t panel = 0;
    int resetPin = -1;
    int backlightPin = -1;
    bool frameFit = true;
    bool shownFit = true;
    TaskHandle_t task = nullptr;
    std::atomic<bool> run{false};
    std::atomic<bool> exited{true};
    std::atomic<bool> up{false};
    std::atomic<uint8_t> turn{1};   // clockwise quarter turns, 1 is 90
    FrameSlot slot;
    std::atomic<size_t> frameWant{0};
    uint8_t* frame = nullptr;
    size_t frameCap = 0;
    uint16_t frameW = 0, frameH = 0;
    uint16_t shownW = 0, shownH = 0;
};
Panel g;

bool wide() { return g.format == static_cast<uint8_t>(DsiFormat::Rgb888); }

const DsiPanel& spec() { return kDsiPanels[g.panel]; }

bool outputPin(int pin) { return GPIO_IS_VALID_OUTPUT_GPIO(pin); }

void backlight(bool on) {
    if (!outputPin(g.backlightPin)) return;
    gpio_set_level(static_cast<gpio_num_t>(g.backlightPin), on ? 1 : 0);
}

void tearDownPanel() {
    backlight(false);
    if (g.dpi) { esp_lcd_panel_del(g.dpi); g.dpi = nullptr; }
    g.fb[0] = g.fb[1] = nullptr;
    g.scan = 0;
    g.handed = false;
    g.restartsKnown = false;
    g.fbBytes = 0;
    if (g.io) { esp_lcd_panel_io_del(g.io); g.io = nullptr; }
    if (g.bus) { esp_lcd_del_dsi_bus(g.bus); g.bus = nullptr; }
    g.shownW = g.shownH = 0;
    g.shownFit = true;
}

bool powerPhy() { return acquireDsiPhy(g.ldo, TAG); }

bool configPins() {
    if (!outputPin(g.resetPin) || !outputPin(g.backlightPin)) return false;
    gpio_config_t cfg = {};
    cfg.pin_bit_mask = (1ULL << g.resetPin) | (1ULL << g.backlightPin);
    cfg.mode = GPIO_MODE_OUTPUT;
    if (gpio_config(&cfg) != ESP_OK) { ESP_LOGE(TAG, "panel pins failed"); return false; }
    backlight(false);
    return true;
}

void resetGlass() {
    if (!outputPin(g.resetPin)) return;
    const gpio_num_t pin = static_cast<gpio_num_t>(g.resetPin);
    gpio_set_level(pin, 1);
    vTaskDelay(pdMS_TO_TICKS(kResetHighMs));
    gpio_set_level(pin, 0);
    vTaskDelay(pdMS_TO_TICKS(kResetLowMs));
    gpio_set_level(pin, 1);
}

bool send(uint8_t cmd, const void* data, size_t len) {
    if (esp_lcd_panel_io_tx_param(g.io, cmd, data, len) == ESP_OK) return true;
    ESP_LOGE(TAG, "command 0x%02x failed", cmd);
    return false;
}

bool sendVendorTable() {
    if (spec().init != DsiInit::Jd9365V1) { ESP_LOGE(TAG, "no command table for this panel"); return false; }
    const uint8_t* p = kJd9365Commands;
    const uint8_t* const end = p + sizeof(kJd9365Commands);
    while (p < end) {
        if (static_cast<size_t>(end - p) < 2) return false;
        const uint8_t cmd = *p++;
        const uint8_t n = *p++;
        if (static_cast<size_t>(end - p) < n) return false;
        if (!send(cmd, n ? p : nullptr, n)) return false;
        p += n;
    }
    return true;
}

bool sendTail() {
    const uint8_t pix = wide() ? kPixRgb888 : kPixRgb565;
    const uint8_t madctl = 0;   // the scan stays portrait; the PPA turns the picture
    vTaskDelay(pdMS_TO_TICKS(kSleepOutWaitMs));
    if (!send(kCmdPixelFormat, &pix, 1) || !send(kCmdMadctl, &madctl, 1) || !send(kCmdInvertOff, nullptr, 0)) return false;
    if (!send(kCmdSleepOut, nullptr, 0)) return false;
    vTaskDelay(pdMS_TO_TICKS(kCommandGapMs));
    if (!send(kCmdDisplayOn, nullptr, 0)) return false;
    vTaskDelay(pdMS_TO_TICKS(kCommandGapMs));
    return true;
}

bool openBus() {
    esp_lcd_dsi_bus_config_t bus = {};
    bus.bus_id = 0;
    bus.num_data_lanes = spec().lanes;
    bus.phy_clk_src = MIPI_DSI_PHY_CLK_SRC_DEFAULT;
    bus.lane_bit_rate_mbps = spec().laneMegabits;
    if (esp_lcd_new_dsi_bus(&bus, &g.bus) != ESP_OK) { ESP_LOGE(TAG, "DSI bus failed"); return false; }
    esp_lcd_dbi_io_config_t dbi = {};
    dbi.virtual_channel = 0;
    dbi.lcd_cmd_bits = 8;
    dbi.lcd_param_bits = 8;
    if (esp_lcd_new_panel_io_dbi(g.bus, &dbi, &g.io) != ESP_OK) { ESP_LOGE(TAG, "DSI command channel failed"); return false; }
    return true;
}

bool openDpi() {
    const lcd_color_format_t fmt = wide() ? LCD_COLOR_FMT_RGB888 : LCD_COLOR_FMT_RGB565;
    esp_lcd_dpi_panel_config_t dpi = {};
    dpi.virtual_channel = 0;
    dpi.dpi_clk_src = MIPI_DSI_DPI_CLK_SRC_PLL_F240M;   // 60 MHz is 240 MHz divided by 4, a clock the P4 makes exactly
    dpi.dpi_clock_freq_mhz = wide() ? spec().clock888Mhz : spec().clock565Mhz;
    dpi.in_color_format = fmt;
    dpi.out_color_format = fmt;
    dpi.num_fbs = 2;   // one buffer on the glass and one being enlarged, so the scan reads a finished frame
    dpi.video_timing.h_size = spec().width;
    dpi.video_timing.v_size = spec().height;
    dpi.video_timing.hsync_pulse_width = spec().hsyncPulse;
    dpi.video_timing.hsync_back_porch = spec().hsyncBack;
    dpi.video_timing.hsync_front_porch = spec().hsyncFront;
    dpi.video_timing.vsync_pulse_width = spec().vsyncPulse;
    dpi.video_timing.vsync_back_porch = spec().vsyncBack;
    dpi.video_timing.vsync_front_porch = spec().vsyncFront;
    if (esp_lcd_new_panel_dpi(g.bus, &dpi, &g.dpi) != ESP_OK) { ESP_LOGE(TAG, "DPI panel failed"); return false; }
    return true;
}

bool startDpi() {
    if (esp_lcd_panel_init(g.dpi) != ESP_OK) { ESP_LOGE(TAG, "DPI start failed"); return false; }
    return true;
}

void clearFramebuffer() {
    for (uint8_t* fb : g.fb) {
        if (!fb) continue;
        std::memset(fb, 0, g.fbBytes);
        esp_cache_msync(fb, g.fbBytes, ESP_CACHE_MSYNC_FLAG_DIR_C2M | ESP_CACHE_MSYNC_FLAG_UNALIGNED);
    }
    g.shownW = g.shownH = 0;
}

/// The DMA has restarted on the buffer it was pointed at. The other buffer can be written.
bool IRAM_ATTR onScanRestart(esp_lcd_panel_handle_t, esp_lcd_dpi_panel_event_data_t*, void*) {
    g.restarts.fetch_add(1, std::memory_order_release);
    BaseType_t woken = pdFALSE;
    if (g.task) vTaskNotifyGiveFromISR(g.task, &woken);
    return woken == pdTRUE;
}

bool takeFramebuffer() {
    void* a = nullptr;
    void* b = nullptr;
    if (esp_lcd_dpi_panel_get_frame_buffer(g.dpi, 2, &a, &b) != ESP_OK || !a || !b) { ESP_LOGE(TAG, "no framebuffer"); return false; }
    g.fb[0] = static_cast<uint8_t*>(a);
    g.fb[1] = static_cast<uint8_t*>(b);
    g.fbBytes = static_cast<size_t>(spec().width) * spec().height * (wide() ? 3 : 2);
    g.scan = 0;
    g.handed = false;
    g.restartsKnown = false;
    esp_lcd_dpi_panel_event_callbacks_t cbs = {};
    cbs.on_frame_buf_complete = onScanRestart;
    if (esp_lcd_dpi_panel_register_event_callbacks(g.dpi, &cbs, nullptr) == ESP_OK) g.restartsKnown = true;
    else ESP_LOGW(TAG, "scan restart not reported; a fast frame may meet the buffer it replaces");
    return true;
}

bool bringUp() {
    if (!powerPhy() || !configPins()) return false;
    if (!openBus() || !openDpi()) { tearDownPanel(); return false; }
    resetGlass();
    if (!startDpi() || !sendVendorTable() || !sendTail() || !takeFramebuffer()) { tearDownPanel(); return false; }
    clearFramebuffer();
    backlight(true);
    ESP_LOGI(TAG, "%s, %ux%u", wide() ? "RGB888" : "RGB565", spec().width, spec().height);
    return true;
}

ppa_srm_rotation_angle_t angleOf(uint8_t quarter) {
    // The PPA turns counter-clockwise. 90 clockwise is 270 counter-clockwise, and 270 clockwise is 90.
    return quarter == 3 ? PPA_SRM_ROTATION_ANGLE_90 : PPA_SRM_ROTATION_ANGLE_270;
}

bool buffersReady(uint16_t w, uint16_t h) {
    return g.fb[0] && g.fb[1] && g.ppa && w != 0 && h != 0;
}

// The buffer handed to the scan stays on the glass until the DMA restarts. Writing it before that cuts the picture.
void waitForRestart() {
    if (!g.handed || !g.restartsKnown) return;
    const uint32_t need = g.restartsAtHand + 1;
    for (int i = 0; i < 40 && g.restarts.load(std::memory_order_acquire) < need && g.run.load(); i++)
        ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(1));
}

void clearBack(uint8_t* dst, uint16_t w, uint16_t h) {
    if (w == g.shownW && h == g.shownH && g.frameFit == g.shownFit) return;
    std::memset(dst, 0, g.fbBytes);
    esp_cache_msync(dst, g.fbBytes, ESP_CACHE_MSYNC_FLAG_DIR_C2M | ESP_CACHE_MSYNC_FLAG_UNALIGNED);
    g.shownW = w;
    g.shownH = h;
    g.shownFit = g.frameFit;
}

void show() {
    const uint16_t w = g.frameW, h = g.frameH;
    if (!buffersReady(w, h)) return;
    const uint8_t back = static_cast<uint8_t>(g.scan ^ 1);
    waitForRestart();
    const DsiPlacement place = dsiPlace(spec(), w, h, g.frameFit);
    uint8_t* dst = g.fb[back];
    clearBack(dst, w, h);
    ppa_srm_oper_config_t op = {};
    ppaInRgb888(op, g.frame, w, h);
    op.out.buffer = dst;
    op.out.buffer_size = g.fbBytes;
    op.out.pic_w = spec().width;
    op.out.pic_h = spec().height;
    op.out.block_offset_x = place.offsetX;
    op.out.block_offset_y = place.offsetY;
    op.out.srm_cm = wide() ? PPA_SRM_COLOR_MODE_RGB888 : PPA_SRM_COLOR_MODE_RGB565;
    op.rotation_angle = angleOf(g.turn.load(std::memory_order_relaxed));
    op.scale_x = place.scaleX;
    op.scale_y = place.scaleY;
    op.rgb_swap = true;   // the frame is R, G, B in memory; the panel framebuffer is B, G, R in both depths
    op.mode = PPA_TRANS_MODE_BLOCKING;
    if (ppa_do_scale_rotate_mirror(g.ppa, &op) != ESP_OK) { ESP_LOGW(TAG, "scale failed"); return; }
    // One row points the DMA at this buffer. The pixels are already in PSRAM; a full-glass write-back would walk the two megabytes the scan is about to read.
    if (esp_lcd_panel_draw_bitmap(g.dpi, 0, 0, spec().width, 1, dst) != ESP_OK) { ESP_LOGW(TAG, "scan switch failed"); return; }
    g.scan = back;
    g.restartsAtHand = g.restarts.load(std::memory_order_acquire);
    g.handed = true;
}

OutputFrame handedFrame() {
    // The panel's frame: the task grows it and the tick fills it.
    return {g.slot, g.frame, g.frameCap, g.frameWant, g.task, g.frameW, g.frameH};
}

void growFrame() { growOutputFrame(handedFrame()); }

void dsiTask(void*) {
    g.up.store(bringUp());
    TickType_t lastRetry = xTaskGetTickCount();
    while (g.run.load()) {
        ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(kRetryMs));
        if (!g.run.load()) break;
        if (!g.up.load()) {
            const TickType_t now = xTaskGetTickCount();
            if (now - lastRetry < pdMS_TO_TICKS(kRetryMs)) continue;
            lastRetry = now;
            tearDownPanel();
            g.up.store(bringUp());
            continue;
        }
        growFrame();
        if (g.slot.claimShow()) { show(); g.slot.release(); }
    }
    tearDownPanel();
    g.up.store(false);
    g.exited.store(true);
    vTaskDelete(nullptr);
}

}  // namespace

bool dsiOpen(uint8_t panel, DsiFormat format, int resetPin, int backlightPin) {
    dsiClose();
    if (panel >= kDsiPanelCount || !outputPin(resetPin) || !outputPin(backlightPin)) return false;
    if (!g.exited.load()) return false;
    if (!dsiBusClaim(kDsiOwner)) return false;
    if (!registerSrm(g.ppa)) { dsiBusRelease(kDsiOwner); return false; }
    g.panel = panel;
    g.format = static_cast<uint8_t>(format);
    g.resetPin = resetPin;
    g.backlightPin = backlightPin;
    static bool shutdownRegistered = false;
    onceShutdown(shutdownRegistered, dsiClose);
    g.frameWant.store(0, std::memory_order_relaxed);
    g.slot.release();
    g.up.store(false);
    if (!startOutputTask(dsiTask, "mmDsi", g.task, g.run, g.exited)) { dsiBusRelease(kDsiOwner); return false; }
    return true;
}

void dsiClose() {
    if (!waitTaskExit(g.run, g.exited, g.task)) return;
    releaseOutput(handedFrame(), g.ppa, g.ldo);
    dsiBusRelease(kDsiOwner);
}

bool dsiWrite(const uint8_t* rgb, uint16_t w, uint16_t h, uint8_t clockwiseQuarter, bool fit) MM_NONBLOCKING {
    if (!rgb || w == 0 || h == 0 || !g.run.load()) return false;
    g.turn.store(clockwiseQuarter, std::memory_order_relaxed);
    if (!g.slot.claimWrite()) return false;
    if (!copyOutputFrame(handedFrame(), rgb, w, h)) return false;
    g.frameFit = fit;   // the task reads this under claimShow, so the write stays inside claimWrite
    g.slot.publish();
    if (g.task) xTaskNotifyGive(g.task);
    return true;
}

bool dsiUp() MM_NONBLOCKING { return g.up.load(); }

}  // namespace mm::platform

#endif  // CONFIG_IDF_TARGET_ESP32P4
