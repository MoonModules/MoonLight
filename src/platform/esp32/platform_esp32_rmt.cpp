/// The peripheral half of the symbol-based LED driver.
///
/// The driver above applies correction and hands down the wire bytes; this file owns the channel, the bit expansion, transmit and wait, and the receive side the loopback test uses.
///
/// @technical
///
/// ## The wire-byte path
///
/// Each byte becomes eight symbols on the way to the peripheral, most significant first, using the two bit shapes the timing call programs. Where the peripheral has its own memory access the SDK's encoder expands them; on the classic chip, the S2 and the C3 the high-priority refill does it inline, so the caller keeps three or four bytes per light and a long strand fits internal memory.
///
/// ## The high-priority refill
///
/// The SDK driver keeps the channel and is bypassed for the transmit itself, because its interrupt runs at a level every critical section masks, which let a refill arrive late. The interrupt source on the second core is rerouted by hand to a high-priority vector, and this code plays each frame out of the channel's memory one half-block at a time from the driver's frame buffer.
///
/// The classic chip, the S2 and the C3 take it, the three chips whose RMT lacks DMA: on the two Xtensa chips the source goes to a level-5 vector, on the classic's second core and on the S2's one core, above the radio's and the USB port's interrupts; on the C3, one core shared with the radio, the line the SDK routed it to takes our handler at the lowest priority a critical section leaves unmasked.
///
/// It lives at file scope outside every namespace, since the assembly bridge calls the handler by its plain name and the peripheral memory is a linker symbol; an anonymous namespace would remove the external linkage both need. Everything the handler touches is in internal memory, so it also runs through a cache-off window, which a flash write opens on both cores.
///
/// ## The channel is created on the second core
///
/// A channel's refill interrupt binds to the core that creates it, and initialization runs on the main task, which is pinned to the first core with the radio. So the driver ticked on one core while its interrupt lived with the radio on the other, and every radio burst above the interrupt's ceiling delayed a refill past its deadline, leaving the strand a few wrong lights at any light count.
///
/// More memory blocks softened it, while a higher priority and halved lights left it unchanged. The vendor's maintainer names this fix: create the channel on the core the radio is off, from a pinned one-shot task (the inter-processor call runs on a small stack). Teardown hops to the allocating core by itself, so the hop is unconditional on every chip.
///
/// ## Re-routing after every channel creation
///
/// Creating a channel routes the source back to the driver's own vector each time, and a config change re-creates the channel. A once-only guard let the second initialization hand the threshold events to the driver's handler, which has no transaction to read, and dereferences a null pointer. A boot loop some ten seconds in, when the network coming up triggered the second sweep.
///
/// ## A refill has half a block to arrive
///
/// The channel's memory plays as two halves: while one goes out, the refill writes the other, so a refill arrives within one half's wire time of the last or the peripheral replays stale symbols, the strip lit partly and out of order.
///
/// A strand holds its share of the transmit memory blocks, all of them for a lone strand, since a half twice as long gives each refill twice the time. On the classic chip, whose receive draws on the same channels, the share leaves one block for a receiver.
///
/// Each refill's gap from the last is timed in CPU cycles, at the high-priority handler on those three chips and around the SDK's encoder, which its refill interrupt calls, on the rest. The driver reads the longest gap of each second against the half's wire time as its headroom.
///
/// ## A timed-out transfer is left alone
///
/// Cancelling one on the classic chip while it is active triggers a watchdog panic, a worse failure than a dropped frame. It self-heals: the next tick re-encodes and transmits again, or skips waiting if the channel is busy. The result still matters, because re-encoding a timed-out frame in flight rewrites bytes the peripheral is clocking out, which shows as a few lights in the wrong color.
///
/// ## Riding a live pipeline means re-arming until a whole frame lands
///
/// Each capture takes ONE run of pulses ending at the next long gap, the strand's reset. A controlled transmit starts the run at the frame start, so one arm yields the whole frame; a free-running pipeline lands an arm mid-frame, so it re-arms until a long enough run arrives. The bounded budget fits INSIDE the outer ceiling.

#include "platform/platform.h"
#include "platform/loopback_verify.h"   // the bit-verify every loopback shares
#include "platform/RmtRefill.h"         // rmtFillHalf: the expansion the high-priority refill runs

#include "driver/rmt_tx.h"
#include "driver/rmt_rx.h"
#include "driver/rmt_encoder.h"
#include "driver/gpio.h"   // continuity pre-check in the loopback self-test
#include "soc/soc_caps.h"  // SOC_RMT_MEM_WORDS_PER_CHANNEL (64 classic, 48 S3)
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "rom/ets_sys.h"   // ets_delay_us for the reset gap

#include "esp_heap_caps.h"   // MALLOC_CAP_*, the loopback capture buffer's memory type
#include "platform/esp32/platform_esp32_heap.h"   // allocCaps, freeCaps: MoonLight's blocks, counted
#include "esp_timer.h"       // timed first transmit
#include "esp_log.h"
#include "esp_cpu.h"           // esp_cpu_get_cycle_count: the refill timing
#include "esp_rom_sys.h"       // esp_rom_get_cpu_ticks_per_us, and esp_rom_route_intr_matrix on the Xtensa chips
// Every chip whose RMT lacks DMA runs the refill in our own high-priority handler, since the refill interrupt is then the whole timing story: a rule on the capability, so a new chip takes it or fails to compile. @xref{the-high-priority-refill|Why}.
#if SOC_RMT_SUPPORTED && !SOC_RMT_SUPPORT_DMA
#define MM_RMT_HI 1
#else
#define MM_RMT_HI 0
#endif
#if MM_RMT_HI
#include "esp_memory_utils.h"     // esp_ptr_internal: the ISR may only read internal RAM
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"        // vTaskDelay in the polled wait
#include "hal/rmt_ll.h"
#include "soc/rmt_struct.h"       // RMT
#include "soc/gpio_struct.h"      // GPIO.func_out_sel_cfg: which channel a pin got
#include "soc/gpio_sig_map.h"     // RMT_SIG_OUT0_IDX
#include "soc/interrupts.h"       // ETS_RMT_INTR_SOURCE
#if CONFIG_IDF_TARGET_ESP32
#include "soc/dport_reg.h"        // the interrupt matrix map registers, read back after routing
#elif __XTENSA__
#include "soc/interrupt_reg.h"    // the S2's one map register, read back after routing
#include "soc/dport_access.h"
#else
#include "soc/interrupt_core0_reg.h"   // the line the RMT source is routed to
#include "riscv/rv_utils.h"            // RVHAL_EXCM_LEVEL: the threshold a critical section raises
#endif
#endif

#include <cstdlib>
#include <cstring>
#include <functional>  // the transmit callback the shared frame loopback takes
#include <new>      // std::nothrow

#if MM_RMT_HI
// The high-priority refill: @xref{the-high-priority-refill|why it bypasses the driver's own interrupt}.
struct RmtHiChannel {
    const uint8_t* cur = nullptr;    // next WIRE BYTE to expand
    const uint8_t* end = nullptr;    // one past the last
    uint32_t sym0 = 0;               // the symbol a 0 bit expands to
    uint32_t sym1 = 0;               // ... and a 1 bit
    uint16_t half = 0;               // symbols per half-block (the threshold)
    uint16_t offset = 0;             // where the next half goes: 0 or `half`
    volatile bool busy = false;      // a frame is on the wire
    volatile bool timing = false;    // false until the frame's first refill, which sets the mark the next ones time from
    volatile uint32_t lastCycles = 0;   // the CPU cycle count at the last refill
    volatile uint32_t worstGap = 0;     // the longest gap between two refills since the stats were read
};
static RmtHiChannel s_hi[RMT_LL_CHANS_PER_INST];

// RMTMEM is a linker-provided address; the IDF types it in a private header, so the same layout is declared here: the channels' blocks contiguous, which is what lets a channel that owns several blocks be addressed as one run past its own.
struct RmtHiMem { struct { volatile uint32_t data32[SOC_RMT_MEM_WORDS_PER_CHANNEL]; } chan[RMT_LL_CHANS_PER_INST]; };
extern "C" RmtHiMem RMTMEM;
#if __XTENSA__
extern "C" void ld_include_rmt_hi_vector();   // forces the .S object to link (the vector symbol is weak elsewhere)
#else
static constexpr int kHiLevel = RVHAL_EXCM_LEVEL + 1;   // the lowest priority a critical section leaves unmasked
#endif

// Copy the next half-block for `ch`. Runs at level 5: no RTOS, no logging, no cache-dependent memory. A frame shorter than the remaining half ends with a zero symbol, which the peripheral treats as end-of-transmission and raises TX_DONE on.
static void IRAM_ATTR rmtHiFill(uint8_t ch) {
    RmtHiChannel& c = s_hi[ch];
    // The wire bytes are expanded here rather than copied as symbols: the resident buffer stays at a few bytes per light instead of thirty-two per byte, and it must be internal memory, which a classic chip has too little of for the expanded form.
    c.cur = mm::platform::detail::rmtFillHalf(c.cur, c.end, &RMTMEM.chan[ch].data32[c.offset], c.half, c.sym0, c.sym1);
    c.offset = static_cast<uint16_t>(c.offset ? 0 : c.half);
}

// Time a refill against the last: @xref{a-refill-has-half-a-block-to-arrive|the headroom it measures}.
static inline void IRAM_ATTR rmtHiTime(RmtHiChannel& c) {
    const uint32_t now = esp_cpu_get_cycle_count();
    const uint32_t gap = now - c.lastCycles;
    if (c.timing && gap > c.worstGap) c.worstGap = gap;
    c.timing = true;
    c.lastCycles = now;
}

// The level-5 handler: called from rmt_hi_vector.S on the Xtensa chips, from the generic vector on RISC-V; must return promptly and must clear what it handles, the interrupt is level-triggered.
extern "C" void IRAM_ATTR rmtHiIsr(void*) {
    const uint32_t st = RMT.int_st.val;
    uint32_t served = 0;
    // The transmit channels only: on the C3 the receive channels' bits sit where TX_DONE(2..3) and TX_THRES(2..3) would.
    for (uint8_t ch = 0; ch < RMT_LL_TX_CANDIDATES_PER_INST; ch++) {
        served |= RMT_LL_EVENT_TX_THRES(ch) | RMT_LL_EVENT_TX_DONE(ch);
        const uint32_t thres = RMT_LL_EVENT_TX_THRES(ch), done = RMT_LL_EVENT_TX_DONE(ch);
        if (st & thres) {
            rmt_ll_clear_interrupt_status(&RMT, thres);
            if (s_hi[ch].busy) { rmtHiTime(s_hi[ch]); rmtHiFill(ch); }
        }
        if (st & done) {
            rmt_ll_clear_interrupt_status(&RMT, done);
            s_hi[ch].busy = false;
            rmt_ll_enable_interrupt(&RMT, thres | done, false);
        }
    }
    // A level-triggered line fires until every source is cleared, so any other event (a receive channel's) is cleared and switched off: it has no handler while this one owns the line.
    if (const uint32_t other = st & ~served) {
        rmt_ll_clear_interrupt_status(&RMT, other);
        rmt_ll_enable_interrupt(&RMT, other, false);
    }
}

// Which peripheral channel the IDF handed this GPIO: the matrix records the output signal, and the RMT signals are consecutive from RMT_SIG_OUT0_IDX. The driver keeps the id private.
static uint8_t rmtHiChannelOf(uint8_t gpio) {
#if __XTENSA__
    const uint32_t sig = GPIO.func_out_sel_cfg[gpio].func_sel;
#else
    const uint32_t sig = GPIO.func_out_sel_cfg[gpio].out_sel;
#endif
    return (sig >= RMT_SIG_OUT0_IDX && sig < RMT_SIG_OUT0_IDX + RMT_LL_CHANS_PER_INST)
           ? static_cast<uint8_t>(sig - RMT_SIG_OUT0_IDX) : 0xFF;
}

// Whether the refill took the RMT interrupt, which every RMT channel shares, a receiver's included.
static bool s_hiRouted = false;

// Route the RMT source to the high-priority vector on this core, false leaving the SDK's refill; after EVERY channel creation: @xref{re-routing-after-every-channel-creation|why}.
static bool rmtHiRouteOnThisCore() {
#if !__XTENSA__
    // RISC-V needs no vector of its own: the generic one nests, so the line the SDK routed the source to takes our handler at a priority a critical section leaves unmasked.
    const uint32_t line = REG_READ(INTERRUPT_CORE0_RMT_INTR_MAP_REG) & INTERRUPT_CORE0_RMT_INTR_MAP;
    if (line == 0) { ESP_LOGW("rmt", "RMT source routed to no line; SDK refill"); return false; }
    // The SDK sets a line's priority again whenever it allocates it, so a freed line goes back as the SDK's.
    esp_cpu_intr_set_handler(static_cast<int>(line), rmtHiIsr, nullptr);
    esp_cpu_intr_set_priority(static_cast<int>(line), kHiLevel);
    esp_cpu_intr_enable(1u << line);
    ESP_LOGI("rmt", "level-%d refill: RMT source on line %lu", kHiLevel, static_cast<unsigned long>(line));
    s_hiRouted = true;
#else
#if defined(CONFIG_ESP_SYSTEM_CHECK_INT_LEVEL_5) || defined(CONFIG_BTDM_CTRL_HLI)
#error "level 5 is taken on this config (system check or Bluetooth HLI); the RMT refill needs it free"
#endif
    (void)&ld_include_rmt_hi_vector;
    constexpr uint32_t kVector = 26;   // level 5, "special" in the descriptor table, free here
    esp_rom_route_intr_matrix(esp_cpu_get_core_id(), ETS_RMT_INTR_SOURCE, kVector);
    esp_cpu_intr_enable(1u << kVector);
    // Read the routing back: the matrix map for this core's RMT source, and this core's INTENABLE. The IDF's esp_intr_enable re-programs the map (intr_alloc.c), so a later call on the driver's own handle undoes this; the readback proves it held.
#if CONFIG_IDF_TARGET_ESP32
    const uint32_t mapReg = esp_cpu_get_core_id() == 0
        ? DPORT_PRO_RMT_INTR_MAP_REG : DPORT_APP_RMT_INTR_MAP_REG;
#else
    const uint32_t mapReg = DPORT_PRO_RMT_INTR_MAP_REG;   // one core
#endif
    ESP_LOGI("rmt", "level-5 refill: RMT source routed to vector %lu on core %d; map reads %lu, INTENABLE 0x%08lx",
             static_cast<unsigned long>(kVector), static_cast<int>(esp_cpu_get_core_id()),
             static_cast<unsigned long>(DPORT_REG_READ(mapReg)),
             static_cast<unsigned long>(esp_cpu_intr_get_enabled_mask()));
    s_hiRouted = true;
#endif
    return true;
}

#endif  // MM_RMT_HI

namespace mm::platform {

bool irBlockedByLedRefill() MM_NONBLOCKING {
#if MM_RMT_HI
    return s_hiRouted;
#else
    return false;
#endif
}
void setTestIrBlockedByLedRefill(bool) {}

namespace {


// The SDK's encoder runs in its refill interrupt; this one wraps it and times each call: @xref{a-refill-has-half-a-block-to-arrive|why}.
struct RefillClock : InternalRamObject {   // internal RAM: the refill interrupt reads it with the cache off
    rmt_encoder_t base{};                    // first, so the SDK's handle is this object
    rmt_encoder_handle_t inner = nullptr;    // the bytes encoder doing the work
    volatile uint32_t lastCycles = 0;        // the CPU cycle count at the last call
    volatile uint32_t worstGap = 0;          // the longest gap between two refills since the stats were read
    volatile uint8_t calls = 0;              // this frame's calls: the fill before the start, then one a refill
};

size_t IRAM_ATTR refillClockEncode(rmt_encoder_t* e, rmt_channel_handle_t ch, const void* data, size_t size,
                                   rmt_encode_state_t* state) {
    auto* c = reinterpret_cast<RefillClock*>(e);
    const uint32_t now = esp_cpu_get_cycle_count();
    // Refill to refill only: the fill runs before the start, so the first refill's gap holds whatever ran in between.
    if (c->calls >= 2) {
        const uint32_t gap = now - c->lastCycles;
        if (gap > c->worstGap) c->worstGap = gap;
    } else {
        c->calls = static_cast<uint8_t>(c->calls + 1);
    }
    c->lastCycles = now;
    return c->inner->encode(c->inner, ch, data, size, state);
}
esp_err_t IRAM_ATTR refillClockReset(rmt_encoder_t* e) {
    auto* c = reinterpret_cast<RefillClock*>(e);
    return c->inner->reset(c->inner);
}
esp_err_t refillClockDel(rmt_encoder_t* e) {
    delete reinterpret_cast<RefillClock*>(e);   // the bytes encoder is the channel state's to delete
    return ESP_OK;
}

// Per-channel peripheral state, hidden behind RmtWs2812Handle::impl so the domain header sees only its own types. One TX channel + the copy encoder it streams symbols through, both allocated once at init.
struct RmtTxState {
    rmt_channel_handle_t channel = nullptr;
    rmt_encoder_handle_t encoder = nullptr;
    RefillClock* clock = nullptr; // the encoder the transmit hands the SDK, timing the bytes encoder's refills
    uint16_t halfSymbols = 0;     // the symbols one refill writes, half the channel's memory
    uint32_t resolutionHz = 0;
    bool     timed = false;       // rmtWs2812SetBitTiming succeeded: a transmit before it would clock all-zero symbols
    uint32_t sym0 = 0, sym1 = 0;  // bit shapes, set live by rmtWs2812SetBitTiming (every chip:
                                  // the bytes encoder takes them, and so does the level-5 refill)
#if MM_RMT_HI
    uint8_t  channelId = 0xFF;    // the peripheral channel the IDF gave us, read back from the GPIO matrix
#endif
};


} // namespace

// The channel is created on the second core, which is the whole point of the detour below: @xref{the-channel-is-created-on-the-second-core|the measurement behind it}.
namespace {
struct RmtInitJob {
    RmtTxState* st;
    uint8_t gpio;
    uint32_t resolutionHz;
    bool invert;
    uint8_t memBlocks;
    bool ok;
};

void rmtInitOnThisCore(void* arg) {
    auto* job = static_cast<RmtInitJob*>(arg);
    RmtTxState* st = job->st;
    rmt_tx_channel_config_t txCfg = {};
    txCfg.gpio_num = static_cast<gpio_num_t>(job->gpio);
    txCfg.clk_src = RMT_CLK_SRC_DEFAULT;
    txCfg.resolution_hz = job->resolutionHz;
    txCfg.trans_queue_depth = 4;
    txCfg.flags.invert_out = job->invert ? 1 : 0;
    // The blocks the driver's share of the channels gives this strand, at the chip's own block size: @xref{a-refill-has-half-a-block-to-arrive|why more blocks help}.
    txCfg.mem_block_symbols = SOC_RMT_MEM_WORDS_PER_CHANNEL * (job->memBlocks ? job->memBlocks : 1);
    gpioTake(job->gpio);
    if (rmt_new_tx_channel(&txCfg, &st->channel) != ESP_OK) { job->ok = false; return; }

    // The SDK's own byte encoder expands each wire byte as it feeds the peripheral, so the caller keeps the few bytes per light the correction produces; the timings are placeholders the driver's live control rewrites before each frame.
    rmt_bytes_encoder_config_t bytesCfg = {};
    bytesCfg.flags.msb_first = 1;          // WS2812 clocks the most significant bit first
    if (rmt_new_bytes_encoder(&bytesCfg, &st->encoder) != ESP_OK) {
        rmt_del_channel(st->channel); st->channel = nullptr;
        job->ok = false; return;
    }
    st->clock = new (std::nothrow) RefillClock();
    if (!st->clock) {
        rmt_del_encoder(st->encoder); st->encoder = nullptr;
        rmt_del_channel(st->channel); st->channel = nullptr;
        job->ok = false; return;
    }
    st->clock->inner = st->encoder;
    st->clock->base.encode = refillClockEncode;
    st->clock->base.reset = refillClockReset;
    st->clock->base.del = refillClockDel;
    st->halfSymbols = static_cast<uint16_t>(txCfg.mem_block_symbols / 2);
    if (rmt_enable(st->channel) != ESP_OK) {
        delete st->clock; st->clock = nullptr;
        rmt_del_encoder(st->encoder); st->encoder = nullptr;
        rmt_del_channel(st->channel); st->channel = nullptr;
        job->ok = false; return;
    }
    ESP_LOGI("rmt", "channel on GPIO %u created on core %d (%lu-symbol block)",
             static_cast<unsigned>(job->gpio), static_cast<int>(esp_cpu_get_core_id()),
             static_cast<unsigned long>(txCfg.mem_block_symbols));
#if MM_RMT_HI
    st->channelId = rmtHiChannelOf(job->gpio);
    if (st->channelId != 0xFF) {
        rmt_ll_tx_enable_wrap(&RMT, st->channelId, true);      // one global bit on the Xtensa chips, per channel on the C3
        rmt_ll_tx_set_limit(&RMT, st->channelId, st->halfSymbols);
        if (!rmtHiRouteOnThisCore()) st->channelId = 0xFF;    // no line to take: the SDK's transmit path
        ESP_LOGI("rmt", "level-5 refill on channel %u, %u-symbol halves",
                 static_cast<unsigned>(st->channelId), static_cast<unsigned>(st->halfSymbols));
    } else {
        ESP_LOGW("rmt", "could not read the channel back from the GPIO matrix; IDF transmit path");
    }
#endif
    job->ok = true;
}
}  // namespace

bool rmtWs2812Init(RmtWs2812Handle& h, uint8_t gpio, uint32_t resolutionHz, bool invert, uint8_t memBlocks) {
#if MM_RMT_HI
    // LEDs outrank an IR receiver: its open channel holds the RMT interrupt every channel shares, and the transmit channel then fails to install its own, so it closes first and the IR service reports itself unavailable.
    irStop();
#endif
    auto* st = new (std::nothrow) RmtTxState();
    if (!st) return false;

    RmtInitJob job{st, gpio, resolutionHz, invert, memBlocks, false};
    WorkerTask hop;
    // 8 KB matches the encode task. If the spawn fails (single core, no memory) the init runs inline on this core, which is the pre-fix behavior rather than no channel at all.
    if (spawnPinnedTask(hop, "mmRmtInit", &rmtInitOnThisCore, &job, 8192, TaskPriority::OneShotInit, 1)) {
        stopPinnedTask(hop);          // joins: the fn already returned, this only reaps the task
    } else {
        rmtInitOnThisCore(&job);
    }
    if (!job.ok) { delete st; return false; }

    st->resolutionHz = resolutionHz;
    h.impl = st;
    return true;
}

uint32_t rmtWs2812Resolution(const RmtWs2812Handle& h) MM_NONBLOCKING {
    auto* st = static_cast<RmtTxState*>(h.impl);
    return st ? st->resolutionHz : 0;
}

bool rmtWs2812SetBitTiming(RmtWs2812Handle& h, uint32_t sym0, uint32_t sym1) {
    auto* st = static_cast<RmtTxState*>(h.impl);
    if (!st || !st->encoder) return false;
    // The `timing` control is live (400 kHz WS2811, 800 kHz, custom ns), so the encoder's bit shapes are rewritten rather than fixed at init.
    rmt_bytes_encoder_config_t cfg = {};
    static_assert(sizeof(rmt_symbol_word_t) == sizeof(uint32_t), "symbol word is one 32-bit word");
    std::memcpy(&cfg.bit0, &sym0, sizeof(uint32_t));
    std::memcpy(&cfg.bit1, &sym1, sizeof(uint32_t));
    cfg.flags.msb_first = 1;
    // Commit the shapes only once the encoder took them, so a transmit always runs on the shapes set last: `timed` is what rmtWs2812Transmit checks.
    if (rmt_bytes_encoder_update_config(st->encoder, &cfg) != ESP_OK) return false;
    st->sym0 = sym0; st->sym1 = sym1; st->timed = true;
    return true;
}

bool rmtWs2812Transmit(RmtWs2812Handle& h, const uint8_t* wire, size_t byteCount) {
    auto* st = static_cast<RmtTxState*>(h.impl);
    if (!st || !wire || byteCount == 0 || !st->timed) return false;   // no bit shapes yet: refuse, not garbage

#if MM_RMT_HI
    if (st->channelId != 0xFF) {
        // The level-5 path expands the bytes itself (rmtHiFill). They must be internal RAM, since the refill runs with the flash cache possibly off, where a PSRAM read faults. At 3-4 bytes per light that is a few KB even for a long strand: issue #94.
        if (!esp_ptr_internal(wire)) return false;
        RmtHiChannel& c = s_hi[st->channelId];
        if (c.busy) return false;
        const uint8_t ch = st->channelId;
        c.cur = wire; c.end = wire + byteCount;
        c.sym0 = st->sym0; c.sym1 = st->sym1;
        // The expander consumes whole BYTES (8 symbols each), so a half-block that is not a multiple of 8 would leave 1..7 symbols unfilled and end the frame early with no diagnostic. True for every chip today; asserted so a mem_block_symbols change says so.
        static_assert(SOC_RMT_MEM_WORDS_PER_CHANNEL % 16 == 0,
                      "half-block must be a multiple of 8 symbols: rmtHiFill expands whole bytes");
        c.half = st->halfSymbols; c.offset = 0;
        c.busy = true;
        rmt_ll_tx_reset_pointer(&RMT, ch);
        rmt_ll_clear_interrupt_status(&RMT, RMT_LL_EVENT_TX_THRES(ch) | RMT_LL_EVENT_TX_DONE(ch));
        rmtHiFill(ch);                     // both halves primed before the start
        rmtHiFill(ch);
        // The mark, then the start, in one critical section: the first refill's gap holds the half-block alone, no task switch; the level-5 refill sits above the section's mask.
        static portMUX_TYPE startMux = portMUX_INITIALIZER_UNLOCKED;
        portENTER_CRITICAL(&startMux);
        c.lastCycles = esp_cpu_get_cycle_count();
        c.timing = true;
        rmt_ll_enable_interrupt(&RMT, RMT_LL_EVENT_TX_THRES(ch) | RMT_LL_EVENT_TX_DONE(ch), true);
        rmt_ll_tx_start(&RMT, ch);
        portEXIT_CRITICAL(&startMux);
        return true;
    }
#endif
    rmt_transmit_config_t txCfg = {};
    txCfg.loop_count = 0;   // single shot, no hardware loop

    // The bytes encoder expands each byte to eight symbols as it feeds the peripheral. This only STARTS the transfer: back-to-back channels clock out concurrently, so a multi-pin frame costs the longest strand. The caller pairs it with rmtWs2812Wait.
    st->clock->calls = 0;   // a new frame: timing starts at its second refill, after the fill and the first
    return rmt_transmit(st->channel, &st->clock->base, wire, byteCount, &txCfg) == ESP_OK;
}

bool rmtWs2812Wait(RmtWs2812Handle& h, uint32_t timeoutMs) {
    auto* st = static_cast<RmtTxState*>(h.impl);
    if (!st) return true;
    // A finite timeout keeps a wedged transfer from hanging the render tick; even the longest realistic frame clocks out well inside it. A timed-out transfer stays running: @xref{a-timed-out-transfer-is-left-alone|why, and what the result costs}.
#if MM_RMT_HI
    if (st->channelId != 0xFF) {
        // TX_DONE clears `busy` from the level-5 handler. Polled with a yield, not a semaphore: the handler runs where no RTOS call is allowed, so it cannot signal one.
        const int64_t deadline = esp_timer_get_time() + static_cast<int64_t>(timeoutMs) * 1000;
        // Spin first and yield only if the frame is long, since the shortest sleep is a whole scheduler tick (measured flat on the bench at any light or lane count); busy-waiting up to one tick suits a frame over in microseconds.
        const int64_t spinUntil = esp_timer_get_time() + 1000000 / configTICK_RATE_HZ;
        while (s_hi[st->channelId].busy) {
            const int64_t now = esp_timer_get_time();
            if (now > deadline) return false;
            if (now > spinUntil) vTaskDelay(1);   // long frame: hand the core back
        }
        return true;
    }
#endif
    return rmt_tx_wait_all_done(st->channel, timeoutMs) == ESP_OK;
}

void rmtWs2812Deinit(RmtWs2812Handle& h) {
    auto* st = static_cast<RmtTxState*>(h.impl);
    if (!st) return;
#if MM_RMT_HI
    if (st->channelId != 0xFF) {
        rmt_ll_enable_interrupt(&RMT, RMT_LL_EVENT_TX_THRES(st->channelId) | RMT_LL_EVENT_TX_DONE(st->channelId), false);
        s_hi[st->channelId].busy = false;
    }
#endif
    if (st->channel) {
        rmt_disable(st->channel);
        rmt_del_channel(st->channel);
    }
    delete st->clock;
    if (st->encoder) rmt_del_encoder(st->encoder);
    delete st;
    h.impl = nullptr;
}

RmtRefillStats rmtWs2812RefillStats(RmtWs2812Handle& h) MM_NONBLOCKING {
    auto* st = static_cast<RmtTxState*>(h.impl);
    if (!st || !st->clock || st->resolutionHz == 0) return {};
    volatile uint32_t* worst = &st->clock->worstGap;
#if MM_RMT_HI
    if (st->channelId != 0xFF) worst = &s_hi[st->channelId].worstGap;
#endif
    RmtRefillStats r;
    // Read and clear as one compare-and-set, atomic against the refill interrupt on either core, so a gap lands in this window or the next.
    do { r.worstGap = *worst; } while (!esp_cpu_compare_and_set(worst, r.worstGap, 0));
    // Every bit shape lasts one period, high and low together, and a refill writes half the channel's memory.
    const uint32_t symbolTicks = (st->sym0 & 0x7FFFu) + ((st->sym0 >> 16) & 0x7FFFu);
    const uint64_t halfTicks = static_cast<uint64_t>(st->halfSymbols) * symbolTicks;
    r.period = static_cast<uint32_t>(halfTicks * esp_rom_get_cpu_ticks_per_us() * 1000000u / st->resolutionHz);
    return r;
}

// Loopback capture, an on-device test only: a one-shot receive channel on the jumpered pin, returning how many symbols landed for the test to decode and compare.

namespace {

// done-callback hands the received symbol count to the waiting capture call via a 1-deep queue. IRAM so it survives a cache-disabled window.
struct RxDone { size_t numSymbols; };

bool IRAM_ATTR rmtRxDoneCb(rmt_channel_handle_t, const rmt_rx_done_event_data_t* edata,
                           void* user) {
    QueueHandle_t q = static_cast<QueueHandle_t>(user);
    RxDone d = { edata->num_symbols };
    BaseType_t high = pdFALSE;
    xQueueSendFromISR(q, &d, &high);
    return high == pdTRUE;
}

} // namespace

size_t rmtWs2812RxCapture(uint8_t gpio, uint32_t resolutionHz,
                          uint32_t* outSymbols, size_t maxSymbols, uint32_t timeoutMs) {
    if (!outSymbols || maxSymbols == 0) return 0;

    rmt_rx_channel_config_t rxCfg = {};
    rxCfg.gpio_num = static_cast<gpio_num_t>(gpio);
    rxCfg.clk_src = RMT_CLK_SRC_DEFAULT;
    rxCfg.resolution_hz = resolutionHz;
    // The receive channel's block is even and at least one hardware block, whose size differs per chip, so a hardcoded one would claim part of a second channel's memory; the capture buffer itself may be smaller.
    size_t memBlock = static_cast<size_t>(maxSymbols);
    if (memBlock < SOC_RMT_MEM_WORDS_PER_CHANNEL) memBlock = SOC_RMT_MEM_WORDS_PER_CHANNEL;
    if (memBlock & 1) memBlock++;
#if SOC_RMT_SUPPORT_DMA
    // A capture larger than one hardware block (whole-frame captures, e.g. the LCD loopback's full-frame check) uses the DMA backend, which can stream an arbitrarily large mem_block. Caller's buffer must then be DMA-capable internal RAM.
    rxCfg.flags.with_dma = maxSymbols > SOC_RMT_MEM_WORDS_PER_CHANNEL;
#else
    // On a chip lacking transfer hardware, asking for more than one channel's memory claims a neighbor's and then fails to allocate, so this caps at a single channel, and the whole-frame loopback sizes its frame to fit one.
    if (memBlock > SOC_RMT_MEM_WORDS_PER_CHANNEL)
        memBlock = SOC_RMT_MEM_WORDS_PER_CHANNEL;
#endif
    rxCfg.mem_block_symbols = memBlock;

    rmt_channel_handle_t rxChan = nullptr;
    if (rmt_new_rx_channel(&rxCfg, &rxChan) != ESP_OK) return 0;

    QueueHandle_t q = xQueueCreate(1, sizeof(RxDone));
    if (!q) { rmt_del_channel(rxChan); return 0; }

    rmt_rx_event_callbacks_t cbs = {};
    cbs.on_recv_done = rmtRxDoneCb;
    rmt_rx_register_event_callbacks(rxChan, &cbs, q);

    // Accept WS2812 pulse widths: anything from a fraction of T0H up to well past a bit cell, so glitches are filtered but real 0/1 pulses pass.
    rmt_receive_config_t rcfg = {};
    rcfg.signal_range_min_ns = 100;       // shorter than any real WS2812 edge
    rcfg.signal_range_max_ns = 100000;    // longer than a bit cell; ends the frame

    size_t got = 0;
    if (rmt_enable(rxChan) == ESP_OK) {
        // Once enabled, the channel must be disabled before delete, even if rmt_receive or the wait fails, or rmt_del_channel rejects it.
        if (rmt_receive(rxChan, outSymbols, maxSymbols * sizeof(uint32_t), &rcfg) == ESP_OK) {
            RxDone d = {};
            if (xQueueReceive(q, &d, pdMS_TO_TICKS(timeoutMs)) == pdTRUE) {
                got = d.numSymbols;
            }
        }
        rmt_disable(rxChan);
    }

    vQueueDelete(q);
    rmt_del_channel(rxChan);
    return got;
}


// The loopback self-test, runnable from the live firmware: send a known pattern, capture it back on the jumpered pin, decode and compare. The symbol build is inlined (two shapes), keeping this layer self-contained.

namespace {

constexpr uint32_t kLoopbackResHz = 40'000'000;  // 25 ns/tick, same as the driver
constexpr uint16_t kT0H = 14, kT1H = 28, kPeriod = 50;  // 350/700/1250 ns in ticks

} // namespace

namespace detail {

// Plain-GPIO continuity check: drive tx, read rx. Separates "wire wrong" from "RMT/LCD wrong" so a failed jumper is reported clearly. Shared with the LCD loopback in platform_esp32_i80.cpp (declared there), hence not anonymous.
bool loopbackJumperOk(uint8_t txGpio, uint8_t rxGpio) {
    gpio_set_direction(static_cast<gpio_num_t>(txGpio), GPIO_MODE_OUTPUT);
    gpio_set_direction(static_cast<gpio_num_t>(rxGpio), GPIO_MODE_INPUT);
    gpio_set_pull_mode(static_cast<gpio_num_t>(rxGpio), GPIO_PULLDOWN_ONLY);
    gpio_set_level(static_cast<gpio_num_t>(txGpio), 1);
    ets_delay_us(2000);
    int hi = gpio_get_level(static_cast<gpio_num_t>(rxGpio));
    gpio_set_level(static_cast<gpio_num_t>(txGpio), 0);
    ets_delay_us(2000);
    int lo = gpio_get_level(static_cast<gpio_num_t>(rxGpio));
    gpio_reset_pin(static_cast<gpio_num_t>(txGpio));
    gpio_reset_pin(static_cast<gpio_num_t>(rxGpio));
    // Log the raw levels, a bench HAL diagnostic (it pinned the MHC-WLED P4 shield loopback: hi=0 lo=0 is a dead path, hi=1 lo=1 an externally pulled-up Rx pin, hi=1 lo=0 clean); it runs when the loopback self-test is invoked, off the hot path.
    ESP_LOGI("mm_loopback", "continuity tx=%u->rx=%u: hi=%d lo=%d (want hi=1 lo=0)",
             txGpio, rxGpio, hi, lo);
    return hi == 1 && lo == 0;
}

// The shared capture and bit-verify for both parallel loopbacks, which differ only in their transmit call and state type. The caller does the jumper pre-check, builds its bus and passes a transmit-and-wait callback.
uint32_t* allocLoopbackCapture(size_t dataBytes) {
    const size_t capMax = dataBytes / 3 + 16;
    return static_cast<uint32_t*>(allocCaps(
        capMax * sizeof(uint32_t), MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL, 64));
}

void captureAndVerifyFrame(uint16_t rxGpio, size_t frameBytes, size_t dataBytes,
                           uint8_t rowBits, uint32_t pclkHz, bool pinExpanderMode, const char* tag,
                           const std::function<void()>& transmitOnce,
                           RmtLoopbackResult& r, bool rideMode, uint32_t* rxSymbols) {
    // The decode threshold derives from the strand's slot rate: a zero is high for one slot and a one for two, so the midpoint separates them at any rate (a fixed threshold decoded every expander one as zero).
    constexpr uint32_t kCapResHz = 40'000'000;
    const uint16_t slotTicks = static_cast<uint16_t>(kCapResHz / pclkHz);
    const uint16_t threshTicks = static_cast<uint16_t>(slotTicks + slotTicks / 2);
    const size_t kBits = dataBytes / 3;
    const size_t capMax = kBits + 16;
    if (!rxSymbols) rxSymbols = allocLoopbackCapture(dataBytes);   // caller didn't pre-allocate
    if (!rxSymbols) {
        ESP_LOGE(tag, "loopback: capture buffer alloc failed (%u B)",
                 (unsigned)(capMax * sizeof(uint32_t)));
        return;
    }

    struct Cap {
        uint8_t rxGpio; uint32_t* buf; size_t max; size_t need;
        bool ride; volatile size_t got = 0; volatile bool done = false;
    };
    // HEAP, because the rx task holds this pointer and the wedged-task exit below returns while the task may still run; a stack Cap would dangle, so that path leaks the heap context alongside rxSymbols on purpose.
    auto* cap = new (std::nothrow) Cap{static_cast<uint8_t>(rxGpio), rxSymbols, capMax, kBits, rideMode};
    if (!cap) { freeCaps(rxSymbols); return; }
    // Re-arm until a whole frame lands: @xref{riding-a-live-pipeline-means-re-arming-until-a-whole-frame-lands|why one arm is not enough here}.
    auto rxTask = [](void* arg) {
        auto* c = static_cast<Cap*>(arg);
        // The retry budget fits inside the outer ceiling below, or the caller frees the buffer while this task still writes into it. A live pipeline delivers a frame within milliseconds, and a dead wire exhausts the budget in bounded time.
        const int attempts = c->ride ? 40 : 1;
        const uint32_t perArmTimeoutMs = c->ride ? 100 : 1000;
        for (int a = 0; a < attempts; a++) {
            const size_t g = rmtWs2812RxCapture(c->rxGpio, kCapResHz, c->buf, c->max, perArmTimeoutMs);
            if (g > c->got) c->got = g;           // keep the fullest capture seen
            if (g >= c->need) break;              // a complete frame — stop
        }
        c->done = true;
        vTaskDelete(nullptr);
    };
    const bool taskStarted = xTaskCreate(rxTask, "lblb", 4096, cap, static_cast<UBaseType_t>(TaskPriority::Loopback), nullptr) == pdPASS;
    if (taskStarted) {
        vTaskDelay(pdMS_TO_TICKS(50));
        // First transmit timed, the wall time of a known byte count confirms the granted pixel clock matches the configured slot rate (the bus driver doesn't expose the granted clock directly).
        {
            const int64_t t0 = esp_timer_get_time();
            transmitOnce();
            const int64_t dt = esp_timer_get_time() - t0;
            r.txWallUs = static_cast<uint32_t>(dt);
            // Expected wire time from the STRAND's view: kBits WS2812 bits x 3 slots each / the slot rate; frameBytes / pclkHz mixes units, since frameBytes counts BUS bytes while pclkHz here is the slot rate, which overstates it 8x in shift mode.
            r.txExpectUs = static_cast<uint32_t>(kBits * 3ull * 1000000ull / pclkHz);
            ESP_LOGI(tag, "loopback: %u bytes in %lld us (expect ~%u us at %u Hz slot rate)",
                     (unsigned)frameBytes, (long long)dt,
                     (unsigned)r.txExpectUs, (unsigned)pclkHz);
        }
        // Back-to-back frames, exactly the render loop's transmit/wait cadence.
        for (int i = 0; i < 100 && !cap->done; i++) transmitOnce();
        // Wait for the capture task. Ride mode re-arms internally (about one frame per arm on a live pipeline), so the ceiling exceeds the controlled-transmit path; a dead wire ends when the task exhausts its bounded retries.
        const int waitTicks = rideMode ? 600 : 200;   // ×10 ms = 6 s (ride) / 2 s (controlled)
        for (int i = 0; i < waitTicks && !cap->done; i++) vTaskDelay(pdMS_TO_TICKS(10));
    }
    r.capturedSymbols = static_cast<uint32_t>(cap->got);
    r.rxIdleLevel = static_cast<int8_t>(gpio_get_level(static_cast<gpio_num_t>(rxGpio)));
    ESP_LOGI(tag, "loopback: rx captured %u symbols (need %u), idle rx level=%d",
             (unsigned)cap->got, (unsigned)kBits, (int)r.rxIdleLevel);

    if (cap->done && cap->got >= kBits) {
        // Verify EVERY bit of the frame against the per-row pattern (r.sent[], zero-padded for RGBW rows), not just the first light.
        const LoopbackBitStats st = verifyLoopbackBits(rxSymbols, kBits, cap->got, rowBits, threshTicks,
                                                       pinExpanderMode, r);
        ESP_LOGI(tag, "loopback: high ticks — 0-bits %u..%u, 1-bits %u..%u (25ns/tick, threshold %u)",
                 (unsigned)st.minHigh[0], (unsigned)st.maxHigh[0], (unsigned)st.minHigh[1], (unsigned)st.maxHigh[1],
                 (unsigned)threshTicks);
        if (!r.pass) {
            ESP_LOGE(tag, "loopback: first bad bit %u (light %u, bit-in-row %u), %u/%u bits bad; row0 got %02x%02x%02x exp %02x%02x%02x",
                     (unsigned)st.mismatch, (unsigned)(st.mismatch / rowBits),
                     (unsigned)(st.mismatch % rowBits), (unsigned)st.mismatchCount, (unsigned)kBits,
                     r.got[0], r.got[1], r.got[2], r.sent[0], r.sent[1], r.sent[2]);
        }
    }
    // Free the capture buffer and the Cap context after the rx task is done: the retry budget sits under the wait ceiling, so cap->done is set; this drains the residue after a starved task, and a task still running (an RMT-driver wedge) leaks both.
    for (int i = 0; taskStarted && !cap->done && i < 500; i++) vTaskDelay(pdMS_TO_TICKS(10));
    if (taskStarted && !cap->done) {
        ESP_LOGE(tag, "loopback: rx task never finished — leaking the capture buffer instead of freeing under it");
        return;   // rxSymbols and cap both stay allocated, deliberately
    }
    freeCaps(rxSymbols);
    delete cap;
}

} // namespace detail

// The intrusive loopback, driver-agnostic: the live pipeline already clocks frames past the receive pin, so this arms the capture, lets one land and shares the capture and verify helper with every family's loopback, at zero extra memory.
RmtLoopbackResult ws2812LoopbackRide(uint16_t rxGpio, const uint8_t* sent, uint8_t sentLen,
                                     size_t dataBytes, uint8_t rowBits, uint8_t clockMultiplier) {
    RmtLoopbackResult r;
    if (!sent || sentLen == 0 || sentLen > 3 || dataBytes < 3 || rowBits < 8 || clockMultiplier == 0)
        return r;
    for (uint8_t i = 0; i < sentLen; i++) r.sent[i] = sent[i];   // the per-light pattern to verify
    r.jumperDetected = true;   // proven by the bit-verify itself, not a plain-GPIO continuity pre-check
    // The STRAND's slot rate (what the RX sees) from the canonical WS2812 timing every family shares: direct slots at kSlotHz; an expander fits `clockMultiplier` bus words per slot, so the slot rate is the fast bus clock divided by the multiplier.
    constexpr uint32_t kSlotHz = 2'666'666;         // direct-mode WS2812 slot (375 ns)
    constexpr uint32_t kShiftBusHz = 26'666'666;    // expander bus clock (300 ns slot at ÷8)
    const bool pinExpanderMode = clockMultiplier > 1;
    const uint32_t slotHz = pinExpanderMode ? (kShiftBusHz / clockMultiplier) : kSlotHz;
    auto noTransmit = []() {};  // the render loop is the transmitter
    detail::captureAndVerifyFrame(rxGpio, dataBytes, dataBytes, rowBits, slotHz, pinExpanderMode,
                                  "ws2812-ride", noTransmit, r, /*rideMode=*/true, /*rxSymbols=*/nullptr);
    return r;
}

RmtLoopbackResult rmtWs2812Loopback(uint8_t txGpio, uint8_t rxGpio) {
    RmtLoopbackResult r = detail::loopbackResult();

    r.jumperDetected = detail::loopbackJumperOk(txGpio, rxGpio);
    if (!r.jumperDetected) return r;   // no point running RMT through a dead wire

    // Build 24 symbols (3 bytes × 8 bits, MSB-first) for the pattern.
    const uint32_t sym0 = static_cast<uint32_t>(kT0H) | (1u << 15)
                        | (static_cast<uint32_t>(kPeriod - kT0H) << 16);
    const uint32_t sym1 = static_cast<uint32_t>(kT1H) | (1u << 15)
                        | (static_cast<uint32_t>(kPeriod - kT1H) << 16);
    constexpr size_t kBits = 24;
    const uint8_t txWire[3] = { r.sent[0], r.sent[1], r.sent[2] };

    RmtWs2812Handle tx;
    if (!rmtWs2812Init(tx, txGpio, kLoopbackResHz, /*invert=*/false)) return r;
    rmtWs2812SetBitTiming(tx, sym0, sym1);

    // RX must be listening while we transmit; run the (blocking) capture in a task and resend the short frame until the receiver latches one or we give up.
    constexpr size_t kCapMax = kBits + 8;
    static uint32_t rxSymbols[kCapMax];
    // Pass rxGpio through the arg struct (the task fn is a plain C pointer, no captures).
    struct Cap { uint8_t rxGpio; volatile size_t got = 0; volatile bool done = false; } cap{rxGpio};
    auto rxTask = [](void* arg) {
        auto* c = static_cast<Cap*>(arg);
        c->got = rmtWs2812RxCapture(c->rxGpio, kLoopbackResHz, rxSymbols, kCapMax, 1000);
        c->done = true;
        vTaskDelete(nullptr);
    };
    if (xTaskCreate(rxTask, "rmtlb", 4096, &cap, static_cast<UBaseType_t>(TaskPriority::Loopback), nullptr) == pdPASS) {
        vTaskDelay(pdMS_TO_TICKS(50));
        for (int i = 0; i < 50 && !cap.done; i++) {
            rmtWs2812Transmit(tx, txWire, sizeof(txWire));
            rmtWs2812Wait(tx, 1000);
            ets_delay_us(300);   // inter-frame latch
            vTaskDelay(pdMS_TO_TICKS(10));
        }
        for (int i = 0; i < 200 && !cap.done; i++) vTaskDelay(pdMS_TO_TICKS(10));
    }
    rmtWs2812Deinit(tx);

    if (cap.done && cap.got >= kBits) {
        // Decode the first 24 captured symbols → bytes (HIGH closer to T1H = 1).
        for (size_t b = 0; b < kBits; b++) {
            uint16_t high = static_cast<uint16_t>(rxSymbols[b] & 0x7FFF);
            uint8_t bit = (high >= ((kT0H + kT1H) / 2)) ? 1 : 0;
            r.got[b / 8] = static_cast<uint8_t>((r.got[b / 8] << 1) | bit);
        }
        r.pass = (r.got[0] == r.sent[0] && r.got[1] == r.sent[1] && r.got[2] == r.sent[2]);
    }
    r.bitsChecked = static_cast<uint32_t>(kBits);
    r.firstBadBit = r.pass ? static_cast<uint32_t>(kBits) : 0;
    return r;
}

// The whole-frame variant: transmit a real frame back to back (one fixed pattern per light, padded for a fourth channel) and verify the whole capture, which drives the sustained transfer path and catches the frame-rate corruption the burst misses.
RmtLoopbackResult rmtWs2812LoopbackFrame(uint8_t txGpio, uint8_t rxGpio,
                                         uint16_t lights, uint8_t channels) {
    RmtLoopbackResult r = detail::loopbackResult();
    if (lights == 0 || channels < 3 || channels > 4) return r;

    r.jumperDetected = detail::loopbackJumperOk(txGpio, rxGpio);
    if (!r.jumperDetected) return r;

    const uint32_t sym0 = static_cast<uint32_t>(kT0H) | (1u << 15)
                        | (static_cast<uint32_t>(kPeriod - kT0H) << 16);
    const uint32_t sym1 = static_cast<uint32_t>(kT1H) | (1u << 15)
                        | (static_cast<uint32_t>(kPeriod - kT1H) << 16);
    const uint8_t bitsPerLight = static_cast<uint8_t>(channels * 8);
#if !SOC_RMT_SUPPORT_DMA
    // On a chip lacking transfer hardware the capture holds one channel's symbols, so the verified frame is capped to whole lights within that block; the frame is transmitted back to back and only the verified part is a prefix.
    const uint16_t maxLights =
        static_cast<uint16_t>(SOC_RMT_MEM_WORDS_PER_CHANNEL / bitsPerLight);
    if (lights > maxLights) lights = maxLights ? maxLights : 1;
#endif
    const size_t kBits = static_cast<size_t>(lights) * bitsPerLight;

    // One real frame's worth of WIRE BYTES, DMA-capable internal RAM (the same place the driver's own frame buffer lives). Off the hot path: a control-driven self-test.
    const size_t txBytes = static_cast<size_t>(lights) * channels;
    auto* txWire = static_cast<uint8_t*>(allocCaps(
        txBytes, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL));
    const size_t capMax = kBits + 16;
    auto* rxSymbols = static_cast<uint32_t*>(allocCaps(
        capMax * sizeof(uint32_t), MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL, 64));
    if (!txWire || !rxSymbols) {
        freeCaps(txWire);
        freeCaps(rxSymbols);
        return r;
    }
    size_t s = 0;
    for (uint16_t light = 0; light < lights; light++)
        for (uint8_t ch = 0; ch < channels; ch++)
            txWire[s++] = ch < 3 ? r.sent[ch] : 0x00;

    RmtWs2812Handle tx;
    if (!rmtWs2812Init(tx, txGpio, kLoopbackResHz, /*invert=*/false)) {
        freeCaps(txWire);
        freeCaps(rxSymbols);
        return r;
    }
    rmtWs2812SetBitTiming(tx, sym0, sym1);

    struct Cap {
        uint8_t rxGpio; uint32_t* buf; size_t max;
        volatile size_t got = 0; volatile bool done = false;
    } cap{rxGpio, rxSymbols, capMax};
    auto rxTask = [](void* arg) {
        auto* c = static_cast<Cap*>(arg);
        c->got = rmtWs2812RxCapture(c->rxGpio, kLoopbackResHz, c->buf, c->max, 1000);
        c->done = true;
        vTaskDelete(nullptr);
    };
    if (xTaskCreate(rxTask, "rmtlbf", 4096, &cap, static_cast<UBaseType_t>(TaskPriority::Loopback), nullptr) == pdPASS) {
        vTaskDelay(pdMS_TO_TICKS(50));
        // Back-to-back frames, the render loop's cadence. The capture latches one whole frame; we keep resending so it can't miss the window.
        for (int i = 0; i < 100 && !cap.done; i++) {
            rmtWs2812Transmit(tx, txWire, txBytes);
            rmtWs2812Wait(tx, 1000);
            ets_delay_us(300);   // inter-frame WS2812 latch
        }
        for (int i = 0; i < 200 && !cap.done; i++) vTaskDelay(pdMS_TO_TICKS(10));
    }
    rmtWs2812Deinit(tx);

    if (cap.done && cap.got >= kBits) {
        size_t mismatch = SIZE_MAX;
        for (size_t b = 0; b < kBits; b++) {
            const uint16_t high = static_cast<uint16_t>(rxSymbols[b] & 0x7FFF);
            const uint8_t bit = (high >= ((kT0H + kT1H) / 2)) ? 1 : 0;
            const uint8_t pos = static_cast<uint8_t>(b % bitsPerLight);
            const uint8_t expByte = (pos / 8u) < 3 ? r.sent[pos / 8u] : 0x00;
            const uint8_t exp = (expByte >> (7 - (pos & 7))) & 1u;
            if (bit != exp && mismatch == SIZE_MAX) mismatch = b;
        }
        r.pass = (mismatch == SIZE_MAX);
        r.bitsChecked = static_cast<uint32_t>(kBits);
        r.firstBadBit = (mismatch == SIZE_MAX) ? static_cast<uint32_t>(kBits)
                                               : static_cast<uint32_t>(mismatch);
        // got[] = the light holding the first mismatch (light 0 when clean).
        const size_t badLight = (mismatch == SIZE_MAX) ? 0 : mismatch / bitsPerLight;
        const size_t lightStart = badLight * bitsPerLight;
        for (size_t b = 0; b < 24 && lightStart + b < cap.got; b++) {
            const uint8_t bit = ((rxSymbols[lightStart + b] & 0x7FFF)
                                 >= ((kT0H + kT1H) / 2)) ? 1 : 0;
            r.got[b / 8] = static_cast<uint8_t>((r.got[b / 8] << 1) | bit);
        }
    }
    freeCaps(txWire);
    freeCaps(rxSymbols);
    return r;
}

} // namespace mm::platform
