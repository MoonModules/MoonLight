/// The peripheral half of the panel driver: the bus, the frame buffer, and the continuous scan.
///
/// The driver above applies correction and encodes the rendered frame into bit planes; no domain logic lives here.
///
/// @technical
///
/// ## The output is continuous, not one-shot
///
/// A strand latches and holds a frame; a panel lights only while clocked, unlike every other output seam. So the start arms one endless scan of the buffer, the driver writes each frame into it while it scans, a tear lasting at most one scan, and no call transmits per frame.
///
/// Where the buffer is cached (the P4), `hub75Commit` writes the encoded frame back after each encode so the engine reads what the encoder wrote.
///
/// ## One circular chain, no CPU
///
/// esp_lcd owns its descriptors and closes every transaction, so a plane read by several nodes and a chain that loops both take a chain of our own; on it the refill gap between scans is gone too, which lifted a 64x64 panel at 6-bit from 1,516 Hz to 1,626 Hz.
///
/// LCD_CAM scans through the shared core (platform_esp32_lcdcam.h): the displayed frame is the runs of `hub75ForEachRun`, each cut into nodes of at most 4092 bytes, and the last node links back to the first.
///
/// A repeated plane is its run on as many nodes as it repeats, so the engine reads the frame again and again by itself.
///
/// Only the chain's last node carries the end-of-frame mark; its interrupt only counts the chain's laps, since the handler sits in instruction memory and a flash write can switch the cache off under it.
///
/// The chain is ours and revisited: the engine's write-back stays off, or it clears each owner bit and halts at the second lap, and the owner check stays off. One buffer is one node, so each chunk is its own buffer, the same frame bytes under many nodes. The link list is sized to exactly the node count, since the SDK would wrap a mount past its pool silently.
///
/// The data lanes the layout leaves as holes (bits 6, 7 and 15) and the address lines a scan rate does not use have no pad; the shift clock is the peripheral's write strobe.
///
/// ## Why the narrow capability guard
///
/// A panel port needs fourteen pins on one bus, which rules the classic chip out, so there is no backend for it and the broad macro would only compile dead code onto it.
///
/// ## The frame must be internal memory
///
/// The peripheral keeps clocking while the transfer engine lags on external reads, which at 20 MHz tears every scan; one chip's external region cannot transfer at all.
///
/// So a frame that does not fit internal memory is refused with the depth to lower: a panel that says why rather than one that scans torn. The chain's nodes count in the same budget, 12 bytes each on the S3 and 16 on the P4.

#include "platform/platform.h"
// The wire format, for the frame size: one home for it, shared with the driver that encodes.
#include "platform/Hub75Bus.h"

#include "sdkconfig.h"
#include "soc/soc_caps.h"

#define MM_HUB75_LCDCAM  SOC_LCDCAM_I80_LCD_SUPPORTED
#define MM_HUB75_PARLIO   (SOC_PARLIO_SUPPORTED && SOC_PARLIO_TX_UNIT_MAX_DATA_WIDTH >= 16)

#if MM_HUB75_LCDCAM || MM_HUB75_PARLIO

#if MM_HUB75_LCDCAM
#include "platform/esp32/platform_esp32_lcdcam.h"
#endif
#if MM_HUB75_PARLIO
#include "driver/parlio_tx.h"
#include "hal/parlio_periph.h"   // soc_parlio_signals: the same, for Parlio
#endif
#include "esp_rom_gpio.h"
#include "esp_heap_caps.h"
#include "platform/esp32/platform_esp32_heap.h"   // allocCaps, freeCaps: MoonLight's blocks, counted
#include "esp_timer.h"
#include "driver/gpio.h"
#include "esp_private/gdma_link.h"   // the chain mount

#include <atomic>
#include <new>

namespace mm::platform {

namespace {

constexpr uint32_t kPclkHz = mm::kHub75PclkHz;   // the shift clock, whose one home is the refresh math

// Parlio's ceiling, PER_FRAME's 0x7FFFF bits, is 65,535 bytes at any bus width (as platform_esp32_parlio.cpp records), which makes a large wall an LCD_CAM job.
constexpr size_t kParlioMaxTransferBytes = 0x7FFFF / 8;

const char* g_lastError = nullptr;

// The OE bit means lit and the panel's OE is active low, so the pin is re-routed inverted and an idle bus is dark (Hub75Bus.h, "The bus word").
constexpr uint8_t kOeLane = Hub75Layout{}.oe;
// The bus lanes the layout uses, bit 0 (R1) to bit 14 (OE); the 16-bit bus's bit 15 is a hole.
constexpr size_t kBusLanes = 15;
#if MM_HUB75_PARLIO
void invertOe(gpio_num_t oe, int signal) { esp_rom_gpio_connect_out_signal(oe, signal, true, false); }
#endif

struct Hub75State : platform::InternalRamObject {
    Hub75Backend backend = Hub75Backend::LcdCam;
#if MM_HUB75_LCDCAM
    lcdcam::Core lcd;                      // the peripheral, its pins, the channel and the circular chain
    bool cached = false;                   // the frame sits in cached memory: hub75Commit writes it back
#endif
#if MM_HUB75_PARLIO
    parlio_tx_unit_handle_t parlio = nullptr;
    gpio_num_t parlioOe = GPIO_NUM_NC;     // held inactive after teardown, which leaves every data pin floating
#endif
    uint8_t* frame = nullptr;
    size_t   frameBytes = 0;
    // ATOMIC: the EOF callbacks read this to decide whether to touch `frame`, and teardown clears it from a task. A plain bool orders nothing between the two, so a callback could pass the check and then read a freed frame.
    std::atomic<bool> running{false};
    // Scans counted by the completion callback, so refresh is measured rather than calculated; atomic, as it crosses from the interrupt to the status tick.
    std::atomic<uint32_t> scans{0};
    uint32_t lapsPerEof = 1;               // laps the chain holds, each end-of-chain interrupt counting that many scans
    uint32_t windowStartUs = 0;
    std::atomic<uint32_t> refreshHz{0};
};

// A panel is lit only while clocked: both backends loop the buffer on their own, so their callbacks only count a finished scan.
#if MM_HUB75_LCDCAM
// The chain's last node was consumed: as many scans as the chain holds laps. In instruction memory (cache-safe), touching the counter alone.
bool IRAM_ATTR hub75EofCb(gdma_channel_handle_t, gdma_event_data_t*, void* ctx) {
    auto* st = static_cast<Hub75State*>(ctx);
    if (!st || !st->running.load(std::memory_order_acquire)) return false;
    st->scans.fetch_add(st->lapsPerEof, std::memory_order_relaxed);
    return false;
}
#endif

#if MM_HUB75_PARLIO
// Parlio counts only: the unit loops the buffer on its own, so re-arming here would queue a second transmission against a transfer that never ends.
bool IRAM_ATTR hub75ParlioDoneCb(parlio_tx_unit_handle_t,
                                 const parlio_tx_done_event_data_t*, void* ctx) {
    auto* st = static_cast<Hub75State*>(ctx);
    if (!st || !st->running.load(std::memory_order_acquire)) return false;
    st->scans.fetch_add(1, std::memory_order_relaxed);
    return false;
}
#endif

void destroyState(Hub75State* st) {
    if (!st) return;
    // Order matters: clear the flag, stop the engine (lcdcam::destroy deletes the channel, which detaches the callback), and only then free the frame the engine reads.
    st->running.store(false, std::memory_order_release);
#if MM_HUB75_LCDCAM
    if (st->backend == Hub75Backend::LcdCam) lcdcam::destroy(st->lcd);
#endif
#if MM_HUB75_PARLIO
    if (st->parlio) {
        parlio_tx_unit_disable(st->parlio);
        parlio_del_tx_unit(st->parlio);
        // The delete disables every data pin's output, so OE would float and a row could stay lit: it is driven inactive, high, as the inverted signal idled it.
        if (st->parlioOe != GPIO_NUM_NC) {
            gpio_set_direction(st->parlioOe, GPIO_MODE_OUTPUT);
            gpio_set_level(st->parlioOe, 1);
        }
    }
#endif
    if (st->frame) freeCaps(st->frame);
    delete st;
}

/// Every panel line in the bit order the layout declares; false when one is unset, such a port being dark rather than degraded.
bool buildPinOrder(const Hub75Pins& p, uint8_t scanRate, gpio_num_t* out) {
    constexpr uint16_t kUnset = 0xFFFF;
    // Bits 0-5: color. Bits 8-12: address. 13: latch. 14: OE. The gap at 6-7 is deliberate, because it matches Hub75Layout, which the encoder reads, so encoder and bus agree on every bit.
    const uint16_t order[kBusLanes] = {
        p.r1, p.g1, p.b1, p.r2, p.g2, p.b2,
        kUnset, kUnset,               // 6, 7: unused by the default layout
        p.a, p.b, p.c, p.d, p.e,
        p.lat, p.oe,
    };
    // Address lines this panel's scan rate uses: a 1/4 panel uses A-B, and a 1/8 panel leaves D and E unwired.
    const uint8_t addrBits = mm::hub75AddressBits(scanRate);

    for (size_t bit = 0; bit < kBusLanes; bit++) {
        const bool isAddr = (bit >= 8 && bit <= 12);
        const bool needed = !isAddr || (bit - 8) < addrBits;
        if (!needed || order[bit] == kUnset) {
            // An unneeded or unwired line still occupies its bus position: the encoder puts data at fixed bit offsets, so a hole cannot shift the lines above it. NC parks it.
            out[bit] = GPIO_NUM_NC;
            continue;
        }
        out[bit] = static_cast<gpio_num_t>(order[bit]);
    }

    // The lines without which nothing lights.
    const uint16_t required[] = {p.r1, p.g1, p.b1, p.r2, p.g2, p.b2,
                                 p.clk, p.lat, p.oe};
    for (uint16_t pin : required) {
        if (pin == kUnset) return false;
    }
    for (uint8_t i = 0; i < addrBits; i++) {
        if (order[8 + i] == kUnset) return false;
    }
    return true;
}

}  // namespace

const char* hub75LastError() { return g_lastError; }

size_t hub75DescriptorBytes(Hub75Backend backend) {
#if MM_HUB75_LCDCAM
    return backend == Hub75Backend::LcdCam ? lcdcam::kDescriptorBytes : 0;
#else
    (void)backend;
    return 0;
#endif
}

bool hub75BackendAvailable(Hub75Backend backend, size_t frameBytes) {
    if (backend == Hub75Backend::Pio || backend == Hub75Backend::Gpio) return false;   // the Pi backends: no RP1 PIO block and no Pi header on an ESP32, and this guard keeps their ask out of the Parlio branch below
    if (backend == Hub75Backend::LcdCam) {
#if MM_HUB75_LCDCAM
        // LCD_CAM has no transfer-size cap of its own: the frame size is a memory question (internal DRAM first, see the allocation in hub75Init).
        (void)frameBytes;
        return true;
#else
        return false;
#endif
    }
#if MM_HUB75_PARLIO
    // Parlio's single-shot transfer caps at 65,535 bytes, width-invariant. Offering it for a frame that cannot fit would be a choice that fails at init, so the ceiling is part of "available".
    return frameBytes <= kParlioMaxTransferBytes;
#else
    (void)frameBytes;
    return false;
#endif
}

bool hub75Init(Hub75Handle& h, Hub75Backend backend, const Hub75Pins& pins, const Hub75Geometry& geometry) {
    hub75Deinit(h);
    g_lastError = nullptr;

    if (backend == Hub75Backend::Pio || backend == Hub75Backend::Gpio) {
        g_lastError = "Pi PIO and Pi GPIO drive a Raspberry Pi's header, not an ESP32";
        return false;
    }

    // The port's own rule: a real panel is 1/4, 1/8, 1/16 or 1/32, and buildPinOrder derives the address width from it.
    const uint8_t scanRate = geometry.scanRate;
    if (scanRate != 4 && scanRate != 8 && scanRate != 16 && scanRate != 32) {
        g_lastError = "scan rate must be 1/4, 1/8, 1/16 or 1/32";
        return false;
    }

    // The size comes from the encoder, which is the one home for the wire format. Recomputing it here is how the two silently disagreed: this must be the exact buffer hub75Encode writes, or a correct encode overruns the DMA frame.
    mm::Hub75Geometry geo = geometry;
    if (backend != Hub75Backend::LcdCam) geo.transitionBit = 0;   // only LCD_CAM repeats planes
    if (geo.bitDepth > hub75MaxBitDepth(backend) || !geo.valid()) {
        g_lastError = "the panel size, scan rate or bit depth is outside what the port encodes";
        return false;
    }

    gpio_num_t busPins[kBusLanes] = {};
    if (!buildPinOrder(pins, scanRate, busPins)) {
        g_lastError = "a HUB75 line is unset: every color, address and control pin is required";
        return false;
    }
    const size_t frameBytesPre = geo.frameBytes();
    if (!hub75BackendAvailable(backend, frameBytesPre)) {
        // Named, never substituted: a user keeping LCD_CAM free for strips must hear that the panel does not fit Parlio.
        g_lastError = (backend == Hub75Backend::Parlio)
            ? "this panel is too big for Parlio (65,535 byte limit): use LCD_CAM or lower the depth"
            : "this chip has no LCD_CAM";
        return false;
    }
    // Taken once the backend is known to fit, so a refused panel leaves the USB pads where they were; the clock with the bus, on either backend.
    for (size_t i = 0; i < kBusLanes; i++) gpioTake(busPins[i]);
    gpioTake(pins.clk);

    auto* st = new (std::nothrow) Hub75State();
    if (!st) {
        g_lastError = "out of memory";
        return false;
    }
    st->backend = backend;

    if (backend == Hub75Backend::Parlio) {
#if MM_HUB75_PARLIO
        parlio_tx_unit_config_t cfg = {};
        cfg.clk_src = PARLIO_CLK_SRC_DEFAULT;
        cfg.data_width = 16;              // the layout puts OE at bit 14
        cfg.clk_in_gpio_num = GPIO_NUM_NC;
        cfg.valid_gpio_num = GPIO_NUM_NC;
        cfg.clk_out_gpio_num = static_cast<gpio_num_t>(pins.clk);
        // Parlio accepts an NC data lane, so the layout's holes (bits 6, 7 and 15) stay unparked.
        for (size_t i = 0; i < 16; i++) {
            cfg.data_gpio_nums[i] = (i < kBusLanes) ? busPins[i] : GPIO_NUM_NC;
        }
        cfg.output_clk_freq_hz = kPclkHz;
        cfg.trans_queue_depth = 1;
        cfg.max_transfer_size = frameBytesPre;
        // The edge the panel's chips sample on: rising for most, falling for some, and the wrong one puts every pixel one column over.
        cfg.shift_edge = pins.clkFalling ? PARLIO_SHIFT_EDGE_NEG : PARLIO_SHIFT_EDGE_POS;
        if (parlio_new_tx_unit(&cfg, &st->parlio) != ESP_OK) {
            g_lastError = "could not claim the Parlio unit: is another driver using it?";
            destroyState(st);
            return false;
        }
        invertOe(busPins[kOeLane], soc_parlio_signals[0].tx_units[0].data_sigs[kOeLane]);
        st->parlioOe = busPins[kOeLane];
        parlio_tx_event_callbacks_t cbs = {};
        cbs.on_trans_done = hub75ParlioDoneCb;
        parlio_tx_unit_register_event_callbacks(st->parlio, &cbs, st);
        parlio_tx_unit_enable(st->parlio);
#else
        g_lastError = "this chip has no Parlio";
        destroyState(st);
        return false;
#endif
    } else {
#if MM_HUB75_LCDCAM
    // The bus is 16 bits wide because the layout puts OE at bit 14: the color and control lines do not fit in 8. WR is the panel's shift clock, on the edge the panel's chips sample on.
    if (!lcdcam::initPeripheral(st->lcd, {16, kPclkHz, pins.clkFalling})) {
        g_lastError = "the LCD peripheral would not start: is another driver using it?";
        destroyState(st);
        return false;
    }
    lcdcam::PinMap pm;
    for (size_t i = 0; i < kBusLanes; i++) {
        if (busPins[i] != GPIO_NUM_NC) pm.data[i] = busPins[i];
    }
    pm.dataInvertMask = static_cast<uint16_t>(1u << kOeLane);
    pm.wr = pins.clk;
    lcdcam::configureGpio(st->lcd, pm);

    // Write-back off and the owner check off on a chain the engine revisits, internal RAM only, the handler in instruction memory: @xref{one-circular-chain-no-cpu|why each one}.
    lcdcam::ChannelConfig ch;
    ch.internalOnly = true;
    ch.cacheSafeIsr = true;
    ch.onEof = hub75EofCb;
    ch.user = st;
    size_t intAlign = 0, extAlign = 0;
    if (!lcdcam::openChannel(st->lcd, ch) || !lcdcam::dmaAlignment(st->lcd, intAlign, extAlign)) {
        g_lastError = "the LCD DMA channel would not open: is another driver using it?";
        destroyState(st);
        return false;
    }
    // Internal transfer-capable memory and only that: @xref{the-frame-must-be-internal-memory|why external fails at this clock}. The mounted length rounds up to the channel's alignment, the zero pad idling dark after the frame.
    const size_t align = intAlign > 4 ? intAlign : 4;
    st->frame = lcdcam::allocFrame(st->lcd, frameBytesPre, /*psram=*/false);
    if (!st->frame) {
        g_lastError = "the panel frame does not fit in memory: lower the bit depth";
        destroyState(st);
        return false;
    }
    const size_t mountBytes = lcdcam::roundToDma(frameBytesPre, align);
    st->lapsPerEof = mm::hub75LapsPerEof(geo, kPclkHz);
    const size_t nodes = mm::hub75ChainNodes(geo, align) * st->lapsPerEof;
    // One node per chunk and exactly that many in the list: a mount past the pool wraps silently.
    if (nodes == 0 || !lcdcam::newLinkList(st->lcd, nodes)) {
        g_lastError = "the LCD DMA chain would not build: lower the bit depth";
        destroyState(st);
        return false;
    }
    bool mounted = true;
    size_t node = 0;
    mm::hub75ForEachNode(geo, align, mountBytes, st->lapsPerEof, [&](size_t start, size_t length, bool final) {
        gdma_buffer_mount_config_t mount = {};
        mount.buffer = st->frame + start;
        mount.length = length;
        mount.flags.mark_eof = final;   // one interrupt per chain, counting its laps
        mount.flags.mark_final = final ? GDMA_FINAL_LINK_TO_HEAD : GDMA_FINAL_LINK_TO_DEFAULT;
        mounted = mounted && gdma_link_mount_buffers(st->lcd.link, static_cast<int>(node++), &mount, 1, nullptr) == ESP_OK;
    });
    if (!mounted) {
        g_lastError = "the LCD DMA chain would not mount";
        destroyState(st);
        return false;
    }
#else
        g_lastError = "this chip has no LCD_CAM";
        destroyState(st);
        return false;
#endif
    }

    if (backend == Hub75Backend::Parlio) {
        // Internal transfer-capable memory and only that: @xref{the-frame-must-be-internal-memory|why external fails at this clock}.
        st->frame = static_cast<uint8_t*>(callocCaps(frameBytesPre, MALLOC_CAP_DMA));
    }
    if (!st->frame) {
        g_lastError = "the panel frame does not fit in memory: lower the bit depth";
        destroyState(st);
        return false;
    }
    st->frameBytes = frameBytesPre;
#if MM_HUB75_LCDCAM
    st->cached = lcdcam::isCached(st->frame);   // asked once, here: the answer is a flash call
#endif
    st->windowStartUs = static_cast<uint32_t>(esp_timer_get_time());

    h.impl = st;
    return true;
}

uint8_t* hub75Buffer(const Hub75Handle& h) MM_NONBLOCKING {
    return h.impl ? static_cast<Hub75State*>(h.impl)->frame : nullptr;
}

void hub75Commit(Hub75Handle& h) MM_NONBLOCKING {
#if MM_HUB75_LCDCAM
    auto* st = static_cast<Hub75State*>(h.impl);
    if (st && st->cached && st->frame) lcdcam::writeBackToDma(st->frame, st->frameBytes);
#else
    (void)h;
#endif
}

bool hub75Start(Hub75Handle& h) {
    auto* st = static_cast<Hub75State*>(h.impl);
    if (!st || !st->frame) return false;
    if (st->running.load(std::memory_order_acquire)) return true;   // starting twice would restart the chain
    st->running.store(true, std::memory_order_release);
    bool ok = false;
    if (st->backend == Hub75Backend::Parlio) {
#if MM_HUB75_PARLIO
        parlio_transmit_config_t xcfg = {};
        // Repeat forever until the unit is disabled: this is what keeps the panel clocked without an ISR re-arming it, and it is why the Parlio done callback only counts.
        xcfg.flags.loop_transmission = 1;
        // Parlio counts in BITS, the one API difference from the LCD_CAM path.
        ok = st->parlio && parlio_tx_unit_transmit(st->parlio, st->frame,
                                                   st->frameBytes * 8, &xcfg) == ESP_OK;
#endif
    } else {
#if MM_HUB75_LCDCAM
        // The zeroed frame written back before the first scan, since a cached buffer's memory still holds what was there; then the chain loops by itself until teardown.
        hub75Commit(h);
        lcdcam::prepare(st->lcd);
        ok = lcdcam::start(st->lcd);
#endif
    }
    if (!ok) {
        st->running.store(false, std::memory_order_release);
        g_lastError = "the panel scan would not start";
    }
    return ok;
}

uint32_t hub75RefreshHz(const Hub75Handle& h) MM_NONBLOCKING {
    auto* st = static_cast<Hub75State*>(h.impl);
    if (!st || !st->running.load(std::memory_order_acquire)) return 0;
    // Averaged over a ~1 s window, recomputed on read. Cheap enough for a 1 Hz status poll, and it keeps the ISR down to one increment.
    const uint32_t now = static_cast<uint32_t>(esp_timer_get_time());
    const uint32_t elapsed = now - st->windowStartUs;
    if (elapsed >= 1'000'000u) {
        const uint32_t scans = st->scans.exchange(0, std::memory_order_relaxed);
        st->refreshHz.store(static_cast<uint32_t>((static_cast<uint64_t>(scans) * 1'000'000u) / elapsed), std::memory_order_relaxed);
        st->windowStartUs = now;
    }
    return st->refreshHz.load(std::memory_order_relaxed);
}

const char* hub75Backend(const Hub75Handle& h) {
    auto* st = static_cast<Hub75State*>(h.impl);
    return st ? hub75BackendLabel(st->backend) : nullptr;
}

void hub75Deinit(Hub75Handle& h) {
    destroyState(static_cast<Hub75State*>(h.impl));
    h.impl = nullptr;
}

}  // namespace mm::platform

#else   // MM_HUB75_LCDCAM || MM_HUB75_PARLIO is false

namespace mm::platform {

// Inert on silicon without the peripheral (the classic ESP32). The driver reports the cause, the same allocate-and-degrade rule every other output seam follows.
const char* hub75LastError() { return "HUB75 needs an ESP32-S3, P4 or S31"; }
bool hub75BackendAvailable(Hub75Backend, size_t) { return false; }
size_t hub75DescriptorBytes(Hub75Backend) { return 0; }
bool hub75Init(Hub75Handle&, Hub75Backend, const Hub75Pins&, const Hub75Geometry&) {
    return false;
}
uint8_t* hub75Buffer(const Hub75Handle&) MM_NONBLOCKING { return nullptr; }
void hub75Commit(Hub75Handle&) MM_NONBLOCKING {}
bool hub75Start(Hub75Handle&) { return false; }
uint32_t hub75RefreshHz(const Hub75Handle&) MM_NONBLOCKING { return 0; }
const char* hub75Backend(const Hub75Handle&) { return nullptr; }
void hub75Deinit(Hub75Handle&) {}

}  // namespace mm::platform

#endif  // MM_HUB75_LCDCAM || MM_HUB75_PARLIO
