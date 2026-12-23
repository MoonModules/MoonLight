/// Every platform seam on macOS, Windows and Linux, so the host build runs what a device runs.
///
/// Where a host has the facility it is real: sockets, the filesystem, executable memory, raw frames. Where it has no silicon the seam is backed by ordinary memory instead of refused, which is what keeps the drivers above testable off device.
///
/// @technical
///
/// ## A host bus is real memory, not a refusal
///
/// A seam that returned failure would leave a driver body of some 2500 lines unrunnable, untestable and invisible to every syntax-tree check.
///
/// So a bus is a heap buffer: init allocates, buffer hands back writable memory, transmit records the byte count, wait returns at once. Everything above the seam is the code that runs on hardware; only the hand-off is absent.
///
/// Deliberately not modelled: timing, wire protocol, pin state and loopback capture, which need silicon and would make a driver's self-test lie. HUB75 stays inert, having no host analogue worth faking; its encoder is tested on plain buffers.
///
/// ## The identity is stored, not read from a NIC
///
/// The address is generated once and kept beside the config, the pattern systemd uses for its machine identity. It is an identity, not a diagnostic: the device name, the MQTT topic prefix and the Home Assistant identifier all derive from it.
///
/// A hardcoded value would make every host instance the same one, so two hosts or a handful of containers fight over one entity. Home Assistant requires such an identifier to survive container recreation, which storing achieves.
///
/// Reading a host interface does not: this Mac lists an internal management interface before its real one, and containers sharing a bridge can present related addresses.
///
/// The address is locally administered and unicast, the range for addresses that are not vendor-assigned, so it cannot collide with real hardware. Config without an identity file seeds the historic value, so an upgrade never renames a device.
///
/// The write is atomic like every other config write, since a torn line would be rejected on the next start and the device would silently take a different identity.
///
/// ## The data root is per-user, not relative
///
/// A shipped binary is launched from a download folder, a menu shortcut or an installer's directory. A relative root lands somewhere unwritable so every save fails, or ties the settings to the folder so a move loses them: both seen on a Windows bench.
///
/// Three sources are tried in order: an explicit override, a repo checkout, then the operating system's per-user application data.
///
/// A checkout is recognized by two markers together, because one of them is true in the root of every CMake project: a developer whose shell sits in an unrelated one would otherwise get settings written into that project's build directory.
///
/// It keys on the working directory rather than the executable's location, since that is the development loop this preserves and an installed copy is never launched that way.
///
/// ## The raw-frame driver is loaded, not linked
///
/// Windows sends a raw layer-two frame only through a third-party driver, which ColorLight's own software also uses. It is resolved at run time, not linked, because this layer is a public dependency of the core, the application and both test binaries.
///
/// Linking would make that vendor's kit a build requirement for CI and every contributor, to compile a path most never run. Loading on demand builds and runs identically without it and reports raw send unavailable instead of failing to link.
///
/// The whole surface is five functions, declared with the library's own signatures rather than by including its header, which would reintroduce the dependency this avoids.
///
/// ## Interface labels carry the negotiated speed
///
/// The lookup is per-operating-system, three interfaces in three units, which is what this layer is for; the rendering is not, so it lives here once. Two copies of the label shape, which the apply path and the driver's remap both parse, would drift.
///
/// A speed of zero means the system would not state one (a virtual adapter, a link that is down) and appends nothing, never a fabricated figure. The suffix appends only whole: a truncated speed reads worse than none, the selection persists by label.
///
/// ## Config files are written owner-only
///
/// The standard open creates a file the umask widens, so it lands world-readable, and config files hold network keys and broker passwords on a machine with other users. A device is unaffected: its filesystem has no modes.
///
/// One platform gets an exclusive create with an explicit mode, since a pre-existing file is a crashed run's leftover or somebody else's. The other has no modes and inherits the directory's access list, its own answer, so it keeps the plain open.
///
/// ## Address reuse means opposite things
///
/// On one platform the option lets a fresh socket claim a port left waiting from a closed connection, and never lets two live binds overlap.
///
/// On the other it is reversed: two live sockets can hold one port, so a second bind succeeds where retry logic expects a refusal. That platform's default already matches the first, so the option is not set there.
///
/// The outcome is still not uniform: on one system the option on a datagram socket bound to every address permits an overlapping bind. A test that needs a bind to fail uses the test override rather than holding the port.
///
/// ## What the allocation counter is for
///
/// Not a heap figure: a host has as much memory as it wants, and the free-heap report stays at nothing because three call sites read that as unlimited and switch off gates that only mean something on a device.
///
/// Its use is the DELTA. Every buffer the system takes on purpose comes through these entry points, so adding or removing a module moves the number by exactly what it costs, on a laptop, in a second, with no board attached.
///
/// The process's resident size cannot answer that, since the allocator, compiler and network buffers move it too. The REQUESTED size is recorded, not the allocator's rounded one, so a delta is the number the caller asked for.
///
/// ## The render sleeps to a frame budget
///
/// Yielding only offers the processor to another runnable thread, so on an idle machine it returns at once and the caller spins a core flat out, seen on a bench as the process slowly eating cycles.
///
/// Nothing consumes a host render faster than a display or a driver's rate limit, so free-running thousands of frames spends a core on frames nobody reads. The budget is far above any rate we drive while leaving the processor idle between.
///
/// A tick that runs longer gets no sleep, so a heavy grid still runs as fast as it can.
///
/// ## The video runtime's structures are transcribed, not included
///
/// The runtime is resolved on demand and never linked, bundled or included, as with the raw-frame driver and for the same licensing reason: the user installs it, and a machine without it builds, runs and reports the feature unavailable.
///
/// The declarations are transcribed from the vendor's public headers and passed by pointer into a binary built against the real ones, so a wrong field type or ORDER is a silent crash, not a compile error. They are quoted verbatim in the plan, untidied.
///
/// ## Naming an adapter when the capture library cannot
///
/// The capture library's own description is sometimes absent, leaving only a 49-character device path to match, so the system's description is found through the interface table, keyed on the identifier the device path carries.
///
/// The negotiated speed rides in the label too: a wall wants the gigabit adapter, and plausible names hide which entries are a dongle, a radio or a virtual switch. A speed the system will not state gets no suffix.
///
/// ## The interface table, not the address list
///
/// An adapter bound to a virtual switch is missing from the address list: the system reports the virtual one and hides the physical one the switch owns, measured where the capture library opens a device whose identifier is in no address-list row.
///
/// The interface table lists the physical one with the same identifier, so one exact key covers a virtualized adapter and one described as nothing; the description cannot, being absent on some and filter-suffixed on others.
///
/// ## Which adapters can carry panel frames
///
/// The type alone is not the test: virtual switch ports, wide-area miniports, the bridge and the personal-area network report the same type, so being a hardware interface separates them. A radio fails the type test, right for a card that needs a wire.
///
/// ## The effect-warning guard
///
/// The clock read allocates nothing and takes no lock, but the library does not say so and the effect warning assumes the worst. The guard asks the compiler whether it HAS the warning, since one vendor reports a high major version while predating it.
///
/// ## The raw-frame capture ring
///
/// A real send needs privileges no test should ask for, so the host records what the driver emitted up to a fixed cap, then counts. The ring allocates on first capture (a static array costs a fifth of a megabyte) and is never freed, off the frame path.
///
/// ## Raw send and the link query
///
/// A bound adapter sends for real, batched (one call per packet measured a fivefold spread the panels show as stutter); unbound, as in every test, it captures. The link query reports the real speed, so the slow-link warning stays honest.
///
/// ## The stream encoder
///
/// A writer thread does the blocking writes while callers enqueue whole frames, so a stalled encoder costs dropped frames, never a stalled tick. Stop TERMs the child BEFORE joining: a blocked write() unblocks reliably only on EPIPE.
///
/// posix_spawn starts the child, since fork in a threaded process can deadlock on the allocator lock, and every fd but stdin closes or a leaked HTTP socket outlives a restart.
///
/// A restart stops the old writer BEFORE resizing, because the writer reads a slot's data pointer without encMutex_.
///
/// ## Why SD is a subfolder, not a second root
///
/// A host has no second card, so a subfolder of the one real root stands in. `sdMounted_` gates it as a missing card would, and format is a wipe-and-recreate.

#include "platform/platform.h"
#include "platform/Hub75Pio.h"          // the PIO seam answers its backend's availability
#include "platform/Hub75Gpio.h"         // and so does the GPIO seam's
#include "platform/Hub75Bus.h"          // the HUB75 test port sizes its frame as the ESP32 port does
#include "platform/usbvideo_frames.h"   // areaMean: the shrink the device backend also uses
#include "core/util/FirmwareImage.h"  // identify/moonBaseRejection: shared image vetting
#include "core/util/H264Bitstream.h"  // where the encoder's frames begin and end
#include "host_update.h"              // inContainer: the label and the update mode both read it

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <type_traits>   // std::is_pointer_v: pthread_t is a pointer on macOS, an integer elsewhere
#include <random>      // the stored identity is generated once, see getMacAddress
#include <fstream>
#ifdef MM_HAVE_CURL
#include <curl/curl.h>   // https POST: the OS's own TLS, nothing vendored
#endif
#include <filesystem>
#include <map>
#include <string>
#ifndef _WIN32
#include <dlfcn.h>   // dlopen/dlsym: the NDI runtime is resolved on demand, never linked
#endif
#include <array>    // the test USB desk's packets
#include <vector>   // HostBus frame buffers: the memory-backed parallel bus
#include <system_error>
#include <thread>
#include <deque>     // encoder frame queue between the render tick and the writer thread
#include <mutex>
#include <condition_variable>
#include <atomic>
#include <limits>
#include <cerrno>
#include <sys/stat.h>   // fstat: a stream's size from its handle

#ifdef _WIN32
// The handle stays an int in the shared header: the narrowing is well-defined for handles in the practical range, and is the standard pattern.
#include <winsock2.h>
#include <ws2tcpip.h>
#include <io.h>     // _fileno, _commit (POSIX fileno/fsync equivalents)
#include <iphlpapi.h>   // GetIfTable2: real link state + negotiated speed (ethLinkUp)
#include <netioapi.h>   // MIB_IF_ROW2: sees a NIC a Hyper-V vSwitch hides from GetAdaptersAddresses
#include <winhttp.h>    // https POST: Windows' own TLS, so the .exe needs no bundled library
#else
#include <sys/socket.h>
#include <sys/select.h>   // select: a receive task's wait over its UDP sockets
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>      // getaddrinfo: resolveName, the lookup NameResolver runs off the render loop
#include <unistd.h>
#include <fcntl.h>
#include <sys/wait.h>   // waitpid: reaping the spawned ffmpeg (encoderRunning/Stop)
#include <spawn.h>      // posix_spawn: fd-hygienic, thread-safe child creation (encoderStart)
extern char** environ;   // posix_spawnp wants the environment explicitly
#include <csignal>      // SIGPIPE ignore + SIGKILL: the encoder pipe's failure surface
#include <sys/mman.h>   // mmap/munmap for allocExec (executable pages)
#include <net/if.h>     // if_nametoindex / ifreq: naming the NIC for raw L2 send
#include <ifaddrs.h>    // getifaddrs: the raw-interface Select enumerates the host NICs
#ifdef __linux__
#include <netpacket/packet.h>   // sockaddr_ll: AF_PACKET raw frames (ethSendRaw)
#include <net/ethernet.h>       // ETH_P_ALL
#endif
#ifdef __APPLE__
#include <sys/sysctl.h>   // the routing table's link-layer entries (arpLookup)
#include <net/route.h>
#include <net/if_dl.h>
#include <net/if_media.h>   // SIOCGIFMEDIA: the negotiated link rate, for the interface labels
#include <pthread.h>    // pthread_jit_write_protect_np: macOS arm64 W^X JIT toggle
#include <sys/ioctl.h>  // BIOCSETIF: binding a BPF device to an interface (ethSendRaw)
#include <net/bpf.h>
#endif
#endif
#include "platform/select_wait.h"   // the select() wait the ESP32 shares
#include "host_mdns.h"   // the responder a host lends the mDNS calls
#include "platform/host/host_address.h"   // which held address is the LAN's
#include "platform/host/host_fs.h"        // hostFsPath, defined here

namespace mm::platform {

namespace {
/// Append the speed to an interface label in the one format every list uses: @xref{interface-labels-carry-the-negotiated-speed|why here, and why zero appends nothing}.
void appendLinkSpeed(char* out, size_t cap, unsigned mbps) {
    if (!out || mbps == 0) return;
    const size_t n = std::strlen(out);
    char speed[24];
    if (mbps >= 1000 && mbps % 1000 == 0)
        std::snprintf(speed, sizeof(speed), ", %u Gb", mbps / 1000);
    else if (mbps >= 1000)
        std::snprintf(speed, sizeof(speed), ", %u.%u Gb", mbps / 1000, (mbps % 1000) / 100);
    else
        std::snprintf(speed, sizeof(speed), ", %u Mb", mbps);
    if (n + std::strlen(speed) + 1 <= cap) std::snprintf(out + n, cap - n, "%s", speed);
}


// Small shims mapping two socket interfaces onto one surface, so each call site reads as plain code.
#ifdef MSG_NOSIGNAL
constexpr int kSendFlags = MSG_NOSIGNAL;   // Linux: no SIGPIPE from a send to a closed peer, see no_sigpipe
#else
constexpr int kSendFlags = 0;
#endif
#ifdef _WIN32
// Cast to the unsigned handle type at the boundary, so the warning level does not fire at every call site.
inline SOCKET sock(int fd) { return static_cast<SOCKET>(fd); }
inline int close_sock(int fd) { return ::closesocket(sock(fd)); }
// Both the would-block and the timed-out cases translate to the same retry semantics the caller expects.
inline bool sockWouldBlock() {
    int err = ::WSAGetLastError();
    return err == WSAEWOULDBLOCK || err == WSAETIMEDOUT;
}
inline int open_sock(int domain, int type, int protocol) {
    SOCKET s = ::socket(domain, type, protocol);
    return (s == INVALID_SOCKET) ? -1 : static_cast<int>(s);
}
inline int make_nonblocking(int fd) {
    u_long mode = 1;
    return ::ioctlsocket(sock(fd), FIONBIO, &mode);
}
inline int make_blocking(int fd) {
    u_long mode = 0;
    return ::ioctlsocket(sock(fd), FIONBIO, &mode);
}
#else
inline int sock(int fd) { return fd; }
inline int close_sock(int fd) { return ::close(fd); }
inline bool sockWouldBlock() { return errno == EAGAIN || errno == EWOULDBLOCK; }
// A write to a closed peer answers EPIPE rather than raising SIGPIPE, which kills a host process that does not ignore it: macOS sets it per socket, Linux per send (kSendFlags).
inline void no_sigpipe(int fd) {
#ifdef SO_NOSIGPIPE
    int on = 1;
    ::setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &on, sizeof(on));
#else
    (void)fd;
#endif
}
// Closed when the program restarts in place (execv), so the new one binds the same port; every descriptor that outlives a call takes it.
inline void close_on_exec(int fd) { ::fcntl(fd, F_SETFD, FD_CLOEXEC); }
inline int open_sock(int domain, int type, int protocol) {
    const int fd = ::socket(domain, type, protocol);
    if (fd >= 0) { no_sigpipe(fd); close_on_exec(fd); }
    return fd;
}
inline int make_nonblocking(int fd) {
    int flags = ::fcntl(fd, F_GETFL, 0);
    return ::fcntl(fd, F_SETFL, flags | O_NONBLOCK);
}
inline int make_blocking(int fd) {
    int flags = ::fcntl(fd, F_GETFL, 0);
    return ::fcntl(fd, F_SETFL, flags & ~O_NONBLOCK);
}
#endif
#ifdef _WIN32
// The stack is initialized once per process by a static guard at library load, which covers the application and the test binaries alike.
struct WinsockInit {
    WinsockInit() {
        WSADATA d;
        ::WSAStartup(MAKEWORD(2, 2), &d);
    }
    ~WinsockInit() { ::WSACleanup(); }
};
static WinsockInit g_winsockInit;
#endif

}  // namespace

static auto startTime = std::chrono::steady_clock::now();
// Test-only clock override, zero meaning the real clock; atomic, since a test sets it from another thread.
static std::atomic<uint32_t> testNowMs{0};

void setTestNowMs(uint32_t ms) { testNowMs.store(ms, std::memory_order_relaxed); }
// How far each reading moves a frozen clock, so a test sees two readings within one tick differ, as on a running device.
static std::atomic<uint32_t> testStepMs{0};
void setTestClockStep(uint32_t ms) { testStepMs.store(ms, std::memory_order_relaxed); }

// Clang gains the effect-warning suppression only where it has the warning: probed with __has_warning, not a version number. @xref{the-effect-warning-guard|why}.
#if defined(__clang__) && defined(__has_warning)
#  if __has_warning("-Wfunction-effects")
#    define MM_SUPPRESS_FUNCTION_EFFECTS 1
#  endif
#endif
#ifdef MM_SUPPRESS_FUNCTION_EFFECTS
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wfunction-effects"
#endif
uint32_t millis() MM_NONBLOCKING {
    uint32_t override_ = testNowMs.load(std::memory_order_relaxed);
    if (override_) {
        const uint32_t step = testStepMs.load(std::memory_order_relaxed);
        return step ? testNowMs.fetch_add(step, std::memory_order_relaxed) + step : override_;
    }
    auto now = std::chrono::steady_clock::now();
    return static_cast<uint32_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(now - startTime).count()
    );
}

#ifndef _WIN32
// A pthread_t as an integer: a pointer on macOS, an integer on glibc and Bionic, so the cast is chosen by the type, in a template where the other branch is discarded.
template <class T>
uintptr_t threadIdBits(T id) {
    if constexpr (std::is_pointer_v<T>) return reinterpret_cast<uintptr_t>(id);
    else return static_cast<uintptr_t>(id);
}
#endif

// The OS thread id as an integer, from each platform's own call since std::this_thread::get_id() does not convert. The +1 keeps it non-zero so callers can treat 0 as none.
uintptr_t currentThreadId() MM_NONBLOCKING {
#ifdef _WIN32
    return static_cast<uintptr_t>(GetCurrentThreadId()) + 1;
#else
    return threadIdBits(pthread_self()) + 1;
#endif
}

uint32_t micros() MM_NONBLOCKING {
    auto now = std::chrono::steady_clock::now();
    return static_cast<uint32_t>(
        std::chrono::duration_cast<std::chrono::microseconds>(now - startTime).count()
    );
}

uint64_t uptimeUs() MM_NONBLOCKING {
    // The test override moves this clock too, so fleet time follows virtual time as millis() does.
    if (const uint32_t override_ = testNowMs.load(std::memory_order_relaxed)) return uint64_t{override_} * 1000u;
    return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - startTime).count());
}
#ifdef MM_SUPPRESS_FUNCTION_EFFECTS
#pragma clang diagnostic pop
#endif

// What this process has deliberately allocated, in bytes: @xref{what-the-allocation-counter-is-for|why it is a delta rather than a heap figure}.
std::atomic<size_t> g_allocatedBytes{0};
std::atomic<size_t> g_allocatedPeak{0};
std::atomic<uint32_t> g_allocCount{0};

namespace {
// The requested size and whether the test heap cut it from its block, kept before the block; sized so the returned pointer keeps the alignment the allocator promised.
constexpr size_t kAllocHeader = 16;
static_assert(2 * sizeof(size_t) <= kAllocHeader, "the header holds the size and the cut flag");

// The test heap's fragments: the largest piece outside its largest block, and how much of the block what is cut from it holds.
std::atomic<size_t> testOutsidePiece{0};
std::atomic<size_t> testBlockCut{0};

void* trackedAlloc(size_t bytes) {
    void* raw = std::malloc(bytes + kAllocHeader);
    if (!raw) return nullptr;
    *static_cast<size_t*>(raw) = bytes;
    const size_t outside = testOutsidePiece.load(std::memory_order_relaxed);
    const bool cut = outside != 0 && bytes > outside;   // the second header word marks a piece cut from the block
    static_cast<size_t*>(raw)[1] = cut;
    if (cut) testBlockCut.fetch_add(bytes, std::memory_order_relaxed);
    const size_t now = g_allocatedBytes.fetch_add(bytes, std::memory_order_relaxed) + bytes;
    // The peak is advisory, so a lost race costs a slightly low high-water mark rather than anything a caller depends on.
    if (now > g_allocatedPeak.load(std::memory_order_relaxed))
        g_allocatedPeak.store(now, std::memory_order_relaxed);
    g_allocCount.fetch_add(1, std::memory_order_relaxed);
    return static_cast<uint8_t*>(raw) + kAllocHeader;
}
}  // namespace

static std::atomic<size_t> testAllocRefusedFrom{0};
void setTestAllocRefusedFrom(size_t bytes) { testAllocRefusedFrom.store(bytes, std::memory_order_relaxed); }
void setTestOutsidePiece(size_t bytes) { testOutsidePiece.store(bytes, std::memory_order_relaxed); }

void* alloc(size_t bytes) {
    const size_t refused = testAllocRefusedFrom.load(std::memory_order_relaxed);
    if (refused && bytes >= refused) return nullptr;
    return trackedAlloc(bytes);
}

static std::atomic<const void*> testPsramBegin{nullptr};
static std::atomic<const void*> testPsramEnd{nullptr};
void setTestPsramRange(const void* begin, const void* end) {
    testPsramBegin.store(begin, std::memory_order_relaxed);
    testPsramEnd.store(end, std::memory_order_relaxed);
}

bool ptrIsPsram(const void* p) {   // host has no PSRAM, unless a test marks a range as such
    const auto* b = static_cast<const uint8_t*>(testPsramBegin.load(std::memory_order_relaxed));
    const auto* e = static_cast<const uint8_t*>(testPsramEnd.load(std::memory_order_relaxed));
    const auto* q = static_cast<const uint8_t*>(p);
    return b && q && q >= b && q < e;
}

void* allocInternal(size_t bytes) {
    return trackedAlloc(bytes);   // host has one flat RAM: internal == ordinary
}

void free(void* ptr) {
    if (!ptr) return;
    void* raw = static_cast<uint8_t*>(ptr) - kAllocHeader;
    g_allocatedBytes.fetch_sub(*static_cast<size_t*>(raw), std::memory_order_relaxed);
    if (static_cast<size_t*>(raw)[1]) testBlockCut.fetch_sub(*static_cast<size_t*>(raw), std::memory_order_relaxed);
    // Decremented, so the count is live blocks rather than allocations ever: otherwise it only climbs and reads as a leak.
    g_allocCount.fetch_sub(1, std::memory_order_relaxed);
    std::free(raw);
}

// Executable memory for emitted code. One platform allows a page to be writable or executable but never both, so the write happens later behind a per-thread toggle; the others allow one plain page.
void* allocExec(size_t bytes) {
    if (bytes == 0) return nullptr;
#ifdef _WIN32
    void* p = VirtualAlloc(nullptr, bytes, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
    return p;   // VirtualAlloc returns nullptr on failure
#elif defined(__APPLE__)
    void* p = ::mmap(nullptr, bytes, PROT_READ | PROT_WRITE | PROT_EXEC,
                     MAP_PRIVATE | MAP_ANONYMOUS | MAP_JIT, -1, 0);
    return p == MAP_FAILED ? nullptr : p;
#else
    void* p = ::mmap(nullptr, bytes, PROT_READ | PROT_WRITE | PROT_EXEC,
                     MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    return p == MAP_FAILED ? nullptr : p;
#endif
}

void freeExec(void* ptr, size_t bytes) {
    if (!ptr) return;
#ifdef _WIN32
    (void)bytes;
    VirtualFree(ptr, 0, MEM_RELEASE);
#else
    ::munmap(ptr, bytes);
#endif
}

void writeExec(void* dst, const void* src, size_t len) {
    if (!dst || !src || !len) return;
#if defined(_WIN32)
    // The page is already both writable and executable here, so a copy suffices, followed by an instruction-cache flush.
    std::memcpy(dst, src, len);
    FlushInstructionCache(GetCurrentProcess(), dst, len);
#elif defined(__APPLE__)
    // Flip this thread's pages to writable, copy, flip back, then sync the instruction cache, which this architecture requires for fresh code.
    pthread_jit_write_protect_np(0);
    std::memcpy(dst, src, len);
    pthread_jit_write_protect_np(1);
    __builtin___clear_cache(static_cast<char*>(dst), static_cast<char*>(dst) + len);
#else
    // The page is plain memory here, so a copy suffices; the cache sync matters on one architecture and is a no-op on the other.
    std::memcpy(dst, src, len);
    __builtin___clear_cache(static_cast<char*>(dst), static_cast<char*>(dst) + len);
#endif
}

void yield() {
    // Hand the processor to another runnable thread, and really yield. The frame boundary polls this waiting for the encode worker, so a no-op would pin a core and starve the very worker it waits for.
    std::this_thread::yield();
}

void delayMs(uint32_t ms) {
    std::this_thread::sleep_for(std::chrono::milliseconds(ms));
}

void delayUs(uint32_t us) {
    std::this_thread::sleep_for(std::chrono::microseconds(us));
}

void pauseLoop() {
    // Sleep to a frame BUDGET rather than a fixed nap: @xref{the-render-sleeps-to-a-frame-budget|why yielding alone spins a core}.
    static constexpr auto kFrameBudget = std::chrono::microseconds(4000);
    static auto lastWake = std::chrono::steady_clock::now();
    const auto now = std::chrono::steady_clock::now();
    const auto spent = now - lastWake;
    if (spent < kFrameBudget) std::this_thread::sleep_for(kFrameBudget - spent);
    lastWake = std::chrono::steady_clock::now();
}

size_t allocatedBytes() { return g_allocatedBytes.load(std::memory_order_relaxed); }
size_t allocatedPeak()  { return g_allocatedPeak.load(std::memory_order_relaxed); }
uint32_t allocatedCount() { return g_allocCount.load(std::memory_order_relaxed); }

static std::atomic<size_t> testFreeHeap{0};
void setTestFreeHeap(size_t bytes) { testFreeHeap.store(bytes, std::memory_order_relaxed); }

size_t freeHeap() {
    return testFreeHeap.load(std::memory_order_relaxed);   // 0 = not meaningful on host (unlimited), unless a test sets it
}

static std::atomic<size_t> testFreeInternal{0};
void setTestFreeInternalHeap(size_t bytes) { testFreeInternal.store(bytes, std::memory_order_relaxed); }

size_t freeInternalHeap() {
    return testFreeInternal.load(std::memory_order_relaxed);   // 0 = not meaningful on host (unlimited), unless a test sets it
}

static std::atomic<size_t> testFreeSend{0};
void setTestFreeSendHeap(size_t bytes) { testFreeSend.store(bytes, std::memory_order_relaxed); }

size_t freeSendHeap() {
    return testFreeSend.load(std::memory_order_relaxed);   // 0 = not meaningful on host (unlimited), unless a test sets it
}
bool sendHeapHolds(const void* /*p*/) { return true; }   // one heap, which a test's send-heap figure stands for

size_t internalFreeFloor() { return kInternalFreeFloor; }   // the floor of a board whose network shares internal RAM, which the tests size against

// Test-only cap on the reported largest free block, so a test can force the paged fallback without a fragmented heap.
static std::atomic<size_t> testMaxBlock{0};
void setTestMaxAllocBlock(size_t bytes) { testMaxBlock.store(bytes, std::memory_order_relaxed); }

size_t maxAllocBlock() {
    const size_t cap = testMaxBlock.load(std::memory_order_relaxed), cut = testBlockCut.load(std::memory_order_relaxed);
    if (cap == 0) return 0;   // unlimited
    return cap > cut ? cap - cut : 1;   // 1, as 0 would read as unlimited
}

size_t maxInternalAllocBlock() {
    return 0; // Not meaningful on host (0 = unlimited)
}

size_t maxExecAllocBlock() {
    return 0;   // no distinct executable pool: pages are mapped per allocation
}

// The process's threads stand for the tasks; a test can inject a canned snapshot to exercise the rows and nesting with fixed figures.
static const TaskInfo* g_testTasks = nullptr;
static size_t g_testTaskCount = 0;
static const char* g_testRenderTask = "";
void setTestTaskSnapshot(const TaskInfo* tasks, size_t count, const char* renderTask) {
    g_testTasks = tasks; g_testTaskCount = count; g_testRenderTask = renderTask ? renderTask : "";
}
void markRenderThread();                     // platform_host_threads.cpp: the thread mm_main runs on
void nameCurrentThread(const char* name);   // platform_host_threads.cpp: the OS's name for the calling thread
void recordSystemHeap() { markRenderThread(); }   // a computer reports no heap, so this records the thread mm_main starts on
void systemHeap(size_t& total, size_t& psram) { total = psram = 0; }
void heapTypes(HeapType& internal, HeapType& psram) { internal = {totalHeap(), freeHeap(), maxAllocBlock(), 0}; psram = {}; }   // a computer has one memory
void moonlightHeap(size_t& total, size_t& psram) { total = psram = 0; }   // counted only where the heap reports a total
bool tasksHeap(size_t& total, size_t& psram) { total = psram = 0; return true; }   // a computer's threads hold their stacks outside any heap this reports
size_t hostThreads(TaskInfo* out, size_t maxTasks);   // platform_host_threads.cpp: the process's threads
size_t taskSnapshot(TaskInfo* out, size_t maxTasks) {
    if (!out) return 0;
    if (!g_testTasks) return hostThreads(out, maxTasks);
    const size_t n = g_testTaskCount < maxTasks ? g_testTaskCount : maxTasks;
    for (size_t i = 0; i < n; i++) out[i] = g_testTasks[i];
    return n;
}
// A computer names no task per core; an injected snapshot names its running task on each.
void currentTaskOnCore(int core, char* out, size_t cap) {
    if (!out || !cap) return;
    out[0] = '\0';
    for (size_t i = 0; g_testTasks && i < g_testTaskCount; i++)
        if (g_testTasks[i].core == core && g_testTasks[i].state == TaskState::Running) { std::snprintf(out, cap, "%s", g_testTasks[i].name); return; }
}
const char* renderTaskName() { return g_testTasks ? g_testRenderTask : "render"; }   // the thread mm_main runs on, named in the table

// The worker seam is a thread and a condition variable, the core pin ignored. The wake is a single-slot latch, matching the device notification's one-pending-count semantics.
namespace {
struct HostWorker {
    std::thread thread;
    std::mutex mtx;
    std::condition_variable cv;
    bool pending = false;   // a notify is waiting to be consumed (the single-slot latch)
    bool stop = false;
};
}  // namespace

static std::atomic<bool> testSpawnFails{false};
void setTestSpawnFails(bool fail) { testSpawnFails.store(fail, std::memory_order_relaxed); }

bool spawnPinnedTask(WorkerTask& t, const char* name, WorkerFn fn, void* user,
                     size_t /*stackBytes*/, TaskPriority /*priority*/, int /*core*/) {
    if (testSpawnFails.load(std::memory_order_relaxed)) return false;
    auto* w = new (std::nothrow) HostWorker();
    if (!w) return false;
    t.impl = w;   // before the thread starts, which waits on it at once
    try {
        w->thread = std::thread([fn, user, label = std::string(name ? name : "")] { nameCurrentThread(label.c_str()); fn(user); });   // the fn owns its loop until stop
    } catch (const std::system_error&) {   // the thread limit: the pool degrades on false
        t.impl = nullptr;
        delete w;
        return false;
    }
    return true;
}

void notifyTask(WorkerTask& t) {
    auto* w = static_cast<HostWorker*>(t.impl);
    if (!w) return;
    { std::scoped_lock<std::mutex> lk(w->mtx); w->pending = true; }
    w->cv.notify_one();
}

bool waitNotify(WorkerTask& t, uint32_t timeoutMs) {
    auto* w = static_cast<HostWorker*>(t.impl);
    if (!w) return false;
    std::unique_lock<std::mutex> lk(w->mtx);
    const bool got = w->cv.wait_for(lk, std::chrono::milliseconds(timeoutMs),
                                    [w] { return w->pending || w->stop; });
    if (!got) return false;         // timed out with no notify/stop
    w->pending = false;             // consume the single-slot latch
    return true;                    // woken by a notify OR stop; the fn re-checks its stop flag
}

void sleepUs(WorkerTask& t, uint32_t us) {
    auto* w = static_cast<HostWorker*>(t.impl);
    if (!w) return;
    std::unique_lock<std::mutex> lk(w->mtx);
    w->cv.wait_for(lk, std::chrono::microseconds(us), [w] { return w->stop; });
}

void stopPinnedTask(WorkerTask& t) {
    auto* w = static_cast<HostWorker*>(t.impl);
    if (!w) return;
    { std::scoped_lock<std::mutex> lk(w->mtx); w->stop = true; }
    w->cv.notify_one();
    if (w->thread.joinable()) w->thread.join();
    delete w;
    t.impl = nullptr;
}

namespace {
// A binary semaphore as the C++ standard builds one: a flag behind a mutex, and a condition variable to sleep on.
struct HostSignal {
    std::mutex mtx;
    std::condition_variable cv;
    bool given = false;
};
}  // namespace

bool signalCreate(Signal& s) {
    if (!s.impl) s.impl = new (std::nothrow) HostSignal();
    return s.impl != nullptr;
}

void signalDestroy(Signal& s) {
    delete static_cast<HostSignal*>(s.impl);
    s.impl = nullptr;
}

void signalGive(Signal& s) {
    auto* h = static_cast<HostSignal*>(s.impl);
    if (!h) return;
    { std::scoped_lock<std::mutex> lk(h->mtx); h->given = true; }
    h->cv.notify_one();
}

bool signalTake(Signal& s, uint32_t timeoutMs) {
    auto* h = static_cast<HostSignal*>(s.impl);
    if (!h) return false;
    std::unique_lock<std::mutex> lk(h->mtx);
    if (!h->cv.wait_for(lk, std::chrono::milliseconds(timeoutMs), [h] { return h->given; })) return false;
    h->given = false;
    return true;
}

void taskWdtSubscribe() {}     // no watchdog on the host
void taskWdtUnsubscribe() {}   // no watchdog on the host
void taskWdtReset() {}         // no watchdog on the host


// A host has no pins to protect, so the map flags nothing, which is correct: there is no silicon to corrupt. A test can override one pin's capability to exercise the severity derivation, held in a small fixed table.
namespace {
struct GpioCapOverride { uint8_t gpio; GpioCapability cap; bool set; };
GpioCapOverride g_gpioCapOverrides[16] = {};
}  // namespace
GpioCapability gpioCapability(uint8_t gpio) {
    for (const auto& o : g_gpioCapOverrides)
        if (o.set && o.gpio == gpio) return o.cap;
    return GpioCapability{};
}

const char* gpioRefusal(uint8_t gpio) {
    const GpioCapability c = gpioCapability(gpio);
    if (!c.validGpio) return "does not exist on this chip package";
    if (c.reserved)   return "is wired to flash/PSRAM on this chip";
    return nullptr;
}
void gpioTake(int /*gpio*/) {}   // a host holds no pads

void setTestGpioCapability(uint8_t gpio, GpioCapability cap) {
    for (auto& o : g_gpioCapOverrides)
        if (!o.set || o.gpio == gpio) { o = {gpio, cap, true}; return; }
}
void clearTestGpioCapability() {
    for (auto& o : g_gpioCapOverrides) o.set = false;
}

// Live state: no real pins, so the map omits the live columns unless a test injects one.
namespace {
struct GpioLiveOverride { uint8_t gpio; GpioLiveState state; bool set; };
GpioLiveOverride g_gpioLiveOverrides[16] = {};
}  // namespace
GpioLiveState gpioLiveState(uint8_t gpio) {
    for (const auto& o : g_gpioLiveOverrides)
        if (o.set && o.gpio == gpio) return o.state;
    return GpioLiveState{};   // valid=false
}
void setTestGpioLiveState(uint8_t gpio, GpioLiveState state) {
    for (auto& o : g_gpioLiveOverrides)
        if (!o.set || o.gpio == gpio) { o = {gpio, state, true}; return; }
}
void clearTestGpioLiveState() {
    for (auto& o : g_gpioLiveOverrides) o.set = false;
}

size_t totalHeap() {
    return 0; // Not meaningful on host
}

size_t totalInternalHeap() {
    return 0; // Not meaningful on host
}

const char* chipModel() {
    // The real instruction set, not a category, so hosts stay distinguishable. Compile-time, since a binary is built for one architecture; an emulated one reports what runs.
#if defined(__aarch64__) || defined(_M_ARM64)
    return "arm64";
#elif defined(__x86_64__) || defined(_M_X64)
    return "x64";
#elif defined(__arm__) || defined(_M_ARM)
    return "arm32";
#elif defined(__i386__) || defined(_M_IX86)
    return "x86";
#else
    return "host";   // an architecture nobody has built for yet; better vague than wrong
#endif
}

const char* chipRevision() { return ""; }   // ESP32-only: the revision picks a classic ESP32 firmware
const char* chipPackage() { return ""; }
size_t psramFoundBytes() { return 0; }

bool httpsAvailable() MM_NONBLOCKING {
#if defined(_WIN32) || defined(MM_HAVE_CURL)
    // Windows needs no libcurl: WinHTTP ships with the OS, so the send path is always compiled in.
    return true;
#else
    return false;   // a build lacking libcurl: httpFetch fails every time
#endif
}

namespace {
std::atomic<HttpFetchFn> testHttpFetch{nullptr};

/// Where an answer collects as it arrives, refusing what would not fit rather than truncating it, or a stream handing each chunk on.
struct FetchSink {
    char*  body;
    size_t cap;
    size_t len = 0;
    bool   tooBig = false;
    bool   refused = false;             ///< the stream turned a chunk down, which ends the transfer as failed
    bool   cut = false;                 ///< the transport broke off mid-answer
    DownloadChunkFn stream = nullptr;   ///< a download's receiver, which takes the answer a chunk at a time
    void*  user = nullptr;
    uint32_t* total = nullptr;          ///< where a download learns the answer's size, once its headers name it
    /// Whether the answer was cut short: a body too big for the caller, a chunk the stream refused, or a transport that broke off.
    bool failed() const { return tooBig || refused || cut; }
    /// Take `n` more bytes, false once they would not fit with the terminator or the stream refuses them.
    bool take(const char* data, size_t n) {
        if (stream) {
            if (stream(user, data, n)) return true;
            refused = true;
            return false;
        }
        if (!body || cap == 0) return true;   // a caller that keeps no answer
        if (len + n + 1 > cap) { tooBig = true; return false; }
        std::memcpy(body + len, data, n);
        len += n;
        body[len] = '\0';
        return true;
    }
};
}  // namespace

void setTestHttpFetch(HttpFetchFn fn) { testHttpFetch.store(fn, std::memory_order_relaxed); }

bool tlsRoom(const char* url) {
    if (!url || std::strncmp(url, "https://", 8) != 0) return true;
    // Zero is the host's "not measured", which only a test replaces with a board's figure.
    const size_t internal = freeInternalHeap();
    return internal == 0 || internal >= internalFreeFloor() + kTlsSessionBytes;
}

namespace {

#ifdef _WIN32
/// The answer's body into `sink`, its size into `sink.total` when asked; a download takes a 200's body alone.
void readAnswer(HINTERNET request, DWORD status, FetchSink& sink) {
    DWORD contentLength = 0, lengthSize = sizeof(contentLength);
    if (sink.total && WinHttpQueryHeaders(request, WINHTTP_QUERY_CONTENT_LENGTH | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX,
                                          &contentLength, &lengthSize, WINHTTP_NO_HEADER_INDEX))
        *sink.total = contentLength;
    if (sink.stream && status != 200u) return;   // DWORD: an unsigned literal keeps MSVC's /W4 quiet
    char chunk[1024];
    DWORD got = 0;
    // A failed read is a broken transfer, apart from the zero-byte read that ends the answer.
    for (;;) {
        if (!WinHttpReadData(request, chunk, sizeof(chunk), &got)) { sink.cut = true; return; }
        if (got == 0 || !sink.take(chunk, got)) return;
    }
}

/// One request over WinHTTP into `sink`; the status, or 0.
int transportFetch(const char* method, const char* url, const char* reqBody, uint32_t timeoutMs, FetchSink& sink,
                   bool followRedirects = false) {
    // The system's own transport and certificate store, nothing vendored; the URL is split by WinHTTP's own splitter, never by hand.
    const int wideLen = MultiByteToWideChar(CP_UTF8, 0, url, -1, nullptr, 0);
    if (wideLen <= 0) return 0;
    std::wstring wideUrl(static_cast<size_t>(wideLen), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, url, -1, wideUrl.data(), wideLen);
    wchar_t wideMethod[16] = {};
    MultiByteToWideChar(CP_UTF8, 0, method, -1, wideMethod, ARRAYSIZE(wideMethod) - 1);

    wchar_t host[256] = {};
    wchar_t path[1024] = {};
    wchar_t query[1024] = {};
    URL_COMPONENTS parts = {};
    parts.dwStructSize      = sizeof(parts);
    parts.lpszHostName      = host;   parts.dwHostNameLength      = ARRAYSIZE(host);
    parts.lpszUrlPath       = path;   parts.dwUrlPathLength       = ARRAYSIZE(path);
    // The splitter separates the query from the path, so asking for it and re-joining keeps this general: a query would otherwise be dropped silently.
    parts.lpszExtraInfo     = query;  parts.dwExtraInfoLength     = ARRAYSIZE(query);
    if (!WinHttpCrackUrl(wideUrl.c_str(), 0, 0, &parts)) return 0;
    const bool secure = parts.nScheme == INTERNET_SCHEME_HTTPS;
    const std::wstring target = std::wstring(path) + query;

    HINTERNET session = WinHttpOpen(L"MoonLight", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                                    WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!session) return 0;

    // The caller's one timeout applied to every phase, since a hung handshake must bound the same way a hung read does.
    const int t = static_cast<int>(timeoutMs);
    WinHttpSetTimeouts(session, t, t, t, t);

    int result = 0;
    if (HINTERNET connection = WinHttpConnect(session, host, parts.nPort, 0)) {
        if (HINTERNET request = WinHttpOpenRequest(connection, wideMethod, target.c_str(), nullptr,
                                                   WINHTTP_NO_REFERER,
                                                   WINHTTP_DEFAULT_ACCEPT_TYPES,
                                                   secure ? WINHTTP_FLAG_SECURE : 0)) {
            // A request stays at the address the caller named, a redirect refused; a download follows one, its digest proving the file.
            DWORD noRedirects = WINHTTP_DISABLE_REDIRECTS;
            if (!followRedirects)
                WinHttpSetOption(request, WINHTTP_OPTION_DISABLE_FEATURE, &noRedirects, sizeof(noRedirects));

            const char* payload = reqBody ? reqBody : "";
            const DWORD payloadLen = static_cast<DWORD>(std::strlen(payload));
            // The body rides with the request, which is what lets a one-shot request skip a separate write.
            if (WinHttpSendRequest(request,
                                   reqBody ? L"Content-Type: application/json\r\n" : WINHTTP_NO_ADDITIONAL_HEADERS,
                                   reqBody ? static_cast<DWORD>(-1) : 0,
                                   const_cast<char*>(payload), payloadLen, payloadLen, 0)
                && WinHttpReceiveResponse(request, nullptr)) {
                DWORD status = 0, statusSize = sizeof(status);
                if (WinHttpQueryHeaders(request,
                                        WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                                        WINHTTP_HEADER_NAME_BY_INDEX, &status, &statusSize,
                                        WINHTTP_NO_HEADER_INDEX)) {
                    result = static_cast<int>(status);
                    readAnswer(request, status, sink);
                }
            }
            WinHttpCloseHandle(request);
        }
        WinHttpCloseHandle(connection);
    }
    WinHttpCloseHandle(session);
    return sink.failed() ? 0 : result;
}
#elif defined(MM_HAVE_CURL)
/// A download's options, when `download` asks for them: redirects followed, on https only when it starts there, an error page refused, the size to `sink.total`.
void followAsDownload(CURL* curl, const char* url, FetchSink& sink, bool download) {
    if (!download) return;
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(curl, CURLOPT_MAXREDIRS, 5L);
    curl_easy_setopt(curl, CURLOPT_FAILONERROR, 1L);
    // A redirect stays on https, as WinHTTP's default policy keeps it; the string option arrived in libcurl 7.85, the bitmask before it.
    if (std::strncmp(url, "https://", 8) == 0) {
#if LIBCURL_VERSION_NUM >= 0x075500
        curl_easy_setopt(curl, CURLOPT_REDIR_PROTOCOLS_STR, "https");
#else
        curl_easy_setopt(curl, CURLOPT_REDIR_PROTOCOLS, static_cast<long>(CURLPROTO_HTTPS));
#endif
    }
    if (!sink.total) return;
    curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);
    curl_easy_setopt(curl, CURLOPT_XFERINFODATA, &sink);
    curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, +[](void* user, curl_off_t downloadTotal, curl_off_t, curl_off_t, curl_off_t) -> int {
        *static_cast<FetchSink*>(user)->total = static_cast<uint32_t>(downloadTotal);
        return 0;
    });
}

/// One request over libcurl into `sink`; the status, or 0.
int transportFetch(const char* method, const char* url, const char* reqBody, uint32_t timeoutMs, FetchSink& sink,
                   bool followRedirects = false) {
    // The library's global init is not thread-safe and must run once, so a function-local static does it: the first call initializes and every later one skips.
    static const bool inited = (curl_global_init(CURL_GLOBAL_DEFAULT) == CURLE_OK);
    if (!inited) return 0;

    CURL* curl = curl_easy_init();
    if (!curl) return 0;

    curl_easy_setopt(curl, CURLOPT_URL, url);
    curl_easy_setopt(curl, CURLOPT_CUSTOMREQUEST, method);
    if (reqBody) curl_easy_setopt(curl, CURLOPT_POSTFIELDS, reqBody);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT_MS, static_cast<long>(timeoutMs));
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT_MS, static_cast<long>(timeoutMs));
    // Both verifications are the defaults, set explicitly so a future edit cannot turn them off quietly: without them the transport proves nothing about who answered.
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 1L);
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 2L);
    // A request stays at the address the caller named, a redirect refused; a download follows one, its digest proving the file.
    followAsDownload(curl, url, sink, followRedirects);
    curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);   // no SIGALRM in a threaded process

    struct curl_slist* headers = reqBody ? curl_slist_append(nullptr, "Content-Type: application/json") : nullptr;
    if (headers) curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);

    // A short count tells the library to stop, which is how an answer too big for the caller ends the transfer.
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &sink);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION,
                     +[](char* data, size_t size, size_t nmemb, void* user) -> size_t {
                         return static_cast<FetchSink*>(user)->take(data, size * nmemb) ? size * nmemb : 0;
                     });

    const CURLcode rc = curl_easy_perform(curl);
    long status = 0;
    if (rc == CURLE_OK) curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &status);

    curl_slist_free_all(headers);
    curl_easy_cleanup(curl);
    return rc == CURLE_OK && !sink.failed() ? static_cast<int>(status) : 0;
}
#endif

}  // namespace

int httpDownload(const char* url, uint32_t timeoutMs, DownloadChunkFn take, void* user, uint32_t* total) {
    if (!url || !*url || !take) return 0;
#if defined(_WIN32) || defined(MM_HAVE_CURL)
    FetchSink sink{nullptr, 0};
    sink.stream = take;
    sink.user = user;
    sink.total = total;
    return transportFetch("GET", url, nullptr, timeoutMs, sink, true);
#else
    (void)timeoutMs; (void)user; (void)total;
    return 0;   // a build lacking libcurl: the download fails, visibly
#endif
}

int httpFetch(const char* method, const char* url, const char* reqBody, uint32_t timeoutMs,
              char* body, size_t bodyLen) {
    if (body && bodyLen) body[0] = '\0';
    if (!method || !url || !*url) return 0;
    if (!tlsRoom(url)) return 0;
    if (HttpFetchFn fn = testHttpFetch.load(std::memory_order_relaxed)) return fn(method, url, reqBody, body, bodyLen);
    FetchSink sink{body, bodyLen};
#if defined(_WIN32) || defined(MM_HAVE_CURL)
    return transportFetch(method, url, reqBody, timeoutMs, sink);
#else
    // Built without libcurl: the caller degrades visibly rather than pretending it sent something.
    (void)reqBody; (void)timeoutMs; (void)sink;
    return 0;
#endif
}

bool inContainer() {
#if defined(__linux__)
    // The marker the runtime itself creates, checked once, since a process cannot move in or out of a container while it runs.
    static const bool inside = std::filesystem::exists("/.dockerenv");
    return inside;
#else
    return false;
#endif
}

const char* hostDeviceModel() {
    // A device model of the catalog (mooninstaller/deviceModels.json), the generic one for the system, so the System card links to its card.
#if defined(__ANDROID__)   // before Linux, which Android also defines: a phone, a tablet or a headset is its own deployment
    return "Generic Android";
#elif defined(__linux__)
    return inContainer() ? "Docker container" : "Generic Linux";   // a container reports as one, since that changes how it behaves
#elif defined(__APPLE__)
    return "Generic macOS";
#elif defined(_WIN32)
    return "Generic Windows";
#else
    return "";
#endif
}

uint8_t currentCore() { return 0; }

uint32_t cycleCount() {
    return static_cast<uint32_t>(
        std::chrono::duration_cast<std::chrono::nanoseconds>(
            std::chrono::steady_clock::now().time_since_epoch()).count());
}

const char* cpuInfo() {
    // Cores only: the host's clock speed has no portable query (and boosts dynamically anyway).
    static char buf[16] = {};
    if (!buf[0])
        std::snprintf(buf, sizeof(buf), "%u cores", static_cast<unsigned>(cpuCores()));
    return buf;
}

uint8_t cpuCores() {
    const unsigned n = std::thread::hardware_concurrency();   // 0 where the count is unknown
    return static_cast<uint8_t>(n == 0 ? 1 : n > 255 ? 255 : n);
}

#ifndef _WIN32
/// Call `f` with every entry of the host's interface list, one per interface and address family, as getifaddrs gives them.
template <typename F>
static bool eachInterface(F f) {
    ifaddrs* list = nullptr;
    if (::getifaddrs(&list) != 0) return false;
    for (const ifaddrs* a = list; a; a = a->ifa_next) f(*a);
    ::freeifaddrs(list);
    return true;
}
#endif
static std::mutex deviceIpMutex_;   ///< guards deviceIp()'s cache and deviceIf_, since the scheduler and the fleet clock's worker both ask
static char deviceIf_[32] = {};   ///< the interface that holds deviceIp()'s address, empty where none does
thread_local char deviceIfSeen_[sizeof(deviceIf_)] = {};   ///< this thread's copy of deviceIf_, taken with its deviceIp() snapshot
/// Name in deviceIf_ the interface holding `addr`, whose link the Network card describes; empty where none does.
static void findDeviceIf(const in_addr& addr) {
    deviceIf_[0] = 0;
#ifndef _WIN32
    eachInterface([&](const ifaddrs& a) {
        if (!a.ifa_addr || a.ifa_addr->sa_family != AF_INET || !a.ifa_name || deviceIf_[0]) return;
        if (reinterpret_cast<const sockaddr_in*>(a.ifa_addr)->sin_addr.s_addr != addr.s_addr) return;
        std::snprintf(deviceIf_, sizeof(deviceIf_), "%s", a.ifa_name);
    });
#else
    (void)addr;
#endif
}
/// The route's own address, as a datagram socket connected toward the internet names it: no packet is sent.
static bool routeAddress(sockaddr_in& local) {
    const int fd = open_sock(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) return false;
    sockaddr_in probe{};
    probe.sin_family = AF_INET;
    probe.sin_port = htons(80);
    inet_pton(AF_INET, "8.8.8.8", &probe.sin_addr);
    socklen_t len = sizeof(local);
    const bool got = ::connect(sock(fd), reinterpret_cast<sockaddr*>(&probe), sizeof(probe)) == 0
                  && ::getsockname(sock(fd), reinterpret_cast<sockaddr*>(&local), &len) == 0;
    close_sock(fd);
    return got;
}
/// The host's LAN address (host_address.h), walking the interfaces when the route's address changes, as a VPN coming up changes it, or ten seconds on, as a network change behind a VPN needs, since the render loop reads deviceIp().
static bool hostAddress(in_addr& out) {
    sockaddr_in route{};
    out.s_addr = routeAddress(route) ? route.sin_addr.s_addr : 0;
#ifndef _WIN32
    static uint32_t walkedRoute = 0, picked = 0, walkedAt = 0;
    static bool walked = false;
    constexpr uint32_t kRewalkMs = 10000;
    const uint32_t now = millis();
    if (walked && out.s_addr == walkedRoute && now - walkedAt < kRewalkMs) { out.s_addr = picked; return picked != 0; }
    walkedRoute = out.s_addr;
    walkedAt = now;
    walked = true;
    HeldAddress held[16];
    size_t count = 0;
    eachInterface([&](const ifaddrs& a) {
        if (count == std::size(held) || !a.ifa_addr || a.ifa_addr->sa_family != AF_INET) return;
        const HeldAddress h{reinterpret_cast<const sockaddr_in*>(a.ifa_addr)->sin_addr.s_addr, a.ifa_flags, virtualInterface(a.ifa_name)};
        if (reachesLan(h) || h.addr == out.s_addr) held[count++] = h;   // only the candidates, so the LAN keeps a slot whatever tunnels and bridges the host has
    });
    out.s_addr = picked = lanAddress(out.s_addr, held, count);
#endif
    return out.s_addr != 0;
}
const char* deviceIp() {
    // Kept for a second, since the wired link reads it every tick, and a laptop that moves networks shows its new address within one; naming the interface runs only when the address changed.
    static char ip[INET_ADDRSTRLEN] = {};
    static uint32_t resolvedAt = 0;
    thread_local char copy[INET_ADDRSTRLEN];   // each thread's own snapshot, which only that thread's next call rewrites
    const std::lock_guard<std::mutex> lock(deviceIpMutex_);
    const uint32_t now = millis();
    if (!resolvedAt || now - resolvedAt >= 1000) {
        resolvedAt = now ? now : 1;
        char was[INET_ADDRSTRLEN];
        std::memcpy(was, ip, sizeof(was));
        in_addr local{};
        if (hostAddress(local)) inet_ntop(AF_INET, &local, ip, sizeof(ip));
        else ip[0] = 0;
        if (std::strcmp(was, ip) != 0) findDeviceIf(local);   // cleared with the address, since no interface holds none
    }
    std::memcpy(copy, ip, sizeof(copy));
    std::memcpy(deviceIfSeen_, deviceIf_, sizeof(deviceIfSeen_));
    return copy;
}

/// The up IPv4 networks of one interface walk: each address and mask, and whether more were up than the slots hold.
struct OnLinkNets {
    uint8_t net[16][2][4] = {};
    size_t count = 0;
    bool overflow = false;   ///< an up network found no slot, so an address matching none of the kept ones may be on it
    /// Keep one network, its address and mask as network-order words, noting an overflow when no slot is free.
    void keep(uint32_t addr, uint32_t mask) {
        if (count == std::size(net)) { overflow = true; return; }
        std::memcpy(net[count][0], &addr, 4);   // a network-order word's bytes are the octets in order, on any host
        std::memcpy(net[count][1], &mask, 4);
        count++;
    }
};
/// The published networks and a host test's override, behind one mutex held for a copy or a scan and never for a walk.
struct OnLinkState {
    std::mutex mutex;
    OnLinkNets nets{{}, 0, true};   ///< the last successful walk; before one, every address answers on-link
    bool testSet = false;           ///< a host test's one network answers in place of the interfaces
    uint8_t test[2][4] = {};        ///< that network's address and mask
};
/// Never destroyed (the leaked-static idiom), since the watcher thread runs on past main's return and static destruction.
static OnLinkState& onLinkState() {
    static OnLinkState& state = *new OnLinkState;
    return state;
}
void setTestOnLinkNetwork(const uint8_t* ip, const uint8_t* mask) {
    OnLinkState& st = onLinkState();
    const std::lock_guard<std::mutex> lock(st.mutex);
    st.testSet = ip && mask;
    for (int i = 0; i < 4; i++) { st.test[0][i] = ip ? ip[i] : 0; st.test[1][i] = mask ? mask[i] : 0; }
}
#ifndef _WIN32
/// Whether `a` is an up interface's IPv4 address with its mask.
static bool isUpIPv4(const ifaddrs& a) {
    return a.ifa_addr && a.ifa_netmask && a.ifa_addr->sa_family == AF_INET && (a.ifa_flags & IFF_UP);
}
#endif
/// Walk the host's up IPv4 interfaces into `out`; answers whether the walk could read them.
static bool walkOnLinkNets(OnLinkNets& out) {
#ifdef _WIN32
    MIB_UNICASTIPADDRESS_TABLE* table = nullptr;
    if (::GetUnicastIpAddressTable(AF_INET, &table) != NO_ERROR || !table) return false;
    for (ULONG i = 0; i < table->NumEntries; i++) {
        const MIB_UNICASTIPADDRESS_ROW& row = table->Table[i];
        if (row.DadState != IpDadStatePreferred) continue;   // an address its interface holds and uses
        ULONG mask = 0;
        if (::ConvertLengthToIpv4Mask(row.OnLinkPrefixLength, &mask) == NO_ERROR) out.keep(row.Address.Ipv4.sin_addr.s_addr, mask);
    }
    ::FreeMibTable(table);
    return true;
#else
    return eachInterface([&out](const ifaddrs& a) {
        if (isUpIPv4(a)) out.keep(reinterpret_cast<const sockaddr_in*>(a.ifa_addr)->sin_addr.s_addr, reinterpret_cast<const sockaddr_in*>(a.ifa_netmask)->sin_addr.s_addr);
    });
#endif
}
/// Walk the interfaces and publish what was found; a failed walk keeps the last published networks.
static void publishOnLinkNets() {
    OnLinkNets walked;
    if (!walkOnLinkNets(walked)) return;
    OnLinkState& st = onLinkState();
    const std::lock_guard<std::mutex> lock(st.mutex);
    st.nets = walked;
}
bool netHolds(const uint8_t ip[4]) {
    OnLinkState& st = onLinkState();
    {
        const std::lock_guard<std::mutex> lock(st.mutex);
        if (st.testSet) return inNetwork(ip, st.test[0], st.test[1]);
    }
    // The first ask walks once, then a watcher walks once a second off every sender's thread, so a laptop that moves networks follows within one.
    static std::once_flag watching;
    std::call_once(watching, [] {
        publishOnLinkNets();
        std::thread([] { for (;;) { std::this_thread::sleep_for(std::chrono::seconds(1)); publishOnLinkNets(); } }).detach();
    });
    const std::lock_guard<std::mutex> lock(st.mutex);
    for (size_t k = 0; k < st.nets.count; k++) if (inNetwork(ip, st.nets.net[k][0], st.nets.net[k][1])) return true;
    return st.nets.overflow;   // a network past the kept ones may hold it, and a stream skipped wrongly is the worse fault
}

const char* sdkVersion() {
#ifdef __clang__
    return "clang " __clang_version__;
#elif defined(__GNUC__)
    return "gcc " __VERSION__;
#else
    return "unknown";
#endif
}

const char* coprocessorWifi() {
    return "";   // host has no WiFi co-processor
}
const char* coprocessorLine() MM_NONBLOCKING { return ""; }
const char* coprocessorHostVersion() { return ""; }
bool coprocessorOutdated() MM_NONBLOCKING { return false; }
bool coprocessorConnect() { return false; }
void coprocessorShutdown() {}

const char* psramType() {
    return "";   // host has no PSRAM
}

const char* flashMode() {
    return "";   // a host runs from its own storage, which has no read mode to show
}

const char* resetReason() {
    // Host has no reset-reason concept; report a benign value the UI treats as "not crashed".
    return "OK";
}

static BootRecord testBootRecord_;
void setTestBootRecord(const BootRecord& r) { testBootRecord_ = r; }
const BootRecord& bootRecord() { return testBootRecord_; }

void setLogLevel(LogLevel) {
    // The terminal takes every line here and the measurement gate reads the level directly, so there is nothing to apply to a platform logger.
}

size_t firmwareSize() { return 0; }
size_t firmwarePartition() { return 0; }
size_t flashChipSize() { return 0; }

// Rooted at fsRoot_, a PER-USER data directory: @xref{the-data-root-is-per-user-not-relative|the three sources and why not a relative one}.

namespace {

// The convention for per-user application data, empty when the environment names no home, which a bare service account really has.
std::filesystem::path userDataDir() {
#ifdef _WIN32
    // LOCALAPPDATA, not APPDATA: this is machine-local state and has no business roaming.
    if (const char* base = std::getenv("LOCALAPPDATA"); base && *base)
        return std::filesystem::path(base) / "MoonLight";
#elif defined(__APPLE__)
    if (const char* home = std::getenv("HOME"); home && *home)
        return std::filesystem::path(home) / "Library" / "Application Support" / "MoonLight";
#else
    if (const char* xdg = std::getenv("XDG_DATA_HOME"); xdg && *xdg)
        return std::filesystem::path(xdg) / "MoonLight";
    if (const char* home = std::getenv("HOME"); home && *home)
        return std::filesystem::path(home) / ".local" / "share" / "MoonLight";
#endif
    return {};
}

// Both markers together, and the working directory rather than the executable's: @xref{the-data-root-is-per-user-not-relative|why}.
std::filesystem::path defaultRoot() {
    if (const char* env = std::getenv("MM_DATA_DIR"); env && *env)
        return std::filesystem::path(env);
    std::error_code ec;
    if (std::filesystem::exists("CMakeLists.txt", ec) && !ec
        && std::filesystem::is_directory("moondeck", ec) && !ec)
        // A subfolder rather than the build tree itself, since rooting it there listed caches and archives beside the few directories a device has.
        return std::filesystem::path("build") / "fs";
    std::filesystem::path user = userDataDir();
    return user.empty() ? std::filesystem::path("build") : user;
}

std::filesystem::path fsRoot_{defaultRoot()};

// No real card on a host, so "/sd" is a subfolder of the same root, gated by this flag the way a missing card gates the real mount: @xref{why-sd-is-a-subfolder-not-a-second-root}.
bool sdMounted_ = false;
// Every open /sd stream, counted so sdUnmount and sdFormat can refuse under one; a flash stream does not count, since unmounting the card does not touch it.
std::atomic<int> sdStreamsOpen_{0};
// True by default: a host has no real slot to pull a card from, so a test flips this to model one going missing or coming back.
bool sdCardPresentForTest_ = true;
bool sdCardHasFilesystemForTest_ = true;
bool sdCardReadableForTest_ = true;
bool sdFormatHeldForTest_ = false;
SdMountError sdMountError_ = SdMountError::None;
SdFormatState sdFormatState_ = SdFormatState::Idle;
}

// Map an API path onto the root, normalize it, and reject one that escapes; an empty result reads as failure, which callers already handle.
std::filesystem::path hostFsPath(const char* path) {
    if (!path) return {};
    while (*path == '/') path++;  // strip any number of leading slashes
    if (!sdMounted_ && isSdPath(path)) return {};   // mirrors a real card not inserted
    std::filesystem::path candidate = (fsRoot_ / path).lexically_normal();
    std::filesystem::path rootNormal = fsRoot_.lexically_normal();
    // A prefix check on the normalized string, compared by iterator so a trailing separator cannot change the answer.
    auto [r, c] = std::mismatch(rootNormal.begin(), rootNormal.end(),
                                candidate.begin(), candidate.end());
    if (r != rootNormal.end()) return {};  // candidate diverges before consuming all of rootNormal
    return candidate;
}

void fsSetRoot(const char* path) {
    fsRoot_ = (path && *path) ? std::filesystem::path(path) : defaultRoot();
    // A trailing separator leaves an empty last element, which the prefix check in hostFsPath matches against no file: stored bare, as a root of "/" already is.
    if (!fsRoot_.has_filename() && fsRoot_.has_relative_path()) fsRoot_ = fsRoot_.parent_path();
}

const char* fsRootPath() {
    // Refreshed per call rather than cached, so it cannot go stale when the root moves.
    static std::string cached;
    cached = fsRoot_.string();
    return cached.c_str();
}

// Open a file for writing, owner-only where the system has file modes: @xref{config-files-are-written-owner-only|why, and what each platform does}.
static FILE* openOwnerOnly(const char* path) {
#ifdef _WIN32
    return std::fopen(path, "wb");
#else
    ::unlink(path);                       // clear a leftover so O_EXCL cannot fail on our own file
    const int fd = ::open(path, O_WRONLY | O_CREAT | O_EXCL | O_TRUNC, 0600);
    if (fd < 0) return nullptr;
    FILE* f = ::fdopen(fd, "wb");
    if (!f) ::close(fd);                  // fdopen failure leaves the descriptor ours to release
    return f;
#endif
}

bool fsMount() {
    // No volume to mount, but a root that may not exist or may not be writable: establishing it here turns an unusable location into one line at startup.
    std::error_code ec;
    std::filesystem::create_directories(fsRoot_, ec);
    if (!std::filesystem::is_directory(fsRoot_, ec)) return false;
    // Probe with the operation that matters: existence does not imply writability, and a failed mkdir says nothing about why. Owner-only through the config-write helper.
    const auto probe = fsRoot_ / ".mm-write-probe";
    std::error_code rm;
    std::filesystem::remove(probe, rm);
    FILE* f = openOwnerOnly(probe.string().c_str());
    if (!f) return false;
    std::fclose(f);
    std::filesystem::remove(probe, rm);
    return true;
}

void fsUnmount() {}

bool fsMkdir(const char* path) {
    std::error_code ec;
    std::filesystem::create_directories(hostFsPath(path), ec);
    return !ec;
}

bool fsExists(const char* path) {
    std::error_code ec;
    return std::filesystem::exists(hostFsPath(path), ec);
}

bool fsRemove(const char* path) {
    std::error_code ec;
    return std::filesystem::remove(hostFsPath(path), ec);
}

int fsRead(const char* path, char* buf, size_t maxLen) {
    if (!buf || maxLen == 0) return -1;
    // The path's native character type differs per platform, so go via a string: one allocation per read, which these rare small reads can afford.
    FILE* f = std::fopen(hostFsPath(path).string().c_str(), "rb");
    if (!f) return -1;
    size_t n = std::fread(buf, 1, maxLen - 1, f);
    std::fclose(f);
    buf[n] = 0;
    return static_cast<int>(n);
}


namespace {
// The files a read stream holds open. LittleFS, the device's filesystem, refuses to replace an open file, and a host that allowed it hid that.
std::mutex openReadsMu_;
std::vector<std::filesystem::path> openReads_;
bool openForRead(const std::filesystem::path& p) {
    std::lock_guard<std::mutex> lk(openReadsMu_);
    return std::find(openReads_.begin(), openReads_.end(), p) != openReads_.end();
}
}

// The folder a write lands in, made first, as the write's contract promises.
static void makeParent(const std::filesystem::path& target) {
    std::error_code ec;
    std::filesystem::create_directories(target.parent_path(), ec);
}

bool fsWriteAtomic(const char* path, const char* data, size_t len) {
    auto target = hostFsPath(path);
    makeParent(target);
    auto tmp = target;
    tmp += ".tmp";

    FILE* f = openOwnerOnly(tmp.string().c_str());
    if (!f) return false;
    size_t written = std::fwrite(data, 1, len, f);
    if (written != len) {
        std::fclose(f);
        std::error_code ec;
        std::filesystem::remove(tmp, ec);
        return false;
    }
    std::fflush(f);
#ifdef _WIN32
    int fd = ::_fileno(f);
    if (fd >= 0) ::_commit(fd);  // Windows equivalent of fsync
#else
    int fd = ::fileno(f);
    if (fd >= 0) ::fsync(fd);
#endif
    std::fclose(f);

    std::error_code ec;
    if (openForRead(target)) ec = std::make_error_code(std::errc::device_or_resource_busy);   // as LittleFS refuses it
    else std::filesystem::rename(tmp, target, ec);
    if (ec) {
        std::filesystem::remove(tmp, ec);
        return false;
    }
    return true;
}

int64_t fsSize(const char* path) {
    std::error_code ec;
    auto p = hostFsPath(path);
    if (!std::filesystem::is_regular_file(p, ec)) return -1;
    const auto sz = std::filesystem::file_size(p, ec);
    return ec ? -1 : static_cast<int64_t>(sz);
}

namespace {
// Tags whether this handle counts toward sdStreamsOpen_, so close() decrements exactly what open() counted, and the file it holds open.
struct HostReadHandle { FILE* f = nullptr; bool isSd = false; std::filesystem::path path; };
}

bool fsReadStreamOpen(FsReadStream& h, const char* path) {
    FILE* f = std::fopen(hostFsPath(path).string().c_str(), "rb");
    if (!f) return false;
    auto* rh = new HostReadHandle();
    rh->f = f;
    rh->isSd = isSdPath(path);
    rh->path = hostFsPath(path);
    {
        std::lock_guard<std::mutex> lk(openReadsMu_);
        openReads_.push_back(rh->path);
    }
    if (rh->isSd) ++sdStreamsOpen_;
    h.impl = rh;
    return true;
}

int fsReadStreamRead(FsReadStream& h, char* buf, size_t len) {
    auto* rh = static_cast<HostReadHandle*>(h.impl);
    if (!rh) return -1;
    const size_t n = std::fread(buf, 1, len, rh->f);
    if (n == 0 && std::ferror(rh->f)) return -1;
    return static_cast<int>(n);
}

int64_t fsReadStreamSize(FsReadStream& h) {
    auto* rh = static_cast<HostReadHandle*>(h.impl);
    if (!rh) return -1;
    // The handle's own size, as the contract asks: the path may have gone since it opened.
#ifdef _WIN32
    struct _stat64 st;
    return ::_fstat64(::_fileno(rh->f), &st) == 0 ? static_cast<int64_t>(st.st_size) : -1;
#else
    struct stat st;
    return ::fstat(::fileno(rh->f), &st) == 0 ? static_cast<int64_t>(st.st_size) : -1;
#endif
}

void fsReadStreamClose(FsReadStream& h) {
    auto* rh = static_cast<HostReadHandle*>(h.impl);
    if (rh) {
        std::fclose(rh->f);
        if (rh->isSd) --sdStreamsOpen_;
        {
            std::lock_guard<std::mutex> lk(openReadsMu_);
            if (auto it = std::find(openReads_.begin(), openReads_.end(), rh->path); it != openReads_.end()) openReads_.erase(it);
        }
        delete rh;
    }
    h.impl = nullptr;
}

namespace {
// Both paths live alongside the FILE*, so close() can rename without re-deriving them; isSd mirrors HostReadHandle's.
struct HostWriteHandle { FILE* f = nullptr; std::filesystem::path target, tmp; bool isSd = false; };
}

bool fsWriteStreamOpen(FsWriteStream& h, const char* path) {
    auto target = hostFsPath(path);
    if (target.empty()) return false;
    makeParent(target);
    auto* wh = new HostWriteHandle();
    wh->target = target;
    wh->tmp = target;
    wh->tmp += ".tmp";
    wh->f = openOwnerOnly(wh->tmp.string().c_str());
    if (!wh->f) { delete wh; return false; }
    wh->isSd = isSdPath(path);
    if (wh->isSd) ++sdStreamsOpen_;
    h.impl = wh;
    return true;
}

bool fsWriteStreamWrite(FsWriteStream& h, const char* buf, size_t len) {
    auto* wh = static_cast<HostWriteHandle*>(h.impl);
    if (!wh) return false;
    return std::fwrite(buf, 1, len, wh->f) == len;
}

bool fsWriteStreamClose(FsWriteStream& h, bool commit) {
    auto* wh = static_cast<HostWriteHandle*>(h.impl);
    if (!wh) return false;
    std::fflush(wh->f);
#ifdef _WIN32
    int fd = ::_fileno(wh->f);
    if (fd >= 0) ::_commit(fd);
#else
    int fd = ::fileno(wh->f);
    if (fd >= 0) ::fsync(fd);
#endif
    std::fclose(wh->f);
    std::error_code ec;
    bool ok = true;
    if (commit) {
        if (openForRead(wh->target)) ok = false;   // as LittleFS refuses it
        else { std::filesystem::rename(wh->tmp, wh->target, ec); ok = !ec; }
    }
    if (!commit || !ok) std::filesystem::remove(wh->tmp, ec);
    if (wh->isSd) --sdStreamsOpen_;
    delete wh;
    h.impl = nullptr;
    return ok;
}

namespace {
// One directory entry to the callback, with its size; the filename round-trips through a string, since its native character type differs per platform.
void listEntry(const std::filesystem::directory_entry& entry, const std::string& name, FsListCb cb, void* user) {
    std::error_code ec;
    const bool isDir = entry.is_directory(ec);
    const auto sz = isDir ? 0u : static_cast<uint32_t>(std::filesystem::file_size(entry.path(), ec));
    cb(name.c_str(), isDir, ec ? 0u : sz, user);
}
}  // namespace

void fsList(const char* dir, FsListCb cb, void* user) {
    if (!cb) return;
    // On the host the card is a real subdirectory, listed by hand while mounted and skipped below as its backing folder.
    const bool sdHere = isFsRoot(dir) && hasSdCard;
    if (sdHere && sdCardMounted()) cb("sd", true, 0, user);
    std::error_code ec;
    auto p = hostFsPath(dir);
    if (!std::filesystem::exists(p, ec)) return;
    for (auto& entry : std::filesystem::directory_iterator(p, ec)) {
        if (ec) break;
        const std::string name = entry.path().filename().string();
        if (!(sdHere && name == "sd")) listEntry(entry, name, cb, user);
    }
}

size_t filesystemUsed() {
    // Sum of file sizes under ./.config/
    std::error_code ec;
    auto root = hostFsPath("/.config");
    if (!std::filesystem::exists(root, ec)) return 0;
    size_t total = 0;
    for (auto& entry : std::filesystem::recursive_directory_iterator(root, ec)) {
        if (ec) break;
        if (entry.is_regular_file(ec)) {
            total += entry.file_size(ec);
        }
    }
    return total;
}

size_t filesystemTotal() {
    // A computer's room is its disk: what MoonLight holds plus what the disk under the data folder has left. A reader keeping 32 bits clamps it there.
    std::error_code ec;
    const auto room = std::filesystem::space(hostFsPath("/"), ec);
    if (ec) return 0;   // unknown: an upload's free-space check stands aside
    return filesystemUsed() + static_cast<size_t>(room.available);
}

namespace {
// A fictional card size for the host; a test can shrink it to reach the 507 "card full" path.
uint64_t sdCardTotalForTest_ = 1024ULL * 1024 * 1024;
}

bool sdMount(const SdPinConfig& pins) {
    if (sdFormatState_ == SdFormatState::Running) return false;
    if (sdMounted_) return true;
    if (pins.clk < 0 || pins.cmd < 0 || pins.d0 < 0 || (pins.bus == SdBus::Spi && pins.d3 < 0)) { sdMountError_ = SdMountError::Pins; return false; }
    if (!sdCardPresentForTest_) { sdMountError_ = SdMountError::NoCard; return false; }   // a real empty slot fails to answer
    if (!sdCardReadableForTest_) { sdMountError_ = SdMountError::Unreadable; return false; }
    if (!sdCardHasFilesystemForTest_) { sdMountError_ = SdMountError::NoFilesystem; return false; }
    sdMountError_ = SdMountError::None;
    std::error_code ec;
    std::filesystem::create_directories(fsRoot_ / "sd", ec);
    if (ec) return false;
    std::filesystem::remove_all(fsRoot_ / "sd" / ".tmp", ec);   // the ESP32's staging folder, which a mount empties
    sdMounted_ = true;
    return true;
}

// No decoder linked on host; the FSEQ player reports "unsupported" for a compressed file here.
bool zlibInflateAll(void*, const uint8_t*, size_t, uint8_t*, size_t, size_t&) { return false; }
size_t zlibWorkspaceBytes() { return 0; }

bool sdCardMounted() { return sdMounted_; }

SdMountError sdMountError() { return sdMountError_; }

bool sdCardPresent() { return sdMounted_ && sdCardPresentForTest_; }

bool sdCardBusy() { return sdStreamsOpen_ > 0 || sdFormatState_ == SdFormatState::Running; }

bool sdUnmount() {
    if (sdFormatState_ == SdFormatState::Running) return false;
    if (!sdMounted_) return true;
    if (sdStreamsOpen_ > 0) return false;   // the ESP32 conflict this fiction still models: a stream mid-transfer
    sdMounted_ = false;
    return true;
}

namespace {
// The work the ESP32 does on its format task, run here in the call unless a test holds it.
void completeSdFormat() {
    // A card without a filesystem is formatted and mounted in one step, as the ESP32's formatting mount does.
    if (sdMountError_ == SdMountError::NoFilesystem) { sdCardHasFilesystemForTest_ = true; sdMountError_ = SdMountError::None; }
    std::error_code ec;
    std::filesystem::remove_all(fsRoot_ / "sd", ec);
    std::filesystem::create_directories(fsRoot_ / "sd", ec);
    sdMounted_ = !ec;
    sdFormatState_ = ec ? SdFormatState::Failed : SdFormatState::Succeeded;
}
}  // namespace

bool sdFormat() {
    if (sdCardBusy()) return false;
    const bool unformatted = !sdMounted_ && sdMountError_ == SdMountError::NoFilesystem && sdCardPresentForTest_;
    if (!sdMounted_ && !unformatted) return false;
    sdMounted_ = false;
    sdFormatState_ = SdFormatState::Running;
    if (!sdFormatHeldForTest_) completeSdFormat();
    return true;
}

SdFormatState sdFormatState() { return sdFormatState_; }

uint64_t sdCardUsed() {
    if (!sdMounted_) return 0;
    std::error_code ec;
    const auto root = fsRoot_ / "sd";
    if (!std::filesystem::exists(root, ec)) return 0;
    uint64_t total = 0;
    for (auto& entry : std::filesystem::recursive_directory_iterator(root, ec)) {
        if (ec) break;
        if (entry.is_regular_file(ec)) total += entry.file_size(ec);
    }
    return total;
}

uint64_t sdCardTotal() { return sdMounted_ ? sdCardTotalForTest_ : 0; }

namespace {
// Off by default: hasSdCard is unconditionally true on host for test coverage, but that must not boot SdCardService into an unrelated session's tree; a test opts it in by name.
bool sdCardBootsByDefault_ = false;
}

bool sdCardBootsByDefault() { return sdCardBootsByDefault_; }

#ifndef ESP_PLATFORM
/// Shrink the fictional card, so a test can reach the "not enough space" path without writing a real gigabyte.
void setTestSdCardTotal(uint64_t bytes) { sdCardTotalForTest_ = bytes; }
/// Opt SdCardService's default boot-wiring in or out for one test's scope.
void setTestSdCardBootsByDefault(bool enabled) { sdCardBootsByDefault_ = enabled; }
void setTestSdCardPresent(bool present) { sdCardPresentForTest_ = present; }
void setTestSdCardHasFilesystem(bool hasFilesystem) { sdCardHasFilesystemForTest_ = hasFilesystem; }
void setTestSdCardReadable(bool readable) { sdCardReadableForTest_ = readable; }
void setTestSdFormatHeld(bool held) {
    sdFormatHeldForTest_ = held;
    if (!held && sdFormatState_ == SdFormatState::Running) completeSdFormat();
}
#endif

// Network stubs (host has no WiFi/Ethernet hardware)

void setEthConfig(const EthPinConfig&) {}   // no eth on host; ethInit stubs false
void ethStop() {}                           // no eth on host
// Test seam: a faked cable and address, all zero meaning none, so a host test can drive the Ethernet cascade.
static uint8_t testEthIp_[4] = {};
static bool testEthFaked() MM_NONBLOCKING { return testEthIp_[0] || testEthIp_[1] || testEthIp_[2] || testEthIp_[3]; }
void setTestEthIPv4(const uint8_t* ip) { for (int i = 0; i < 4; i++) testEthIp_[i] = ip ? ip[i] : 0; }
// The host's own network is the host's wired link, the one ethGetIPv4 reports: whatever the OS routes through, up whenever it has an address. A test turns it off to drive the cascade on the fakes alone.
static bool testHostNetwork_ = true;
void setTestDeviceNetwork(bool counts) { testHostNetwork_ = counts; }
/// What carries the host's wired link: see wiredLink() below.
enum class WiredLink : uint8_t { Faked, Host, Adapter, None };
static bool hostLinkUp() MM_NONBLOCKING {
    if (!testHostNetwork_) return false;
    uint8_t ip[4];
    ethGetIPv4(ip);
    return (ip[0] | ip[1] | ip[2] | ip[3]) != 0;
}
bool ethInit() { return testEthFaked() || hostLinkUp(); }

// Raw-frame capture, the host half of the send seam: the host records what the driver emitted, with fixed capacity and counted overflow. @xref{the-raw-frame-capture-ring|why}.
namespace {
// Sized for the largest sequence a test asserts over, allocated on first capture and never freed. @xref{the-raw-frame-capture-ring|why}.
constexpr size_t kEthTestMaxFrames = 132;
uint8_t (*ethTestFrames_)[kEthTestFrameMax] = nullptr;
size_t  ethTestLens_[kEthTestMaxFrames] = {};
size_t  ethTestCount_ = 0;
bool    ethTestSendFails_ = false;
uint16_t ethTestLinkSpeed_ = 1000;   // host reports gigabit unless a test says otherwise
int      ethRawClaims_ = 0;          // drivers holding the link for direct L2 use
// Atomic as on the ESP32: a driver sends from the encode task while its tick1s reads the streak on the main loop.
std::atomic<uint32_t> ethSendFails_{0};    // consecutive ethSendRaw failures (the streak)
std::atomic<uint32_t> ethFailTotal_{0};    // cumulative since boot; what ethSendFailCounts reports
uint32_t ethRestarts_ = 0;           // ethRestartTx() calls, for the once-per-wedge test
bool     ethRestartFails_ = false;   // simulated recovery failure
#ifndef _WIN32
// The bound raw socket, or -1 for capture mode (the default, and all any test sees).
int      ethRawFd_ = -1;
unsigned ethRawIfIndex_ = 0;         // Linux AF_PACKET needs the index; BPF binds by name
// The interface the raw sender bound to, so the link queries describe that one rather than whichever the host lists first.
char     ethRawIfName_[64] = {};
#else
// Npcap/WinPcap, resolved at RUN TIME rather than linked: @xref{the-raw-frame-driver-is-loaded-not-linked|why}.
struct PcapIf { PcapIf* next; char* name; char* description; /* remaining fields unused */ };
using PcapT = struct pcap;
// The library's send queue, a preformatted block the kernel transmits in one call; the layout must match exactly, so these fields are a binary interface rather than a convenience.
struct PcapSendQueue { unsigned maxlen; unsigned len; char* buffer; };
struct PcapTimeval { long tv_sec; long tv_usec; };            // Windows long is 32-bit
struct PcapPktHdr  { PcapTimeval ts; unsigned caplen; unsigned len; };
using PcapOpenLiveFn    = PcapT* (*)(const char*, int, int, int, char*);
using PcapSendPacketFn  = int (*)(PcapT*, const unsigned char*, int);
using PcapCloseFn       = void (*)(PcapT*);
using PcapFindAllDevsFn = int (*)(PcapIf**, char*);
using PcapFreeAllDevsFn = void (*)(PcapIf*);
using PcapQAllocFn      = PcapSendQueue* (*)(unsigned);
using PcapQQueueFn      = int (*)(PcapSendQueue*, const PcapPktHdr*, const unsigned char*);
using PcapQTransmitFn   = unsigned (*)(PcapT*, PcapSendQueue*, int);
using PcapQDestroyFn    = void (*)(PcapSendQueue*);

HMODULE           wpcapLib_ = nullptr;
PcapOpenLiveFn    pcapOpenLive_ = nullptr;
PcapSendPacketFn  pcapSendPacket_ = nullptr;
PcapCloseFn       pcapClose_ = nullptr;
PcapFindAllDevsFn pcapFindAllDevs_ = nullptr;
PcapFreeAllDevsFn pcapFreeAllDevs_ = nullptr;
PcapQAllocFn      pcapQAlloc_ = nullptr;
PcapQQueueFn      pcapQQueue_ = nullptr;
PcapQTransmitFn   pcapQTransmit_ = nullptr;
PcapQDestroyFn    pcapQDestroy_ = nullptr;
PcapT*            pcapHandle_ = nullptr;   // the open adapter, or null for capture mode
// The batch the send fills and the flush hands over, allocated once at bind time because the send path must not allocate. Null when the library is too old to offer it.
PcapSendQueue*    pcapQueue_ = nullptr;
// Sized for one wall frame with headroom, a one-time allocation on a machine that has just chosen to drive a wall.
constexpr unsigned kSendQueueBytes = 264u * (unsigned)(kEthTestFrameMax + sizeof(PcapPktHdr));
// The adapter identifier the handle belongs to, keyed on the one every device carries rather than the description, which some adapters do not report at all.
char              boundGuid_[40] = {};   // "{8BB7C86E-E3D1-4842-8333-DAD18FD0ADD5}" + NUL

/// Resolve wpcap.dll once. False when Npcap is not installed, which is an ordinary state.
bool wpcapLoad() {
    if (pcapSendPacket_) return true;
    if (!wpcapLib_) wpcapLib_ = ::LoadLibraryA("wpcap.dll");
    if (!wpcapLib_) return false;
    auto sym = [](HMODULE m, const char* n) {
        return reinterpret_cast<void*>(::GetProcAddress(m, n));
    };
    pcapOpenLive_    = reinterpret_cast<PcapOpenLiveFn>(sym(wpcapLib_, "pcap_open_live"));
    pcapSendPacket_  = reinterpret_cast<PcapSendPacketFn>(sym(wpcapLib_, "pcap_sendpacket"));
    pcapClose_       = reinterpret_cast<PcapCloseFn>(sym(wpcapLib_, "pcap_close"));
    pcapFindAllDevs_ = reinterpret_cast<PcapFindAllDevsFn>(sym(wpcapLib_, "pcap_findalldevs"));
    pcapFreeAllDevs_ = reinterpret_cast<PcapFreeAllDevsFn>(sym(wpcapLib_, "pcap_freealldevs"));
    // The batch interface is an optional extension absent from some builds; without it the sends stay one call per packet, which works and merely jitters.
    pcapQAlloc_    = reinterpret_cast<PcapQAllocFn>(sym(wpcapLib_, "pcap_sendqueue_alloc"));
    pcapQQueue_    = reinterpret_cast<PcapQQueueFn>(sym(wpcapLib_, "pcap_sendqueue_queue"));
    pcapQTransmit_ = reinterpret_cast<PcapQTransmitFn>(sym(wpcapLib_, "pcap_sendqueue_transmit"));
    pcapQDestroy_  = reinterpret_cast<PcapQDestroyFn>(sym(wpcapLib_, "pcap_sendqueue_destroy"));
    return pcapOpenLive_ && pcapSendPacket_ && pcapClose_ && pcapFindAllDevs_ && pcapFreeAllDevs_;
}

/// Case-insensitive substring test, so an adapter can be named the way Windows shows it.
bool containsNoCase(const char* haystack, const char* needle) {
    if (!haystack || !needle || !*needle) return false;
    for (const char* h = haystack; *h; h++) {
        const char* a = h;
        const char* b = needle;
        while (*a && *b && std::tolower(static_cast<unsigned char>(*a)) ==
                           std::tolower(static_cast<unsigned char>(*b))) { a++; b++; }
        if (!*b) return true;
    }
    return false;
}

/// Case-insensitive equality, for two strings already in the same canonical form.
bool equalsNoCase(const char* a, const char* b) {
    for (; *a && *b; a++, b++) {
        if (std::tolower(static_cast<unsigned char>(*a)) !=
            std::tolower(static_cast<unsigned char>(*b))) return false;
    }
    return !*a && !*b;
}

/// The `{GUID}` out of a pcap device name (`\Device\NPF_{8BB7C86E-...}`), braces included.
bool guidFromPcapName(const char* name, char* out, size_t cap) {
    if (!name || !out || cap == 0) return false;
    const char* open = std::strchr(name, '{');
    if (!open) return false;
    const char* close = std::strchr(open, '}');
    if (!close) return false;
    const size_t n = static_cast<size_t>(close - open) + 1;
    if (n >= cap) return false;
    std::memcpy(out, open, n);
    out[n] = '\0';
    return true;
}

/// A MIB row's GUID in the spelling pcap uses, so the two can be compared as text.
void guidToString(const GUID& g, char* out, size_t cap) {
    std::snprintf(out, cap, "{%08lX-%04X-%04X-%02X%02X-%02X%02X%02X%02X%02X%02X}",
                  static_cast<unsigned long>(g.Data1), g.Data2, g.Data3,
                  g.Data4[0], g.Data4[1], g.Data4[2], g.Data4[3],
                  g.Data4[4], g.Data4[5], g.Data4[6], g.Data4[7]);
}

/// The interface-table row behind a capture device, matched on the identifier in its device name: @xref{naming-an-adapter-when-the-capture-library-cannot|why the label is built this way}.
const MIB_IF_ROW2* winRowForPcapName(const MIB_IF_TABLE2* table, const char* pcapName) {
    if (!table) return nullptr;
    char want[40];
    if (!guidFromPcapName(pcapName, want, sizeof(want))) return nullptr;
    for (ULONG i = 0; i < table->NumEntries; i++) {
        char have[40];
        guidToString(table->Table[i].InterfaceGuid, have, sizeof(have));
        if (equalsNoCase(have, want)) return &table->Table[i];
    }
    return nullptr;
}

/// Whether this adapter can carry panel frames, which only physical wired ones can: @xref{which-adapters-can-carry-panel-frames|why the type alone is not the test}.
bool winIsPanelCapableNic(const MIB_IF_ROW2* row) {
    return row && row->Type == IF_TYPE_ETHERNET_CSMACD
        && row->InterfaceAndOperStatusFlags.HardwareInterface;
}

bool winDescForPcapName(const MIB_IF_TABLE2* table, const char* pcapName, char* out, size_t cap) {
    if (!out || cap == 0) return false;
    const MIB_IF_ROW2* row = winRowForPcapName(table, pcapName);
    if (!row) return false;
    // Narrow the wide description as we copy: an adapter description is ASCII.
    size_t n = 0;
    for (; n + 1 < cap && row->Description[n]; n++) {
        out[n] = static_cast<char>(row->Description[n]);
    }
    out[n] = '\0';
    if (n == 0) return false;

    // The same source and unknown-speed guard as the link query, converted here so the shared formatter takes one unit from every platform.
    const unsigned long long bps = row->TransmitLinkSpeed;
    if (bps == 0 || bps == ~0ULL) return true;
    appendLinkSpeed(out, cap, static_cast<unsigned>(bps / 1000000ULL));
    return true;
}
#endif  // _WIN32
}  // namespace

namespace {
uint8_t testArpIp_[4] = {}, testArpMac_[6] = {};   // one faked table entry, an all-zero address meaning none

#ifdef _WIN32
// The neighbor table Windows keeps, IPv4 rows only.
bool osArpLookup(const uint8_t ip[4], uint8_t mac[6]) {
    MIB_IPNET_TABLE2* table = nullptr;
    if (GetIpNetTable2(AF_INET, &table) != NO_ERROR) return false;
    bool found = false;
    for (ULONG i = 0; i < table->NumEntries && !found; i++) {
        const MIB_IPNET_ROW2& row = table->Table[i];
        if (row.PhysicalAddressLength != 6 || std::memcmp(&row.Address.Ipv4.sin_addr, ip, 4) != 0) continue;
        std::memcpy(mac, row.PhysicalAddress, 6);
        found = true;
    }
    FreeMibTable(table);
    return found;
}
#elif defined(__linux__)
// The kernel's table as /proc/net/arp lists it, a complete entry flagged 0x2.
bool osArpLookup(const uint8_t ip[4], uint8_t mac[6]) {
    FILE* f = std::fopen("/proc/net/arp", "r");
    if (!f) return false;
    char want[16], line[160], addr[16], hw[18];
    std::snprintf(want, sizeof(want), "%u.%u.%u.%u", ip[0], ip[1], ip[2], ip[3]);
    unsigned type = 0, flags = 0;
    bool found = false;
    while (!found && std::fgets(line, sizeof(line), f)) {
        if (std::sscanf(line, "%15s 0x%x 0x%x %17s", addr, &type, &flags, hw) != 4 || std::strcmp(addr, want) != 0 || !(flags & 0x2)) continue;
        unsigned b[6];
        found = std::sscanf(hw, "%x:%x:%x:%x:%x:%x", &b[0], &b[1], &b[2], &b[3], &b[4], &b[5]) == 6;
        for (int k = 0; found && k < 6; k++) mac[k] = static_cast<uint8_t>(b[k]);
    }
    std::fclose(f);
    return found;
}
#elif defined(__APPLE__)
// The routing table's link-layer entries, as arp(8) reads them; macOS 27 returns them only to a binary signed with an identifier, which the build gives it.
bool osArpLookup(const uint8_t ip[4], uint8_t mac[6]) {
    int mib[6] = {CTL_NET, PF_ROUTE, 0, AF_INET, NET_RT_FLAGS, RTF_LLINFO};
    size_t len = 0;
    if (sysctl(mib, 6, nullptr, &len, nullptr, 0) < 0 || len == 0) return false;
    std::vector<char> buf(len);
    if (sysctl(mib, 6, buf.data(), &len, nullptr, 0) < 0) return false;
    const auto roundUp = [](size_t a) { return a ? 1 + ((a - 1) | (sizeof(uint32_t) - 1)) : sizeof(uint32_t); };   // arp(8)'s ROUNDUP
    for (const char* p = buf.data(); p + sizeof(rt_msghdr) <= buf.data() + len;) {
        const auto* rtm = reinterpret_cast<const rt_msghdr*>(p);
        if (rtm->rtm_msglen == 0) break;
        const auto* sin = reinterpret_cast<const sockaddr_in*>(rtm + 1);
        const auto* sdl = reinterpret_cast<const sockaddr_dl*>(reinterpret_cast<const char*>(sin) + roundUp(sin->sin_len));
        if (std::memcmp(&sin->sin_addr, ip, 4) == 0 && sdl->sdl_alen == 6) {
            std::memcpy(mac, LLADDR(sdl), 6);
            return true;
        }
        p += rtm->rtm_msglen;
    }
    return false;
}
#else
bool osArpLookup(const uint8_t[4], uint8_t[6]) { return false; }
#endif
}  // namespace

void setTestArpEntry(const uint8_t* ip, const uint8_t* mac) {
    for (int i = 0; i < 4; i++) testArpIp_[i] = ip ? ip[i] : 0;
    for (int i = 0; i < 6; i++) testArpMac_[i] = mac ? mac[i] : 0;
}

bool arpLookup(const uint8_t ip[4], uint8_t mac[6]) {
    if (testArpIp_[0] && std::memcmp(testArpIp_, ip, 4) == 0) {
        std::memcpy(mac, testArpMac_, 6);
        return true;
    }
    return osArpLookup(ip, mac);
}

void getMacAddress(uint8_t mac[6]) {
    // A stored identity, generated once and kept beside the config: @xref{the-identity-is-stored-not-read-from-a-nic|why}. Cached per ROOT rather than per process, since the root is settable and a stale cache would describe the wrong install.
    static std::filesystem::path resolvedFor;
    static uint8_t cached[6] = {0xDE, 0xAD, 0xBE, 0xEF, 0xCA, 0xFE};
    if (resolvedFor != fsRoot_) {
        resolvedFor = fsRoot_;
        for (int i = 0; i < 6; i++) cached[i] = 0;
        cached[0] = 0xDE; cached[1] = 0xAD; cached[2] = 0xBE;
        cached[3] = 0xEF; cached[4] = 0xCA; cached[5] = 0xFE;
        std::error_code ec;
        // The live root rather than the default one, so the identity follows the config it belongs to rather than the working directory.
        const std::filesystem::path file = fsRoot_ / ".config" / "identity";
        bool loaded = false;
        if (std::ifstream in(file); in) {
            unsigned b[6] = {};
            if (in >> std::hex >> b[0] >> b[1] >> b[2] >> b[3] >> b[4] >> b[5]) {
                bool sane = true;
                for (int i = 0; i < 6; i++) if (b[i] > 0xFF) sane = false;
                if (sane) { for (int i = 0; i < 6; i++) cached[i] = static_cast<uint8_t>(b[i]); loaded = true; }
            }
        }
        if (!loaded) {
            // No stored identity: a fresh install, or one predating the file, told apart by whether the tree already holds config. Safe to read here, since this runs before the config load.
            bool existing = false;
            if (std::filesystem::is_directory(fsRoot_ / ".config", ec) && !ec) {
                for (const auto& e : std::filesystem::directory_iterator(fsRoot_ / ".config", ec)) {
                    if (e.path().extension() == ".json") { existing = true; break; }
                }
            }
            if (!existing) {
                std::random_device rd;
                for (int i = 0; i < 6; i++) cached[i] = static_cast<uint8_t>(rd() & 0xFF);
                cached[0] = static_cast<uint8_t>((cached[0] & 0xFC) | 0x02);   // locally administered, unicast
            }
            std::filesystem::create_directories(file.parent_path(), ec);
            // Atomic, like every other config write: a torn line would be rejected on the next start and the device would silently take a different identity.
            char line[24];
            const int n = std::snprintf(line, sizeof(line), "%02X %02X %02X %02X %02X %02X\n",
                                        cached[0], cached[1], cached[2], cached[3], cached[4], cached[5]);
            if (n > 0) (void)fsWriteAtomic("/.config/identity", line, static_cast<size_t>(n));
            // A write failure is not fatal for this run, since the address above serves. What it costs is persistence: a fresh install on a read-only mount then moves its name on every start.
        }
    }
    for (int i = 0; i < 6; i++) mac[i] = cached[i];
}

// Open a raw socket so a host drives panels for real, the same path a device takes; both systems need privileges, so an ordinary test run stays in capture mode.
bool ethBindRawInterface(const char* ifName) {
#ifdef _WIN32
    // Close any previous handle first, since the interface is a live control and a rebind must not leak the old adapter.
    if (pcapHandle_ && pcapClose_) { pcapClose_(pcapHandle_); }
    pcapHandle_ = nullptr;
    if (pcapQueue_ && pcapQDestroy_) { pcapQDestroy_(pcapQueue_); }
    pcapQueue_ = nullptr;
    boundGuid_[0] = '\0';
    if (!ifName || !ifName[0]) return true;   // explicit return to capture mode, as on POSIX
    if (!wpcapLoad()) return false;           // no Npcap installed: the driver reports it

    // Match the string against the device name and both descriptions, first hit wins. The extra lookup matters since some adapters report no description and a name outruns the control's width.
    PcapIf* devs = nullptr;
    char err[256] = {};
    if (pcapFindAllDevs_(&devs, err) != 0 || !devs) return false;
    MIB_IF_TABLE2* table = nullptr;
    if (::GetIfTable2(&table) != NO_ERROR) table = nullptr;   // fall back to pcap's own text
    const PcapIf* hit = nullptr;
    for (const PcapIf* d = devs; d; d = d->next) {
        if (containsNoCase(d->name, ifName) || containsNoCase(d->description, ifName)) { hit = d; break; }
        char desc[256];
        if (winDescForPcapName(table, d->name, desc, sizeof(desc)) &&
            containsNoCase(desc, ifName)) { hit = d; break; }
    }
    if (table) ::FreeMibTable(table);
    if (!hit) { pcapFreeAllDevs_(devs); return false; }

    // This handle only ever sends, so capture stays non-promiscuous: otherwise it would cost interrupts for frames nothing reads.
    PcapT* h = pcapOpenLive_(hit->name, 65536, 0, 1, err);
    if (h) {
        // Keep the identifier the link query matches on. The description was the old key and fell back to a string no row can match, so a bound adapter reported no link forever.
        guidFromPcapName(hit->name, boundGuid_, sizeof(boundGuid_));
    }
    pcapFreeAllDevs_(devs);
    pcapHandle_ = h;
    // Allocate the batch here, off the hot path, so ethSendRaw only ever fills it.
    if (h && pcapQAlloc_ && pcapQQueue_ && pcapQTransmit_) pcapQueue_ = pcapQAlloc_(kSendQueueBytes);
    return h != nullptr;
#else
    if (ethRawFd_ >= 0) { ::close(ethRawFd_); ethRawFd_ = -1; }
    ethRawIfIndex_ = 0;
    ethRawIfName_[0] = '\0';
    if (!ifName || !ifName[0]) return true;   // explicit return to capture mode

#if defined(__linux__)
    const int fd = ::socket(AF_PACKET, SOCK_RAW | SOCK_CLOEXEC, htons(ETH_P_ALL));
    if (fd < 0) return false;
    const unsigned idx = if_nametoindex(ifName);
    if (idx == 0) { ::close(fd); return false; }
    ethRawFd_ = fd;
    ethRawIfIndex_ = idx;
    std::snprintf(ethRawIfName_, sizeof(ethRawIfName_), "%s", ifName);
    return true;
#elif defined(__APPLE__)
    // BPF has no single device: open the first free /dev/bpfN, then bind it to the interface.
    for (int i = 0; i < 99; i++) {
        char dev[24];
        std::snprintf(dev, sizeof(dev), "/dev/bpf%d", i);
        const int fd = ::open(dev, O_RDWR | O_CLOEXEC);
        if (fd < 0) continue;              // busy or no permission, try the next
        ifreq ifr = {};
        std::snprintf(ifr.ifr_name, sizeof(ifr.ifr_name), "%s", ifName);
        if (::ioctl(fd, BIOCSETIF, &ifr) < 0) { ::close(fd); return false; }
        // Write whole frames as given: otherwise the layer supplies its own source address over the fixed one the cards filter on, and the frames go out well-formed and ignored.
        unsigned hdrComplete = 1;
        if (::ioctl(fd, BIOCSHDRCMPLT, &hdrComplete) < 0) { ::close(fd); return false; }
        ethRawFd_ = fd;
        std::snprintf(ethRawIfName_, sizeof(ethRawIfName_), "%s", ifName);
        return true;
    }
    return false;
#else
    (void)ifName;
    return false;   // no raw-L2 path on this host OS
#endif
#endif  // _WIN32
}

// Send the frame on the bound interface, or record it when none is bound. The capture branch is what every unit test exercises; the raw branch is what makes a host a panel controller.
bool ethSendRaw(const uint8_t* frame, size_t len) MM_NONBLOCKING {
    if (!frame || len == 0) return false;
    if (ethTestSendFails_) { ethSendFails_++; ethFailTotal_++; return false; }   // simulated link-down / full ring

#ifdef _WIN32
    // A bound adapter sends for real; unbound, as in every test, falls to the capture ring. Batched where the queue exists. @xref{raw-send-and-the-link-query|why}.
    if (pcapHandle_ && pcapQueue_ && pcapQQueue_) {
        PcapPktHdr hdr = {};
        hdr.caplen = static_cast<unsigned>(len);
        hdr.len    = static_cast<unsigned>(len);
        // The streak is not cleared here, since queuing says nothing about reaching the wire. Only the flush knows how many bytes went out, and clearing on enqueue would pin the streak at zero forever.
        if (pcapQQueue_(pcapQueue_, &hdr, frame) == 0) return true;
        // Queue full: flush and retry once, so an unexpectedly large wall degrades to two batches rather than dropping the rest of the frame.
        ethFlushRaw();
        if (pcapQQueue_(pcapQueue_, &hdr, frame) == 0) return true;
        ethSendFails_++; ethFailTotal_++;
        return false;
    }
    if (pcapHandle_ && pcapSendPacket_) {
        const int rc = pcapSendPacket_(pcapHandle_, frame, static_cast<int>(len));
        if (rc != 0) { ethSendFails_++; ethFailTotal_++; return false; }
        ethSendFails_ = 0;
        return true;
    }
#endif

#ifndef _WIN32
    if (ethRawFd_ >= 0) {
#if defined(__linux__)
        sockaddr_ll dst = {};
        dst.sll_family = AF_PACKET;
        dst.sll_ifindex = static_cast<int>(ethRawIfIndex_);
        dst.sll_halen = 6;
        std::memcpy(dst.sll_addr, frame, 6);   // destination MAC is the frame's first 6 bytes
        const ssize_t n = ::sendto(ethRawFd_, frame, len, 0,
                                   reinterpret_cast<sockaddr*>(&dst), sizeof(dst));
#else
        const ssize_t n = ::write(ethRawFd_, frame, len);
#endif
        // Track failures on the real send path too, since a bound host is where frames reach a wire.
        if (n != static_cast<ssize_t>(len)) { ethSendFails_++; ethFailTotal_++; return false; }
        ethSendFails_ = 0;
        return true;
    }
#endif

    if (ethTestCount_ < kEthTestMaxFrames) {
        if (!ethTestFrames_) {
            ethTestFrames_ = static_cast<uint8_t(*)[kEthTestFrameMax]>(
                std::calloc(kEthTestMaxFrames, kEthTestFrameMax));
        }
        if (ethTestFrames_) {
            // Record the true length even when the copy is clipped, so an oversized frame is visible rather than silently short.
            const size_t copy = len < kEthTestFrameMax ? len : kEthTestFrameMax;
            std::memcpy(ethTestFrames_[ethTestCount_], frame, copy);
            ethTestLens_[ethTestCount_] = len;
        }
    }
    ethTestCount_++;
    ethSendFails_ = 0;
    return true;
}

uint32_t ethSendFailStreak() MM_NONBLOCKING { return ethSendFails_; }

// A host socket has no driver link state to refuse against, so every failure is the full-buffer case.
void ethSendFailCounts(uint32_t& linkDown, uint32_t& ringFull) MM_NONBLOCKING {
    linkDown = 0; ringFull = ethFailTotal_;
}

// Nothing to restart here, so clear the streak and let a test exercise the driver's recovery path.
bool ethRestartTx() {
    ethRestarts_++;
    if (ethRestartFails_) return false;
    ethSendFails_ = 0;
    return true;
}

void setTestEthRestartFails(bool fail) { ethRestartFails_ = fail; }

uint32_t ethRestartCountForTest() { return ethRestarts_; }

// Hand the batched burst to the kernel; a no-op wherever the send already gave each frame over, leaving nothing held back.
void ethFlushRaw() MM_NONBLOCKING {
#ifdef _WIN32
    if (!pcapHandle_ || !pcapQueue_ || !pcapQTransmit_ || pcapQueue_->len == 0) return;
    // Transmit at wire speed rather than replaying the queued timestamps, since the card wants the whole burst inside one window.
    const unsigned queued = pcapQueue_->len;
    const unsigned sent = pcapQTransmit_(pcapHandle_, pcapQueue_, 0);
    // The one place that knows the burst left, so it owns both ends of the streak. A short write is the failure, and a complete one the only honest reason to clear it.
    if (sent < queued) { ethSendFails_++; ethFailTotal_++; }
    else               { ethSendFails_ = 0; }
    // Reset for the next frame: the queue is a buffer, and transmit does not rewind it.
    pcapQueue_->len = 0;
#endif
}

void ethClaimRawL2(bool claim) {
    if (claim) ethRawClaims_++;
    else if (ethRawClaims_ > 0) ethRawClaims_--;
}

bool ethRawL2Claimed() MM_NONBLOCKING { return ethRawClaims_ > 0; }

// Link state and negotiated speed of the bound adapter; elsewhere a test chooses them. @xref{raw-send-and-the-link-query|why}.
#ifdef _WIN32
namespace {
/// The link state and speed for the bound adapter, matched through the interface table: @xref{the-interface-table-not-the-address-list|why not the address list}.
bool adapterLink(uint16_t& mbps) {
    mbps = 0;
    if (!boundGuid_[0]) return false;
    MIB_IF_TABLE2* table = nullptr;
    if (::GetIfTable2(&table) != NO_ERROR || !table) return false;
    bool up = false;
    for (ULONG i = 0; i < table->NumEntries; i++) {
        const MIB_IF_ROW2& row = table->Table[i];
        char have[40];
        guidToString(row.InterfaceGuid, have, sizeof(have));
        if (!equalsNoCase(have, boundGuid_)) continue;
        up = (row.OperStatus == IfOperStatusUp);
        const unsigned long long bps = row.TransmitLinkSpeed;
        mbps = (bps == 0 || bps == ~0ULL) ? 0
             : static_cast<uint16_t>((bps / 1000000ULL) > 65535ULL ? 65535ULL : (bps / 1000000ULL));
        break;
    }
    ::FreeMibTable(table);
    return up;
}
/// The host route's rate, which Windows states nowhere here.
uint16_t routeLinkMbps() MM_NONBLOCKING { return 0; }
}  // namespace
#else
namespace {
/// The carrier state and speed for a named interface, the one place either question is asked of the system.
bool posixIfLink(const char* ifname, uint16_t& mbps) MM_NONBLOCKING {
    mbps = 0;
    if (!ifname || !*ifname) return false;
#if defined(__linux__) && !defined(__ANDROID__)   // SELinux denies an Android app /sys/class/net, and Android has no raw-L2 path
    // The kernel's own word for the carrier, which a virtual interface leaves unknown; only up counts.
    char path[128];
    std::snprintf(path, sizeof(path), "/sys/class/net/%s/operstate", ifname);
    FILE* f = std::fopen(path, "r");
    if (!f) return false;
    char state[16] = {};
    const bool read = std::fscanf(f, "%15s", state) == 1;
    std::fclose(f);
    if (!read || std::strcmp(state, "up") != 0) return false;
    // Speed rides along from the same sysfs tree, in Mbit. Absent or -1 where none is stated.
    std::snprintf(path, sizeof(path), "/sys/class/net/%s/speed", ifname);
    if (FILE* sf = std::fopen(path, "r")) {
        long v = 0;
        if (std::fscanf(sf, "%ld", &v) == 1 && v > 0) mbps = static_cast<uint16_t>(v);
        std::fclose(sf);
    }
    return true;
#elif defined(__APPLE__)
    // IFM_ACTIVE is the carrier bit; the negotiated rate is encoded as the media SUBTYPE.
    const int fd = ::socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) return false;
    ifmediareq req{};
    // A name too long to have bound is refused rather than truncated, which would describe the wrong adapter.
    if (std::strlen(ifname) >= sizeof(req.ifm_name)) { ::close(fd); return false; }
    std::memcpy(req.ifm_name, ifname, std::strlen(ifname) + 1);
    bool up = false;
    if (::ioctl(fd, SIOCGIFMEDIA, &req) == 0 && (req.ifm_status & IFM_ACTIVE)) {
        up = true;
        // The subtype numbers are per media type, 802.11's 54 Mbit sharing its number with 1000BASE-T, so a rate is read for Ethernet alone and WiFi states none.
        if (IFM_TYPE(req.ifm_active) == IFM_ETHER) switch (IFM_SUBTYPE(req.ifm_active)) {
            case IFM_10_T:   mbps = 10;    break;
            case IFM_100_TX: mbps = 100;   break;
            case IFM_1000_T: mbps = 1000;  break;
            case IFM_2500_T: mbps = 2500;  break;
            case IFM_5000_T: mbps = 5000;  break;
            case IFM_10G_T:  mbps = 10000; break;
            default: break;
        }
    }
    ::close(fd);
    return up;
#else
    (void)ifname;
    return false;   // a host OS with no raw-L2 path: nothing to describe
#endif
}

/// The link state and speed for the interface the raw sender bound to, or nothing when none is.
bool adapterLink(uint16_t& mbps) MM_NONBLOCKING {
    mbps = 0;
    if (!ethRawIfName_[0]) return false;   // capture mode, or a bind that failed
    return posixIfLink(ethRawIfName_, mbps);
}

/// The route interface's rate, which WiFi leaves unstated, named by the deviceIp() that wiredLink() read on this thread.
uint16_t routeLinkMbps() MM_NONBLOCKING {
    uint16_t m = 0;
#ifdef MM_SUPPRESS_FUNCTION_EFFECTS
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wfunction-effects"   // a thread_local in the executable is a fixed offset from the thread pointer, which takes no lock and no allocation
#endif
    posixIfLink(deviceIfSeen_, m);
#ifdef MM_SUPPRESS_FUNCTION_EFFECTS
#pragma clang diagnostic pop
#endif
    return m;
}
}  // namespace
#endif

/// What carries the wired link, the one answer the link state, its name and its rate follow: a cabled interface a test fakes, the host's own route, or the adapter the raw sender bound where no route exists beside it.
static WiredLink wiredLink() MM_NONBLOCKING {
    if (testEthFaked()) return WiredLink::Faked;
    if (hostLinkUp()) return WiredLink::Host;
    uint16_t m = 0;
    return adapterLink(m) ? WiredLink::Adapter : WiredLink::None;
}
bool ethLinkUp() MM_NONBLOCKING { return wiredLink() != WiredLink::None; }
bool ethConnected() MM_NONBLOCKING { return ethLinkUp(); }
const char* wiredLinkName() MM_NONBLOCKING { return wiredLink() == WiredLink::Host ? "Host" : "Ethernet"; }
uint16_t ethLinkSpeedMbps() MM_NONBLOCKING {
    uint16_t m = 0;
    switch (wiredLink()) {
        case WiredLink::Host:    return routeLinkMbps();
        case WiredLink::Adapter: return adapterLink(m) ? m : 0;   // bound and up: the OS's answer, 0 included
        case WiredLink::Faked:   return ethTestLinkSpeed_;
        default: return 0;   // a rate the OS states is the one shown, since inventing one is worse than admitting it is unknown
    }
}

size_t ethTestFrameCount() { return ethTestCount_; }
size_t ethTestFrameLength(size_t i) { return i < kEthTestMaxFrames ? ethTestLens_[i] : 0; }
const uint8_t* ethTestFrameData(size_t i) {
    return (ethTestFrames_ && i < kEthTestMaxFrames) ? ethTestFrames_[i] : nullptr;
}
void ethTestClearFrames() { ethTestCount_ = 0; ethSendFails_ = 0; ethFailTotal_ = 0; }
void setTestEthSendFails(bool fail) { ethTestSendFails_ = fail; }
void setTestEthLinkSpeed(uint16_t mbps) { ethTestLinkSpeed_ = mbps; }
void ethGetIPv4(uint8_t out[4]) MM_NONBLOCKING {
    // No real interface state, but the discovery module needs this host's address to scan from, so the outbound-route answer is reported as the wired one it reads first.
    if (testEthFaked()) { for (int i = 0; i < 4; i++) out[i] = testEthIp_[i]; return; }
    out[0] = out[1] = out[2] = out[3] = 0;
    if (!testHostNetwork_) return;   // a test that keeps the machine's own network out sees no address until it fakes one
    const char* ip = deviceIp();
    if (ip && ip[0]) {
        // Parse the address with the system call already used here, since this layer does not include the core's parser.
        in_addr a{};
        if (inet_pton(AF_INET, ip, &a) == 1) {
            uint32_t n = a.s_addr;   // network byte order: octet 0 is the low byte
            out[0] = static_cast<uint8_t>(n & 0xff);
            out[1] = static_cast<uint8_t>((n >> 8) & 0xff);
            out[2] = static_cast<uint8_t>((n >> 16) & 0xff);
            out[3] = static_cast<uint8_t>((n >> 24) & 0xff);
        }
    }
}

// Test seam: no radio here, so the init reports none unless a test fakes one to drive the waiting path.
static std::atomic<bool> testWifiStaAvailable{false};
void setTestWifiStaAvailable(bool available) { testWifiStaAvailable.store(available, std::memory_order_relaxed); }
static char testLastStaSsid_[33] = {};
const char* testLastStaSsid() { return testLastStaSsid_; }
// Test seam: a radio that waits for its chip, as a WiFi coproc board's does before the link is up; ready by default.
static std::atomic<bool> testWifiRadioReady{true};
void setTestWifiRadioReady(bool ready) { testWifiRadioReady.store(ready, std::memory_order_relaxed); }
bool wifiRadioReady() MM_NONBLOCKING { return testWifiRadioReady.load(std::memory_order_relaxed); }
bool wifiStaInit(const char* ssid, const char* /*password*/) {
    if (!wifiRadioReady()) return false;   // refused before any join, as the board's radio refuses
    std::snprintf(testLastStaSsid_, sizeof(testLastStaSsid_), "%s", ssid ? ssid : "");
    return testWifiStaAvailable.load(std::memory_order_relaxed);
}
static uint8_t testStaIp_[4] = {};
void setTestWifiStaIPv4(const uint8_t* ip) { for (int i = 0; i < 4; i++) testStaIp_[i] = ip ? ip[i] : 0; }
bool wifiStaConnected() MM_NONBLOCKING { return testStaIp_[0] || testStaIp_[1] || testStaIp_[2] || testStaIp_[3]; }
static std::atomic<bool> testStaAssociated_{false};
void setTestWifiStaAssociated(bool associated) { testStaAssociated_.store(associated, std::memory_order_relaxed); }
bool wifiStaAssociated() MM_NONBLOCKING { return testStaAssociated_.load(std::memory_order_relaxed) || wifiStaConnected(); }
void wifiStaGetIPv4(uint8_t out[4]) MM_NONBLOCKING { for (int i = 0; i < 4; i++) out[i] = testStaIp_[i]; }
// Addressing is managed by the system here, so the setters reach only the test seams: a per-interface counter, and the faked cable's address.
static std::atomic<uint32_t> testStaticApplies[2] = {};   // indexed by NetIface
void netSetStaticIPv4(NetIface iface, const uint8_t ip[4], const uint8_t[4],
                      const uint8_t[4], const uint8_t[4]) {
    testStaticApplies[static_cast<uint8_t>(iface)].fetch_add(1, std::memory_order_relaxed);
    if (iface == NetIface::Eth && testEthFaked()) setTestEthIPv4(ip);   // a faked cable takes the address, as a real one does
}
uint32_t testNetStaticApplyCount(NetIface iface) {
    return testStaticApplies[static_cast<uint8_t>(iface)].load(std::memory_order_relaxed);
}
static std::atomic<uint32_t> testDhcpRestores[2]{};
void netSetDhcp(NetIface iface) { testDhcpRestores[static_cast<uint8_t>(iface)].fetch_add(1, std::memory_order_relaxed); }
uint32_t testNetDhcpCount(NetIface iface) { return testDhcpRestores[static_cast<uint8_t>(iface)].load(std::memory_order_relaxed); }
static uint8_t testLease_[3][4] = {};   // gateway, mask, DNS
void setTestNetLease(const uint8_t gw[4], const uint8_t mask[4], const uint8_t dns[4]) {
    const uint8_t* in[3] = {gw, mask, dns};
    for (int k = 0; k < 3; k++) for (int i = 0; i < 4; i++) testLease_[k][i] = in[k] ? in[k][i] : 0;
}
void netGetIPv4(NetIface iface, uint8_t ip[4], uint8_t gw[4], uint8_t mask[4], uint8_t dns[4]) {
    if (iface == NetIface::Sta) wifiStaGetIPv4(ip); else ethGetIPv4(ip);
    uint8_t* outs[3] = {gw, mask, dns};
    for (int k = 0; k < 3; k++) for (int i = 0; i < 4; i++) outs[k][i] = testLease_[k][i];
}
void setHostname(const char* /*name*/) {}   // no DHCP client on host
void wifiStaStop() {}
int wifiStaRssi() { return 0; }
// The scan and the join outcome are test seams here, the host having no radio of its own.
static WifiNetwork testScan_[16] = {};
static int testScanCount_ = 0;
static bool testScanStarted_ = false;
void setTestWifiScan(const WifiNetwork* networks, int count) {
    testScanCount_ = count < 0 ? -1 : 0;
    for (int i = 0; i < count && i < 16; i++) testScan_[testScanCount_++] = networks[i];
}
static bool testScanRefused_ = false;
void setTestWifiScanRefused(bool refused) { testScanRefused_ = refused; }
bool wifiScanStart() {
    if (testScanRefused_) return false;
    testScanStarted_ = true;
    return true;
}
int wifiScanResults(WifiNetwork* out, int max) {
    if (!testScanStarted_ || testScanCount_ < 0) return -1;   // not started, or a scan that never finishes
    testScanStarted_ = false;
    int n = 0;
    for (; n < testScanCount_ && n < max; n++) out[n] = testScan_[n];
    return n;
}
static WifiFailure testWifiFailure_ = WifiFailure::None;
void setTestWifiFailure(WifiFailure why) { testWifiFailure_ = why; }
WifiFailure wifiStaLastFailure() { return testWifiFailure_; }
void wifiStaBssid(uint8_t out[6]) { std::memset(out, 0, 6); }
int wifiStaChannel() { return 0; }

// No access point on a host: a test seam stands in, keeping copies of what it was given.
static bool testApUp_ = false;
static uint32_t testApClients_ = 0;
void setTestWifiApClients(uint32_t n) { testApClients_ = n; }
static bool testApAvailable_ = false;
static char testApName_[33] = {}, testApPassword_[64] = {};
static WifiApConfig testApConfig_{testApName_, "", testApPassword_};
void setTestWifiApAvailable(bool available) {
    testApAvailable_ = available;
    if (!available) { testApUp_ = false; testApClients_ = 0; }
}
const WifiApConfig& testLastApConfig() { return testApConfig_; }
bool wifiApInit(const WifiApConfig& cfg) {
    if (!wifiRadioReady()) return false;
    std::snprintf(testApName_, sizeof(testApName_), "%s", cfg.name ? cfg.name : "");
    std::snprintf(testApPassword_, sizeof(testApPassword_), "%s", cfg.password ? cfg.password : "");
    testApUp_ = testApAvailable_;
    return testApUp_;
}
bool wifiApConnected() { return testApUp_; }
void wifiApStop() { testApUp_ = false; }
uint32_t wifiApClientCount() { return testApUp_ ? testApClients_ : 0; }

// Host sockets work whatever the link predicates above say, and there is no initialization race, so this is always safe.
bool networkReady() { return true; }
int wifiTxPower() { return 0; }
static int8_t testTxPower_ = 0;   // the last cap a test radio took, in quarter dBm
int8_t testLastTxPower() { return testTxPower_; }
// A test access point takes the cap, so a host test sees what reaches the radio. With no radio, zero is a successful no-op, as lifting a cap is, and anything else fails.
bool wifiSetTxPower(int8_t quarterDbm) {
    if (testApUp_) { testTxPower_ = quarterDbm; return true; }
    return quarterDbm == 0;
}

static bool testMdns_ = false;      // a stand-in mDNS stack a test opts in to, used while no responder is lent
static uint32_t testMdnsInits_ = 0;
void setTestMdnsAvailable(bool available) { testMdns_ = available; testMdnsInits_ = 0; }
uint32_t testMdnsInitCount() { return testMdnsInits_; }
static const char* testMdnsFailure_ = nullptr;   // a reason a test makes mdnsInit fail with
void setTestMdnsFailure(const char* why) { testMdnsFailure_ = why; }
// The responder a host lends, such as the Android app's NsdManager; with none lent, the services are remembered alone, which is what a test reads back.
static HostMdns hostMdns_;
void setHostMdns(const HostMdns& responder) { hostMdns_ = responder; }
bool mdnsInit(const char* deviceName) {
    if (hostMdns_.begin) return hostMdns_.begin(deviceName);
    return testMdns_ && !testMdnsFailure_ && ++testMdnsInits_;
}
const char* mdnsError() {
    if (testMdnsFailure_) return testMdnsFailure_;
    return hostMdns_.error ? hostMdns_.error() : "";
}
void mdnsStop() { if (hostMdns_.end) hostMdns_.end(); }
const char* mdnsHostName(const char* deviceName) {
    const char* own = hostMdns_.hostName ? hostMdns_.hostName() : nullptr;
    return own && *own ? own : deviceName;
}

// A computer reports no heap, so the network holds what a test says.
static size_t testNetHeap_[2] = {};
void networkHeap(size_t& total, size_t& psram) { total = testNetHeap_[0]; psram = testNetHeap_[1]; }
void setTestNetworkHeap(size_t total, size_t psram) { testNetHeap_[0] = total; testNetHeap_[1] = psram; }
struct MdnsService { uint16_t port; std::string txt; };
static std::map<std::string, MdnsService> mdnsServices_;
void mdnsAdvertise(const char* type, const char* proto, uint16_t port, const char* txt) {
    mdnsServices_[std::string(type) + "." + proto] = {port, txt ? txt : ""};
    if (hostMdns_.advertise) hostMdns_.advertise(type, proto, port, txt ? txt : "");
}
void mdnsWithdraw(const char* type, const char* proto) {
    mdnsServices_.erase(std::string(type) + "." + proto);
    if (hostMdns_.withdraw) hostMdns_.withdraw(type, proto);
}
uint16_t mdnsAdvertisedPort(const char* type, const char* proto) {
    const auto it = mdnsServices_.find(std::string(type) + "." + proto);
    return it == mdnsServices_.end() ? 0 : it->second.port;
}
const char* mdnsAdvertisedTxt(const char* type, const char* proto) {
    const auto it = mdnsServices_.find(std::string(type) + "." + proto);
    return it == mdnsServices_.end() ? "" : it->second.txt.c_str();
}
void mdnsShutdown() { if (hostMdns_.end) hostMdns_.end(); }

// The system resolver answers `.local` too on macOS and Windows, and on Linux with nss-mdns, so one call covers both kinds of name.
bool resolveName(const char* name, uint8_t ip[4]) {
    struct addrinfo hints = {};
    hints.ai_family = AF_INET;
    struct addrinfo* res = nullptr;
    if (::getaddrinfo(name, nullptr, &hints, &res) != 0 || !res) return false;
    const auto* in = reinterpret_cast<const struct sockaddr_in*>(res->ai_addr);
    std::memcpy(ip, &in->sin_addr.s_addr, 4);   // network order is the octets in order
    ::freeaddrinfo(res);
    return true;
}

// resolveName runs on the resolver's worker task here, so this step answers Failed: it is reached only when that task could not be created.
LookupStep resolveNameStep(const char*, uint8_t*) { return LookupStep::Failed; }

// No partitions on host: there is no recovery image and nothing to boot into, unless a host test gives it one to read.
static const char* testMoonBaseVersion_ = nullptr;
static const char* testMoonBaseBuilt_ = nullptr;
static uint32_t testMoonBaseHandoff_ = 0;
void setTestMoonBase(const char* version, const char* built, uint32_t handoff) {
    testMoonBaseVersion_ = version; testMoonBaseBuilt_ = built; testMoonBaseHandoff_ = handoff;
}
bool otaHasMoonBase() { return testMoonBaseVersion_ != nullptr; }
bool otaBootMoonBase() { return false; }
bool otaRunningMoonBase() { return false; }
bool otaMoonBaseVersion(char* out, size_t len) {
    if (!testMoonBaseVersion_ || !out || len == 0) return false;
    std::snprintf(out, len, "%s", testMoonBaseVersion_);
    return out[0] != 0;
}
bool otaMoonBaseBuild(char* out, size_t len) {
    if (!testMoonBaseBuilt_ || !out || len == 0) return false;
    std::snprintf(out, len, "%s", testMoonBaseBuilt_);
    return out[0] != 0;
}
uint32_t otaMoonBaseHandoff() { return testMoonBaseVersion_ ? testMoonBaseHandoff_ : 0; }
bool otaMoonBaseSize(uint32_t*, uint32_t*) { return false; }
// No image to install into off-device, of any target.
bool otaFetchUrl(OtaTarget, const char*, char* statusBuf, size_t statusBufLen,
                 uint32_t* bytesReadOut, uint32_t* bytesTotalOut) {
    if (statusBuf && statusBufLen > 0) std::snprintf(statusBuf, statusBufLen, "unsupported on host");
    if (bytesReadOut) *bytesReadOut = 0;
    if (bytesTotalOut) *bytesTotalOut = 0;
    return false;
}

// No recovery partition here, so this installs nothing and consumes nothing, and refuses without touching the source.
bool moonbaseStageInstallUrl(const char*) { return false; }
void moonbaseClearStagedUrl() {}

// An outbound request over the local network, blocking and bounded by a timeout: it builds into a stack buffer, sends, and returns the status and body.
int httpRequest(const char* method, const char* host, uint16_t port, const char* path,
                const char* reqBody, uint32_t timeoutMs, char* body, size_t bodyLen) {
    if (body && bodyLen) body[0] = '\0';
    if (!method || !host || !path) return 0;
    if (HttpFetchFn fn = testHttpFetch.load(std::memory_order_relaxed)) {   // a test answers instead of the network
        char url[128];
        std::snprintf(url, sizeof(url), "http://%s:%u%s", host, static_cast<unsigned>(port), path);
        return fn(method, url, reqBody, body, bodyLen);
    }

    // One budget shared by every phase, so the total cannot exceed the caller's timeout. The remainder is floored above zero (zero blocks forever) and tracked as elapsed time, which survives counter rollover.
    const uint32_t start = millis();
    auto remainingMs = [&]() -> uint32_t {
        const uint32_t elapsed = millis() - start;
        return elapsed >= timeoutMs ? 1u : (timeoutMs - elapsed);
    };

    int fd = open_sock(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) return 0;
    struct CloseGuard { int f; ~CloseGuard() { close_sock(f); } } guard{fd};

    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
    if (inet_pton(AF_INET, host, &addr.sin_addr) != 1) return 0;

    // Bound the connect too, since a blocking one to an unreachable host hangs for tens of seconds. This shares a thread with the render loop, so it connects without blocking and waits for writability.
    if (make_nonblocking(fd) != 0) return 0;
    int cr = ::connect(sock(fd), reinterpret_cast<const sockaddr*>(&addr), sizeof(addr));
    // A connect that did not complete at once reports as in progress, under a different name per platform; anything else is a hard failure.
#ifdef _WIN32
    const bool inProgress = (cr != 0 && ::WSAGetLastError() == WSAEWOULDBLOCK);
#else
    const bool inProgress = (cr != 0 && errno == EINPROGRESS);
#endif
    if (cr != 0 && !inProgress) return 0;          // immediate hard failure
    if (cr != 0) {                                 // connect in progress: wait for writable
        fd_set wf; FD_ZERO(&wf); FD_SET(sock(fd), &wf);
        const uint32_t cms = remainingMs();
        timeval ctv{};
        ctv.tv_sec = static_cast<time_t>(cms / 1000);
        // Take the field's own type rather than a named one, which does not exist on every platform.
        ctv.tv_usec = static_cast<decltype(ctv.tv_usec)>((cms % 1000) * 1000);
        if (::select(static_cast<int>(sock(fd)) + 1, nullptr, &wf, nullptr, &ctv) <= 0) return 0;  // timeout / error
        int soerr = 0; socklen_t len = sizeof(soerr);
        ::getsockopt(sock(fd), SOL_SOCKET, SO_ERROR, reinterpret_cast<char*>(&soerr), &len);
        if (soerr != 0) return 0;                  // connect failed
    }
    if (make_blocking(fd) != 0) return 0;          // back to blocking for the bounded send/recv

    // Bound the send and the read with the time left on the shared deadline, so every phase together stays within the caller's budget.
    const uint32_t sms = remainingMs();
#ifdef _WIN32
    DWORD tv = sms;
    ::setsockopt(sock(fd), SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&tv), sizeof(tv));
    ::setsockopt(sock(fd), SOL_SOCKET, SO_SNDTIMEO, reinterpret_cast<const char*>(&tv), sizeof(tv));
#else
    timeval tv{};
    tv.tv_sec = static_cast<time_t>(sms / 1000);
    tv.tv_usec = static_cast<decltype(tv.tv_usec)>((sms % 1000) * 1000);
    ::setsockopt(sock(fd), SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    ::setsockopt(sock(fd), SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
#endif

    char req[1024];
    const size_t blen = reqBody ? std::strlen(reqBody) : 0;
    int n = blen
        ? std::snprintf(req, sizeof(req),
              "%s %s HTTP/1.1\r\nHost: %s\r\nConnection: close\r\n"
              "Content-Type: application/json\r\nContent-Length: %zu\r\n\r\n%s",
              method, path, host, blen, reqBody)
        : std::snprintf(req, sizeof(req),
              "%s %s HTTP/1.1\r\nHost: %s\r\nConnection: close\r\n\r\n",
              method, path, host);
    if (n <= 0 || n >= static_cast<int>(sizeof(req))) return 0;
    // Send the whole request, looping because a blocking send can return short under backpressure.
    for (int off = 0; off < n;) {
        auto w = ::send(sock(fd), req + off, n - off, kSendFlags);
        if (w > 0) off += static_cast<int>(w);
        else return 0;
    }

    // Read into the caller's buffer when they want the body, so they size it, and into a small local one otherwise, just far enough for the status line.
    char scratch[256];
    char* buf = body ? body : scratch;
    const size_t cap = body ? bodyLen : sizeof(scratch);
    if (cap < 16) return 0;
    int total = 0;
    while (total < static_cast<int>(cap - 1)) {
        auto r = ::recv(sock(fd), buf + total, cap - 1 - total, 0);
        if (r > 0) total += static_cast<int>(r);
        else break;   // closed or timeout
    }
    buf[total] = '\0';
    if (total < 12 || std::strncmp(buf, "HTTP/1.", 7) != 0) { if (body) body[0] = '\0'; return 0; }
    int status = std::atoi(buf + 9);   // "HTTP/1.1 NNN ..."
    if (body) {
        char* b = std::strstr(body, "\r\n\r\n");
        if (b) std::memmove(body, b + 4, std::strlen(b + 4) + 1);   // drop headers, keep just the body
        else body[0] = '\0';
    }
    return status;
}


// No serial provisioning path here, and the module gates on the capability, so this stub exists for compile coverage.
bool improvProvisioningInit(const ImprovDeviceInfo& /*info*/,
                            char* /*ssidOut*/, size_t /*ssidOutLen*/,
                            char* /*passwordOut*/, size_t /*passwordOutLen*/,
                            std::atomic<bool>* /*ready*/,
                            char* statusBuf, size_t statusBufLen,
                            uint8_t* /*txPowerOut*/,
                            std::atomic<bool>* /*txPowerReady*/,
                            char* /*opOut*/, size_t /*opOutLen*/,
                            std::atomic<bool>* /*opReady*/) {
    if (statusBuf && statusBufLen > 0) {
        std::snprintf(statusBuf, statusBufLen, "unsupported on host");
    }
    return false;
}
void improvPoll() MM_NONBLOCKING {}


// UdpSocket

UdpSocket::~UdpSocket() {
    close();
}

bool UdpSocket::open() {
    if (fd_ >= 0) return true;
    fd_ = open_sock(AF_INET, SOCK_DGRAM, 0);
    if (fd_ < 0) return false;
    // Allow broadcast sends, which the system otherwise refuses; it has no effect on the other kinds.
    const int on = 1;
    ::setsockopt(sock(fd_), SOL_SOCKET, SO_BROADCAST,
                 reinterpret_cast<const char*>(&on), sizeof(on));
    // Non-blocking from the start, so neither a send-only socket nor the render loop's drain ever waits on the stack.
    if (make_nonblocking(fd_) != 0) { close(); return false; }
    return true;
}

// Test override forcing a bind to fail, since relying on the system to refuse a port is not portable.
static std::atomic<bool> testBindFails{false};
void setTestBindFails(bool fail) { testBindFails.store(fail, std::memory_order_relaxed); }

// The bind both binds share, once the address options are set: one local address, or every interface.
static bool bindAddress(decltype(sock(0)) fd, uint16_t port, const uint8_t localIp[4]) {   // SOCKET on Windows, int elsewhere
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
    if (localIp) std::memcpy(&addr.sin_addr.s_addr, localIp, 4);   // octets are network order
    else addr.sin_addr.s_addr = htonl(INADDR_ANY);
    return ::bind(fd, reinterpret_cast<const sockaddr*>(&addr), sizeof(addr)) == 0;
}

bool UdpSocket::bind(uint16_t port, const uint8_t localIp[4]) {
    if (fd_ < 0) return false;
    if (testBindFails.load(std::memory_order_relaxed)) return false;
    // The address-reuse option means opposite things per platform: @xref{address-reuse-means-opposite-things|the split, and what a test must do instead}.
#ifndef _WIN32
    int reuse = 1;
    ::setsockopt(sock(fd_), SOL_SOCKET, SO_REUSEADDR,
                 reinterpret_cast<const char*>(&reuse), sizeof(reuse));
#endif
    return bindAddress(sock(fd_), port, localIp);
}

uint16_t UdpSocket::localPort() const { return detail::boundPort(fd_, [](int fd) { return sock(fd); }); }

bool UdpSocket::bindShared(uint16_t port) {
    if (fd_ < 0) return false;
    if (testBindFails.load(std::memory_order_relaxed)) return false;
    int reuse = 1;
    // Every listener sets it, so they share the port: on Windows the address option already means sharing, elsewhere the port option does.
#ifdef _WIN32
    ::setsockopt(sock(fd_), SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char*>(&reuse), sizeof(reuse));
#else
    ::setsockopt(sock(fd_), SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof(reuse));
    ::setsockopt(sock(fd_), SOL_SOCKET, SO_REUSEPORT, &reuse, sizeof(reuse));
#endif
    return bindAddress(sock(fd_), port, nullptr);
}

int UdpSocket::recvFrom(uint8_t* buf, size_t maxLen, uint8_t srcIp[4], uint16_t* srcPort) {
    if (fd_ < 0) return -1;
    sockaddr_in src{};
    socklen_t srcLen = sizeof(src);
    auto n = ::recvfrom(sock(fd_), reinterpret_cast<char*>(buf), static_cast<int>(maxLen), 0,
                        reinterpret_cast<sockaddr*>(&src), &srcLen);
    // 0-byte datagrams and would-block both mean "nothing usable pending".
    if (n <= 0) { keepMembership(); return -1; }
    heard();
    if (srcIp) std::memcpy(srcIp, &src.sin_addr.s_addr, 4);   // network order = octets
    if (srcPort) *srcPort = ntohs(src.sin_port);
    return static_cast<int>(n);
}

// select() over the bound sockets, the textbook wait for a receive task; the render loop keeps polling recvFrom instead.
int UdpSocket::waitReadable(UdpSocket* const* sockets, int count, uint32_t timeoutMs) {
    int fds[kMaxWaitSockets];
    const int n = count < kMaxWaitSockets ? count : kMaxWaitSockets;
    for (int i = 0; i < n; i++) fds[i] = sockets[i] ? sockets[i]->fd_ : -1;
    return detail::selectReadable(fds, n, timeoutMs, [](int fd) { return sock(fd); });
}

// Test override for multicast membership: a test can neither take the host's network away nor keep its traffic out otherwise.
static std::atomic<TestJoin> testJoin{TestJoin::Network};
void setTestJoin(TestJoin mode) { testJoin.store(mode, std::memory_order_relaxed); }
static std::atomic<uint32_t> testLastLeft{0};   // the four octets in one word, since every socket's leave writes it, from whichever thread owns the socket
void testLastLeftGroup(uint8_t out[4]) { const uint32_t g = testLastLeft.load(std::memory_order_relaxed); std::memcpy(out, &g, 4); }

// Join a multicast group so the bound socket receives its datagrams; letting the stack pick the interface is what a single-homed device wants.
bool UdpSocket::membership(const uint8_t group[4], bool join) {
    if (fd_ < 0) return false;
    if (!join) { uint32_t g; std::memcpy(&g, group, 4); testLastLeft.store(g, std::memory_order_relaxed); }
    const TestJoin mode = testJoin.load(std::memory_order_relaxed);
    if (mode == TestJoin::Fail) return false;
    if (mode == TestJoin::Succeed) return true;
    ip_mreq mreq{};
    std::memcpy(&mreq.imr_multiaddr.s_addr, group, 4);   // network order = octets
    mreq.imr_interface.s_addr = htonl(INADDR_ANY);
#ifndef _WIN32
    // A socket that joins a group and also sends to it must not hear its own sends back. Windows applies this option to the receiving socket, where it would also deaden every other local sender, so there it stays at its default.
    const unsigned char loop = 0;
    if (join) ::setsockopt(sock(fd_), IPPROTO_IP, IP_MULTICAST_LOOP, reinterpret_cast<const char*>(&loop), sizeof(loop));
#endif
    return ::setsockopt(sock(fd_), IPPROTO_IP, join ? IP_ADD_MEMBERSHIP : IP_DROP_MEMBERSHIP,
                        reinterpret_cast<const char*>(&mreq), sizeof(mreq)) == 0;
}

bool UdpSocket::sendToAddr(const uint8_t ip[4], uint16_t port,
                           const uint8_t* data, size_t len) {
    if (fd_ < 0) return false;
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
    std::memcpy(&addr.sin_addr.s_addr, ip, 4);
    return ::sendto(sock(fd_), reinterpret_cast<const char*>(data), static_cast<int>(len), 0,
                    reinterpret_cast<const sockaddr*>(&addr), sizeof(addr)) >= 0;
}

void UdpSocket::close() {
    if (fd_ >= 0) {
        close_sock(fd_);
        fd_ = -1;
    }
    forgetGroups();   // the membership went with the socket
    joinCount_ = 0;
}

// TcpConnection

TcpConnection::~TcpConnection() {
    close();
}

int TcpConnection::read(uint8_t* buf, size_t maxLen) {
    if (fd_ < 0) return -1;
    // The read behaves the same on both platforms, and each one's would-block result is translated to the same value for the caller.
    auto n = ::recv(sock(fd_), reinterpret_cast<char*>(buf), static_cast<int>(maxLen), 0);
    if (n > 0) return static_cast<int>(n);
    if (n == 0) return 0; // peer closed
    if (sockWouldBlock()) return -1; // read timed out, nothing available
    return 0; // error → treat as closed
}

// getpeername and getsockname rather than a field captured at accept: an earlier copy outlives a reconnect.
static bool socketIPv4(int fd, bool local, uint8_t out[4]) {
    if (fd < 0 || !out) return false;
    sockaddr_in addr{};
    socklen_t len = sizeof(addr);
#ifdef _WIN32
    const auto s = sock(fd);
#else
    const int s = fd;
#endif
    const int rc = local ? ::getsockname(s, reinterpret_cast<sockaddr*>(&addr), &len)
                         : ::getpeername(s, reinterpret_cast<sockaddr*>(&addr), &len);
    if (rc != 0 || addr.sin_family != AF_INET) return false;
    const uint32_t ip = ntohl(addr.sin_addr.s_addr);
    out[0] = static_cast<uint8_t>(ip >> 24);
    out[1] = static_cast<uint8_t>(ip >> 16);
    out[2] = static_cast<uint8_t>(ip >> 8);
    out[3] = static_cast<uint8_t>(ip);
    return true;
}
bool TcpConnection::peerIPv4(uint8_t out[4]) const { return socketIPv4(fd_, false, out); }
bool TcpConnection::localIPv4(uint8_t out[4]) const { return socketIPv4(fd_, true, out); }

bool TcpConnection::write(const uint8_t* data, size_t len) {
    if (fd_ < 0) return false;
    // Send every byte, bounded because this runs on the render thread. Two bounds as on a device: progress resets the stall one so a slow steady transfer finishes, the total one stops a trickling peer holding the loop.
    constexpr uint32_t kWriteStallMs = 2000;
    constexpr uint32_t kWriteTotalMs = 8000;
    const uint32_t start = millis();
    uint32_t lastProgress = start;
    size_t sent = 0;
    while (sent < len) {
        auto n = ::send(sock(fd_), reinterpret_cast<const char*>(data + sent),
                        static_cast<int>(len - sent), kSendFlags);
        if (n > 0) {
            sent += static_cast<size_t>(n);
            lastProgress = millis();
        } else if (sockWouldBlock()) {
            const uint32_t now = millis();
            if (now - lastProgress >= kWriteStallMs || now - start >= kWriteTotalMs)
                return false;   // stalled or crawling peer: close it, never hang the loop
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
#ifndef _WIN32
        } else if (errno == EINTR) {
            continue; // interrupted by signal, retry
#endif
        } else {
            return false;
        }
    }
    return true;
}

static std::atomic<bool> testTcpWriteStalled{false};
void setTestTcpWriteStalled(bool stalled) { testTcpWriteStalled.store(stalled, std::memory_order_relaxed); }

int TcpConnection::writeSome(const uint8_t* data, size_t len) {
    if (fd_ < 0) return -1;
    if (len == 0 || testTcpWriteStalled.load(std::memory_order_relaxed)) return 0;   // a stalled test socket reports itself full
    // The accepted socket is permanently non-blocking, so a full send buffer surfaces as would-block and is reported as nothing sent; the caller advances its own offset.
    auto n = ::send(sock(fd_), reinterpret_cast<const char*>(data), static_cast<int>(len), kSendFlags);
    if (n > 0) return static_cast<int>(n);
    if (n == 0) return 0;
    if (sockWouldBlock()) return 0;         // buffer full, try later
#ifndef _WIN32
    if (errno == EINTR) return 0;           // interrupted, try later
#endif
    return -1;                              // real socket error
}


bool TcpConnection::connectTo(const uint8_t ip[4], uint16_t port) {
    sockaddr_in to{};
    to.sin_family = AF_INET;
    to.sin_port = htons(port);
    std::memcpy(&to.sin_addr.s_addr, ip, 4);
    int fd = open_sock(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) return false;
    if (make_nonblocking(fd) != 0) { close_sock(fd); return false; }
    int cr = ::connect(sock(fd), reinterpret_cast<const sockaddr*>(&to), static_cast<int>(sizeof(to)));
#ifdef _WIN32
    const bool inProgress = (cr != 0 && ::WSAGetLastError() == WSAEWOULDBLOCK);
#else
    const bool inProgress = (cr != 0 && errno == EINPROGRESS);
#endif
    if (cr != 0 && !inProgress) { close_sock(fd); return false; }   // immediate hard failure
    fd_ = fd;   // in flight (or already connected): connectPoll() resolves which
    return true;
}

TcpConnection::ConnectResult TcpConnection::connectPoll() {
    if (fd_ < 0) return ConnectResult::Failed;
    // A zero-timeout poll that never blocks, watching both writability and the exception set: a refused connect signals only through the latter on one platform.
    fd_set wf; FD_ZERO(&wf); FD_SET(sock(fd_), &wf);
    fd_set ef; FD_ZERO(&ef); FD_SET(sock(fd_), &ef);
    timeval zero{};   // 0s / 0us
    const int r = ::select(static_cast<int>(sock(fd_)) + 1, nullptr, &wf, &ef, &zero);
    if (r == 0) return ConnectResult::Pending;                       // neither writable nor errored yet
    if (r < 0)  { close(); return ConnectResult::Failed; }
    // SO_ERROR distinguishes a real connect from an errored one on both platforms.
    int soerr = 0; socklen_t len = sizeof(soerr);
    ::getsockopt(sock(fd_), SOL_SOCKET, SO_ERROR, reinterpret_cast<char*>(&soerr), &len);
    if (soerr != 0) { close(); return ConnectResult::Failed; }
    return ConnectResult::Connected;                                 // socket stays non-blocking
}

// Send the FIN after the reply and read away what already arrived, as a lingering close opens (RFC 9112 section 9.6): closing over unread bytes makes Windows send a reset, which discards a reply the peer still has to read.
void TcpConnection::close() {
    if (fd_ >= 0) {
        ::shutdown(sock(fd_), 1);   // SD_SEND on Windows, SHUT_WR elsewhere: both are 1
        char sink[64];   // at most 64 KB read away, a TCP receive window's worth: a peer streaming past that gets the reset, and a request-and-reply peer stays well under it
        for (int i = 0; i < 1024 && ::recv(sock(fd_), sink, sizeof(sink), 0) > 0; i++) {}
        close_sock(fd_);
        fd_ = -1;
    }
}

// TcpServer

TcpServer::~TcpServer() {
    close();
}

bool TcpServer::open(uint16_t port) {
    if (fd_ >= 0) return true;
    if (testBindFails.load(std::memory_order_relaxed)) return false;   // the same seam as a UDP bind, for a refused listener
    fd_ = open_sock(AF_INET, SOCK_STREAM, 0);
    if (fd_ < 0) return false;

    int opt = 1;
    setsockopt(sock(fd_), SOL_SOCKET, SO_REUSEADDR,
               reinterpret_cast<const char*>(&opt), sizeof(opt));

    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = INADDR_ANY;
    addr.sin_port = htons(port);

    if (::bind(sock(fd_), reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) < 0) {
        close_sock(fd_);
        fd_ = -1;
        return false;
    }

    if (::listen(sock(fd_), 8) < 0) {
        close_sock(fd_);
        fd_ = -1;
        return false;
    }

    make_nonblocking(fd_);

    return true;
}

TcpConnection TcpServer::accept() {
    if (fd_ < 0) return TcpConnection();
#ifdef _WIN32
    SOCKET client = ::accept(sock(fd_), nullptr, nullptr);
    if (client == INVALID_SOCKET) return TcpConnection();
    int clientFd = static_cast<int>(client);
    // Non-blocking, since a blocking read on the single-loop server stalls the whole render loop.
    make_nonblocking(clientFd);
#else
    int clientFd = ::accept(fd_, nullptr, nullptr);
    if (clientFd < 0) return TcpConnection();
    no_sigpipe(clientFd);
    close_on_exec(clientFd);
    // A non-blocking client socket, since a blocking read's timeout froze the loop when the bytes had not landed on accept. The request is read across a few rapid retries.
    make_nonblocking(clientFd);
#endif
    return TcpConnection(clientFd);
}

void TcpServer::close() {
    if (fd_ >= 0) {
        close_sock(fd_);
        fd_ = -1;
    }
}

// PWM on the host keeps a classic ESP32's shape, 4 timers and 16 channels on an 80 MHz clock, and records each duty so the driver's mapping is tested here.
namespace {
constexpr int kHostPwmTimers = 4;
constexpr int kHostPwmChannels = 16;
struct HostPwmChannel { int timer = -1; int pin = -1; uint32_t duty = 0; uint32_t phase = 0; };
bool g_pwmTimerUsed[kHostPwmTimers] = {};
HostPwmChannel g_pwmChannels[kHostPwmChannels];
}  // namespace

uint8_t pwmChannelCount() MM_NONBLOCKING { return kHostPwmChannels; }

uint8_t pwmMaxBits() MM_NONBLOCKING { return 20; }   // the classic ESP32's timer

int pwmStart(uint8_t bits) {
    if (bits == 0 || bits > pwmMaxBits()) return -1;
    for (int t = 0; t < kHostPwmTimers; t++)
        if (!g_pwmTimerUsed[t]) { g_pwmTimerUsed[t] = true; return t; }
    return -1;
}

int pwmAttach(int timer, uint8_t pin, uint32_t phase) {
    if (timer < 0 || timer >= kHostPwmTimers || !g_pwmTimerUsed[timer]) return -1;
    for (int c = 0; c < kHostPwmChannels; c++)
        if (g_pwmChannels[c].timer < 0) { g_pwmChannels[c] = {timer, pin, 0, phase}; return c; }
    return -1;
}

void pwmWrite(int channel, uint32_t duty) MM_NONBLOCKING {
    if (channel >= 0 && channel < kHostPwmChannels) g_pwmChannels[channel].duty = duty;
}

void pwmStop(int timer) {
    if (timer < 0 || timer >= kHostPwmTimers) return;
    for (auto& c : g_pwmChannels)
        if (c.timer == timer) c = {};
    g_pwmTimerUsed[timer] = false;
}

uint32_t pwmDutyForTest(int channel) {
    return (channel >= 0 && channel < kHostPwmChannels) ? g_pwmChannels[channel].duty : 0;
}

int pwmPinForTest(int channel) {
    return (channel >= 0 && channel < kHostPwmChannels) ? g_pwmChannels[channel].pin : -1;
}

uint32_t pwmPhaseForTest(int channel) {
    return (channel >= 0 && channel < kHostPwmChannels) ? g_pwmChannels[channel].phase : 0;
}

// The host accepts symbol output with the resolution echoed, and allocates transmit memory as ESP-IDF does, n blocks from a free channel on, so a starving driver fails here too.
namespace {
struct HostRmt { uint32_t resolutionHz = 0; uint8_t first = 0; uint8_t blocks = 0; };
bool g_rmtBlockUsed[rmtTxBlocks] = {};

// The first channel whose `blocks` blocks are all free, or -1.
int freeRmtRun(uint8_t blocks) {
    for (uint8_t start = 0; start < rmtTxChannels && start + blocks <= rmtTxBlocks; start++) {
        bool free = true;
        for (uint8_t b = start; b < start + blocks; b++) free = free && !g_rmtBlockUsed[b];
        if (free) return start;
    }
    return -1;
}
}  // namespace

bool rmtWs2812Init(RmtWs2812Handle& h, uint8_t /*gpio*/, uint32_t resolutionHz,
                   bool /*invert*/, uint8_t memBlocks) {
    // A zero resolution would make the driver divide by zero, so refuse it rather than hand back an unusable channel.
    if (resolutionHz == 0 || h.impl) return false;
    const uint8_t blocks = memBlocks ? memBlocks : 1;
    const int start = freeRmtRun(blocks);
    if (start < 0) return false;
    for (uint8_t b = 0; b < blocks; b++) g_rmtBlockUsed[start + b] = true;
    h.impl = new HostRmt{resolutionHz, static_cast<uint8_t>(start), blocks};
    return true;
}

uint32_t rmtWs2812Resolution(const RmtWs2812Handle& h) MM_NONBLOCKING {
    return h.impl ? static_cast<HostRmt*>(h.impl)->resolutionHz : 0;
}
bool rmtWs2812Transmit(RmtWs2812Handle& h, const uint8_t* wire, size_t byteCount) {
    if (!h.impl || !wire || byteCount == 0) return false;
    return true;
}

bool rmtWs2812SetBitTiming(RmtWs2812Handle& h, uint32_t /*sym0*/, uint32_t /*sym1*/) {
    return h.impl != nullptr;   // no peripheral to program off-target
}
bool rmtWs2812Wait(RmtWs2812Handle& /*h*/, uint32_t /*timeoutMs*/) { return true; }
void rmtWs2812Deinit(RmtWs2812Handle& h) {
    if (auto* r = static_cast<HostRmt*>(h.impl)) {
        for (uint8_t b = 0; b < r->blocks; b++) g_rmtBlockUsed[r->first + b] = false;
        delete r;
    }
    h.impl = nullptr;
}
RmtRefillStats rmtWs2812RefillStats(RmtWs2812Handle&) MM_NONBLOCKING { return {}; }   // no peripheral refills off-target
size_t rmtWs2812RxCapture(uint8_t /*gpio*/, uint32_t /*resolutionHz*/,
                          uint32_t* /*outSymbols*/, size_t /*maxSymbols*/,
                          uint32_t /*timeoutMs*/) {
    return 0;
}
RmtLoopbackResult rmtWs2812Loopback(uint8_t /*txGpio*/, uint8_t /*rxGpio*/) {
    return {};   // not supported off ESP32
}
RmtLoopbackResult rmtWs2812LoopbackFrame(uint8_t /*txGpio*/, uint8_t /*rxGpio*/,
                                         uint16_t /*lights*/, uint8_t /*channels*/) {
    return {};   // not supported off ESP32
}
RmtLoopbackResult ws2812LoopbackRide(uint16_t /*rxGpio*/, const uint8_t* /*sent*/, uint8_t /*sentLen*/,
                                     size_t /*dataBytes*/, uint8_t /*rowBits*/,
                                     uint8_t /*clockMultiplier*/) {
    return {};   // no RMT-RX capture off ESP32
}

// Parallel WS2812 buses on host, backed by real memory: @xref{a-host-bus-is-real-memory-not-a-refusal|what is and is not modeled}.
namespace {

/// One memory-backed parallel bus, shared by every parallel seam below: three peripherals for the same job, and off device that job is holding a frame.
struct HostBus {
    std::vector<uint8_t> buf[2];
    size_t capacity = 0;

    bool init(size_t bytes, bool wantSecond) {
        if (bytes == 0) return false;
        capacity = bytes;
        buf[0].assign(bytes, 0);
        if (wantSecond) buf[1].assign(bytes, 0);
        else            buf[1].clear();
        return true;
    }
    uint8_t* buffer(uint8_t i) {
        if (i > 1 || buf[i].empty()) return nullptr;
        return buf[i].data();
    }
    bool transmit(uint8_t i, size_t bytes) {
        if (i > 1 || buf[i].empty() || bytes > capacity) return false;
        return true;
    }
};

HostBus* hostBus(void*& impl) {
    if (!impl) impl = new HostBus();
    return static_cast<HostBus*>(impl);
}
void freeHostBus(void*& impl) {
    delete static_cast<HostBus*>(impl);
    impl = nullptr;
}

}  // namespace

const char* i80Ws2812LastError() { return nullptr; }   // the emulated bus never refuses for a cause
bool i80Ws2812SharedBusFree() { return false; }        // and shares no peripheral, so never retries
bool i80Ws2812Init(I80Ws2812Handle& h, const uint16_t* /*dataPins*/,
                   uint8_t /*laneCount*/, uint16_t /*wrGpio*/, uint16_t /*dcGpio*/,
                   size_t bufferBytes, bool wantSecondBuffer,
                   uint8_t /*clockMultiplier*/) {
    if (bufferBytes == 0) return false;   // refuse before allocating, as the RMT seam does
    return hostBus(h.impl)->init(bufferBytes, wantSecondBuffer);
}
uint8_t* i80Ws2812Buffer(const I80Ws2812Handle& h, uint8_t buffer) {
    return h.impl ? static_cast<HostBus*>(h.impl)->buffer(buffer) : nullptr;
}
size_t i80Ws2812BufferCapacity(const I80Ws2812Handle& h) {
    return h.impl ? static_cast<HostBus*>(h.impl)->capacity : 0;
}
bool i80Ws2812Transmit(I80Ws2812Handle& h, uint8_t buffer, size_t bytes) {
    return h.impl && static_cast<HostBus*>(h.impl)->transmit(buffer, bytes);
}
// True rather than false: the driver reads false as an incomplete previous frame and holds the next back, stalling a bus that is never busy.
bool i80Ws2812Wait(I80Ws2812Handle& /*h*/, uint8_t /*buffer*/, uint32_t /*timeoutMs*/) { return true; }
uint32_t i80Ws2812LastTransmitUs(const I80Ws2812Handle& /*h*/) { return 0; }
void i80Ws2812Deinit(I80Ws2812Handle& h) { freeHostBus(h.impl); }
RmtLoopbackResult i80Ws2812Loopback(const uint16_t* /*dataPins*/, uint8_t /*laneCount*/,
                                    uint16_t /*wrGpio*/, uint16_t /*dcGpio*/,
                                    uint16_t /*rxGpio*/, const uint8_t* /*frame*/,
                                    size_t /*frameBytes*/, size_t /*dataBytes*/,
                                    uint8_t /*rowBits*/, uint8_t /*clockMultiplier*/) {
    return {};   // not supported off the S3
}

// Our own driver, on the same memory-backed bus as the family above; the ring path stays inert, so a driver that would stream on device runs whole-frame here.
bool moonI80Ws2812Init(MoonI80Ws2812Handle& h, const uint16_t* /*dataPins*/,
                       uint8_t /*laneCount*/, uint16_t /*wrGpio*/,
                       size_t bufferBytes, bool wantSecondBuffer,
                       uint8_t /*clockMultiplier*/) {
    if (bufferBytes == 0) return false;   // refuse before allocating, as the other seams do
    return hostBus(h.impl)->init(bufferBytes, wantSecondBuffer);
}
// Ring mode has no host equivalent, so it stays inert and a driver that would pick it on device runs whole-frame here.
bool moonI80Ws2812InitRing(MoonI80Ws2812Handle& /*h*/, const uint16_t* /*dataPins*/,
                           uint8_t /*laneCount*/, uint16_t /*wrGpio*/, size_t /*rowBytes*/,
                           uint32_t /*totalRows*/, uint32_t /*rowsPerBuf*/, uint8_t /*ringBufs*/,
                           uint8_t /*padUs*/, uint8_t /*clockMultiplier*/, MoonI80EncodeFn /*encode*/,
                           void* /*user*/) {
    return false;
}
bool moonI80Ws2812TransmitRing(MoonI80Ws2812Handle& /*h*/) { return false; }
void moonI80SetShiftClockDiv(uint8_t /*div*/) {}
bool moonI80Ws2812IsRing(const MoonI80Ws2812Handle& /*h*/) { return false; }
bool moonI80Ws2812InternalFits(size_t /*bytes*/) { return false; }
uint8_t* moonI80Ws2812Buffer(const MoonI80Ws2812Handle& h, uint8_t buffer) {
    return h.impl ? static_cast<HostBus*>(h.impl)->buffer(buffer) : nullptr;
}
size_t moonI80Ws2812BufferCapacity(const MoonI80Ws2812Handle& h) {
    return h.impl ? static_cast<HostBus*>(h.impl)->capacity : 0;
}
size_t moonI80Ws2812HeapBytes(const MoonI80Ws2812Handle& h) {
    return h.impl ? moonI80Ws2812BufferCapacity(h) * (moonI80Ws2812Buffer(h, 1) ? 2 : 1) : 0;
}
bool moonI80Ws2812Transmit(MoonI80Ws2812Handle& h, uint8_t buffer, size_t bytes) {
    return h.impl && static_cast<HostBus*>(h.impl)->transmit(buffer, bytes);
}
bool moonI80Ws2812Wait(MoonI80Ws2812Handle& /*h*/, uint8_t /*buffer*/, uint32_t /*timeoutMs*/) { return true; }
uint32_t moonI80Ws2812LastTransmitUs(const MoonI80Ws2812Handle& /*h*/) { return 0; }
uint32_t moonI80Ws2812FrameUs(const MoonI80Ws2812Handle& /*h*/) { return 0; }
MoonI80RingStats moonI80Ws2812RingStats(const MoonI80Ws2812Handle& /*h*/) { return {}; }
void moonI80Ws2812Deinit(MoonI80Ws2812Handle& h) { freeHostBus(h.impl); }
RmtLoopbackResult moonI80Ws2812Loopback(const uint16_t* /*dataPins*/, uint8_t /*laneCount*/,
                                        uint16_t /*wrGpio*/,
                                        uint16_t /*rxGpio*/, const uint8_t* /*frame*/,
                                        size_t /*frameBytes*/, size_t /*dataBytes*/,
                                        uint8_t /*rowBits*/, uint8_t /*clockMultiplier*/,
                                        uint32_t /*ringRows*/, uint32_t /*ringBufs*/,
                                        bool /*useRing*/) {
    return {};   // not supported off LCD_CAM
}

// The same memory-backed bus again: no silicon here, but the driver runs and its sizing is pinned by tests.
bool parlioWs2812Init(ParlioWs2812Handle& h, const uint16_t* /*dataPins*/,
                      uint8_t /*laneCount*/, uint32_t /*pclkHz*/, size_t bufferBytes,
                      bool wantSecondBuffer) {
    if (bufferBytes == 0) return false;   // refuse before allocating, as the other seams do
    return hostBus(h.impl)->init(bufferBytes, wantSecondBuffer);
}
uint8_t* parlioWs2812Buffer(const ParlioWs2812Handle& h, uint8_t buffer) {
    return h.impl ? static_cast<HostBus*>(h.impl)->buffer(buffer) : nullptr;
}
size_t parlioWs2812BufferCapacity(const ParlioWs2812Handle& h) {
    return h.impl ? static_cast<HostBus*>(h.impl)->capacity : 0;
}
// The bus is ordinary memory here, so there is no transfer ceiling to declare and zero is the contract for no bound.
size_t parlioMaxTransferBytes() { return 0; }
bool parlioWs2812Transmit(ParlioWs2812Handle& h, uint8_t buffer, size_t bytes) {
    return h.impl && static_cast<HostBus*>(h.impl)->transmit(buffer, bytes);
}
bool parlioWs2812Wait(ParlioWs2812Handle& /*h*/, uint8_t /*buffer*/, uint32_t /*timeoutMs*/) { return true; }
uint32_t parlioWs2812LastTransmitUs(const ParlioWs2812Handle& /*h*/) { return 0; }
void parlioWs2812Deinit(ParlioWs2812Handle& h) { freeHostBus(h.impl); }

// The SPI bus on the same memory-backed bus: no silicon, but the driver runs and its sizing is pinned by tests. The host offers two SPI hosts, as an ESP32 does, so a driver past them fails as it would there.
namespace {
constexpr uint8_t kHostSpiHosts = 2;
uint8_t g_spiHostsOpen = 0;   // the LED buses open on a host
uint8_t g_spiHostsHeld = 0;   // the hosts a test holds for another user
}  // namespace

void setTestSpiHostsHeld(uint8_t hosts) { g_spiHostsHeld = hosts; }

bool spiWs2812Init(SpiWs2812Handle& h, const uint16_t* /*dataPins*/, uint8_t laneCount, uint32_t /*clockHz*/,
                   size_t bufferBytes, bool wantSecondBuffer) {
    if (bufferBytes == 0 || !spiLanesFit(laneCount)) return false;
    if (!h.impl && g_spiHostsOpen + g_spiHostsHeld >= kHostSpiHosts) return false;   // every host taken
    if (!h.impl) g_spiHostsOpen++;
    return hostBus(h.impl)->init(bufferBytes, wantSecondBuffer);
}
uint8_t* spiWs2812Buffer(const SpiWs2812Handle& h, uint8_t buffer) {
    return h.impl ? static_cast<HostBus*>(h.impl)->buffer(buffer) : nullptr;
}
size_t spiWs2812BufferCapacity(const SpiWs2812Handle& h) {
    return h.impl ? static_cast<HostBus*>(h.impl)->capacity : 0;
}
size_t spiMaxTransferBytes() { return 0; }   // ordinary memory: no ceiling
bool spiWs2812Transmit(SpiWs2812Handle& h, uint8_t buffer, size_t bytes) {
    return h.impl && static_cast<HostBus*>(h.impl)->transmit(buffer, bytes);
}
bool spiWs2812Wait(SpiWs2812Handle& /*h*/, uint8_t /*buffer*/, uint32_t /*timeoutMs*/) { return true; }
uint32_t spiWs2812LastTransmitUs(const SpiWs2812Handle& /*h*/) { return 0; }
void spiWs2812Deinit(SpiWs2812Handle& h) {
    if (h.impl) g_spiHostsOpen--;
    freeHostBus(h.impl);
}

// The GPIO-DMA bus on the same memory-backed bus: one buffer, as the Teensy's.
bool gpioDmaWs2812Init(GpioDmaWs2812Handle& h, const uint16_t* /*dataPins*/, uint8_t /*laneCount*/,
                       size_t bufferBytes) {
    if (bufferBytes == 0) return false;
    return hostBus(h.impl)->init(bufferBytes, false);
}
uint8_t* gpioDmaWs2812Buffer(const GpioDmaWs2812Handle& h) {
    return h.impl ? static_cast<HostBus*>(h.impl)->buffer(0) : nullptr;
}
size_t gpioDmaWs2812BufferCapacity(const GpioDmaWs2812Handle& h) {
    return h.impl ? static_cast<HostBus*>(h.impl)->capacity : 0;
}
size_t gpioDmaWs2812HeapBytes(const GpioDmaWs2812Handle& h) { return gpioDmaWs2812BufferCapacity(h); }
bool gpioDmaWs2812Transmit(GpioDmaWs2812Handle& h, size_t bytes, uint32_t /*waitMs*/) {
    return h.impl && static_cast<HostBus*>(h.impl)->transmit(0, bytes);
}
uint32_t gpioDmaWs2812LastTransmitUs(const GpioDmaWs2812Handle& /*h*/) { return 0; }
void gpioDmaWs2812Deinit(GpioDmaWs2812Handle& h) { freeHostBus(h.impl); }
RmtLoopbackResult gpioDmaWs2812Loopback(const uint16_t* /*dataPins*/, uint8_t /*laneCount*/,
                                        uint16_t /*rxGpio*/, const uint8_t* /*frame*/,
                                        size_t /*frameBytes*/, size_t /*dataBytes*/,
                                        uint8_t /*rowBits*/) {
    return {};   // no wire on a host
}

// No panel on a host: the init refuses, as on a chip without the silicon. setTestHub75 opens the port for a test, which reads the bit planes the driver packs into a frame sized as the ESP32 port sizes it.
namespace {
bool hub75TestOpen_ = false;
bool hub75TestParlio_ = false;
uint32_t hub75TestRefreshHz_ = 0;
bool hub75TestStartFails_ = false;
Hub75TestPort hub75TestPort_;
std::vector<uint8_t> hub75TestFrame_;
}  // namespace
const char* hub75LastError() { return hub75TestOpen_ ? nullptr : "HUB75 needs an ESP32-S3, P4 or S31"; }
bool hub75BackendAvailable(Hub75Backend backend, size_t frameBytes) {
    if (backend == Hub75Backend::Pio) return hub75PioAvailable();   // the Pi 5's PIO answers through its own seam
    if (backend == Hub75Backend::Gpio) return hub75GpioAvailable();   // the Pi 3/4's GPIO likewise
    hub75TestPort_.offeredBytes = frameBytes;
    return hub75TestOpen_ && (backend == Hub75Backend::LcdCam || hub75TestParlio_);
}
size_t hub75DescriptorBytes(Hub75Backend backend) { return backend == Hub75Backend::LcdCam ? 12 : 0; }   // the S3's item size, as the ESP32 port prices it
bool hub75Init(Hub75Handle& /*h*/, Hub75Backend backend, const Hub75Pins& pins, const Hub75Geometry& geometry) {
    hub75TestPort_.backend = backend;
    hub75TestPort_.pins = pins;
    hub75TestPort_.bitDepth = geometry.bitDepth;
    hub75TestPort_.transitionBit = geometry.transitionBit;
    hub75TestFrame_.clear();   // closed first, as the ESP32 port deinits first, so a refused re-init leaves no frame behind
    if (!hub75TestOpen_) return false;
    Hub75Geometry geo = geometry;
    if (backend != Hub75Backend::LcdCam) geo.transitionBit = 0;   // as the ESP32 port: only LCD_CAM repeats planes
    if (geo.bitDepth > hub75MaxBitDepth(backend) || !geo.valid()) return false;   // the ESP32 port's refusal, so a test reaches it
    hub75TestFrame_.assign(geo.frameBytes(), 0);
    return true;
}
uint8_t* hub75Buffer(const Hub75Handle& /*h*/) MM_NONBLOCKING {
    return hub75TestFrame_.empty() ? nullptr : hub75TestFrame_.data();
}
void hub75Commit(Hub75Handle& /*h*/) MM_NONBLOCKING {}
bool hub75Start(Hub75Handle& /*h*/) { return !hub75TestFrame_.empty() && !hub75TestStartFails_; }
uint32_t hub75RefreshHz(const Hub75Handle& /*h*/) MM_NONBLOCKING { return hub75TestFrame_.empty() ? 0 : hub75TestRefreshHz_; }
const char* hub75Backend(const Hub75Handle& /*h*/) {
    return hub75TestFrame_.empty() ? nullptr : hub75BackendLabel(hub75TestPort_.backend);
}
void hub75Deinit(Hub75Handle& /*h*/) {
    hub75TestPort_.deinits++;
    hub75TestFrame_.clear();
}
void setTestHub75(bool on, bool parlio) {
    hub75TestOpen_ = on;
    hub75TestParlio_ = parlio;
    hub75TestRefreshHz_ = 0;
    hub75TestStartFails_ = false;
    hub75TestPort_ = Hub75TestPort{};
    hub75TestFrame_.clear();
}
void setTestHub75RefreshHz(uint32_t hz) { hub75TestRefreshHz_ = hz; }
void setTestHub75StartFails(bool fails) { hub75TestStartFails_ = fails; }
const Hub75TestPort& hub75TestPort() { return hub75TestPort_; }
const uint8_t* hub75TestFrame(size_t* bytes) {
    if (bytes) *bytes = hub75TestFrame_.size();
    return hub75TestFrame_.empty() ? nullptr : hub75TestFrame_.data();
}
RmtLoopbackResult parlioWs2812Loopback(const uint16_t* /*dataPins*/, uint8_t /*laneCount*/,
                                       uint16_t /*rxGpio*/, const uint8_t* /*frame*/,
                                       size_t /*frameBytes*/, size_t /*dataBytes*/,
                                       uint8_t /*rowBits*/) {
    return {};   // not supported off the P4
}

// The codec and capture live in their own file: the codec succeeds with nothing to bring up, and the microphone reads the system capture device.

// No wires here, so the bus is state alone: open, closed and its generation behave as on a board, and a scan finds what a test injected.
namespace {
bool testI2cOpen_ = false;
uint16_t testI2cSda_ = 0, testI2cScl_ = 0;
std::atomic<uint32_t> testI2cGeneration_{0};
uint8_t testI2cDevices_[16] = {};
size_t testI2cDeviceCount_ = 0;
}  // namespace
void setTestI2cDevices(const uint8_t* addrs, size_t n) {
    testI2cDeviceCount_ = addrs ? std::min(n, sizeof(testI2cDevices_)) : 0;
    for (size_t i = 0; i < testI2cDeviceCount_; i++) testI2cDevices_[i] = addrs[i];
}
bool i2cBusOpen(uint16_t sda, uint16_t scl) {
    if (testI2cOpen_ && sda == testI2cSda_ && scl == testI2cScl_) return true;
    i2cBusClose();
    testI2cOpen_ = true; testI2cSda_ = sda; testI2cScl_ = scl;
    testI2cGeneration_.fetch_add(1, std::memory_order_relaxed);
    return true;
}
void i2cBusClose() {
    if (!testI2cOpen_) return;
    testI2cOpen_ = false;
    testI2cGeneration_.fetch_add(1, std::memory_order_relaxed);
}
bool i2cBusReady() MM_NONBLOCKING { return testI2cOpen_; }
uint32_t i2cBusGeneration() MM_NONBLOCKING { return testI2cGeneration_.load(std::memory_order_relaxed); }
size_t i2cScan(uint8_t* out, size_t maxOut) {
    if (!testI2cOpen_) return kI2cBusUnavailable;
    if (!out) return 0;
    const size_t n = std::min(testI2cDeviceCount_, maxOut);
    for (size_t i = 0; i < n; i++) out[i] = testI2cDevices_[i];
    return n;
}

// No receiver or pins here, so the seam is a no-op and reads come from what a test injected. The button logic is ordinary code, leaving only the electrical half for the bench.
namespace {
// A flat table rather than a map: a pin number IS the index, there are at most 48 of them, and this allocates nothing.
constexpr uint8_t kMaxGpio = 48;
bool g_gpioLevel[kMaxGpio] = {};
}

bool gpioInputBegin(uint8_t gpio, GpioPull pull) {
    if (gpio >= kMaxGpio) return false;
    // The PULL sets the resting level as on a board: pull-up idles HIGH, pull-down LOW. Otherwise an active-low button reads as HELD. A test wanting another level calls setTestGpioLevel after.
    g_gpioLevel[gpio] = (pull == GpioPull::Up);
    return true;
}

bool gpioRead(uint8_t gpio) { return gpio < kMaxGpio && g_gpioLevel[gpio]; }

bool gpioWrite(uint8_t gpio, bool high) {
    // A write is observable through gpioRead, so a test can drive a pin and read back what a module put there (a relay enable, MoonLive's write-then-read hello world).
    if (gpio >= kMaxGpio) return false;
    g_gpioLevel[gpio] = high;
    return true;
}

void setTestGpioLevel(uint8_t gpio, bool level) { if (gpio < kMaxGpio) g_gpioLevel[gpio] = level; }
void clearTestGpioLevel() { for (bool& b : g_gpioLevel) b = false; }

// --- ADC ---
// The host has no converter, so a read reports what a test injected, as with the GPIO level. That pins a pedal's mapping, min/max/invert and smoothing on the host.
namespace {
uint16_t g_adcValue[kMaxGpio] = {};
// Millivolts are injected SEPARATELY from the raw count. The chip's eFuse curve relates them on a board, and deriving one here would pass against a relation hardware lacks.
uint16_t g_adcMv[kMaxGpio] = {};
}

bool adcRead(uint8_t gpio, uint16_t& raw) {
    if (gpio >= kMaxGpio) return false;
    raw = g_adcValue[gpio];
    return true;
}

// The ESP32's 12-bit full scale, so a mapping verified against 4095 on the host behaves the same on a device.
uint16_t adcMaxCount() { return 4095; }

void setTestAdcValue(uint8_t gpio, uint16_t raw) { if (gpio < kMaxGpio) g_adcValue[gpio] = raw; }
void clearTestAdcValue() { for (uint16_t& v : g_adcValue) v = 0; for (uint16_t& v : g_adcMv) v = 0; }

bool adcReadMv(uint8_t gpio, uint16_t& mv) {
    if (gpio >= kMaxGpio) return false;
    mv = g_adcMv[gpio];
    return true;
}

void setTestAdcMv(uint8_t gpio, uint16_t mv) { if (gpio < kMaxGpio) g_adcMv[gpio] = mv; }

bool irRead(uint16_t /*pin*/, uint32_t& /*codeOut*/) { return false; }
void irStop() {}   // no IR hardware on host
bool irChannelReady(uint16_t /*pin*/) { return true; }   // no channel to fail on host
bool g_irBlockedForTest = false;
bool irBlockedByLedRefill() MM_NONBLOCKING { return g_irBlockedForTest; }   // no RMT refill on the host: a test sets it
void setTestIrBlockedByLedRefill(bool blocked) { g_irBlockedForTest = blocked; }

// A desk on the computer reaches the MIDI service through the browser, so the USB host here is a test desk only.
namespace {
struct TestUsbDesk {
    bool attached = false;
    bool owned = false;   ///< one owner at a time, as on a board
    std::vector<std::array<uint8_t, 4>> in, out;
} g_usbDesk;
}  // namespace
bool usbMidiBegin() {
    if (!g_usbDesk.attached || g_usbDesk.owned) return false;
    g_usbDesk.owned = true;
    return true;
}
void usbMidiEnd() { g_usbDesk.owned = false; }
bool usbMidiConnected() { return g_usbDesk.attached; }
size_t usbMidiRead(uint8_t (*packets)[4], size_t max) {
    size_t n = 0;
    for (; n < max && n < g_usbDesk.in.size(); n++) std::memcpy(packets[n], g_usbDesk.in[n].data(), 4);
    g_usbDesk.in.erase(g_usbDesk.in.begin(), g_usbDesk.in.begin() + static_cast<long>(n));
    return n;
}
bool usbMidiWrite(const uint8_t (*packets)[4], size_t count) {
    if (!g_usbDesk.attached) return false;
    for (size_t i = 0; i < count; i++) g_usbDesk.out.push_back({packets[i][0], packets[i][1], packets[i][2], packets[i][3]});
    return true;
}
void setTestUsbMidiDesk(bool attached) { g_usbDesk = TestUsbDesk{}; g_usbDesk.attached = attached; }
void injectTestUsbMidi(const uint8_t (*packets)[4], size_t count) {
    for (size_t i = 0; i < count; i++) g_usbDesk.in.push_back({packets[i][0], packets[i][1], packets[i][2], packets[i][3]});
}
size_t takeTestUsbMidiSent(uint8_t (*packets)[4], size_t max) {
    size_t n = 0;
    for (; n < max && n < g_usbDesk.out.size(); n++) std::memcpy(packets[n], g_usbDesk.out[n].data(), 4);
    g_usbDesk.out.erase(g_usbDesk.out.begin(), g_usbDesk.out.begin() + static_cast<long>(n));
    return n;
}

// No grabber on the computer, so USB video here is a stand-in that the capture tests drive. The test thread and the capture task share it, so what both touch is atomic.
namespace {
struct TestGrabber {
    std::vector<VideoCaptureFormat> formats;   ///< written by a test while no capture runs
    std::atomic<uint32_t> generation{0};
    std::atomic<bool> attached{false};
    uint16_t openW = 0, openH = 0;   ///< the mode videoCaptureInit settled on, before the task starts
    uint8_t openFps = 0;             ///< and the rate it delivers at
    std::atomic<uint8_t> r{0}, g{0}, b{0};   ///< what a decode writes into every pixel
    std::atomic<bool> decodeFails{false};
    std::atomic<bool> open{false};
    std::atomic<uint32_t> decoded{0}, failed{0};
    std::vector<uint8_t> frame;   ///< the synthesized source, rebuilt only when its size or color moves
    uint8_t frameRgb[3] = {};
    const char* fault = nullptr;   ///< which step refused the last open, or null where none has
} g_grabber;
// How far `have` is from `want`, so the nearest advertised mode can be picked without <cstdlib>.
long apart(long have, long want) { return have > want ? have - want : want - have; }
}  // namespace

// 0 while nothing is attached, as a device reports no list; the counter itself only grows.
uint32_t videoCaptureFormatGeneration() MM_NONBLOCKING { return g_grabber.attached.load() ? g_grabber.generation.load() : 0; }

bool videoCaptureInit(VideoCaptureHandle& h, uint16_t width, uint16_t height, uint8_t fps) {
    // One owner at a time, as a device is claimed once.
    if (g_grabber.formats.empty()) { g_grabber.fault = "no grabber attached"; return false; }
    if (g_grabber.open) { g_grabber.fault = "a capture is already open"; return false; }
    g_grabber.fault = nullptr;   // this open answers for itself
    // The nearest advertised mode by area then by rate, as a grabber settles a request it cannot meet.
    const VideoCaptureFormat* best = &g_grabber.formats.front();
    long bestCost = std::numeric_limits<long>::max();
    for (const VideoCaptureFormat& f : g_grabber.formats) {
        const long cost = apart(long(f.width) * f.height, long(width) * height) + apart(f.fps, fps);
        if (cost < bestCost) { best = &f; bestCost = cost; }
    }
    g_grabber.openW = best->width;
    g_grabber.openH = best->height;
    g_grabber.openFps = best->fps;
    g_grabber.decoded = 0;
    g_grabber.failed = 0;
    g_grabber.open = true;
    h.impl = &g_grabber;
    return true;
}

bool videoCaptureAwaitFrame(VideoCaptureHandle& h, uint32_t timeoutMs) {
    if (!h.impl || !g_grabber.open) return false;
    // A frame every period of the mode's rate; a period longer than the wait answers no frame yet.
    const uint32_t period = g_grabber.openFps ? 1000u / g_grabber.openFps : 33u;
    std::this_thread::sleep_for(std::chrono::milliseconds(period < timeoutMs ? period : timeoutMs));
    return period <= timeoutMs;
}

bool videoCaptureDecodeInto(VideoCaptureHandle& h, uint8_t* dst, uint16_t maxWidth, uint16_t maxHeight,
                            uint16_t& outWidth, uint16_t& outHeight, uint8_t floor) {
    if (!h.impl || !g_grabber.open) return false;
    if (g_grabber.decodeFails) { g_grabber.failed++; return false; }
    if (!maxWidth || !maxHeight) { g_grabber.failed++; return false; }
    // A frame at the mode the device opened, averaged onto the whole picture. It runs the same code the device backend does, so the host proves that path rather than a shortcut past it.
    const uint16_t w = g_grabber.openW, hh = g_grabber.openH;
    const uint8_t rgb[3] = {g_grabber.r, g_grabber.g, g_grabber.b};
    const size_t need = static_cast<size_t>(w) * hh * 3;
    if (g_grabber.frame.size() != need || std::memcmp(g_grabber.frameRgb, rgb, 3) != 0) {
        g_grabber.frame.resize(need);
        for (size_t i = 0; i < need; i += 3) std::memcpy(g_grabber.frame.data() + i, rgb, 3);
        std::memcpy(g_grabber.frameRgb, rgb, 3);
    }
    usbvideo::areaAverage(g_grabber.frame.data(), static_cast<size_t>(w) * 3, w, hh,
                          Sink{dst, maxWidth, maxHeight, floor});
    outWidth = maxWidth;
    outHeight = maxHeight;
    g_grabber.decoded++;
    return true;
}

const char* videoCaptureFault() MM_NONBLOCKING { return g_grabber.fault; }

bool videoCaptureSettling() MM_NONBLOCKING { return false; }   // the stand-in tears down inside the call

void videoCaptureDeinit(VideoCaptureHandle& h) {
    if (h.impl == &g_grabber) g_grabber.open = false;   // only the owning handle closes it
    h.impl = nullptr;
}

void videoCaptureShutdown() {}   // the stand-in installs nothing

VideoCaptureStats videoCaptureStats() MM_NONBLOCKING {
    VideoCaptureStats s;
    s.decoded = g_grabber.decoded.load();
    s.failed = g_grabber.failed.load();
    if (g_grabber.open.load()) s.stream = {g_grabber.openW, g_grabber.openH, g_grabber.openFps};   // set before open, which publishes it
    return s;
}

void setTestVideoCaptureFormats(const VideoCaptureFormat* formats, size_t count) {
    g_grabber.formats.assign(formats, formats + count);
    g_grabber.generation++;   // a device enumerating or leaving, as the bus reports it
    g_grabber.attached = count != 0;
    if (!count) g_grabber.open = false;   // an unplug ends the stream
}

void setTestVideoCaptureColor(uint8_t r, uint8_t g, uint8_t b) {
    g_grabber.r = r;
    g_grabber.g = g;
    g_grabber.b = b;
}

void setTestVideoCaptureDecodeFails(bool fail) { g_grabber.decodeFails = fail; }


// Video output, resolved on demand and never linked: @xref{the-video-runtimes-structures-are-transcribed-not-included|why the declarations below must not be tidied}.
namespace {

using NdiSendInstance = void*;

// Processing.NDI.structs.h, NDIlib_video_frame_v2_t, verbatim field order.
struct NdiVideoFrameV2 {
    int         xres, yres;
    int         FourCC;                 // NDIlib_FourCC_video_type_e, an int-sized enum
    int         frame_rate_N, frame_rate_D;
    float       picture_aspect_ratio;
    int         frame_format_type;      // NDIlib_frame_format_type_e
    int64_t     timecode;
    uint8_t*    p_data;
    union { int line_stride_in_bytes; int data_size_in_bytes; };
    const char* p_metadata;
    int64_t     timestamp;
};

// Processing.NDI.Send.h, NDIlib_send_create_t, verbatim field order.
struct NdiSendCreate {
    const char* p_ndi_name;
    const char* p_groups;
    bool        clock_video, clock_audio;
};

// NDI_LIB_FOURCC('B','G','R','X'), X, not A: MoonLight has no alpha to send, and an ignored alpha channel is exactly what the X variants mean. Little-endian packing, as the macro builds it.
constexpr int kFourCCBgrx = 'B' | ('G' << 8) | ('R' << 16) | (static_cast<int>('X') << 24);
constexpr int kFrameFormatProgressive = 1;   // NDIlib_frame_format_type_progressive

using NdiInitFn       = bool (*)();
using NdiDestroyFn    = void (*)();
using NdiSendCreateFn = NdiSendInstance (*)(const NdiSendCreate*);
using NdiSendVideoFn  = void (*)(NdiSendInstance, const NdiVideoFrameV2*);
using NdiSendDestroyFn= void (*)(NdiSendInstance);

NdiInitFn        ndiInit_        = nullptr;
NdiDestroyFn     ndiDestroy_     = nullptr;
NdiSendCreateFn  ndiSendCreate_  = nullptr;
NdiSendVideoFn   ndiSendVideo_   = nullptr;
NdiSendDestroyFn ndiSendDestroy_ = nullptr;

// Test capture (platform.h § NDI test seam). Recording is OFF unless a test turns it on, so a host build with a real runtime behaves exactly as it would in production.
struct NdiCapturedFrame { uint16_t w, h; uint8_t fps; std::vector<uint8_t> rgb; };
NdiTestMode                  ndiTestMode_ = NdiTestMode::Off;
std::vector<NdiCapturedFrame> ndiCaptured_;
std::string                  ndiCapturedName_;

void*           ndiLib_    = nullptr;
NdiSendInstance ndiSender_ = nullptr;
std::string     ndiName_;                 // owned: NDIlib_send_create_t holds the pointer, not a copy
std::vector<uint8_t> ndiFrame_;           // BGRX staging, resized only on a geometry change

/// The runtime's file name per platform, tried in order and resolved through the search path the vendor's installer sets.
const char* const kNdiLibNames[] = {
#if defined(_WIN32)
    "Processing.NDI.Lib.x64.dll", "Processing.NDI.Lib.x86.dll",
#elif defined(__APPLE__)
    // NDI Tools for macOS bundles the runtime INSIDE its apps, so a plain name resolves nothing. Bundle paths are tried by name: `libndi_advanced` ships with NDI Tools, `libndi` with Resolume.
    "libndi.dylib", "/usr/local/lib/libndi.dylib", "/opt/homebrew/lib/libndi.dylib",
    "/Applications/NDI Video Monitor.app/Contents/Frameworks/libndi_advanced.dylib",
    "/Applications/NDI Studio Monitor.app/Contents/Frameworks/libndi_advanced.dylib",
    "/Applications/NDI Discovery.app/Contents/Frameworks/libndi_advanced.dylib",
    "/Applications/Resolume Arena/libndi.dylib",
    "/Applications/Resolume Avenue/libndi.dylib",
#else
    "libndi.so.5", "libndi.so.6", "libndi.so",
#endif
};

bool ndiLoad() {
    if (ndiSendVideo_) return true;      // already resolved
    if (!ndiLib_) {
        for (const char* name : kNdiLibNames) {
#if defined(_WIN32)
            ndiLib_ = reinterpret_cast<void*>(::LoadLibraryA(name));
#else
            ndiLib_ = ::dlopen(name, RTLD_LAZY | RTLD_LOCAL);
#endif
            if (ndiLib_) break;
        }
    }
    if (!ndiLib_) return false;
    auto sym = [](void* m, const char* n) -> void* {
#if defined(_WIN32)
        return reinterpret_cast<void*>(::GetProcAddress(static_cast<HMODULE>(m), n));
#else
        return ::dlsym(m, n);
#endif
    };
    ndiInit_         = reinterpret_cast<NdiInitFn>(sym(ndiLib_, "NDIlib_initialize"));
    ndiDestroy_      = reinterpret_cast<NdiDestroyFn>(sym(ndiLib_, "NDIlib_destroy"));
    ndiSendCreate_   = reinterpret_cast<NdiSendCreateFn>(sym(ndiLib_, "NDIlib_send_create"));
    ndiSendVideo_    = reinterpret_cast<NdiSendVideoFn>(sym(ndiLib_, "NDIlib_send_send_video_v2"));
    ndiSendDestroy_  = reinterpret_cast<NdiSendDestroyFn>(sym(ndiLib_, "NDIlib_send_destroy"));
    if (!ndiInit_ || !ndiSendCreate_ || !ndiSendVideo_ || !ndiSendDestroy_) {
        ndiSendVideo_ = nullptr;         // treat a partial resolve as absent
        return false;
    }
    // NDIlib_initialize returns false when the CPU is unsupported, a real "cannot use it" that must not read as "installed and working".
    if (!ndiInit_()) { ndiSendVideo_ = nullptr; return false; }
    // NDIlib_destroy pairs with NDIlib_initialize at process exit, as a sender may reopen in the same run; only with none open, since a reboot exits with the render thread still sending.
    std::atexit([]() { if (ndiDestroy_ && !ndiSender_) ndiDestroy_(); });
    return true;
}

}  // namespace

bool ndiAvailable() {
    if (ndiTestMode_ == NdiTestMode::ForceAvailable) return true;
    if (ndiTestMode_ == NdiTestMode::ForceMissing) return false;
    return ndiLoad();
}

bool ndiSenderOpen(const char* name) {
    if (ndiTestMode_ == NdiTestMode::ForceMissing) return false;
    if (ndiTestMode_ == NdiTestMode::ForceAvailable) { ndiCapturedName_ = (name && name[0]) ? name : "MoonLight"; return true; }
    if (!ndiLoad()) return false;
    ndiSenderClose();
    ndiName_ = (name && name[0]) ? name : "MoonLight";
    NdiSendCreate create{};
    create.p_ndi_name = ndiName_.c_str();   // the string must outlive the sender, hence ndiName_
    create.p_groups   = nullptr;
    // FALSE deliberately: clock_video makes send_send_video_v2 BLOCK to pace the caller, and this is called from the render thread which must never block. The driver already rate-limits to its fps control, so the pacing is ours to do.
    create.clock_video = false;
    create.clock_audio = false;             // no audio is sent
    ndiSender_ = ndiSendCreate_(&create);
    return ndiSender_ != nullptr;
}

void ndiSenderClose() {
    if (ndiTestMode_ != NdiTestMode::Off) { ndiCapturedName_.clear(); return; }
    if (ndiSender_) { ndiSendDestroy_(ndiSender_); ndiSender_ = nullptr; }
    ndiFrame_.clear();
    ndiFrame_.shrink_to_fit();
}

bool ndiSendFrame(const uint8_t* rgb, uint16_t w, uint16_t h, uint8_t fps) {
    if (!rgb || w == 0 || h == 0) return false;
    if (ndiTestMode_ == NdiTestMode::ForceAvailable) {
        // Record what the driver produced, tight RGB, exactly as handed over.
        NdiCapturedFrame f{w, h, fps, {}};
        f.rgb.assign(rgb, rgb + static_cast<size_t>(w) * h * 3);
        ndiCaptured_.push_back(std::move(f));
        return true;
    }
    if (!ndiSender_) return false;
    const size_t pixels = static_cast<size_t>(w) * h;
    ndiFrame_.resize(pixels * 4);           // no-op once warm; the only allocation, never per frame
    // RGB -> BGRX. The 4th byte is the ignored X, written once as 0xFF so a receiver that reads it as alpha sees opaque rather than transparent.
    for (size_t i = 0; i < pixels; ++i) {
        ndiFrame_[i * 4 + 0] = rgb[i * 3 + 2];
        ndiFrame_[i * 4 + 1] = rgb[i * 3 + 1];
        ndiFrame_[i * 4 + 2] = rgb[i * 3 + 0];
        ndiFrame_[i * 4 + 3] = 0xFF;
    }
    NdiVideoFrameV2 f{};
    f.xres = w;
    f.yres = h;
    f.FourCC = kFourCCBgrx;
    f.frame_rate_N = fps ? fps : 30;
    f.frame_rate_D = 1;
    f.picture_aspect_ratio = 0.0f;          // 0 = square pixels, which a light grid has
    f.frame_format_type = kFrameFormatProgressive;
    f.timecode = INT64_MAX;                 // NDIlib_send_timecode_synthesize: let NDI stamp it
    f.p_data = ndiFrame_.data();
    f.line_stride_in_bytes = static_cast<int>(w) * 4;
    ndiSendVideo_(ndiSender_, &f);          // synchronous, and clocked by clock_video above
    return true;
}

void setTestNdiMode(NdiTestMode mode) {
    ndiTestMode_ = mode;
    if (mode != NdiTestMode::ForceAvailable) { ndiCaptured_.clear(); ndiCapturedName_.clear(); }
}
size_t ndiTestFrameCount() { return ndiCaptured_.size(); }
uint16_t ndiTestFrameWidth(size_t i)  { return i < ndiCaptured_.size() ? ndiCaptured_[i].w : 0; }
uint16_t ndiTestFrameHeight(size_t i) { return i < ndiCaptured_.size() ? ndiCaptured_[i].h : 0; }
uint8_t  ndiTestFrameFps(size_t i)    { return i < ndiCaptured_.size() ? ndiCaptured_[i].fps : 0; }
const uint8_t* ndiTestFrameData(size_t i) {
    return i < ndiCaptured_.size() ? ndiCaptured_[i].rgb.data() : nullptr;
}
const char* ndiTestSenderName() { return ndiCapturedName_.c_str(); }
void ndiTestClearFrames() { ndiCaptured_.clear(); }


// The stream encoder: one spawned process with piped input. A writer thread does the blocking writes while callers enqueue whole frames, and a test seam mirrors the video one. @xref{the-stream-encoder|why}.

namespace {
// Lifecycle calls come only from the render task and need no lock. encoderWrite and the writer thread share encMutex_, which guards only the queue and flags, never a blocking write.
std::mutex encMutex_;
std::condition_variable encCv_;
// A fixed ring of REUSED frame slots, whole frames only, so enqueue never heap-allocates after the first lap. Three slots absorb a burst, and the newest is dropped past that.
constexpr size_t kEncQueueMax = 3;
std::vector<uint8_t> encSlots_[kEncQueueMax];
size_t encHead_ = 0;    // slot the writer consumes next
size_t encCount_ = 0;   // filled slots
std::thread encWriter_;
bool encWriterStop_ = false;
bool encWriterDead_ = false;                  // the writer saw EPIPE/error: the process is gone
EncoderTestMode encTestMode_ = EncoderTestMode::Off;
constexpr int kEncTestWriteNormal = 1;   // sentinel: record normally (real results are 0/-1/len)
int encTestWriteResult_ = kEncTestWriteNormal;
std::vector<std::vector<uint8_t>> encCaptured_;
std::string encCapturedArgs_;

#ifdef _WIN32
HANDLE encProcess_ = nullptr;
HANDLE encStdin_ = nullptr;
HANDLE encStdout_ = nullptr;
#else
pid_t encPid_ = -1;
int encStdin_ = -1;
int encStdout_ = -1;
int esWake_[2] = {-1, -1};   // the reader waits on this beside the encoder's output
#endif

// --- The elementary stream, which RTSP ships and HLS has no use for -------------------------
// ffmpeg writes Annex B to stdout when the encoder runs without an output directory, and this thread cuts it into whole access units.
std::thread esReader_;
std::atomic<bool> esStop_{false};   // written by the render thread, read by the reader
std::mutex esMutex_;
std::vector<uint8_t> esFrame_;      // the published access unit, read under esMutex_
uint32_t esFrameSeq_ = 0;           // rises per published frame, so a taker can tell one from the next
uint32_t esTakenSeq_ = 0;
uint32_t esPts90_ = 0;
bool esKeyframe_ = false;
uint8_t esFps_ = 30;                // the rate the pts is advanced at, from the running config
constexpr uint32_t kRtpVideoClockHz = 90000;   // the RTP video clock the timestamps count in
}  // namespace


// Stop the child and the writer without deadlock: TERM the child FIRST, since a blocked write() only unblocks reliably when the read side dies. Called only from the render task. @xref{the-stream-encoder|why}.
static void stopEncoderProcess() {
    if (encTestMode_ != EncoderTestMode::Off) return;
    {
        std::lock_guard<std::mutex> lk(encMutex_);
        encWriterStop_ = true;
        // The ring counters are NOT reset here, so a mid-write head slot stays occupied for a racing producer. encoderStart resets the ring under the lock after the join.
        encCv_.notify_all();
    }
    esStop_ = true;
#ifdef _WIN32
    if (encProcess_) TerminateProcess(encProcess_, 0);
    if (encWriter_.joinable()) encWriter_.join();
    // CancelIoEx, never a close, while the reader is parked in ReadFile: closing a handle under a blocked read is undefined, and the value can be recycled onto another object.
    if (encStdout_ && esReader_.joinable()) CancelIoEx(encStdout_, nullptr);
    if (esReader_.joinable()) esReader_.join();
    if (encStdout_) { CloseHandle(encStdout_); encStdout_ = nullptr; }
    if (encStdin_) { CloseHandle(encStdin_); encStdin_ = nullptr; }
    if (encProcess_) { WaitForSingleObject(encProcess_, 500); CloseHandle(encProcess_); encProcess_ = nullptr; }
#else
    if (encPid_ >= 0) ::kill(encPid_, SIGTERM);
    if (encWriter_.joinable()) encWriter_.join();
    // Wake the reader through its OWN pipe: a signalled child holds the write end until reaped, so waiting for EOF deadlocks the render thread.
    if (esWake_[1] >= 0) { const char b = 1; (void)!::write(esWake_[1], &b, 1); }
    if (esReader_.joinable()) esReader_.join();
    if (esWake_[0] >= 0) { ::close(esWake_[0]); esWake_[0] = -1; }
    if (esWake_[1] >= 0) { ::close(esWake_[1]); esWake_[1] = -1; }
    if (encStdout_ >= 0) { ::close(encStdout_); encStdout_ = -1; }
    if (encStdin_ >= 0) { ::close(encStdin_); encStdin_ = -1; }
    if (encPid_ >= 0) {
        for (int i = 0; i < 20; i++) {                   // ~200 ms of graceful exit
            if (::waitpid(encPid_, nullptr, WNOHANG) == encPid_) { encPid_ = -1; break; }
            ::usleep(10 * 1000);
        }
        if (encPid_ >= 0) { ::kill(encPid_, SIGKILL); ::waitpid(encPid_, nullptr, 0); encPid_ = -1; }
    }
#endif
}

// Cut `pending` into whole access units, keeping the tail still arriving: core owns where a frame begins, this owns the buffering.
static void publishAccessUnits(std::vector<uint8_t>& pending, uint32_t& frames) {
    std::vector<size_t> starts;
    mm::h264::findAccessUnits(pending.data(), pending.size(), &starts);
    if (starts.size() < 2) return;      // a frame is whole only once the next one has begun

    for (size_t i = 0; i + 1 < starts.size(); i++) {
        const size_t from = starts[i], to = starts[i + 1];
        std::lock_guard<std::mutex> lk(esMutex_);
        esFrame_.assign(pending.begin() + static_cast<long>(from),
                        pending.begin() + static_cast<long>(to));
        esPts90_ = static_cast<uint32_t>(static_cast<uint64_t>(frames) *
                                         kRtpVideoClockHz / (esFps_ ? esFps_ : 30));
        esKeyframe_ = mm::h264::hasKeyframe(pending.data() + from, to - from);
        esFrameSeq_++;
        frames++;
    }
    pending.erase(pending.begin(), pending.begin() + static_cast<long>(starts.back()));
}

// Spawn `argv` with its stdin piped from us, and its stdout too where `captureStdout` asks: that is the elementary stream RTSP ships. This half is pure process plumbing.
static bool spawnEncoderProcess(const char* const argv[], bool captureStdout = false) {
    stopEncoderProcess();
    if (encTestMode_ != EncoderTestMode::Off) {
        encCapturedArgs_.clear();
        for (const char* const* a = argv; *a; a++) {
            if (!encCapturedArgs_.empty()) encCapturedArgs_ += ' ';
            encCapturedArgs_ += *a;
        }
        return encTestMode_ == EncoderTestMode::Record;
    }
#ifdef _WIN32
    // Anonymous pipe, our end non-inheritable; ffmpeg resolved via PATH by CreateProcess.
    SECURITY_ATTRIBUTES sa{sizeof(sa), nullptr, TRUE};
    HANDLE readEnd = nullptr, writeEnd = nullptr;
    if (!CreatePipe(&readEnd, &writeEnd, &sa, 4 * 1024 * 1024)) return false;
    SetHandleInformation(writeEnd, HANDLE_FLAG_INHERIT, 0);
    HANDLE outRead = nullptr, outWrite = nullptr;
    if (captureStdout) {
        if (!CreatePipe(&outRead, &outWrite, &sa, 4 * 1024 * 1024)) {
            CloseHandle(readEnd); CloseHandle(writeEnd); return false;
        }
        SetHandleInformation(outRead, HANDLE_FLAG_INHERIT, 0);
    }
    // Quoted only where it needs to be: a bare `-` names ffmpeg's stdin and stdout, and quoting it hands the child a literal `"-"` it rejects. POSIX passes an array and never sees this.
    std::string cmd;
    for (const char* const* a = argv; *a; a++) {
        if (!cmd.empty()) cmd += ' ';
        const std::string arg(*a);
        const bool needsQuotes = arg.empty() ||
                                 arg.find_first_of(" \t\"") != std::string::npos;
        if (!needsQuotes) { cmd += arg; continue; }
        cmd += '"';
        for (const char c : arg) {
            if (c == '"') cmd += '\\';
            cmd += c;
        }
        cmd += '"';
    }
    STARTUPINFOA si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdInput = readEnd;
    si.hStdOutput = captureStdout ? outWrite : GetStdHandle(STD_OUTPUT_HANDLE);
    si.hStdError = GetStdHandle(STD_ERROR_HANDLE);
    PROCESS_INFORMATION pi{};
    const BOOL ok = CreateProcessA(nullptr, cmd.data(), nullptr, nullptr, TRUE,
                                   CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi);
    CloseHandle(readEnd);
    if (outWrite) CloseHandle(outWrite);       // the child holds it; ours would keep EOF away
    if (!ok) {
        CloseHandle(writeEnd);
        if (outRead) CloseHandle(outRead);
        return false;
    }
    CloseHandle(pi.hThread);
    encProcess_ = pi.hProcess;
    encStdin_ = writeEnd;
    encStdout_ = outRead;
#else
    // posix_spawn, not fork/exec: fork in a threaded process can deadlock on the allocator lock, and a plain exec leaks parent fds into the child. All but the dup2'd stdin are closed in the child. @xref{the-stream-encoder|why}.
    int fds[2];
    if (::pipe(fds) != 0) return false;
    int outFds[2] = {-1, -1};
    if (captureStdout && ::pipe(outFds) != 0) { ::close(fds[0]); ::close(fds[1]); return false; }
    posix_spawn_file_actions_t fa;
    posix_spawn_file_actions_init(&fa);
    posix_spawn_file_actions_adddup2(&fa, fds[0], 0);
    if (captureStdout) posix_spawn_file_actions_adddup2(&fa, outFds[1], 1);
    pid_t pid = -1;
    int rc;
#ifdef __APPLE__
    posix_spawnattr_t attr;
    posix_spawnattr_init(&attr);
    posix_spawnattr_setflags(&attr, POSIX_SPAWN_CLOEXEC_DEFAULT);
    rc = ::posix_spawnp(&pid, argv[0], &fa, &attr, const_cast<char* const*>(argv), environ);
    posix_spawnattr_destroy(&attr);
#else
#ifndef __ANDROID__   // a glibc extension Bionic lacks; an Android app has no encoder binary to spawn, so the spawn fails there regardless
    posix_spawn_file_actions_addclosefrom_np(&fa, 3);
#endif
    rc = ::posix_spawnp(&pid, argv[0], &fa, nullptr, const_cast<char* const*>(argv), environ);
#endif
    posix_spawn_file_actions_destroy(&fa);
    ::close(fds[0]);
    if (outFds[1] >= 0) ::close(outFds[1]);   // the child holds the write end; ours would keep EOF away
    if (rc != 0) {
        ::close(fds[1]);
        if (outFds[0] >= 0) ::close(outFds[0]);
        return false;
    }
    ::signal(SIGPIPE, SIG_IGN);             // a dead ffmpeg surfaces as EPIPE, not a signal
    // Ours close on exec, so a restart in place hands the encoder its EOF rather than this run's pipes.
    close_on_exec(fds[1]);
    if (outFds[0] >= 0) close_on_exec(outFds[0]);
    encPid_ = pid;
    encStdin_ = fds[1];
    encStdout_ = outFds[0];
#endif
    // The writer thread does the BLOCKING writes, so a stalled encoder costs dropped frames, never a stalled tick, torn frame or false death. @xref{the-stream-encoder|why}.
    {
        std::lock_guard<std::mutex> lk(encMutex_);   // producers may race this restart
        encWriterStop_ = false;
        encWriterDead_ = false;
        encHead_ = 0;
        encCount_ = 0;
    }
    encWriter_ = std::thread([] {
        for (;;) {
            const std::vector<uint8_t>* frame = nullptr;
            {
                std::unique_lock<std::mutex> lk(encMutex_);
                encCv_.wait(lk, [] { return encWriterStop_ || encCount_ > 0; });
                if (encWriterStop_) return;
                frame = &encSlots_[encHead_];   // the writer owns the head slot until it advances
            }
            size_t off = 0;
            while (off < frame->size()) {
#ifdef _WIN32
                DWORD wrote = 0;
                if (!WriteFile(encStdin_, frame->data() + off,
                               static_cast<DWORD>(frame->size() - off), &wrote, nullptr)) {
                    std::lock_guard<std::mutex> lk(encMutex_);
                    encWriterDead_ = true;
                    return;
                }
                off += wrote;
#else
                const ssize_t n = ::write(encStdin_, frame->data() + off, frame->size() - off);
                if (n < 0 && errno == EINTR) continue;
                if (n <= 0) {
                    std::printf("encoder: pipe closed at %zu/%zu bytes\n", off, frame->size());
                    std::lock_guard<std::mutex> lk(encMutex_);
                    encWriterDead_ = true;   // EPIPE etc.: the process is gone
                    return;
                }
                off += static_cast<size_t>(n);
#endif
            }
            {
                std::lock_guard<std::mutex> lk(encMutex_);
                encHead_ = (encHead_ + 1) % kEncQueueMax;
                encCount_--;
            }
        }
    });

    // The elementary-stream reader, started only where the caller asked for stdout. It owns the splitting, so `rtspTakeFrame` is a copy under a lock and nothing more.
    if (captureStdout) {
        // A joinable thread assigned over terminates the process, and a run without stdout capture leaves this one unjoined.
        if (esReader_.joinable()) { esStop_ = true; esReader_.join(); }
        esStop_ = false;
#ifndef _WIN32
        if (esWake_[0] >= 0) { ::close(esWake_[0]); esWake_[0] = -1; }
        if (esWake_[1] >= 0) { ::close(esWake_[1]); esWake_[1] = -1; }
        // Without this pipe the stop path cannot reach a reader parked on a silent encoder, and the join would hold the render thread forever.
        if (::pipe(esWake_) != 0) {
            esWake_[0] = esWake_[1] = -1;
            return true;   // the encoder runs; only the frames this thread would publish are absent
        }
        close_on_exec(esWake_[0]);
        close_on_exec(esWake_[1]);
#endif
        {
            std::lock_guard<std::mutex> lk(esMutex_);
            esFrame_.clear();
            esFrameSeq_ = 0;
            esTakenSeq_ = 0;
            esPts90_ = 0;
        }
        // Captured BY VALUE: the stop path clears the globals while this thread runs, and reading them here would race that write. Windows wakes the reader with CancelIoEx and so has no wake pipe to capture.
#ifdef _WIN32
        esReader_ = std::thread([out = encStdout_] {
#else
        esReader_ = std::thread([out = encStdout_, wake = esWake_[0]] {
#endif
            std::vector<uint8_t> pending;     // bytes read but not yet a whole access unit
            uint8_t buf[16384];
            uint32_t frames = 0;
            for (;;) {
#ifdef _WIN32
                DWORD got = 0;
                // A canceled read reports ERROR_OPERATION_ABORTED, which is the stop path asking.
                if (!out || !ReadFile(out, buf, static_cast<DWORD>(sizeof(buf)), &got, nullptr) ||
                    got == 0) return;
                const size_t n = got;
#else
                // Both descriptors, so a stop is noticed even while the encoder sends nothing.
                if (out < 0) return;
                fd_set rd;
                FD_ZERO(&rd);
                FD_SET(out, &rd);
                if (wake >= 0) FD_SET(wake, &rd);
                const int maxFd = (wake > out ? wake : out) + 1;
                const int ready = ::select(maxFd, &rd, nullptr, nullptr, nullptr);
                if (ready < 0 && errno == EINTR) continue;
                if (ready < 0) return;
                if (wake >= 0 && FD_ISSET(wake, &rd)) return;   // asked to stop
                const ssize_t r = ::read(out, buf, sizeof(buf));
                if (r < 0 && errno == EINTR) continue;
                if (r <= 0) return;           // the child closed its stdout: the encoder is gone
                const size_t n = static_cast<size_t>(r);
#endif
                if (esStop_) return;
                pending.insert(pending.end(), buf, buf + n);
                publishAccessUnits(pending, frames);
            }
        });
    }
    return true;
}

// The ffmpeg invocation is the host encode contract: raw RGB in, zerolatency x264 out as 1 s segments on a short rolling playlist (glass-to-glass 2-5 s).
bool encoderStart(const EncoderConfig& cfg) {
    char geo[16], rate[8], gop[8], bv[12], out[192];
    std::snprintf(geo, sizeof(geo), "%ux%u", static_cast<unsigned>(cfg.width),
                  static_cast<unsigned>(cfg.height));
    std::snprintf(rate, sizeof(rate), "%u", static_cast<unsigned>(cfg.fps));
    std::snprintf(gop, sizeof(gop), "%u", static_cast<unsigned>(cfg.fps));
    std::snprintf(bv, sizeof(bv), "%uk", static_cast<unsigned>(cfg.bitrateKbit));
    // A null outDir asks for the elementary stream rather than a playlist: that is RTSP, which takes the frames itself.
    const bool elementary = (cfg.outDir == nullptr);
    if (!elementary) std::snprintf(out, sizeof(out), "%s/stream.m3u8", cfg.outDir);
    esFps_ = cfg.fps ? cfg.fps : 30;

    // Assembled by index so the software tuning flags stay off the hardware encoders, which reject them. Frame slots are sized HERE, off the tick, and a failure fails the start.
    const size_t frameBytes = static_cast<size_t>(cfg.width) * cfg.height * 3;
    // Stop FIRST, then resize: the old writer reads a slot's data without encMutex_, so growing frameBytes under it frees a buffer in use. spawnEncoderProcess stops again, a no-op. @xref{the-stream-encoder|why}.
    stopEncoderProcess();
    try {
        for (auto& slot : encSlots_) slot.reserve(frameBytes);
    } catch (const std::bad_alloc&) {
        return false;
    }

    const char* encoder = cfg.encoderName ? cfg.encoderName : "libx264";
    const bool x264 = std::strcmp(encoder, "libx264") == 0;
    const char* argv[40];
    size_t i = 0;
    auto add = [&](const char* a) { if (i + 1 < sizeof(argv) / sizeof(argv[0])) argv[i++] = a; };
    for (const char* a : std::initializer_list<const char*>{
             "ffmpeg", "-hide_banner", "-loglevel", "error",
             "-f", "rawvideo", "-pix_fmt", "rgb24", "-s", geo,
             "-r", rate, "-i", "-",
             "-c:v", encoder }) add(a);
    if (x264) { add("-preset"); add("veryfast"); add("-tune"); add("zerolatency"); }
    add("-g"); add(gop); add("-b:v"); add(bv);
    if (elementary) {
        // Annex B to stdout; `dump_extra` repeats the parameter sets per keyframe, so a client joining mid-stream decodes at once.
        for (const char* a : std::initializer_list<const char*>{
                 "-bsf:v", "dump_extra", "-f", "h264", "-" }) add(a);
    } else {
        for (const char* a : std::initializer_list<const char*>{
                 "-f", "hls", "-hls_time", "1", "-hls_list_size", "6",
                 "-hls_flags", "delete_segments+temp_file", out }) add(a);   // temp_file: the playlist lands by RENAME, never served half-written
    }
    argv[i] = nullptr;
    return spawnEncoderProcess(argv, elementary);
}

namespace {
const char* g_uiFolder = "src/ui";
}

void setUiFolder(const char* path) { g_uiFolder = path; }

// A plain name in the folder only: no subfolder, no way out of it.
static bool plainFileName(const char* name) {
    // On Windows a colon names a drive, which leaves the folder, or a file's alternate data stream.
    return name[0] && !std::strchr(name, '/') && !std::strchr(name, '\\') && !std::strchr(name, ':') && !std::strstr(name, "..");
}

// Read on every request, so an edit shows on the next reload without a rebuild.
bool uiFolderFile(const char* name, char*& data, size_t& len) {
    if (!g_uiFolder || !plainFileName(name)) return false;
    const std::filesystem::path path = std::filesystem::path(g_uiFolder) / name;
    std::error_code ec;
    if (!std::filesystem::is_regular_file(path, ec)) return false;
    const auto size = std::filesystem::file_size(path, ec);
    if (ec) return false;
    // A FILE rather than an ifstream, whose 500-byte object would sit on the caller's frame.
    FILE* f = std::fopen(path.string().c_str(), "rb");
    if (!f) return false;
    char* buf = static_cast<char*>(alloc(size ? size : 1));
    const bool read = buf && std::fread(buf, 1, size, f) == size;
    std::fclose(f);
    if (!read) { free(buf); return false; }
    data = buf;
    len = size;
    return true;
}

// ffmpeg writes the playlist and segments to disk itself, so there is nothing in RAM to serve and the HTTP server uses its normal file path.
bool hlsSegment(const char*, const uint8_t**, size_t*) { return false; }
void hlsSegmentRelease() {}
// The frame the reader published, copied out under the lock into a buffer that outlives the next read. The sequence is what says whether this caller has seen it.
bool rtspTakeFrame(EncodedFrame* out) {
    if (!out) return false;
    static std::vector<uint8_t> taken;        // the caller reads this after the lock drops
    std::lock_guard<std::mutex> lk(esMutex_);
    if (esFrameSeq_ == esTakenSeq_ || esFrame_.empty()) return false;
    esTakenSeq_ = esFrameSeq_;
    taken = esFrame_;
    out->nal      = taken.data();
    out->len      = taken.size();
    out->pts90    = esPts90_;
    out->keyframe = esKeyframe_;
    return true;
}

// The taker already owns its copy here, so there is nothing to hand back.
void rtspReleaseFrame() {}

// `dump_extra` above repeats the parameter sets on every keyframe, so a client joining at one decodes from it.
bool rtspParameterSets(EncodedFrame*, EncodedFrame*) { return false; }

int encoderWrite(const uint8_t* data, size_t len) {
    std::lock_guard<std::mutex> lock(encMutex_);
    if (encTestMode_ == EncoderTestMode::Record) {
        if (encTestWriteResult_ != kEncTestWriteNormal) return encTestWriteResult_;
        encCaptured_.emplace_back(data, data + len);
        return static_cast<int>(len);
    }
    if (encWriterDead_) return -1;
    if (encCount_ >= kEncQueueMax) return 0;   // encoder behind: drop-newest, stay live
    // assign() into the reused slot. The capacity was reserved by encoderStart, so this copies without allocating -- including the first lap, which is why the reserve is there.
    encSlots_[(encHead_ + encCount_) % kEncQueueMax].assign(data, data + len);
    encCount_++;
    encCv_.notify_one();
    return static_cast<int>(len);
}

bool encoderRunning() {
    if (encTestMode_ != EncoderTestMode::Off) return encTestMode_ == EncoderTestMode::Record;
    {
        std::lock_guard<std::mutex> lock(encMutex_);
        if (encWriterDead_) return false;
    }
#ifdef _WIN32
    if (!encProcess_) return false;
    return WaitForSingleObject(encProcess_, 0) == WAIT_TIMEOUT;
#else
    if (encPid_ < 0) return false;
    int status = 0;
    const pid_t r = ::waitpid(encPid_, &status, WNOHANG);
    if (r == encPid_) {
        std::printf("encoder: process exited (status %d)\n", status);
        encPid_ = -1;
        return false;
    }
    if (r < 0 && errno == ECHILD) { encPid_ = -1; return false; }   // reaped elsewhere: a stale
                                                                    // pid must never be SIGKILLed
    return true;   // running, or EINTR (a signal is not an exit)
#endif
}

void encoderStop() {
    stopEncoderProcess();
}

void setTestEncoderMode(EncoderTestMode mode) {
    encTestMode_ = mode;
    encTestWriteResult_ = kEncTestWriteNormal;
    if (mode == EncoderTestMode::Off) { encCaptured_.clear(); encCapturedArgs_.clear(); }
}
void setTestEncoderWriteResult(int result) { encTestWriteResult_ = result; }
size_t encoderTestFrameCount() { return encCaptured_.size(); }
size_t encoderTestFrameSize(size_t i) { return i < encCaptured_.size() ? encCaptured_[i].size() : 0; }
const uint8_t* encoderTestFrameData(size_t i) {
    return i < encCaptured_.size() ? encCaptured_[i].data() : nullptr;
}
const char* encoderTestArgs() { return encCapturedArgs_.c_str(); }
void encoderTestClearFrames() { encCaptured_.clear(); }


// Raw-interface enumeration for the driver's selection: human labels, bind names, and the capture-only row first. One system labels by the adapter's friendly description, the other by its name.

namespace {
// FIXED storage refilled in place, so a Select's aux never dangles across re-enumerations. 16 NICs plus the capture row cover any sane host.
constexpr size_t kRawIfMax = 17;
char rawIfLabels_[kRawIfMax][64];
char rawIfNames_[kRawIfMax][64];
const char* rawIfOptions_[kRawIfMax];
size_t rawIfCount_ = 0;
std::vector<std::string> rawIfTest_;   // test seam: label == bind name

void rawIfPush(const char* label, const char* name) {
    if (rawIfCount_ >= kRawIfMax) return;
    // 63 not 64: the Select apply path rejects a label filling its 64-byte buffer, so a row must persist at 62 chars or the pick dies on reboot.
    std::snprintf(rawIfLabels_[rawIfCount_], 63, "%s", label);
    std::snprintf(rawIfNames_[rawIfCount_], sizeof(rawIfNames_[0]), "%s", name);
    rawIfCount_++;
}
}  // namespace

void setTestRawInterfaces(const char* const* names, size_t count) {
    // The documented reset is (nullptr, 0) and `names + count` on null is undefined, so the reset is its own path.
    if (!names || count == 0) { rawIfTest_.clear(); return; }
    rawIfTest_.assign(names, names + count);
}

size_t rawInterfaces(const char* const** optionsOut) {
    rawIfCount_ = 0;
    rawIfPush("none (capture only)", "");
    if (!rawIfTest_.empty()) {
        for (const auto& n : rawIfTest_) rawIfPush(n.c_str(), n.c_str());
    } else {
#ifdef _WIN32
        if (wpcapLoad()) {
            PcapIf* devs = nullptr;
            char err[256] = {};
            if (pcapFindAllDevs_(&devs, err) == 0 && devs) {
                MIB_IF_TABLE2* table = nullptr;
                if (::GetIfTable2(&table) != NO_ERROR) table = nullptr;
                for (const PcapIf* d = devs; d; d = d->next) {
                    // Show only what could carry panel frames, which the interface table answers here. Skipped when that table is unreadable, since every row would otherwise be filtered out.
                    if (table && !winIsPanelCapableNic(winRowForPcapName(table, d->name))) continue;
                    char desc[256] = {};
                    const char* label = nullptr;
                    if (winDescForPcapName(table, d->name, desc, sizeof(desc))) label = desc;
                    else if (d->description && d->description[0]) label = d->description;
                    else label = d->name;   // pcap reports no description for some adapters
                    char row[64];
                    std::snprintf(row, sizeof(row), "%s", label);
                    // Two identical adapters would collide as Select rows: suffix the device name's tail so each row stays a distinct, matchable label.
                    for (size_t i = 1; i < rawIfCount_; i++) {
                        if (std::strcmp(rawIfLabels_[i], row) == 0) {
                            const char* tail = d->name + (std::strlen(d->name) > 8 ? std::strlen(d->name) - 8 : 0);
                            std::snprintf(row, sizeof(row), "%s (%s)", label, tail);
                            break;
                        }
                    }
                    rawIfPush(row, d->name);
                }
                if (table) ::FreeMibTable(table);
                pcapFreeAllDevs_(devs);
            }
        }
#else
            // The negotiated speed rides in the label, or nothing when unstated, so the fast adapter is distinguishable from a tunnel. The shared helper discards the carrier.
            auto linkMbps = [](const char* ifname) -> unsigned {
                uint16_t mbps = 0;
                posixIfLink(ifname, mbps);
                return mbps;
            };

        eachInterface([&](const ifaddrs& a) {
            if (!a.ifa_name || !(a.ifa_flags & IFF_UP)) return;
            if ((a.ifa_flags & IFF_LOOPBACK) || virtualInterface(a.ifa_name)) return;   // they reach no panel card and bury the real NICs
            for (size_t i = 1; i < rawIfCount_; i++)
                if (std::strcmp(rawIfNames_[i], a.ifa_name) == 0) return;   // getifaddrs lists one row per address family
            // Label carries the speed, bind name does not: the name is the adapter's identity and the speed changes when a link renegotiates (platform.h § raw interfaces). Same "NAME, N Gb" shape as the Windows branch.
            char label[64];
            std::snprintf(label, sizeof(label), "%s", a.ifa_name);
            appendLinkSpeed(label, sizeof(label), linkMbps(a.ifa_name));
            rawIfPush(label, a.ifa_name);
        });
#endif
    }
    for (size_t i = 0; i < rawIfCount_; i++) rawIfOptions_[i] = rawIfLabels_[i];
    if (optionsOut) *optionsOut = rawIfOptions_;
    return rawIfCount_;
}

const char* rawInterfaceName(size_t i) {
    if (i == 0 || i >= rawIfCount_) return nullptr;   // row 0: capture only
    return rawIfNames_[i];
}

} // namespace mm::platform
