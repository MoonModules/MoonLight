#pragma once
/// The shared LCD_CAM i80 core: the peripheral, its pins and one GDMA channel with a link list. Internal to src/platform/esp32; the WS2812 backend and a HUB75 backend sit on it.

#include "sdkconfig.h"
#include "soc/soc_caps.h"

#if SOC_LCDCAM_I80_LCD_SUPPORTED

#include <cstddef>
#include <cstdint>

#include "esp_attr.h"
#include "esp_cache.h"
#include "hal/lcd_hal.h"
#include "esp_private/gdma.h"
#include "esp_private/gdma_link.h"

namespace mm::platform::lcdcam {

/// The descriptor alignment follows the bus: 4 bytes on the AHB GDMA, 8 on the AXI one.
#if defined(SOC_GDMA_BUS_AXI) && (SOC_GDMA_TRIG_PERIPH_LCD0_BUS == SOC_GDMA_BUS_AXI)
constexpr size_t kDescriptorAlign = 8;
#else
constexpr size_t kDescriptorAlign = 4;
#endif
/// Bytes one link-list item takes: the control, buffer and next words, 12, rounded up to the alignment, so 12 on the S3 and 16 on the P4 (gdma_link.c).
constexpr size_t kDescriptorBytes = (12 + kDescriptorAlign - 1) / kDescriptorAlign * kDescriptorAlign;

/// One peripheral, its GDMA channel and its link list, owned by whoever embeds it.
struct Core {
    lcd_hal_context_t hal = {};                ///< the LCD_CAM register context
    gdma_channel_handle_t dma = nullptr;       ///< the TX channel wired to the LCD trigger
    gdma_link_list_handle_t link = nullptr;    ///< the descriptor chain the channel walks
    size_t busWidth = 8;                       ///< 8 or 16 data lines, chosen by the caller
    bool sourceEnabled = false;                ///< the clock-source reference this core holds
    bool clockAcquired = false;                ///< the PERIPH_RCC bus-clock reference this core holds
    uint16_t routedPins[16] = {};              ///< the GPIOs routed to the bus, kept for teardown
    uint8_t routedPinCount = 0;                ///< how many of routedPins are set
    uint16_t routedInverted = 0;               ///< bit i: routedPins[i] leaves its pad inverted, kept on teardown
    int32_t routedWrGpio = -1;                 ///< the GPIO carrying WR when routed, else -1
};

/// The peripheral's clock and bus.
struct PeripheralConfig {
    uint8_t busWidth = 8;       ///< 8 or 16 data lines
    uint32_t pclkHz = 0;        ///< the pixel clock; it must divide the bus resolution exactly
    bool clkFalling = false;    ///< data latched on the falling edge; the rising edge when false
};

/// The pad of each signal; a data signal without a pad (-1) stays inside the peripheral.
struct PinMap {
    int16_t data[16];           ///< the GPIO of each data signal, -1 for none (holes allowed)
    uint16_t dataInvertMask = 0;  ///< bit L set: data signal L leaves its pad inverted
    int16_t wr = -1;            ///< the GPIO for WR (a HUB75 clock, an expander's shift clock), -1 leaves WR inside
    bool wrInvert = false;      ///< WR leaves its pad inverted
    /// Every data signal starts without a pad.
    PinMap() { for (auto& d : data) d = -1; }
};

/// The GDMA channel's behavior and its event hooks.
struct ChannelConfig {
    bool writeBack = false;     ///< the engine writes each descriptor back as it consumes it
    bool internalOnly = false;  ///< the channel reads internal RAM only
    uint8_t intrPriority = 0;   ///< interrupt priority, 0 takes the default
    bool cacheSafeIsr = false;  ///< the handlers run with the flash cache off, so they sit in instruction memory
    gdma_event_callback_t onEof = nullptr;      ///< a descriptor marked EOF was consumed
    gdma_event_callback_t onDescErr = nullptr;  ///< a descriptor fetch faulted
    void* user = nullptr;       ///< handed to both callbacks
};

/// Bring the peripheral up for a pure data phase: clock source, bus-clock reference, divider, no LCD interrupt, i80 mode, output always on, DC low.
bool initPeripheral(Core& c, const PeripheralConfig& cfg);
/// Route the signals of `pins` onto pads, at maximum drive strength.
void configureGpio(Core& c, const PinMap& pins);
/// Create the GDMA channel, connect it to the LCD trigger and register its callbacks.
bool openChannel(Core& c, const ChannelConfig& cfg);
/// Create the link list with room for `items` descriptors, with the chip's descriptor alignment and the owner check off.
bool newLinkList(Core& c, size_t items);
/// The buffer alignment of the channel for internal and for external memory.
bool dmaAlignment(const Core& c, size_t& intAlign, size_t& extAlign);
/// `bytes` rounded up to `align`, so a buffer's cache lines are its own and a write-back touches no neighbor.
size_t roundToDma(size_t bytes, size_t align);
/// Allocate a zeroed DMA frame buffer, address and length aligned for the channel; null when refused.
uint8_t* allocFrame(const Core& c, size_t bytes, bool psram);
/// Program a data phase and clear the FIFO, the step before start.
void prepare(Core& c);
/// Start the channel on the head of the link list, then the peripheral.
bool start(Core& c);
/// Stop the channel; the peripheral idles once the chain is gone.
void stopDma(Core& c);
/// Stop the peripheral and the channel, the recovery from a transfer still running past its end.
void abort(Core& c);
/// Release the channel, the pins, the peripheral and its clock reference, in that order; the caller frees its buffers after.
void destroy(Core& c);

/// Whether a buffer sits in cached memory, the case that needs writeBackToDma; a flash call, so an interrupt hoists the answer.
static inline bool isCached(const void* buf) { return esp_cache_get_line_size_by_addr(buf) > 0; }
/// Write a buffer back from cache to memory so the GDMA reads what the CPU wrote. Inline, so an interrupt in instruction memory can call it.
static inline __attribute__((always_inline)) void writeBackToDma(void* buf, size_t bytes) {
    esp_cache_msync(buf, bytes, ESP_CACHE_MSYNC_FLAG_DIR_C2M | ESP_CACHE_MSYNC_FLAG_UNALIGNED);
}

}  // namespace mm::platform::lcdcam

#endif  // SOC_LCDCAM_I80_LCD_SUPPORTED
