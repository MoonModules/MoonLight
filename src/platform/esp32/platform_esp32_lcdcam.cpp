/// The shared LCD_CAM i80 core: the peripheral, its pins, one GDMA channel and its link list.
///
/// This file owns what every LCD_CAM backend repeats: the clock and bus-clock reference, the pin routes, the channel with its chip-specific descriptor alignment, DMA-aligned buffers, the start sequence and the teardown order. A backend above it owns its chain shape, its buffers and its events (WS2812 in platform_esp32_moon_i80.cpp).
///
/// The hazards the core holds for every backend: the chain is ours, so the owner check stays off; write-back stays off on a chain the engine revisits, or it halts at a node whose owner bit it cleared.
///
/// Stop the engine before rewriting descriptors; one buffer is one descriptor node; a refill interrupt runs on the core that registered it; two quick re-inits of this peripheral fail, so a backend tears down once and rebuilds once.

#include "platform/esp32/platform_esp32_lcdcam.h"

#if SOC_LCDCAM_I80_LCD_SUPPORTED

#include "platform/platform.h"
#include "platform/esp32/platform_esp32_heap.h"   // callocCaps, freeCaps: MoonLight's blocks, counted

#include "esp_clk_tree.h"
#include "esp_heap_caps.h"
#include "esp_rom_gpio.h"
#include "esp_rom_sys.h"       // esp_rom_delay_us: the DMA-to-FIFO settle before lcd_ll_start
#include "soc/gpio_sig_map.h"  // SIG_GPIO_OUT_IDX: detaches a matrix route (destroy)
#include "driver/gpio.h"
#include "soc/io_mux_reg.h"    // PIN_FUNC_GPIO: the IO-MUX function the matrix routes through

#include "hal/gdma_channel.h"          // the GDMA_MAKE_TRIGGER operands
#include "hal/lcd_ll.h"                // the LCD_CAM low-level register API
#include "hal/lcd_periph.h"            // soc_lcd_i80_signals: the GPIO-matrix signal indices
#include "esp_private/gpio.h"          // gpio_func_sel: the IO-MUX select esp_lcd's GPIO setup uses
#include "esp_private/periph_ctrl.h"   // PERIPH_RCC_ACQUIRE_ATOMIC / PERIPH_RCC_RELEASE_ATOMIC / PERIPH_RCC_ATOMIC
#include "esp_private/esp_clk_tree_common.h"  // esp_clk_tree_enable_src: power the LCD clock source

namespace mm::platform::lcdcam {

namespace {

// The group divider, restated rather than included because its header is private; kept identical to the sibling's so both produce the same waveform.
constexpr uint32_t kClockPreScale = 2;
// The LCD_CAM group the clock calls name: the chips carry one.
constexpr int kLcdGroup = 0;
// The bus index; both chips have exactly one.
constexpr int kBusId = 0;

}  // namespace

bool initPeripheral(Core& c, const PeripheralConfig& cfg) {
    if (cfg.pclkHz == 0) return false;   // the prescale divides by it
    c.busWidth = cfg.busWidth;
    // Bus resolution = source clock / the group prescale. Ask the clock tree rather than assuming 160 MHz, so a future default-source change can't silently retune the waveform.
    uint32_t srcHz = 0;
    if (esp_clk_tree_enable_src(static_cast<soc_module_clk_t>(LCD_CLK_SRC_DEFAULT), true) != ESP_OK)
        return false;
    c.sourceEnabled = true;
    if (esp_clk_tree_src_get_freq_hz(static_cast<soc_module_clk_t>(LCD_CLK_SRC_DEFAULT),
                                     ESP_CLK_TREE_SRC_FREQ_PRECISION_CACHED, &srcHz) != ESP_OK)
        return false;
    const uint32_t resolutionHz = srcHz / kClockPreScale;   // 80 MHz with the PLL160M default
    const uint32_t prescale = resolutionHz / cfg.pclkHz;
    // The prescale is an integer register field: an inexact pclk rounds DOWN into a LONGER slot, and a too-long WS2812 zero pulse reads as a one (the max-white washout). A rate that does not divide the bus resolution is the caller's to avoid.
    if (prescale == 0 || prescale > LCD_LL_PCLK_DIV_MAX) return false;

    // Power the peripheral's APB/bus clock. Reference-counted: esp_lcd may hold the same peripheral for the sibling driver, so the reset only fires for the first holder.
    PERIPH_RCC_ACQUIRE_ATOMIC(soc_lcd_i80_signals[kBusId].module, ref_count) {
        if (ref_count == 0) {
            lcd_ll_enable_bus_clock(kBusId, true);
            lcd_ll_reset_register(kBusId);
        }
    }
    c.clockAcquired = true;

    lcd_hal_init(&c.hal, kBusId);
    lcd_cam_dev_t* dev = c.hal.dev;

    PERIPH_RCC_ATOMIC() {
        lcd_ll_enable_clock(dev, true);
        lcd_ll_select_clk_src(kLcdGroup, LCD_CLK_SRC_DEFAULT);
        // Integer division only (0/0 for the fractional part): a fractional group divider adds clock jitter, which on a self-clocked stream is bit error.
        lcd_ll_set_group_clock_coeff(kLcdGroup, static_cast<int>(kClockPreScale), 0, 0);
    }

    lcd_ll_reset(dev);
    lcd_ll_fifo_reset(dev);

    // Install no LCD interrupt: esp_lcd needs one for its transaction queue, and the GDMA EOF is the backend's completion event. Mask the peripheral's interrupts and clear leftovers, so a stale TRANS_DONE cannot fire into a foreign ISR.
    PERIPH_RCC_ATOMIC() {
        lcd_ll_enable_interrupt(dev, LCD_LL_EVENT_I80, false);
    }
    lcd_ll_clear_interrupt_status(dev, UINT32_MAX);

    lcd_ll_enable_rgb_mode(dev, false);        // i80 (command/data) mode, not RGB timing mode
    lcd_ll_enable_color_convert(dev, false);   // no RGB/YUV conversion: the frame is raw bus words
    lcd_ll_set_dma_read_stride(dev, c.busWidth);   // bytes the FIFO pulls per bus word
    lcd_ll_set_data_wire_width(dev, c.busWidth);   // data lines driven
    // "output always on" is what makes the data-phase length come from the DMA chain rather than a cycle count, the property every backend here is built on (esp_lcd_panel_io_i80.c:226).
    lcd_ll_enable_output_always_on(dev, true);
    lcd_ll_set_swizzle_mode(dev, LCD_LL_SWIZZLE_AB2BA);  // mode select only; the swizzle stays OFF below
    lcd_ll_enable_swizzle(dev, false);              // byte order as encoded: the encoder writes bus words directly
    lcd_ll_reverse_dma_data_bit_order(dev, false);  // bit L of the word IS data line L (the encoder's contract)
    lcd_ll_swap_dma_data_byte_order(dev, false);

    lcd_ll_set_pixel_clock_prescale(dev, prescale);
    lcd_ll_set_clock_idle_level(dev, false);   // WR rests LOW, like the data lines (pclk_idle_low)
    lcd_ll_set_pixel_clock_edge(dev, cfg.clkFalling);
    // DC is a peripheral-mandated line the backends ignore; park it LOW in every phase so it cannot toggle a neighboring signal if a board wires it to one.
    lcd_ll_set_dc_level(dev, /*idle=*/false, /*cmd=*/false, /*dummy=*/false, /*data=*/false);
    return true;
}

// A peripheral signal left unconnected to a pad stays inside the peripheral, so an unrouted data signal or WR costs no pin, and the data-command line stays unrouted.
void configureGpio(Core& c, const PinMap& pins) {
    uint8_t n = 0;
    c.routedInverted = 0;
    for (uint8_t i = 0; i < 16; i++) {
        if (pins.data[i] < 0) continue;
        const uint16_t gpio = static_cast<uint16_t>(pins.data[i]);
        gpioTake(gpio);
        gpio_func_sel(static_cast<gpio_num_t>(gpio), PIN_FUNC_GPIO);
        esp_rom_gpio_connect_out_signal(gpio, soc_lcd_i80_signals[kBusId].data_sigs[i],
                                        (pins.dataInvertMask >> i) & 1u, false);
        // Maximum drive strength on every routed pin: strong pads give sharp edges, which the receiving register needs to sample cleanly over real wiring.
        gpio_set_drive_capability(static_cast<gpio_num_t>(gpio), GPIO_DRIVE_CAP_3);
        if ((pins.dataInvertMask >> i) & 1u) c.routedInverted |= static_cast<uint16_t>(1u << n);
        c.routedPins[n++] = gpio;   // recorded for teardown (see destroy)
    }
    c.routedPinCount = n;
    if (pins.wr >= 0) {
        const uint16_t wr = static_cast<uint16_t>(pins.wr);
        gpioTake(wr);
        gpio_func_sel(static_cast<gpio_num_t>(wr), PIN_FUNC_GPIO);
        esp_rom_gpio_connect_out_signal(wr, soc_lcd_i80_signals[kBusId].wr_sig, pins.wrInvert, false);
        gpio_set_drive_capability(static_cast<gpio_num_t>(wr), GPIO_DRIVE_CAP_3);   // the clock edge
        c.routedWrGpio = wr;
    }
}

bool dmaAlignment(const Core& c, size_t& intAlign, size_t& extAlign) {
    gdma_channel_alignment_info_t info = {};
    if (gdma_get_channel_alignment_constraints(c.dma, &info) != ESP_OK) return false;
    intAlign = info.int_mem_alignment;
    extAlign = info.ext_enc_mem_alignment;   // the encrypted-PSRAM worst case ESP-IDF names as the safe default
    return true;
}

bool openChannel(Core& c, const ChannelConfig& cfg) {
    gdma_channel_alloc_config_t chanCfg = {};
    chanCfg.intr_priority = cfg.intrPriority;
    chanCfg.flags.isr_cache_safe = cfg.cacheSafeIsr;
    // The S3's LCD hangs off the AHB GDMA, the P4's off the AXI one. This is esp_lcd's selection (esp_lcd_panel_io_i80.c:19-27) with its `defined(...) &&` guard, since an absent AXI symbol compares as 0.
#if defined(SOC_GDMA_BUS_AXI) && (SOC_GDMA_TRIG_PERIPH_LCD0_BUS == SOC_GDMA_BUS_AXI)
    if (gdma_new_axi_channel(&chanCfg, &c.dma, nullptr) != ESP_OK) return false;
#else
    if (gdma_new_ahb_channel(&chanCfg, &c.dma, nullptr) != ESP_OK) return false;
#endif
    if (gdma_connect(c.dma, GDMA_MAKE_TRIGGER(GDMA_TRIG_PERIPH_LCD, 0)) != ESP_OK) return false;

    gdma_strategy_config_t strategy = {};
    // Write-back off keeps each owner bit armed on a revisited chain (on, the engine clears it and halts at the next lap); the owner check is off, since the chain is ours.
    strategy.auto_update_desc = cfg.writeBack;
    strategy.owner_check = false;
    if (gdma_apply_strategy(c.dma, &strategy) != ESP_OK) return false;

    gdma_transfer_config_t transfer = {};
    transfer.max_data_burst_size = 64;   // the burst esp_lcd's callers ask for; keeps PSRAM reads efficient
    transfer.access_ext_mem = !cfg.internalOnly;   // LCD_CAM GDMA reaches PSRAM
    if (gdma_config_transfer(c.dma, &transfer) != ESP_OK) return false;

    // The refill interrupt runs on the core that registers it: on core 1 it faulted when a flash write on core 0 switched the cache off mid-refill, so a backend registers from core 0.
    gdma_tx_event_callbacks_t cbs = {};
    cbs.on_trans_eof = cfg.onEof;
    cbs.on_descr_err = cfg.onDescErr;
    return gdma_register_tx_event_callbacks(c.dma, &cbs, cfg.user) == ESP_OK;
}

bool newLinkList(Core& c, size_t items) {
    gdma_link_list_config_t linkCfg = {};
    linkCfg.item_alignment = kDescriptorAlign;
    linkCfg.num_items = items;
    linkCfg.flags.check_owner = false;   // the chain is ours and rebuilt on demand, so the check only fails
    return gdma_new_link_list(&linkCfg, &c.link) == ESP_OK;
}

size_t roundToDma(size_t bytes, size_t align) { return align > 1 ? ((bytes + align - 1) / align) * align : bytes; }

// Both the address and the length must be a cache-line multiple on the P4 and on PSRAM, or the cache write-back before a transfer would touch neighboring allocations.
uint8_t* allocFrame(const Core& c, size_t bytes, bool psram) {
    size_t intAlign = 0, extAlign = 0;
    dmaAlignment(c, intAlign, extAlign);
    const size_t align = psram ? extAlign : intAlign;
    const uint32_t caps = MALLOC_CAP_8BIT | MALLOC_CAP_DMA
                        | (psram ? MALLOC_CAP_SPIRAM : MALLOC_CAP_INTERNAL);
    // The length rounds up too, so the write-back of the frame's last cache line stays inside this allocation; the zeroed pad extends the frame's trailing gap, where the lines already idle LOW.
    return static_cast<uint8_t*>(callocCaps(roundToDma(bytes, align), caps, align ? align : 4));
}

void prepare(Core& c) {
    lcd_cam_dev_t* dev = c.hal.dev;
    // Data phase only: no command or dummy cycles; `data_cycles = 1` is a boolean ENABLE, and the peripheral clocks whatever the DMA chain feeds it and stops when the chain ends (esp_lcd_panel_io_i80.c:778).
    lcd_ll_set_phase_cycles(dev, /*cmd=*/0, /*dummy=*/0, /*data=*/1);
    lcd_ll_set_blank_cycles(dev, 1, 1);
    lcd_ll_reset(dev);
    lcd_ll_fifo_reset(dev);   // discard any FIFO residue from the previous transfer
}

bool start(Core& c) {
    // Start the transfer engine first, so the peripheral consumes once data has reached its queue. The settle is the sibling's, shortened: at these clocks the queue fills far faster than one word period, which keeps the inter-frame gap short.
    if (gdma_start(c.dma, gdma_link_get_head_addr(c.link)) != ESP_OK) return false;
    esp_rom_delay_us(1);
    lcd_ll_start(c.hal.dev);
    return true;
}

// The engine stops before its descriptors are rewritten, so no in-flight prefetch reads a half-edited link.
void stopDma(Core& c) { gdma_stop(c.dma); }

void abort(Core& c) {
    lcd_ll_stop(c.hal.dev);
    gdma_stop(c.dma);
}

void destroy(Core& c) {
    // GDMA teardown FIRST: a refill runs in the EOF ISR, so stopping and deleting the channel (gdma_del_channel detaches the ISR) guarantees no refill fires into a buffer about to be freed.
    if (c.dma) {
        gdma_stop(c.dma);
        gdma_disconnect(c.dma);
        gdma_del_channel(c.dma);
        c.dma = nullptr;
    }
    if (c.link) {
        gdma_del_link_list(c.link);
        c.link = nullptr;
    }
    // The peripheral stopped right after the engine, so it clocks no stale word onto a pin while the pins go back.
    if (c.hal.dev) {
        lcd_ll_stop(c.hal.dev);
        PERIPH_RCC_ATOMIC() {
            lcd_ll_enable_clock(c.hal.dev, false);
        }
    }
    // Each route back to plain GPIO after the GDMA barrier, keeping its inversion so a line idles inactive: an inverted HUB75 OE stays high, the panel dark.
    for (uint8_t i = 0; i < c.routedPinCount; i++) {
        const bool inverted = (c.routedInverted >> i) & 1u;
        if (inverted) gpio_set_level(static_cast<gpio_num_t>(c.routedPins[i]), 0);   // the latch low, so the inverted line idles high whatever an earlier driver left in it
        esp_rom_gpio_connect_out_signal(c.routedPins[i], SIG_GPIO_OUT_IDX, inverted, false);
    }
    c.routedPinCount = 0;
    if (c.routedWrGpio >= 0) {
        esp_rom_gpio_connect_out_signal(static_cast<uint16_t>(c.routedWrGpio), SIG_GPIO_OUT_IDX,
                                        false, false);
        c.routedWrGpio = -1;
    }
    // Release the bus-clock reference taken in initPeripheral: the peripheral powers down when the last holder, this core or an esp_lcd bus, lets go. Mirrors esp_lcd_del_i80_bus, esp_lcd_panel_io_i80.c:305.
    if (c.clockAcquired) {
        PERIPH_RCC_RELEASE_ATOMIC(soc_lcd_i80_signals[kBusId].module, ref_count) {
            if (ref_count == 0) lcd_ll_enable_bus_clock(kBusId, false);
        }
        c.clockAcquired = false;
    }
    // And the clock-source reference initPeripheral took, as esp_lcd_del_i80_bus releases it.
    if (c.sourceEnabled) {
        esp_clk_tree_enable_src(static_cast<soc_module_clk_t>(LCD_CLK_SRC_DEFAULT), false);
        c.sourceEnabled = false;
    }
}

}  // namespace mm::platform::lcdcam

#endif  // SOC_LCDCAM_I80_LCD_SUPPORTED
