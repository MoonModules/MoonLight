/// The platform seam on PJRC's Teensy 4 core: one core, no RTOS, settings in LittleFS on program flash, Ethernet through the on-board PHY or a W5500.

#include "platform/platform.h"

#include <Arduino.h>
#include <CrashReport.h>
#include <QNEthernet.h>
#include "qnethernet/qnethernet_dual_driver.h"
#include <qnethernet/QNDNSClient.h>
#include <qnethernet/util/ip_tools.h>
#include <lwip/opt.h>

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <malloc.h>
#include <string>
#include <vector>

#include <smalloc_i.h>   // PJRC's smalloc, with its block header, which the pool's accounting reads

extern "C" {
extern unsigned long _heap_start;   // the linker script's OCRAM heap, which sbrk grows through
extern unsigned long _heap_end;
extern unsigned long _ebss;         // the end of DTCM's variables, where PJRC's stack trap sits
extern unsigned long _estack;       // the top of DTCM, where the stack starts down
extern char* __brkval;
extern char* __malloc_sbrk_base;   // newlib malloc's arena: where its first chunk starts
extern void* __malloc_av_[];        // its bins (newlib's `mbinptr __malloc_av_[]`, pointers alike), whose third word is the top chunk

// The host's live UI folder is tried through stdio first; with no stdio filesystem here, the open fails and the embedded UI is served.
int _open(const char*, int, ...) { errno = ENOSYS; return -1; }
}

namespace mm::platform {


// --- Time ---------------------------------------------------------------------------------------

uint32_t millis() MM_NONBLOCKING { return ::millis(); }
uint32_t micros() MM_NONBLOCKING { return ::micros(); }
/// The 32-bit counter widened by counting its wraps, read far more often than once per 71 minutes, every frame by the layer; one thread, so no lock.
uint64_t uptimeUs() MM_NONBLOCKING {
    static uint32_t last = 0;
    static uint64_t high = 0;
    const uint32_t now = ::micros();
    if (now < last) high += uint64_t{1} << 32;
    last = now;
    return high | now;
}
uintptr_t currentThreadId() MM_NONBLOCKING { return 1; }   // one thread, and the id is never zero
uint32_t cycleCount() { return ARM_DWT_CYCCNT; }
uint8_t currentCore() { return 0; }
void yield() { ::yield(); }
void pauseLoop() { ::yield(); }   // nothing else needs the core
void delayMs(uint32_t ms) { ::delay(ms); }
void delayUs(uint32_t us) { ::delayMicroseconds(us); }

// --- Heap: a DTCM pool through PJRC's smalloc first, single-cycle and uncached, then malloc on OCRAM, which also holds MoonLive's code; the stack keeps kStackBytes above an MPU trap ---

namespace {
constexpr size_t kAllocHeader = 8;            // the size and the raw block, before an 8-byte aligned user block
constexpr size_t kStackBytes = 64 * 1024;     // the loop's stack, which ESP32's main task fits in 12 KB
constexpr uintptr_t kTrapBytes = 32;          // the MPU's smallest region
constexpr uint32_t kStackPaint = 0x57AC57ACu; // what the stack's unused part holds, so its deepest reach shows
static_assert(sizeof(void*) == 4 && sizeof(size_t) == 4, "the header holds two 32-bit words");

size_t g_allocatedBytes = 0;
size_t g_allocatedPeak = 0;
uint32_t g_allocCount = 0;

smalloc_pool g_dtcm{};
uintptr_t g_dtcmStart = 0, g_dtcmEnd = 0;     // the pool, a whole number of smalloc headers
uintptr_t g_stackFloor = 0;                   // above the pool and the trap
size_t g_dtcmTaken = 0;                       // pool bytes in blocks, smalloc's headers included

size_t heapTop() { return reinterpret_cast<size_t>(&_heap_end) - reinterpret_cast<size_t>(__brkval); }
size_t poolBlockBytes(const void* raw) { return USER_TO_HEADER(raw)->rsz + 2 * HEADER_SZ; }

// Once, before the first allocation: the pool, the trap at the stack's floor, and the paint under the running frame.
void initDtcm() {
    static bool done = false;
    if (done) return;
    done = true;
    const uintptr_t sp = reinterpret_cast<uintptr_t>(__builtin_frame_address(0));
    const uintptr_t start = (reinterpret_cast<uintptr_t>(&_ebss) + kTrapBytes + 7) & ~uintptr_t{7};   // past PJRC's trap at _ebss
    const uintptr_t end = (reinterpret_cast<uintptr_t>(&_estack) - kStackBytes - kTrapBytes) & ~(kTrapBytes - 1);
    if (end <= start || sp < end + 2 * kTrapBytes) return;   // no room, or the stack is already below its floor: OCRAM alone
    const size_t size = (end - start) - (end - start) % HEADER_SZ;
    // Zeroed first: smalloc finds its blocks by the headers in the pool itself, and RAM keeps a previous boot's across a reset.
    std::memset(reinterpret_cast<void*>(start), 0, size);
    if (!sm_set_pool(&g_dtcm, reinterpret_cast<void*>(start), size, 0, nullptr)) return;
    g_dtcmStart = start;
    g_dtcmEnd = start + size;
    g_stackFloor = end + kTrapBytes;
    // The region one below the exec region in allowExecInOcram; a higher region wins over PJRC's DTCM one.
    const uint32_t trap = ((SCB_MPU_TYPE >> 8) & 0xFF) - 2;
    asm volatile("dsb" ::: "memory");
    SCB_MPU_RBAR = end | SCB_MPU_RBAR_REGION(trap) | SCB_MPU_RBAR_VALID;
    SCB_MPU_RASR = SCB_MPU_RASR_AP(0) | SCB_MPU_RASR_XN | SCB_MPU_RASR_SIZE(4) | SCB_MPU_RASR_ENABLE;   // no access, 32 bytes
    asm volatile("dsb\n isb" ::: "memory");
    for (uintptr_t p = g_stackFloor; p + 256 < sp; p += 4) *reinterpret_cast<volatile uint32_t*>(p) = kStackPaint;
}

bool inDtcm(const void* p) { const auto a = reinterpret_cast<uintptr_t>(p); return a >= g_dtcmStart && a < g_dtcmEnd; }

// The largest block the pool still gives, walking it as smalloc does: over a block by its size, over free space a header at a time.
size_t dtcmMaxBlock() {
    if (!g_dtcmEnd) return 0;
    size_t best = 0, run = 0;
    auto* h = reinterpret_cast<smalloc_hdr*>(g_dtcmStart);
    while (reinterpret_cast<uintptr_t>(h) < g_dtcmEnd) {
        if (smalloc_is_alloc(&g_dtcm, h)) {
            run = 0;
            h = reinterpret_cast<smalloc_hdr*>(reinterpret_cast<uint8_t*>(h) + h->rsz + 2 * HEADER_SZ);
            continue;
        }
        run += HEADER_SZ;
        if (run > best) best = run;
        h++;
    }
    const size_t overhead = 2 * HEADER_SZ + kAllocHeader + 4;   // smalloc's two headers, ours, and the alignment slack
    return best > overhead ? best - overhead : 0;
}
}  // namespace

void* alloc(size_t bytes) {
    initDtcm();
    // smalloc aligns to 4, so 4 more bytes leave room to align the user block to 8 as malloc does.
    void* raw = g_dtcmEnd ? sm_malloc_pool(&g_dtcm, bytes + kAllocHeader + 4) : nullptr;
    if (raw) g_dtcmTaken += poolBlockBytes(raw);
    else raw = std::malloc(bytes + kAllocHeader);
    if (!raw) return nullptr;
    auto* user = reinterpret_cast<uint8_t*>((reinterpret_cast<uintptr_t>(raw) + kAllocHeader + 7) & ~uintptr_t{7});
    reinterpret_cast<size_t*>(user)[-2] = bytes;
    reinterpret_cast<void**>(user)[-1] = raw;
    g_allocatedBytes += bytes;
    if (g_allocatedBytes > g_allocatedPeak) g_allocatedPeak = g_allocatedBytes;
    g_allocCount++;
    return user;
}

void free(void* ptr) {
    if (!ptr) return;
    void* raw = static_cast<void**>(ptr)[-1];
    g_allocatedBytes -= static_cast<size_t*>(ptr)[-2];
    g_allocCount--;
    if (inDtcm(raw)) {
        g_dtcmTaken -= poolBlockBytes(raw);
        sm_free_pool(&g_dtcm, raw);
    } else {
        std::free(raw);
    }
}

void* allocInternal(size_t bytes) { return alloc(bytes); }   // no PSRAM to keep out of

bool ptrIsPsram(const void* /*p*/) { return false; }   // alloc never reaches the optional PSRAM chip

size_t allocatedBytes() { return g_allocatedBytes; }
size_t allocatedPeak() { return g_allocatedPeak; }
uint32_t allocatedCount() { return g_allocCount; }

size_t freeHeap() { return heapTop() + mallinfo().fordblks + (g_dtcmEnd - g_dtcmStart - g_dtcmTaken); }
size_t freeInternalHeap() { return freeHeap(); }
size_t freeSendHeap() { return freeHeap(); }   // one pool: lwIP's segments and everything else
bool sendHeapHolds(const void* /*p*/) { return true; }
size_t internalFreeFloor() { return kInternalFreeFloor; }   // the network shares the one pool
// The largest block malloc gives: its top chunk with the space it borders, or a free chunk inside, walking newlib's dlmalloc arena, where a chunk is free when the next one's PREV_INUSE bit is clear.
size_t ocramMaxBlock() {
    constexpr size_t kSizeWord = sizeof(size_t), kPrevInUse = 1, kSizeFlags = 3, kMinChunk = 16;
    // From the top a request rounds up to 8 with its size word, and leaves a minimum chunk behind.
    const size_t top = heapTop() + mallinfo().keepcost;
    size_t best = top > kMinChunk + kSizeWord ? ((top - kMinChunk) & ~size_t{7}) - kSizeWord : 0;
    if (__malloc_sbrk_base != reinterpret_cast<char*>(-1)) {
        const auto* top = static_cast<const uint8_t*>(__malloc_av_[2]);
        auto* p = reinterpret_cast<const uint8_t*>((reinterpret_cast<uintptr_t>(__malloc_sbrk_base) + 7) & ~uintptr_t{7});
        while (p < top) {
            const size_t size = reinterpret_cast<const size_t*>(p)[1] & ~kSizeFlags;
            if (size == 0) break;
            const uint8_t* next = p + size;
            const bool free = !(reinterpret_cast<const size_t*>(next)[1] & kPrevInUse);
            if (free && size - kSizeWord > best) best = size - kSizeWord;
            p = next;
        }
    }
    return best > kAllocHeader ? best - kAllocHeader : 0;
}
size_t maxAllocBlock() { return std::max(ocramMaxBlock(), dtcmMaxBlock()); }
size_t maxInternalAllocBlock() { return maxAllocBlock(); }
size_t totalHeap() { return reinterpret_cast<size_t>(&_heap_end) - reinterpret_cast<size_t>(&_heap_start) + (g_dtcmEnd - g_dtcmStart); }
size_t totalInternalHeap() { return totalHeap(); }

namespace {
// PJRC marks the OCRAM heap data-only (XN) and the highest matching MPU region decides, so the last one re-maps it executable when MoonLive first asks; code runs from flash through the cache anyway, so OCRAM costs no speed, and ITCM has 9 KB.
void allowExecInOcram() {
    static bool done = false;
    if (done) return;
    done = true;
    const uint32_t last = ((SCB_MPU_TYPE >> 8) & 0xFF) - 1;   // DREGION, 16 regions on this core
    asm volatile("dsb" ::: "memory");
    SCB_MPU_RBAR = 0x20200000 | SCB_MPU_RBAR_REGION(last) | SCB_MPU_RBAR_VALID;
    // Normal write-back write-allocate memory and read-write, as PJRC's own region over it, with no XN bit.
    SCB_MPU_RASR = SCB_MPU_RASR_TEX(1) | SCB_MPU_RASR_C | SCB_MPU_RASR_B | SCB_MPU_RASR_AP(3)
                 | SCB_MPU_RASR_SIZE(18) | SCB_MPU_RASR_ENABLE;
    asm volatile("dsb\n isb" ::: "memory");
}
}  // namespace

// MoonLive's code runs from the heap; the 32-byte alignment keeps a block on cache lines of its own.
void* allocExec(size_t bytes) {
    if (bytes == 0) return nullptr;
    allowExecInOcram();
    return aligned_alloc(32, (bytes + 31) & ~size_t{31});
}
void freeExec(void* ptr, size_t) { std::free(ptr); }
void writeExec(void* dst, const void* src, size_t len) {
    if (!dst || !src || !len) return;
    std::memcpy(dst, src, len);
    arm_dcache_flush(dst, len);   // to memory, which instruction fetch reads
    SCB_CACHE_ICIALLU = 0;        // and no stale line from the block's previous code
    asm volatile("dsb\n isb" ::: "memory");
}
size_t maxExecAllocBlock() { return ocramMaxBlock(); }

// --- Tasks: none without an RTOS, so callers keep their work on the one loop -------------------

// One row, the loop, whose free stack is the painted words still untouched above the floor.
void recordSystemHeap() {}   // no system below MoonLight holds heap here
void systemHeap(size_t& total, size_t& psram) { total = psram = 0; }
void heapTypes(HeapType& internal, HeapType& psram) { internal = {totalHeap(), freeHeap(), maxAllocBlock(), 0}; psram = {}; }   // alloc reaches no PSRAM here, as ptrIsPsram says
void moonlightHeap(size_t& total, size_t& psram) { total = psram = 0; }   // counted only where the heap reports a total
void processMemory(size_t& resident, size_t& available) { resident = available = 0; }   // a board's heap figures say it
bool tasksHeap(size_t& total, size_t& psram) { total = psram = 0; return true; }   // no RTOS, so no task holds a stack of its own
size_t taskSnapshot(TaskInfo* out, size_t maxTasks) {
    if (!out || maxTasks == 0 || !g_dtcmEnd) return 0;
    uintptr_t p = g_stackFloor;
    while (p < reinterpret_cast<uintptr_t>(&_estack) && *reinterpret_cast<const uint32_t*>(p) == kStackPaint) p += 4;
    out[0] = TaskInfo{};
    std::snprintf(out[0].name, sizeof(out[0].name), "loop");
    out[0].state = TaskState::Running;
    out[0].core = 0;
    out[0].stackFreeBytes = static_cast<uint32_t>(p - g_stackFloor);
    return 1;
}
void currentTaskOnCore(int, char* out, size_t cap) { if (out && cap) out[0] = '\0'; }
const char* renderTaskName() { return ""; }
bool spawnPinnedTask(WorkerTask&, const char*, WorkerFn, void*, size_t, TaskPriority, int) { return false; }
void notifyTask(WorkerTask&) {}
bool waitNotify(WorkerTask&, uint32_t) { return false; }
void sleepUs(WorkerTask&, uint32_t) {}
void stopPinnedTask(WorkerTask&) {}
bool signalCreate(Signal&) { return false; }   // one loop, so no task waits on another
void signalDestroy(Signal&) {}
void signalGive(Signal&) {}
bool signalTake(Signal&, uint32_t) { return false; }
// --- Watchdog: WDOG1 on the one loop, which feeds it every tick --------------------------------

namespace {
constexpr uint32_t kWdtTimeoutS = 12;            // as the ESP32's task watchdog
constexpr uint32_t kWdtResetMark = 0x0BAD0D06;   // in SRC_GPR5 beside the core's fault mark, so the next boot reads WDT
bool g_wdtOn = false;
void markBootStableIfDue();   // with the boot record below

// WDOG1 counts and flags its timeout, but its reset does not reach the core on this board, so the warning half a second ahead resets in software.
void wdtWarning() {
    SRC_GPR5 = kWdtResetMark;
    SCB_AIRCR = 0x05FA0004;   // SYSRESETREQ, as reboot() does
    for (;;) {}
}
}  // namespace

// The one loop is the one task, so the first subscription starts WDOG1 for good: its enable bit stays set until the next reset.
void taskWdtSubscribe() {
    if (g_wdtOn) return;
    CCM_CCGR3 |= CCM_CCGR3_WDOG1(CCM_CCGR_ON);
    WDOG1_WMCR = 0;   // the power-down counter, which would reset the chip 16 s after any reset
    // Highest priority, so a handler that hangs below it is caught too; only a hang with interrupts off is not.
    attachInterruptVector(IRQ_WDOG1, wdtWarning);
    NVIC_SET_PRIORITY(IRQ_WDOG1, 0);
    NVIC_ENABLE_IRQ(IRQ_WDOG1);
    WDOG1_WICR = (1u << 15) | 1;   // WIE, one half-second step before the timeout
    // Half-second steps, so the warning lands at the timeout the ESP32 uses.
    WDOG1_WCR = WDOG_WCR_WT(kWdtTimeoutS * 2) | WDOG_WCR_WDE | WDOG_WCR_SRS | WDOG_WCR_WDA;
    g_wdtOn = true;
    taskWdtReset();
}
void taskWdtUnsubscribe() {}   // WDOG1 cannot stop once started, and the loop never exits
// The service sequence the WDOG1 block defines.
void taskWdtReset() {
    if (!g_wdtOn) return;
    WDOG1_WSR = 0x5555;
    WDOG1_WSR = 0xAAAA;
    markBootStableIfDue();   // the loop's heartbeat is where a boot proves it stays up
}

// --- GPIO and ADC -------------------------------------------------------------------------------

GpioCapability gpioCapability(uint8_t gpio) {
    GpioCapability c;
    c.validGpio = gpio < CORE_NUM_DIGITAL;
    c.outputCapable = c.validGpio;
    return c;
}

namespace {
bool ethOwnsPin(uint8_t gpio);   // with the Ethernet below
}

const char* gpioRefusal(uint8_t gpio) {
    if (!gpioCapability(gpio).validGpio) return "does not exist on this board";
    if (ethOwnsPin(gpio)) return "carries the W5500's SPI bus";
    return nullptr;
}
void gpioTake(int /*gpio*/) {}   // its USB port has its own pins, apart from the GPIO header

GpioLiveState gpioLiveState(uint8_t gpio) {
    GpioLiveState s;
    if (gpio >= CORE_NUM_DIGITAL) return s;
    s.valid = true;
    s.level = digitalReadFast(gpio);
    s.output = (*portModeRegister(gpio) & digitalPinToBitMask(gpio)) != 0;
    s.input = true;
    return s;
}

bool gpioInputBegin(uint8_t gpio, GpioPull pull) {
    if (gpio >= CORE_NUM_DIGITAL) return false;
    ::pinMode(gpio, pull == GpioPull::Up ? INPUT_PULLUP : pull == GpioPull::Down ? INPUT_PULLDOWN : INPUT);
    return true;
}

bool gpioRead(uint8_t gpio) { return gpio < CORE_NUM_DIGITAL && ::digitalRead(gpio); }

bool gpioWrite(uint8_t gpio, bool high) {
    if (gpio >= CORE_NUM_DIGITAL) return false;
    ::pinMode(gpio, OUTPUT);
    ::digitalWrite(gpio, high ? HIGH : LOW);
    return true;
}

namespace {
// A0 to A13 are pins 14 to 27, A14 to A17 are pins 38 to 41.
bool isAnalogPin(uint8_t gpio) { return (gpio >= 14 && gpio <= 27) || (gpio >= 38 && gpio <= 41); }
constexpr uint16_t kAdcMax = 1023;   // the core's default 10-bit resolution
}  // namespace

bool adcRead(uint8_t gpio, uint16_t& raw) {
    if (!isAnalogPin(gpio)) return false;
    raw = static_cast<uint16_t>(::analogRead(gpio));
    return true;
}

uint16_t adcMaxCount() { return kAdcMax; }

bool adcReadMv(uint8_t gpio, uint16_t& mv) {
    uint16_t raw = 0;
    if (!adcRead(gpio, raw)) return false;
    mv = static_cast<uint16_t>(uint32_t{raw} * 3300 / kAdcMax);
    return true;
}

// --- Identity -----------------------------------------------------------------------------------

void getMacAddress(uint8_t mac[6]) {
    // PJRC programs a MAC into the fuses of every Teensy 4.1.
    const uint32_t hi = HW_OCOTP_MAC1, lo = HW_OCOTP_MAC0;
    mac[0] = hi >> 8; mac[1] = hi;
    mac[2] = lo >> 24; mac[3] = lo >> 16; mac[4] = lo >> 8; mac[5] = lo;
}

bool arpLookup(const uint8_t[4], uint8_t[6]) { return false; }   // QNEthernet keeps its lwIP table private

const char* chipModel() { return "i.MX RT1062"; }
const char* chipRevision() { return ""; }
const char* chipPackage() { return ""; }
size_t psramFoundBytes() { return 0; }
const char* hostDeviceModel() { return ""; }
// The board installs an image it is handed, uploaded, having no TLS to fetch one.
UpdateMode updateMode() { return UpdateMode::Self; }
bool imageAwaitsInstaller() { return false; }   // a board boots its own image
const char* psramType() { return ""; }
// The radio, where a board has one, is native: no companion chip to report or update.
const char* coprocessorWifi() { return ""; }
const char* coprocessorLine() MM_NONBLOCKING { return ""; }
const char* coprocessorHostVersion() { return ""; }
bool coprocessorOutdated() MM_NONBLOCKING { return false; }
bool coprocessorConnect() { return false; }
void coprocessorShutdown() {}
bool wifiRadioReady() MM_NONBLOCKING { return true; }
const char* wiredLinkName() MM_NONBLOCKING { return "Ethernet"; }
const char* flashMode() { return "QIO"; }   // the boot data's FlexSPI read is command 0xEB, quad I/O, fixed at boot
const char* deviceIp() { return ""; }

const char* sdkVersion() {
    static char buf[48] = {};
    if (!buf[0]) std::snprintf(buf, sizeof(buf), "Teensyduino %d.%02d, gcc %s", TEENSYDUINO / 100, TEENSYDUINO % 100, __VERSION__);
    return buf;
}

const char* cpuInfo() {
    static char buf[24] = {};
    std::snprintf(buf, sizeof(buf), "%lu MHz, 1 core", static_cast<unsigned long>(F_CPU_ACTUAL / 1000000));
    return buf;
}

uint8_t cpuCores() { return 1; }

// The reset status register keeps its bits across a warm reset, so it is read once and cleared for the next boot.
namespace {
// The cause the reset status register latched, the most specific first.
const char* reasonFor(uint32_t srsr, bool faulted, bool watchdog) {
    if ((srsr & SRC_SRSR_LOCKUP_SYSRESETREQ) && watchdog) return "WDT";
    if ((srsr & SRC_SRSR_LOCKUP_SYSRESETREQ) && faulted) return "PANIC";
    if (srsr & (SRC_SRSR_WDOG_RST_B | SRC_SRSR_WDOG3_RST_B)) return "WDT";
    if (srsr & SRC_SRSR_LOCKUP_SYSRESETREQ) return "SW";
    if (srsr & SRC_SRSR_IPP_RESET_B) return "POWERON";
    return "UNKNOWN";
}
}  // namespace

const char* resetReason() {
    static const char* reason = nullptr;
    if (reason) return reason;
    const uint32_t srsr = SRC_SRSR;
    const bool faulted = SRC_GPR5 == 0x0BAD00F1;   // the core's mark for its reboot after a fault
    const bool watchdog = SRC_GPR5 == kWdtResetMark;
    // A pending crash report reads both registers to name the cause, and clears them once it has printed.
    if (!CrashReport) {
        SRC_SRSR = srsr;
        SRC_GPR5 = 0;
    }
    reason = reasonFor(srsr, faulted, watchdog);
    return reason;
}

// SNVS general-purpose register 0 keeps its value across every reset short of a power loss, which is what a crash loop needs: the failed boots in a row.
namespace {
constexpr uint32_t kBootTag = 0x4D4C0000;   // "ML", so a value left by another firmware reads as none
bool g_bootStable = false;

void storeBoot(uint8_t restarts) { SNVS_LPGPR0 = kBootTag | restarts; }

void markBootStableIfDue() {
    if (g_bootStable || ::millis() < kBootStableMs) return;
    g_bootStable = true;
    storeBoot(0);
}
}  // namespace

// No switch-on gesture without WiFi, and a power loss clears the register, so this counts the restarts nobody asked for: a watchdog or a fault.
const BootRecord& bootRecord() {
    static BootRecord record;
    static bool counted = false;
    if (counted) return record;
    counted = true;
    record.booted = true;
    const uint32_t reg = SNVS_LPGPR0;
    const bool ours = (reg & 0xFFFF0000) == kBootTag;
    const uint8_t restarts = ours ? static_cast<uint8_t>(reg & 0xFF) : 0;
    const char* why = resetReason();
    const bool failed = std::strcmp(why, "WDT") == 0 || std::strcmp(why, "PANIC") == 0;
    record.abnormalRestarts = failed ? static_cast<uint8_t>(restarts < 250 ? restarts + 1 : restarts) : 0;
    storeBoot(record.abnormalRestarts);
    return record;
}

void setLogLevel(LogLevel) {}   // stdout goes straight to USB serial

void applyStagedFirmware();   // platform_teensy_ota.cpp: a checked upload replaces the program here

[[noreturn]] void reboot() {
    applyStagedFirmware();    // returns only when no update waits
    SCB_AIRCR = 0x05FA0004;   // SYSRESETREQ with the write key
    for (;;) {}
}

// --- Ethernet: the on-board PHY or a W5500 through QNEthernet, whose lwIP runs from yield() ----------

namespace {
using qindesign::network::Ethernet;
EthPinConfig g_ethConfig = ethConfigDefault;
bool g_ethStarted = false;

void copyIp(const IPAddress& from, uint8_t out[4]) {
    if (out) for (int i = 0; i < 4; i++) out[i] = from[i];
}

// Reconfiguring an SPI pin takes it from the bus, and the network with it until a reboot.
bool ethOwnsPin(uint8_t gpio) {
    if (!g_ethStarted || !mmEthernetIsW5500()) return false;   // the on-board PHY's lines reach no header pin
    const EthPinConfig& c = g_ethConfig;
    return gpio == c.spiMiso || gpio == c.spiMosi || gpio == c.spiSck || gpio == c.spiCs;
}
}  // namespace

void setEthConfig(const EthPinConfig& cfg) { g_ethConfig = cfg; }

// Starts DHCP and returns at once; false when the build's interface does not answer.
bool ethInit() {
    g_ethStarted = Ethernet.begin();
    std::printf("Ethernet: %s %s\n", mmEthernetIsW5500() ? "W5500" : "PHY",
                g_ethStarted ? "found, DHCP started" : "not found, check the wiring");
    return g_ethStarted;
}

void ethStop() {
    if (g_ethStarted) Ethernet.end();
    g_ethStarted = false;
}

bool ethLinkUp() MM_NONBLOCKING { return g_ethStarted && Ethernet.linkState(); }
bool ethConnected() MM_NONBLOCKING { return ethLinkUp() && Ethernet.localIP() != INADDR_NONE; }
void ethGetIPv4(uint8_t out[4]) MM_NONBLOCKING { copyIp(g_ethStarted ? Ethernet.localIP() : INADDR_NONE, out); }
uint16_t ethLinkSpeedMbps() MM_NONBLOCKING { return ethLinkUp() ? static_cast<uint16_t>(Ethernet.linkInfo().speed) : 0; }
bool ethRawL2Claimed() MM_NONBLOCKING { return false; }
bool networkReady() { return ethConnected(); }

void netSetStaticIPv4(NetIface, const uint8_t ip[4], const uint8_t gw[4], const uint8_t mask[4], const uint8_t dns[4]) {
    Ethernet.setDHCPEnabled(false);
    Ethernet.setLocalIP(IPAddress(ip));
    Ethernet.setSubnetMask(IPAddress(mask));
    Ethernet.setGatewayIP(IPAddress(gw));
    if (dns) Ethernet.setDNSServerIP(IPAddress(dns));
}

void netSetDhcp(NetIface) { Ethernet.setDHCPEnabled(true); }

void netGetIPv4(NetIface, uint8_t ip[4], uint8_t gw[4], uint8_t mask[4], uint8_t dns[4]) {
    copyIp(Ethernet.localIP(), ip);
    copyIp(Ethernet.gatewayIP(), gw);
    copyIp(Ethernet.subnetMask(), mask);
    copyIp(Ethernet.dnsServerIP(), dns);
}

// On-link through the one Ethernet interface.
bool netOnLink(const uint8_t ip[4]) {
    if (ip[0] >= 224) return true;   // multicast, the reserved block above it and the limited broadcast: on-link by scope
    uint8_t own[4], mask[4];
    copyIp(Ethernet.localIP(), own);
    copyIp(Ethernet.subnetMask(), mask);
    return inNetwork(ip, own, mask);
}

void setHostname(const char* name) { if (name) Ethernet.setHostname(name); }

// --- mDNS: QNEthernet's responder, with the records the ESP32 announces ---------------------------

namespace {
using qindesign::network::DNSClient;
using qindesign::network::MDNS;

constexpr uint16_t kHttpPort = 80;
constexpr uint32_t kResolveTimeoutMs = 2000;   // bounded, as on the ESP32
struct ExtraService { char type[16]; char proto[8]; uint16_t port; };
ExtraService g_extraServices[4] = {};

// `mm=1` tells a browsing MoonLight peer this is one of its own without an HTTP probe.
std::vector<std::string> httpTxt() { return {"mm=1"}; }

// The WLED apps key a device on `mac=`, lowercase hex without separators, and drop a record without it.
std::vector<std::string> wledTxt() {
    uint8_t m[6];
    getMacAddress(m);
    char buf[17];
    std::snprintf(buf, sizeof(buf), "mac=%02x%02x%02x%02x%02x%02x", m[0], m[1], m[2], m[3], m[4], m[5]);
    return {buf};
}

bool sameService(const ExtraService& e, const char* type, const char* proto) {
    return e.port && std::strcmp(e.type, type) == 0 && std::strcmp(e.proto, proto) == 0;
}

void announceExtra(const ExtraService& e) {
    MDNS.removeService(e.type, e.proto, e.port);   // a fresh announcement when the port moved
    MDNS.addService(e.type, e.proto, e.port);
}
}  // namespace

// Renames the responder when it already runs, so one path serves the first start and a rename.
const char* mdnsError() { return ""; }   // the Teensy's responder reports no reason
bool mdnsInit(const char* deviceName) {
    if (!deviceName || !deviceName[0] || !MDNS.begin(deviceName)) return false;
    MDNS.removeService(deviceName, "_http", "_tcp", kHttpPort);
    MDNS.removeService(deviceName, "_wled", "_tcp", kHttpPort);
    const bool ok = MDNS.addService(deviceName, "_http", "_tcp", kHttpPort, httpTxt);
    MDNS.addService(deviceName, "_wled", "_tcp", kHttpPort, wledTxt);
    for (const auto& e : g_extraServices) if (e.port) announceExtra(e);
    std::printf("mDNS: %s.local%s\n", deviceName, ok ? "" : " (the _http._tcp record failed)");
    return ok;
}

void mdnsAdvertise(const char* type, const char* proto, uint16_t port) {
    ExtraService* slot = nullptr;
    for (auto& e : g_extraServices) {
        if (sameService(e, type, proto)) { slot = &e; break; }
        if (!e.port && !slot) slot = &e;
    }
    if (!slot) return;   // the table is full: the service stays unannounced
    if (slot->port && MDNS.hostname()[0]) MDNS.removeService(slot->type, slot->proto, slot->port);
    std::snprintf(slot->type, sizeof(slot->type), "%s", type);
    std::snprintf(slot->proto, sizeof(slot->proto), "%s", proto);
    slot->port = port;
    if (MDNS.hostname()[0]) announceExtra(*slot);
}

void mdnsWithdraw(const char* type, const char* proto) {
    for (auto& e : g_extraServices) {
        if (!sameService(e, type, proto)) continue;
        if (MDNS.hostname()[0]) MDNS.removeService(e.type, e.proto, e.port);
        e = ExtraService{};
    }
}

uint16_t mdnsAdvertisedPort(const char* type, const char* proto) {
    for (const auto& e : g_extraServices)
        if (sameService(e, type, proto)) return e.port;
    return 0;
}

// The responder restarts cheaply here, so stopping and shutting down are one call.
void mdnsStop() { MDNS.end(); }
void networkHeap(size_t& total, size_t& psram) { total = psram = 0; }   // QNEthernet's lwIP keeps its memory in static pools (MEM_SIZE), outside the heap
void mdnsShutdown() { MDNS.end(); }

// Unicast DNS through lwIP; lwIP's responder answers for this device but does not query, so a .local name fails.
bool resolveName(const char* name, uint8_t ip[4]) {
    IPAddress addr;
    if (!name || !ethConnected() || !DNSClient::getHostByName(name, addr, kResolveTimeoutMs)) return false;
    copyIp(addr, ip);
    return true;
}

namespace {
enum class DnsState : uint8_t { Idle, InFlight, Found, Failed };
// The one lookup in flight; lwIP answers it through the callback while Ethernet.loop runs in yield.
struct DnsStep {
    char name[64] = {};
    DnsState state = DnsState::Idle;
    uint8_t ip[4] = {};
    uint32_t startMs = 0;
    uint32_t generation = 0;   // tells an abandoned lookup's late answer from the current one
};
DnsStep g_dns;
}  // namespace

LookupStep resolveNameStep(const char* name, uint8_t ip[4]) {
    // A lookup the lost connection carried is abandoned, so a reconnect starts afresh and its late answer is ignored.
    if (!ethConnected()) {
        if (g_dns.state != DnsState::Idle) { ++g_dns.generation; g_dns.state = DnsState::Idle; }
        return LookupStep::Failed;
    }
    if (!name || std::strlen(name) >= sizeof(g_dns.name)) return LookupStep::Failed;
    if (g_dns.state == DnsState::Idle || std::strcmp(g_dns.name, name) != 0) {
        std::strcpy(g_dns.name, name);
        const uint32_t generation = ++g_dns.generation;
        g_dns.state = DnsState::InFlight;
        g_dns.startMs = ::millis();
        const bool started = DNSClient::getHostByName(g_dns.name, [generation](const ip_addr_t* found) {
            if (generation != g_dns.generation) return;
            if (found) copyIp(IPAddress(qindesign::network::util::ip_addr_get_ip4_uint32(found)), g_dns.ip);
            g_dns.state = found ? DnsState::Found : DnsState::Failed;
        }, kResolveTimeoutMs);
        if (!started) g_dns.state = DnsState::Failed;
    }
    // QNEthernet drops an answer that arrives after the timeout without calling back, so the timeout is read here.
    if (g_dns.state == DnsState::InFlight && ::millis() - g_dns.startMs >= kResolveTimeoutMs) g_dns.state = DnsState::Failed;
    if (g_dns.state == DnsState::InFlight) return LookupStep::Pending;
    const bool found = g_dns.state == DnsState::Found;
    if (found) std::memcpy(ip, g_dns.ip, 4);
    g_dns.state = DnsState::Idle;
    return found ? LookupStep::Resolved : LookupStep::Failed;
}

// --- WiFi: none on a Teensy ---------------------------------------------------------------------

void wifiStaGetIPv4(uint8_t out[4]) MM_NONBLOCKING { std::memset(out, 0, 4); }
int wifiStaRssi() { return 0; }
bool wifiScanStart() { return false; }
int wifiScanResults(WifiNetwork*, int) { return 0; }
void wifiStaBssid(uint8_t out[6]) { std::memset(out, 0, 6); }
int wifiStaChannel() { return 0; }
bool wifiApConnected() { return false; }
int httpRequest(const char*, const char*, uint16_t, const char*, const char*, uint32_t, char* body, size_t bodyLen) {
    if (body && bodyLen) body[0] = '\0';
    return 0;
}
bool httpsAvailable() MM_NONBLOCKING { return false; }
int httpFetch(const char*, const char*, const char*, uint32_t, char* body, size_t bodyLen) {
    if (body && bodyLen) body[0] = '\0';
    return 0;
}
bool tlsRoom(const char* url) { return !url || std::strncmp(url, "https://", 8) != 0; }   // only HTTPS waits, and this board has no TLS
// The interface is the embedded one alone.
bool uiFolderFile(const char*, char*&, size_t&) { return false; }
void setUiFolder(const char*) {}
bool hlsSegment(const char*, const uint8_t**, size_t*) { return false; }
void hlsSegmentRelease() {}

// --- Sockets: each class's descriptor is a slot in a fixed pool of QNEthernet objects -------------

namespace {
using qindesign::network::EthernetClient;
using qindesign::network::EthernetServer;
using qindesign::network::EthernetUDP;

// As many as lwIP holds control blocks for; DHCP, mDNS and the DNS client each keep a UDP one of their own.
constexpr int kTcpSlots = MEMP_NUM_TCP_PCB;
constexpr int kServerSlots = 4;
constexpr int kUdpSlots = MEMP_NUM_UDP_PCB - 3;
// Datagrams queued per socket between two drains, so a burst of Art-Net or DDP universes survives a frame.
constexpr size_t kUdpQueue = 16;

EthernetClient g_tcp[kTcpSlots];
bool g_tcpUsed[kTcpSlots] = {};
EthernetServer g_servers[kServerSlots];
bool g_serverUsed[kServerSlots] = {};
EthernetUDP g_udp[kUdpSlots];
bool g_udpUsed[kUdpSlots] = {};

template <size_t N>
int claimSlot(bool (&used)[N]) {
    for (size_t i = 0; i < N; i++)
        if (!used[i]) { used[i] = true; return static_cast<int>(i); }
    return -1;
}

// Said at most once a second, so a burst of refusals shows without flooding the log.
void degrade(const char* what) {
    static uint32_t last = 0;
    if (::millis() - last < 1000) return;
    last = ::millis();
    std::printf("  DEGRADE  %s\n", what);
}

int claimTcp(const EthernetClient& c) {
    const int slot = claimSlot(g_tcpUsed);
    if (slot < 0) {   // no slot: refuse the connection rather than leak it
        EthernetClient(c).abort();
        degrade("tcp: connection refused, all slots busy");
        return -1;
    }
    g_tcp[slot] = c;
    return slot;
}
}  // namespace

UdpSocket::~UdpSocket() { close(); }

bool UdpSocket::open() {
    if (fd_ >= 0) return true;
    fd_ = claimSlot(g_udpUsed);
    if (fd_ >= 0) g_udp[fd_].setReceiveQueueCapacity(kUdpQueue);
    return fd_ >= 0;
}

// One interface, so `localIp` selects nothing here.
bool UdpSocket::bind(uint16_t port, const uint8_t[4]) {
    if (fd_ < 0) return false;
    if (g_udp[fd_].beginWithReuse(port)) return true;
    degrade("udp: bind refused");
    return false;
}

bool UdpSocket::bindShared(uint16_t port) { return bind(port, nullptr); }   // one process on the board, so nothing to share with

uint16_t UdpSocket::localPort() const { return fd_ < 0 ? 0 : g_udp[fd_].localPort(); }

// One loop and no tasks: the receive side polls recvFrom from the render loop, so there is nothing to wait in.
int UdpSocket::waitReadable(UdpSocket* const*, int, uint32_t) { return -1; }

int UdpSocket::recvFrom(uint8_t* buf, size_t maxLen, uint8_t srcIp[4], uint16_t* srcPort) {
    if (fd_ < 0) return -1;
    EthernetUDP& udp = g_udp[fd_];
    const int size = udp.parsePacket();
    // 0-byte datagrams and an empty queue both mean nothing usable is pending.
    if (size <= 0) { keepMembership(); return -1; }
    heard();
    const int n = udp.read(buf, maxLen < static_cast<size_t>(size) ? maxLen : static_cast<size_t>(size));
    copyIp(udp.remoteIP(), srcIp);
    if (srcPort) *srcPort = udp.remotePort();
    return n;
}

bool UdpSocket::membership(const uint8_t group[4], bool join) {
    if (fd_ < 0) return false;
    const IPAddress ip(group[0], group[1], group[2], group[3]);
    return join ? Ethernet.joinGroup(ip) : Ethernet.leaveGroup(ip);
}

bool UdpSocket::sendToAddr(const uint8_t ip[4], uint16_t port, const uint8_t* data, size_t len) {
    return fd_ >= 0 && g_udp[fd_].send(IPAddress(ip), port, data, len);
}

void UdpSocket::close() {
    if (fd_ >= 0) {
        for (uint8_t i = 0; i < count_; i++) membership(groups_[i].ip, false);   // the interface holds the groups, not the socket
        g_udp[fd_].stop();
        g_udpUsed[fd_] = false;
        fd_ = -1;
    }
    forgetGroups();
    joinCount_ = 0;
}

TcpConnection::~TcpConnection() { close(); }

// Bytes read, 0 once the peer closed, -1 while nothing is pending.
int TcpConnection::read(uint8_t* buf, size_t maxLen) {
    if (fd_ < 0) return -1;
    EthernetClient& c = g_tcp[fd_];
    if (c.available() > 0) return c.read(buf, maxLen);
    return c.connected() ? -1 : 0;
}

bool TcpConnection::peerIPv4(uint8_t out[4]) const {
    if (fd_ < 0 || !out) return false;
    copyIp(g_tcp[fd_].remoteIP(), out);
    return true;
}

bool TcpConnection::localIPv4(uint8_t out[4]) const {
    if (fd_ < 0 || !out) return false;
    copyIp(g_tcp[fd_].localIP(), out);
    return true;
}

// Bytes queued, 0 while the send buffer is full, -1 once the connection is gone.
int TcpConnection::writeSome(const uint8_t* data, size_t len) {
    if (fd_ < 0) return -1;
    EthernetClient& c = g_tcp[fd_];
    if (!c.connected()) return -1;
    if (len == 0) return 0;
    const int room = c.availableForWrite();
    if (room <= 0) return 0;
    const size_t n = c.write(data, len < static_cast<size_t>(room) ? len : static_cast<size_t>(room));
    c.flush();   // hand the segment to lwIP now rather than on the next loop
    return static_cast<int>(n);
}

// Every byte, bounded as on the other platforms: a stall without progress or a crawling peer gives up rather than hold the loop.
bool TcpConnection::write(const uint8_t* data, size_t len) {
    constexpr uint32_t kWriteStallMs = 2000;
    constexpr uint32_t kWriteTotalMs = 8000;
    const uint32_t start = ::millis();
    uint32_t lastProgress = start;
    size_t sent = 0;
    while (sent < len) {
        const int n = writeSome(data + sent, len - sent);
        if (n < 0) return false;
        const uint32_t now = ::millis();
        if (n > 0) { sent += static_cast<size_t>(n); lastProgress = now; continue; }
        if (now - lastProgress >= kWriteStallMs || now - start >= kWriteTotalMs) {
            degrade("tcp: write gave up on a stalled peer");
            return false;
        }
        ::yield();   // runs lwIP, which drains the send buffer as the peer acknowledges
    }
    return true;
}

bool TcpConnection::connectTo(const uint8_t ip[4], uint16_t port) {
    EthernetClient c;
    if (!c.connectNoWait(IPAddress(ip[0], ip[1], ip[2], ip[3]), port)) return false;
    fd_ = claimTcp(c);
    return fd_ >= 0;
}

TcpConnection::ConnectResult TcpConnection::connectPoll() {
    if (fd_ < 0) return ConnectResult::Failed;
    EthernetClient& c = g_tcp[fd_];
    if (c.connected()) return ConnectResult::Connected;
    if (c.connecting()) return ConnectResult::Pending;
    close();
    return ConnectResult::Failed;
}

void TcpConnection::close() {
    if (fd_ < 0) return;
    g_tcp[fd_].close();
    g_tcp[fd_] = EthernetClient{};
    g_tcpUsed[fd_] = false;
    fd_ = -1;
}

TcpServer::~TcpServer() { close(); }

bool TcpServer::open(uint16_t port) {
    if (fd_ >= 0) return true;
    const int slot = claimSlot(g_serverUsed);
    if (slot < 0) return false;
    if (!g_servers[slot].beginWithReuse(port)) { g_serverUsed[slot] = false; return false; }
    fd_ = slot;
    return true;
}

TcpConnection TcpServer::accept() {
    if (fd_ < 0) return TcpConnection();
    EthernetClient c = g_servers[fd_].accept();
    if (!c) return TcpConnection();
    // Nagle off, as on the ESP32: a header write then a body write, and the second would wait on a delayed ACK.
    c.setNoDelay(true);
    return TcpConnection(claimTcp(c));
}

void TcpServer::close() {
    if (fd_ < 0) return;
    g_servers[fd_].end();
    g_serverUsed[fd_] = false;
    fd_ = -1;
}

// --- Peripherals with no Teensy driver ----------------------------------------------------------

bool i2cBusOpen(uint16_t, uint16_t) { return false; }
void i2cBusClose() {}
uint32_t i2cBusGeneration() MM_NONBLOCKING { return 0; }
size_t i2cScan(uint8_t*, size_t) { return kI2cBusUnavailable; }
bool irRead(uint16_t, uint32_t&) { return false; }
void irStop() {}
bool irChannelReady(uint16_t) { return false; }
bool irBlockedByLedRefill() MM_NONBLOCKING { return false; }   // no RMT refill here
void setTestIrBlockedByLedRefill(bool) {}
size_t audioCaptureDevices(const char* const** optionsOut) { if (optionsOut) *optionsOut = nullptr; return 0; }
const char* audioCaptureBackend() MM_NONBLOCKING { return "none"; }
bool audioCaptureInit(AudioMicHandle&, uint8_t, uint32_t) { return false; }
bool audioMicInit(AudioMicHandle&, uint16_t, uint16_t, uint16_t, int16_t, uint32_t, MicMode) { return false; }
size_t audioMicRead(AudioMicHandle&, int32_t*, size_t, uint32_t) { return 0; }
bool audioMicSharedBusFree(MicMode) { return true; }   // nothing shares a bus with a microphone here
void audioMicDeinit(AudioMicHandle&) {}
bool usbMidiBegin() { return false; }
void usbMidiEnd() {}
bool usbMidiConnected() { return false; }
size_t usbMidiRead(uint8_t (*)[4], size_t) { return 0; }
bool usbMidiWrite(const uint8_t (*)[4], size_t) { return false; }

// No USB host on this chip, so a capture source finds no device and says so in its status.
uint32_t videoCaptureFormatGeneration() MM_NONBLOCKING { return 0; }
bool videoCaptureInit(VideoCaptureHandle&, uint16_t, uint16_t, uint8_t) { return false; }
const char* videoCaptureFault() MM_NONBLOCKING { return nullptr; }
bool videoCaptureSettling() MM_NONBLOCKING { return false; }
bool videoCaptureAwaitFrame(VideoCaptureHandle&, uint32_t) { return false; }
bool videoCaptureDecodeInto(VideoCaptureHandle&, uint8_t*, uint16_t, uint16_t, uint16_t&, uint16_t&,
                            uint8_t) { return false; }
void videoCaptureDeinit(VideoCaptureHandle&) {}
void videoCaptureShutdown() {}
VideoCaptureStats videoCaptureStats() MM_NONBLOCKING { return VideoCaptureStats{}; }

bool videoFileDecoderAvailable() { return false; }
bool videoFileOpen(VideoFileHandle&, const char*, uint16_t, uint16_t, uint8_t&, bool) { return false; }
VideoFrameStatus videoFileReadFrame(VideoFileHandle&, uint8_t*, size_t) { return VideoFrameStatus::Error; }
void videoFileClose(VideoFileHandle&) {}
const char* videoFileLastError() { return nullptr; }
bool jpegDecoderAvailable() { return false; }
bool jpegDecodeRgb(const uint8_t*, size_t, uint8_t*, uint16_t, uint16_t, uint16_t&, uint16_t&) { return false; }

}  // namespace mm::platform
