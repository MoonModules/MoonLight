/// The device facts its summary and its row on the map share, written in one place, as DeviceSummary.h declares.
#include "core/system/DeviceSummary.h"

#include "core/module/Scheduler.h"
#include "core/system/FirmwareUpdateModule.h"
#include "core/system/SystemModule.h"
#include "core/util/JsonSink.h"
#include "platform/platform_system.h"   // chipRevision, chipPackage, psramFoundBytes

#include <cstdio>
#include <cstring>

namespace mm {

// What the board tells about itself, from which a client names the firmware it takes (measuredFirmware in install-picker-devices.js); an ESP32 only.
struct Hardware {
    const char* revision;   ///< "v0.2", empty off an ESP32
    unsigned flashMB;       ///< the flash chip's size
    unsigned psramMB;       ///< the PSRAM found, 0 with none
    char mode[8];           ///< the found PSRAM's interface, "octal" or "quad", empty with none
};

static Hardware readHardware() {
    Hardware h{platform::chipRevision(), static_cast<unsigned>(platform::flashChipSize() >> 20), 0, {}};
    const size_t psram = platform::psramFoundBytes();
    h.psramMB = static_cast<unsigned>(psram >> 20);
    // The interface the build drives, "hex, 200 MHz", "octal, 80 MHz" or "quad, 40 MHz", is the found PSRAM's: its first word.
    const char* mode = psram ? platform::psramType() : "";
    for (size_t i = 0; i + 1 < sizeof(h.mode) && mode[i] && mode[i] != ','; i++) h.mode[i] = mode[i];
    return h;
}

static void writeHardware(JsonSink& sink) {
    const Hardware h = readHardware();
    if (!h.revision[0]) return;
    sink.append(",\"hardware\":{\"revision\":");
    sink.writeJsonString(h.revision);
    sink.append(",\"package\":");
    sink.writeJsonString(platform::chipPackage());
    sink.appendf(",\"flashMB\":%u,\"psramMB\":%u,\"psramMode\":\"%s\"}", h.flashMB, h.psramMB, h.mode);
}

void formatHardware(char* out, size_t len) {
    if (!out || len == 0) return;
    const Hardware h = readHardware();
    if (!h.revision[0]) { out[0] = '\0'; return; }
    std::snprintf(out, len, "%s %u %u %s", h.revision, h.flashMB, h.psramMB, h.mode);
}

void writeDeviceFacts(JsonSink& sink) {
    const Scheduler* sched = Scheduler::instance();
    const MoonModule* sys = sched ? sched->topOfType("SystemModule") : nullptr;
    sink.appendf(",\"mode\":%u", static_cast<unsigned>(sys ? static_cast<const SystemModule*>(sys)->mode() : 0));
    sink.append(",\"assetPrefix\":");   // the release image names this device updates from (kReleaseAssetUrlFormat)
    sink.writeJsonString(kReleaseAssetPrefix);
    if (kMoonBaseFamily[0]) {   // the MoonBase image it takes, shared-moonbase-<family>.bin
        sink.append(",\"moonbase\":");
        sink.writeJsonString(kMoonBaseFamily);
    }
    writeHardware(sink);
    const MoonModule* fw = sched ? sched->topOfType("FirmwareUpdateModule") : nullptr;
    if (const char* moonbase = fw ? static_cast<const FirmwareUpdateModule*>(fw)->moonbaseMismatch() : nullptr) {
        sink.append(",\"moonbaseMismatch\":");
        sink.writeJsonString(moonbase);
    }
    if (const char* coprocessor = FirmwareUpdateModule::coprocessorMismatch()) {
        sink.append(",\"coprocessorMismatch\":");
        sink.writeJsonString(coprocessor);
    }
}

}  // namespace mm
