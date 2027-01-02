/// The serial and native-USB command dispatch.
///
/// Self-contained: it owns its state privately and reaches the rest of the layer only through declared accessors.
///
/// @technical
///
/// ## It runs on every target, wireless or not
///
/// The serial transport and vendor commands need no radio, so the installer can push a model config to a wired device; only provisioning and its radio calls are guarded out, and the state query reports the wired link.
///
/// ## Two transports, because the port may be either
///
/// Bytes arrive on the built-in USB serial or the hardware port, so both are listened on and one firmware fits either board; the console moves to the USB driver once installed, and a failed install leaves the hardware port alone.
///
/// On a chip whose one USB port is USB-OTG (the S2), the USB side is a TinyUSB CDC serial port, which the log moves onto as well.
///
/// One parser per transport keeps framing state separate, so a partial frame on one side stays intact when the other receives bytes; both are polled symmetrically, yielding only when both are empty.
///
/// ## Replies go back the way the request came
///
/// One stored source, set before dispatch, suffices as the task handles one frame at a time; startup status broadcasts to both, and a USB send returns at once when the host does not drain (the installer retries a drop).
///
/// ## The two vendor operations
///
/// One carries a transmit-power cap for a board that browns out at full power; it must persist before the first association, which leaves no chance for the cap to arrive over the network.
///
/// The other carries one operation as a document in the network interface's shape, so the installer applies device-model defaults while it owns the port; long values are chunked, each frame is acknowledged, and the main loop applies it.

#include "platform/platform.h"

#include "core/util/ImprovFrame.h"
#include "core/util/ImprovOpReassembler.h"
#include "core/util/JoinWindow.h"

#include "driver/uart.h"
#include "esp_log.h"
#ifndef MM_NO_WIFI
#include "esp_wifi.h"   // only the WiFi-provisioning RPCs touch esp_wifi_*
#endif
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "improv.h"
#include "soc/soc_caps.h"

// The built-in USB peripheral, which many boards wire their socket to instead of the hardware port: @xref{two-transports-because-the-port-may-be-either|why both are listened on}.
#if SOC_USB_SERIAL_JTAG_SUPPORTED
#include "driver/usb_serial_jtag.h"
#include "driver/usb_serial_jtag_vfs.h"   // the console's writes through the driver, once it owns the port
#endif
// A chip whose one USB port is USB-OTG (the S2) gets its serial port from TinyUSB's CDC class, which carries the log and Improv.
#if CONFIG_TINYUSB_CDC_ENABLED
#include "core/util/BootloaderRequest.h"
#include "device/dcd.h"         // dcd_int_disable, before the USB peripheral is reset
#include "esp_attr.h"
#include "esp_private/periph_ctrl.h"   // PERIPH_RCC_ATOMIC, around the USB peripheral's reset
#include "esp_rom_sys.h"        // esp_rom_install_channel_putc
#include "esp_system.h"         // esp_restart, into the ROM's download mode
#include "hal/usb_wrap_ll.h"    // the USB peripheral's reset and bus clock
#include "soc/rtc_cntl_reg.h"   // RTC_CNTL_FORCE_DOWNLOAD_BOOT
#include "tinyusb.h"
#include "tinyusb_cdc_acm.h"
#include "tinyusb_console.h"
#include "tinyusb_default_config.h"
#endif

#include <atomic>
#include <mutex>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace mm::platform {
namespace {

// Improv-serial framing, see src/core/ImprovFrame.h. That header carries the parser, builder, and checksum, all unit-tested at test/test_improv_frame.cpp. This task only does the IO + RPC dispatch.

// Shared with the Improv task; const after init.
struct ImprovTaskState {
    char name[33] = {};               // copied from ImprovDeviceInfo at init
    char chipFamily[16] = {};
    char firmwareVersion[16] = {};
    char* ssidOut = nullptr;          // module-owned buffers (NetworkModule's
    char* passwordOut = nullptr;      // ssid_ / password_ via the module)
    size_t ssidOutLen = 0;
    size_t passwordOutLen = 0;
    std::atomic<bool>* ready = nullptr;   // module polls and clears
    char* statusBuf = nullptr;        // module shows as `provision_status`
    size_t statusBufLen = 0;

    // Vendor SET_TX_POWER RPC (command 0xFD): pre-association TX-power cap in whole dBm for brown-out-prone boards. Same producer/consumer dance.
    uint8_t* txPowerOut = nullptr;
    std::atomic<bool>* txPowerReady = nullptr;

    // The operation buffer and its ready flag, the same producer and consumer dance as the credentials: @xref{the-two-vendor-operations|what it carries}. Module-owned and sized for the largest operation; only these two are shared state here.
    char* opOut = nullptr;
    size_t opOutLen = 0;
    std::atomic<bool>* opReady = nullptr;
};
static ImprovTaskState g_improv;  // single global: one Improv task per device

static const char* IMPROV_TAG = "mm_improv";  // ESP_LOG* tag for the Improv task

static void improvSetStatus(const char* fmt, ...) {
    if (!g_improv.statusBuf || g_improv.statusBufLen == 0) return;
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(g_improv.statusBuf, g_improv.statusBufLen, fmt, args);
    va_end(args);
}

// Whether the USB read driver is up, which gates sending on that transport so only a live peripheral is written to; written on the Improv task, read by a driver asking for its pads.
#if SOC_USB_SERIAL_JTAG_SUPPORTED
static std::atomic<bool> g_jtagReady{false};
// A light driver taking the USB pads: the Improv task, on the core it installed the driver on, uninstalls it and gives the semaphore; once taken, the pads keep the driver out.
static std::atomic<bool> g_jtagPadsTaken{false};
static std::atomic<bool> g_jtagReleaseAsked{false};
static SemaphoreHandle_t g_jtagReleased = nullptr;
// One decision at a time: the task's look at the pads and its install against a driver's claim and its look at the install, so a driver always lands on a released pad.
static std::mutex g_jtagMutex;
#endif

// Hand the USB pads to the light driver asking for them: called wherever the task waits, its loop and its long RPCs alike, so a request is served within one 100 ms poll.
static void serveUsbRelease() {
#if SOC_USB_SERIAL_JTAG_SUPPORTED
    if (!g_jtagReleaseAsked.exchange(false)) return;
    if (g_jtagReady) {   // the driver goes first, on the core it was installed on
        usb_serial_jtag_vfs_use_nonblocking();
        usb_serial_jtag_driver_uninstall();
        g_jtagReady = false;
        improvSetStatus("listening (USB pins taken by a light driver)");
    }
    xSemaphoreGive(g_jtagReleased);
#endif
}

// Which transport a reply goes back on: @xref{replies-go-back-the-way-the-request-came|why one stored value suffices}.
enum class ImprovSource : uint8_t { Both, Uart, Usb };

#if CONFIG_TINYUSB_CDC_ENABLED
// Whether the CDC port is up; written and read on the Improv task.
static bool g_cdcReady = false;
// A flashing tool asked for the bootloader (BootloaderRequest). Set in the USB task, served on the Improv task.
static std::atomic<bool> g_cdcBootloaderAsked{false};

static void cdcLineState(int /*itf*/, cdcacm_event_t* event) {
    static BootloaderRequest request;
    if (request.step(event->line_state_changed_data.dtr, event->line_state_changed_data.rts)) g_cdcBootloaderAsked = true;
}

// Reset the USB peripheral with its clock on, the state both TinyUSB and the ROM's own USB device start from.
static inline void IRAM_ATTR usbPeripheralReset() {
    PERIPH_RCC_ATOMIC() {
        usb_wrap_ll_enable_bus_clock(true);
        usb_wrap_ll_reset_register();
    }
}

// A restart's way into the ROM's download mode, as Espressif's Arduino core does it: the ROM brings USB up itself, from a peripheral reset with its interrupt quiet. Earlier handlers run after it, so the log leaves the port first (cdcServe).
static void IRAM_ATTR cdcToBootloader() {
    dcd_int_disable(TINYUSB_PORT_FULL_SPEED_0);
    usbPeripheralReset();
    REG_WRITE(RTC_CNTL_OPTION1_REG, RTC_CNTL_FORCE_DOWNLOAD_BOOT);
}

// Send on the CDC port. The flush returns at once, so a host that does not drain cannot stall the task, and the installer retries a drop.
static void cdcWrite(const uint8_t* frame, size_t n) {
    tinyusb_cdcacm_write_queue(TINYUSB_CDC_ACM_0, frame, n);
    tinyusb_cdcacm_write_flush(TINYUSB_CDC_ACM_0, 0);
}
#endif
static ImprovSource g_replySource = ImprovSource::Both;

// Send a framed message to the transport that received the request, or broadcast when no source is set. The frame-type values match the upstream protocol numerically; the host test path keeps its own enumeration.
static void improvSend(ImprovFrameType type, const std::vector<uint8_t>& payload) {
    uint8_t frame[6 + 1 + 1 + 1 + kImprovMaxPayload + 1];
    size_t n = buildImprovFrame(type, payload.data(), payload.size(),
                                frame, sizeof(frame));
    if (n == 0) return;  // oversize payload: a caller bug, dropped
    if (g_replySource != ImprovSource::Usb) {
        uart_write_bytes(UART_NUM_0, reinterpret_cast<const char*>(frame), n);
    }
#if CONFIG_TINYUSB_CDC_ENABLED
    if (g_cdcReady && g_replySource != ImprovSource::Uart) cdcWrite(frame, n);
#endif
#if SOC_USB_SERIAL_JTAG_SUPPORTED
    if (g_jtagReady && g_replySource != ImprovSource::Uart) {
        // Non-blocking, so a host that opened the endpoint without draining cannot stall the task: what fits is queued and the rest dropped, and the installer retries. Replies are small and fit one transaction on any healthy host.
        usb_serial_jtag_write_bytes(frame, n, 0);
    }
#endif
}

static void improvSendCurrentState(improv::State state) {
    improvSend(ImprovFrameType::CurrentState, {static_cast<uint8_t>(state)});
}

static void improvSendError(improv::Error err) {
    improvSend(ImprovFrameType::ErrorState, {static_cast<uint8_t>(err)});
}

static void improvSendDeviceInfo() {
    // RPC response: [type=GET_DEVICE_INFO][len][n strings].
    std::vector<std::string> data = {
        "MoonLight",                            // firmware name
        g_improv.firmwareVersion,
        g_improv.chipFamily,
        g_improv.name,
    };
    auto rpc = improv::build_rpc_response(improv::GET_DEVICE_INFO, data, false);
    improvSend(ImprovFrameType::RpcResponse, rpc);
}

// Send the device's URL, on WiFi or Ethernet, as the WIFI_SETTINGS reply Improv reads it from.
static void improvSendUrl(const uint8_t ip[4]) {
    // Format the dotted-quad inline (platform layer doesn't pull core/Control.h's formatDottedQuad).
    char url[64];
    std::snprintf(url, sizeof(url), "http://%u.%u.%u.%u/", ip[0], ip[1], ip[2], ip[3]);
    std::vector<std::string> urls = { url };
    improvSend(ImprovFrameType::RpcResponse, improv::build_rpc_response(improv::WIFI_SETTINGS, urls, false));
}

#ifndef MM_NO_WIFI
// --- WiFi-provisioning RPCs: only on WiFi builds. On Ethernet-only (MM_NO_WIFI)
// these aren't offered (no STA to provision) and the esp_wifi_* calls aren't linked. ---

static void improvSendWifiNetworks() {
    // One network per frame, then an empty payload; the scan is awaited here as this is Improv's own task, and one before the radio starts fails cleanly.
    if (!wifiScanStart()) {
        improvSendError(improv::ERROR_UNKNOWN);
        return;
    }
    WifiNetwork found[10] = {};
    int n = -1;
    for (int waited = 0; n < 0 && waited < 100; waited++) {   // up to 10 s @ 100 ms
        vTaskDelay(pdMS_TO_TICKS(100));
        serveUsbRelease();
        n = wifiScanResults(found, 10);
    }
    if (n < 0) n = 0;
    for (int i = 0; i < n; i++) {
        char rssi[8];
        std::snprintf(rssi, sizeof(rssi), "%d", static_cast<int>(found[i].rssi));
        std::vector<std::string> data = {
            found[i].ssid,
            rssi,
            found[i].secured ? "YES" : "NO",
        };
        auto rpc = improv::build_rpc_response(improv::GET_WIFI_NETWORKS, data, false);
        improvSend(ImprovFrameType::RpcResponse, rpc);
    }
    // End-of-list sentinel: empty payload.
    improvSend(ImprovFrameType::RpcResponse,
               improv::build_rpc_response(improv::GET_WIFI_NETWORKS, {}, false));
}

// Answer a join with the device's URL, the success Improv's WIFI_SETTINGS reply names.
static void improvSendJoined(const uint8_t ip[4], const char* ssid) {
    improvSetStatus("connected: %s", ssid);
    improvSendUrl(ip);
    improvSendCurrentState(improv::STATE_PROVISIONED);
}

// Whether the station is on network `ssid` with an address, written to `ip`.
static bool improvOnNetwork(const std::string& ssid, uint8_t ip[4]) {
    wifi_ap_record_t ap{};
    if (!wifiStaConnected() || esp_wifi_sta_get_ap_info(&ap) != ESP_OK) return false;
    if (ssid != reinterpret_cast<const char*>(ap.ssid)) return false;
    wifiStaGetIPv4(ip);
    return ip[0] || ip[1] || ip[2] || ip[3];
}

// Stash the credentials for the module to consume on its own tick, rather than bringing the radio up from the parser task's stack.
static void improvHandleProvision(const improv::ImprovCommand& cmd) {
    // Credentials for the network the board is on are a join already made: its saved WiFi can join after the installer stopped reading the boot log.
    uint8_t ip[4] = {};
    if (improvOnNetwork(cmd.ssid, ip)) { improvSendJoined(ip, cmd.ssid.c_str()); return; }
    if (wifiStaConnected()) {
        improvSetStatus("error: already connected");
        improvSendError(improv::ERROR_UNABLE_TO_CONNECT);
        return;
    }
    improvSetStatus("received credentials");
    std::strncpy(g_improv.ssidOut, cmd.ssid.c_str(), g_improv.ssidOutLen - 1);
    g_improv.ssidOut[g_improv.ssidOutLen - 1] = 0;
    std::strncpy(g_improv.passwordOut, cmd.password.c_str(), g_improv.passwordOutLen - 1);
    g_improv.passwordOut[g_improv.passwordOutLen - 1] = 0;
    // release-store pairs with the acquire-load in tick1s(): the SSID/password writes above are visible before ready=true (dual-core S3; a no-op on single-core ESP32).
    g_improv.ready->store(true, std::memory_order_release);
    improvSendCurrentState(improv::STATE_PROVISIONING);

    // Wait for an address over the station window so a wrong password or missing network is answered inside the installer's 30 s; the module joins on its next 1 s tick, which the 2 s margin covers.
    bool associated = false;
    for (uint32_t waited = 0; waited < mm::staWindowMs(associated) + 2000; waited += 100) {
        vTaskDelay(pdMS_TO_TICKS(100));
        serveUsbRelease();
        associated = wifiStaAssociated();
        if (wifiStaConnected()) {
            wifiStaGetIPv4(ip);
            if (ip[0] || ip[1] || ip[2] || ip[3]) break;   // the lease landed, not merely the association
        }
    }
    // No usable lease is a failure: http://0.0.0.0/ would be worse than an honest error.
    if (!ip[0] && !ip[1] && !ip[2] && !ip[3]) {
        improvSetStatus(associated ? "error: joined but no address" : "error: could not join: wrong password or network not found");
        improvSendError(improv::ERROR_UNABLE_TO_CONNECT);
        return;
    }
    improvSendJoined(ip, cmd.ssid.c_str());
}

#endif // MM_NO_WIFI: end of the WiFi-provisioning RPCs

// The transmit-power operation, the escape hatch for a board that browns out at full power: @xref{the-two-vendor-operations|why it must arrive before association}. The payload is one byte of whole dB, zero lifting the cap.
static constexpr uint8_t IMPROV_CMD_SET_TX_POWER = 0xFD;
static constexpr uint8_t IMPROV_ERROR_INVALID_TX_POWER = 0x81;

static void improvHandleSetTxPower(const uint8_t* payload, uint8_t len) {
    if (!g_improv.txPowerOut || !g_improv.txPowerReady) {
        improvSendError(improv::ERROR_UNKNOWN_RPC);
        return;
    }
    // payload[0] = command (dispatched on), payload[1] = data_len, payload[2] = dBm.
    if (len != 3 || payload[1] != 1 || payload[2] > 21) {
        improvSendError(static_cast<improv::Error>(IMPROV_ERROR_INVALID_TX_POWER));
        return;
    }
    *g_improv.txPowerOut = payload[2];
    // release-store pairs with the module's acquire-load in tick1s().
    g_improv.txPowerReady->store(true, std::memory_order_release);
    auto rpc = improv::build_rpc_response(
        static_cast<improv::Command>(IMPROV_CMD_SET_TX_POWER),
        std::vector<std::string>{}, false);
    improvSend(ImprovFrameType::RpcResponse, rpc);
}

// The apply operation carries one request as a document in the network interface's shape (@xref{the-two-vendor-operations|why over serial}): a chunk index, a last flag and a slice; the first index resets the buffer, the last marks it ready.
static void improvHandleApplyOp(const uint8_t* payload, uint8_t len) {
    if (!g_improv.opOut || !g_improv.opReady) {
        improvSendError(improv::ERROR_UNKNOWN_RPC);
        return;
    }
    // The handling lives in core, shared with every transport and tested without hardware; this owns only the replies. Bound once at the first call, the buffer being set before the task starts and one task living for the device's lifetime.
    static mm::ImprovOpReassembler reasm(g_improv.opOut, g_improv.opOutLen);
    if (mm::improvApplyOp(reasm, payload, len, *g_improv.opReady) == mm::ImprovApplyOpReply::Refused) {
        // The installer treats this as "retry shortly", which a busy buffer needs.
        improvSendError(static_cast<improv::Error>(mm::kImprovErrorInvalidOp));
        return;
    }
    // Ack every chunk (empty RpcResponse for 0xFC) so the installer awaits each.
    auto rpc = improv::build_rpc_response(
        static_cast<improv::Command>(mm::kImprovCmdApplyOp),
        std::vector<std::string>{}, false);
    improvSend(ImprovFrameType::RpcResponse, rpc);
}

// Dispatch a completed frame from the parser. Only RPC frames carry commands we care about; the spec lets the other types through silently.
static void improvDispatchFrame(const ImprovFrameParser& parser) {
    if (parser.lastType() != improv::TYPE_RPC) return;
    // Vendor RPCs short-circuit the standard improv::parse_improv_data path because that helper is WIFI_SETTINGS-shaped (n length-prefixed strings into ssid/password). Peek at the command byte first; vendor-RPC parsing handles its own payload.
    const uint8_t* raw = parser.lastPayload();
    uint8_t rawLen = parser.lastPayloadLen();
    if (rawLen >= 1 && raw[0] == IMPROV_CMD_SET_TX_POWER) {
        improvHandleSetTxPower(raw, rawLen);
        return;
    }
    if (rawLen >= 1 && raw[0] == mm::kImprovCmdApplyOp) {
        improvHandleApplyOp(raw, rawLen);
        return;
    }
    improv::ImprovCommand cmd = improv::parse_improv_data(
        parser.lastPayload(), parser.lastPayloadLen(), false);
    switch (cmd.command) {
        case improv::GET_CURRENT_STATE: {
            // Connected means the STA has an IP (WiFi) or the eth link has a DHCP lease (Ethernet-only): report PROVISIONED + the device URL, as ESPHome does, so every reconnect is self-describing. Otherwise AUTHORIZED.
            uint8_t ip[4] = {};
            bool connected = false;
#ifndef MM_NO_WIFI
            if (wifiStaConnected()) { wifiStaGetIPv4(ip); connected = true; }
            else
#endif
            if (ethConnected()) { ethGetIPv4(ip); connected = true; }
            if (connected) {
                improvSendCurrentState(improv::STATE_PROVISIONED);
                if (ip[0] || ip[1] || ip[2] || ip[3]) improvSendUrl(ip);
            } else {
                improvSendCurrentState(improv::STATE_AUTHORIZED);
            }
            break;
        }
        case improv::GET_DEVICE_INFO: improvSendDeviceInfo(); break;
#ifndef MM_NO_WIFI
        case improv::GET_WIFI_NETWORKS:
            // Refuse scans while WiFi STA is connected, esp_wifi_scan_start puts the radio into scan mode for 2-5 s, dropping inbound ArtNet (a visible glitch on a 16K-LED rig). GET_CURRENT_STATE already reports online.
            if (wifiStaConnected()) improvSendError(improv::ERROR_UNABLE_TO_CONNECT);
            else                    improvSendWifiNetworks();
            break;
        case improv::WIFI_SETTINGS: improvHandleProvision(cmd); break;
#endif
        default:                    improvSendError(improv::ERROR_UNKNOWN_RPC); break;
    }
}

// Feed one byte into the parser and dispatch as needed, the source naming which transport it arrived on so the reply routes back there alone. Reset to both afterwards, so any later unsolicited send broadcasts as before.
static void improvFeedByte(ImprovFrameParser& parser, uint8_t b, ImprovSource source) {
    switch (parser.feed(b)) {
        case ImprovFeedResult::NeedMore:
            break;
        case ImprovFeedResult::FrameReady:
            g_replySource = source;
            improvDispatchFrame(parser);
            g_replySource = ImprovSource::Both;
            break;
        case ImprovFeedResult::BadChecksum:
            g_replySource = source;
            improvSendError(improv::ERROR_INVALID_RPC);
            g_replySource = ImprovSource::Both;
            break;
        case ImprovFeedResult::OversizePayload:
            // Length byte > 128, almost certainly noise / bit-flip; resync silently.
            break;
    }
}

// Install the USB driver, which on a native-USB board is the interface the host talks to; best-effort, since the secondary console may have taken the peripheral first, and skipped once a light driver has its pads.
static void installUsbSerial() {
#if SOC_USB_SERIAL_JTAG_SUPPORTED
    std::lock_guard<std::mutex> padLock(g_jtagMutex);
    if (g_jtagPadsTaken) return;   // a light driver drives the USB pads, which the driver's interrupt would storm on
    if (usb_serial_jtag_is_driver_installed()) {
        // Someone else installed it (rare). We read and write through it, and the console must too.
        usb_serial_jtag_vfs_use_driver();
        g_jtagReady = true;
        return;
    }
    usb_serial_jtag_driver_config_t jtag_cfg = USB_SERIAL_JTAG_DRIVER_CONFIG_DEFAULT();
    esp_err_t jtag_err = usb_serial_jtag_driver_install(&jtag_cfg);
    if (jtag_err != ESP_OK) {
        ESP_LOGW(IMPROV_TAG, "usb_serial_jtag_install failed: %s", esp_err_to_name(jtag_err));
        return;
    }
    usb_serial_jtag_vfs_use_driver();   // or the log's direct FIFO writes collide with the driver and the port goes silent
    g_jtagReady = true;
#endif
}

#if CONFIG_TINYUSB_CDC_ENABLED
// Bring the CDC port up and move the log onto it; best-effort, a failure leaving the hardware port alone.
static void installUsbCdc() {
    // A restart out of the ROM's download mode keeps the ROM's USB device alive, through two bits that outlast every restart short of a power cycle. Cleared, with the peripheral reset, the port enumerates afresh, as Espressif's Arduino core starts it.
    REG_CLR_BIT(RTC_CNTL_USB_CONF_REG, RTC_CNTL_IO_MUX_RESET_DISABLE | RTC_CNTL_USB_RESET_DISABLE);
    usbPeripheralReset();
    const tinyusb_config_t usb = TINYUSB_DEFAULT_CONFIG();
    tinyusb_config_cdcacm_t acm = {};
    acm.cdc_port = TINYUSB_CDC_ACM_0;
    acm.callback_line_state_changed = &cdcLineState;
    if (tinyusb_driver_install(&usb) != ESP_OK || tinyusb_cdcacm_init(&acm) != ESP_OK) {
        ESP_LOGW(IMPROV_TAG, "USB CDC install failed");
        return;
    }
    tinyusb_console_init(TINYUSB_CDC_ACM_0);
    g_cdcReady = true;
}

// One pass over the CDC port: restart into the ROM's download mode for a tool that asked, else feed the parser what the port holds, at most 64 bytes as the other transports do; whether a byte came.
static bool cdcServe(ImprovFrameParser& parser) {
    if (g_cdcBootloaderAsked.exchange(false)) {
        if (const esp_err_t e = esp_register_shutdown_handler(&cdcToBootloader); e != ESP_OK) {
            ESP_LOGW(IMPROV_TAG, "no restart into the bootloader: %s", esp_err_to_name(e));
            return false;
        }
        tinyusb_console_deinit(TINYUSB_CDC_ACM_0);   // the log goes back to the UART, so WiFi's stop writes nothing to a USB peripheral already reset
        esp_rom_install_channel_putc(1, nullptr);   // the ROM's output channels go quiet first: one left on can keep the chip out of download mode
        esp_rom_install_channel_putc(2, nullptr);
        esp_restart();
    }
    uint8_t held[64];
    size_t n = 0;
    if (!g_cdcReady || tinyusb_cdcacm_read(TINYUSB_CDC_ACM_0, held, sizeof(held), &n) != ESP_OK) return false;
    for (size_t i = 0; i < n; i++) improvFeedByte(parser, held[i], ImprovSource::Usb);
    return n > 0;
}
#endif

static void improvTask(void* /*arg*/) {
    // UART0 driver install. UART0 is already configured at 115200-8N1 by the bootloader; we just claim the interrupt + RX FIFO. RX buf 256 is plenty (Improv RPC payloads max out around 96 bytes).
    bool uartReady = false;
    esp_err_t uart_err = uart_driver_install(UART_NUM_0, 256, 0, 0, nullptr, 0);
    if (uart_err == ESP_OK) {
        uartReady = true;
    } else {
        // Do not park the task, since the other transport may still work on this board; the warning reaches the log and the status below surfaces it in the interface.
        ESP_LOGW(IMPROV_TAG, "uart_driver_install failed: %s",
                 esp_err_to_name(uart_err));
    }

    installUsbSerial();
#if CONFIG_TINYUSB_CDC_ENABLED
    installUsbCdc();
#endif

    // If both installs failed, the task has nothing to do. Park it.
#if SOC_USB_SERIAL_JTAG_SUPPORTED
    const bool usbReady = g_jtagReady;
#elif CONFIG_TINYUSB_CDC_ENABLED
    const bool usbReady = g_cdcReady;
#else
    const bool usbReady = uartReady;   // a chip with no USB port of its own has the UART alone
#endif
    if (!uartReady && !usbReady) {
        improvSetStatus("error: no transport (the serial install failed)");
        vTaskDelete(nullptr);
        return;
    }

    // Compound status so a user inspecting `provision_status` can see partial failures (one transport up, the other failed). Without this the listening-state status overwrites any prior warn line and the failure is invisible in the UI.
    if (uartReady && usbReady) improvSetStatus("listening");
    else                       improvSetStatus(uartReady ? "listening (USB unavailable)" : "listening (UART unavailable)");

    // One parser per transport, each with its own framing state and buffer: @xref{two-transports-because-the-port-may-be-either|why sharing one corrupts a partial frame}.
    ImprovFrameParser parser_uart;
#if SOC_USB_SERIAL_JTAG_SUPPORTED || CONFIG_TINYUSB_CDC_ENABLED
    ImprovFrameParser parser_usb;
#endif
    uint8_t b;
    for (;;) {
        serveUsbRelease();
        // A symmetric non-blocking poll of both, draining whichever has data and yielding only when both come up empty. Blocking on one made the other lumpy on a board that has both.
        bool anyRead = false;
        if (uartReady) {
            for (int drained = 0; drained < 64; ++drained) {
                int n = uart_read_bytes(UART_NUM_0, &b, 1, 0);
                if (n <= 0) break;
                improvFeedByte(parser_uart, b, ImprovSource::Uart);
                anyRead = true;
            }
        }
#if SOC_USB_SERIAL_JTAG_SUPPORTED
        if (g_jtagReady) {
            for (int drained = 0; drained < 64; ++drained) {
                int n = usb_serial_jtag_read_bytes(&b, 1, 0);
                if (n <= 0) break;
                improvFeedByte(parser_usb, b, ImprovSource::Usb);
                anyRead = true;
            }
        }
#endif
#if CONFIG_TINYUSB_CDC_ENABLED
        anyRead |= cdcServe(parser_usb);
#endif
        if (!anyRead) {
            // Nothing on either side, so yield and let lower-priority work run; the wait matches what the blocking poll achieved and is identical from this task's perspective.
            vTaskDelay(pdMS_TO_TICKS(10));
        }
    }
}

} // anonymous namespace

void gpioTake(int gpio) {
#if SOC_USB_SERIAL_JTAG_SUPPORTED
    if (gpio < 0 || gpio > 255 || !gpioCapability(static_cast<uint8_t>(gpio)).usbSerial) return;   // unset or out of range: not a pad
    {
        std::lock_guard<std::mutex> lock(g_jtagMutex);
        g_jtagPadsTaken = true;
        if (!g_jtagReady || !g_jtagReleased) return;
        g_jtagReleaseAsked = true;
    }
    // The task serves it within one 100 ms poll, wherever it waits; a frame it is sending finishes first.
    if (xSemaphoreTake(g_jtagReleased, pdMS_TO_TICKS(500)) != pdTRUE)
        ESP_LOGW(IMPROV_TAG, "GPIO %d: the USB serial driver is still installed", gpio);
#else
    (void)gpio;
#endif
}

bool improvProvisioningInit(const ImprovDeviceInfo& info,
                            char* ssidOut, size_t ssidOutLen,
                            char* passwordOut, size_t passwordOutLen,
                            std::atomic<bool>* ready,
                            char* statusBuf, size_t statusBufLen,
                            uint8_t* txPowerOut,
                            std::atomic<bool>* txPowerReady,
                            char* opOut, size_t opOutLen,
                            std::atomic<bool>* opReady) {
    if (!info.name || !info.chipFamily || !info.firmwareVersion ||
        !ssidOut || ssidOutLen == 0 ||
        !passwordOut || passwordOutLen == 0 ||
        !ready || !statusBuf || statusBufLen == 0) {
        return false;
    }
    std::strncpy(g_improv.name, info.name, sizeof(g_improv.name) - 1);
    std::strncpy(g_improv.chipFamily, info.chipFamily, sizeof(g_improv.chipFamily) - 1);
    std::strncpy(g_improv.firmwareVersion, info.firmwareVersion, sizeof(g_improv.firmwareVersion) - 1);
    g_improv.ssidOut = ssidOut;
    g_improv.ssidOutLen = ssidOutLen;
    g_improv.passwordOut = passwordOut;
    g_improv.passwordOutLen = passwordOutLen;
    g_improv.ready = ready;
    g_improv.statusBuf = statusBuf;
    g_improv.statusBufLen = statusBufLen;
    // SET_TX_POWER opt-in, same shape.
    g_improv.txPowerOut = txPowerOut;
    g_improv.txPowerReady = txPowerReady;
    // APPLY_OP opt-in, same shape (the op reassembly buffer + ready flag).
    g_improv.opOut = opOut;
    g_improv.opOutLen = opOutLen;
    g_improv.opReady = opReady;

    // 4 KB stack: the deepest path, a scan answered network by network, measured at 1.5 KB on the classic, the strings and vectors being on the heap.
#if SOC_USB_SERIAL_JTAG_SUPPORTED
    if (!g_jtagReleased) g_jtagReleased = xSemaphoreCreateBinary();
#endif
    // Pinned: the USB driver must be uninstalled on the core it was installed on (usb_serial_jtag.h), which a light driver taking its pads asks for.
    BaseType_t ok = xTaskCreatePinnedToCore(&improvTask, "improv", 4096, nullptr, static_cast<UBaseType_t>(TaskPriority::UsbDevice), nullptr, 0);
    if (ok != pdPASS) {
        improvSetStatus("error: task create failed");
        return false;
    }
    return true;
}

// The task drains the transports, so the tick has nothing to add.
void improvPoll() MM_NONBLOCKING {}

} // namespace mm::platform
