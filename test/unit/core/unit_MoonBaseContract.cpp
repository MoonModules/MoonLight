/// @module NetworkModule
/// @also FilesystemModule, FirmwareUpdateModule

/// The handoff contract between the app and MoonBase: the config keys MoonBase scrapes with ConfigScrape.h, the install routes both images serve, and the version that numbers them ([FirmwareImage.h](../../../src/core/util/FirmwareImage.h)).

#include "doctest.h"
#include "unit/source_tree.h"
#include "core/util/ConfigScrape.h"
#include "core/util/SecretSeal.h"   // open: the saved WiFi password, as MoonBase opens it
#include "platform/platform_system.h"   // deviceSecretKey
#include "core/util/FirmwareImage.h"   // kHandoffVersion and the NVS names: the contract's number and its one shared part
#include "network_device.h"
#include "unit/system_temp_dir.h"   // mm::systemTempDir: the system temp folder, which Android and Windows place elsewhere than /tmp
#include "platform/platform_clock.h"   // millis
#include "platform/platform_fs.h"   // fsSetRoot

#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <regex>
#include <set>
#include <string>

namespace {
char* textControl(mm::MoonModule& m, const char* name) {
    for (uint8_t i = 0; i < m.controls().count(); i++)
        if (std::strcmp(m.controls()[i].name, name) == 0) return static_cast<char*>(m.controls()[i].ptr);
    return nullptr;
}
}  // namespace

// The keys MoonBase scrapes are in the files the app writes, read by the scraper MoonBase itself runs.
TEST_CASE("the app's saved config carries every key MoonBase reads") {
    const std::string tmpRoot = mm::systemTempDir() + "/mm_moonbase_contract_" + std::to_string(mm::platform::millis());
    std::filesystem::remove_all(tmpRoot);
    std::filesystem::create_directories(std::string(tmpRoot) + "/.config");

    auto device = std::make_unique<mm::NetworkDevice>(tmpRoot.c_str());
    auto& d = *device;
    auto* fs = d.fs;
    auto* sys = d.sys;
    auto* net = d.net;

    std::strcpy(textControl(*sys, "deviceName"), "MM-bench");
    // A full known list with long passphrases, which puts the later keys past 2048 bytes where Ethernet is previewed: why MoonBase reads the whole file.
    for (int i = 0; i < 7; i++) {
        char name[24];
        std::snprintf(name, sizeof(name), "network-%02d", i);
        net->setWifiCredentials(name, "a-passphrase-as-long-as-wpa2-allows-sixty-three-characters-long");
    }
    net->setTxPowerSetting(8);
    net->setWifiCredentials("bench-ssid", "bench-password");   // the first known network
    // A static address on the first known network and on Ethernet, which MoonBase must answer on too.
    auto* wifi = d.wifi;
    const uint32_t first = wifi->idAt(0);
    REQUIRE(wifi->setListRowField(first, "ipSettings", "{\"value\":1}"));
    REQUIRE(wifi->setListRowField(first, "ip", "{\"value\":\"192.168.1.77\"}"));
    REQUIRE(wifi->setListRowField(first, "gateway", "{\"value\":\"192.168.1.1\"}"));
    if constexpr (mm::platform::hasEthernet || mm::platform::previewsHardwareControls) {
        for (uint8_t i = 0; i < d.eth->controls().count(); i++) {
            auto& c = d.eth->controls()[i];
            if (std::strcmp(c.name, "ipSettings") == 0) *static_cast<uint8_t*>(c.ptr) = 1;
            if (std::strcmp(c.name, "ip") == 0) std::memcpy(c.ptr, "\xC0\xA8\x01\xD3", 4);   // 192.168.1.211
            if (std::strcmp(c.name, "gateway") == 0) std::memcpy(c.ptr, "\xC0\xA8\x01\x01", 4);
        }
    }
    sys->markDirty();
    net->markDirty();
    fs->flush();

    const auto readFile = [&](const char* name) {
        std::ifstream f(std::string(tmpRoot) + "/.config/" + name);
        REQUIRE(f.good());
        return std::string((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    };
    const std::string content = readFile("NetworkModule.json");

    // The password is sealed under the device key, which MoonBase reads from the same NVS blob the app made it in.
    char ssid[64] = {}, stored[mm::seal::kSealedChars + 1] = {}, password[64] = {};
    REQUIRE(mm::configscrape::findNetwork(content.c_str(), 0, ssid, sizeof(ssid), stored, sizeof(stored)));
    CHECK(std::string(ssid) == "bench-ssid");
    CHECK(mm::seal::isSealed(stored));
    uint8_t key[32];
    REQUIRE(mm::platform::deviceSecretKey(key));
    char slot[mm::seal::kMaxSlotChars];
    mm::firmware::wifiPasswordSlot(ssid, slot, sizeof(slot));
    REQUIRE(mm::seal::open(key, slot, stored, password, sizeof(password)));
    CHECK(std::string(password) == "bench-password");
    int tx = 0;
    mm::configscrape::findInt(content.c_str(), "txPowerSetting", &tx);
    CHECK(tx == 8);
    // The Ethernet wiring is there too where this build previews it.
    if constexpr (mm::platform::hasEthernet || mm::platform::previewsHardwareControls) {
        int ethType = -2;
        mm::configscrape::findInt(content.c_str(), "ethType", &ethType);
        CHECK(ethType != -2);
    }
    // Each interface's addressing, read where the app wrote it.
    const mm::configscrape::SavedIp row = mm::configscrape::findNetworkIp(content.c_str(), 0);
    CHECK(row.usable());
    CHECK(row.ip[3] == 77);
    CHECK_FALSE(mm::configscrape::findNetworkIp(content.c_str(), 1).usable());
    if constexpr (mm::platform::hasEthernet || mm::platform::previewsHardwareControls) {
        const mm::configscrape::SavedIp eth = mm::configscrape::findChildIp(content.c_str(), "EthernetModule");
        CHECK(eth.usable());
        CHECK(eth.ip[3] == 211);
    }
    // The name MoonBase opens its access point under, the same one the app's carries.
    char name[33] = {};
    REQUIRE(mm::configscrape::findString(readFile("SystemModule.json").c_str(), "deviceName", name, sizeof(name)));
    CHECK(std::string(name) == "MM-bench");

    device.reset();   // released while its folder still exists
    std::filesystem::remove_all(tmpRoot);
    mm::platform::fsSetRoot(nullptr);   // the default root
}

// The scraper matches a whole key anywhere in the document, the module's own or a child's, and never inside another key's name.
TEST_CASE("the config scraper finds a key at any depth, and only whole keys") {
    const char* json = R"({"Network":{"mDNS":true,"Ethernet":{"type":"EthernetModule","ethType":3},)"
                       R"("WiFi":{"type":"WiFiModule","known":[{"id":1,"ssid":"a\"b","password":"p"}]},"myssid":"no"}})";
    int t = 0;
    mm::configscrape::findInt(json, "ethType", &t);
    CHECK(t == 3);
    char ssid[16] = {}, pw[16] = {};
    REQUIRE(mm::configscrape::findNetwork(json, 0, ssid, sizeof(ssid), pw, sizeof(pw)));
    CHECK(std::string(ssid) == "a\"b");
    CHECK(std::string(pw) == "p");
    CHECK_FALSE(mm::configscrape::findNetwork(json, 1, ssid, sizeof(ssid), pw, sizeof(pw)));
    char mine[8] = {};
    CHECK_FALSE(mm::configscrape::findString(json, "ssid2", mine, sizeof(mine)));
    bool b = false;
    mm::configscrape::findBool(json, "mDNS", &b);
    CHECK(b);
}

// MoonBase tries the known networks in the app's order, so a device on its second network at another site still reaches an update.
TEST_CASE("the config scraper reads every known network in order, and a control byte as the app escapes it") {
    const char* json = R"({"Network":{"WiFi":{"type":"WiFiModule","known":[{"id":1,"ssid":"home","password":"h"},{"id":2,"ssid":"site","password":"s\u0001t"}]}}})";
    char ssid[16] = {}, pw[16] = {};
    REQUIRE(mm::configscrape::findNetwork(json, 1, ssid, sizeof(ssid), pw, sizeof(pw)));
    CHECK(std::string(ssid) == "site");
    CHECK(std::string(pw) == "s\x01t");
    CHECK_FALSE(mm::configscrape::findNetwork(json, 2, ssid, sizeof(ssid), pw, sizeof(pw)));
    // Past ASCII is refused rather than mis-decoded, which shows as a failed join.
    CHECK_FALSE(mm::configscrape::findString(R"({"ssid":"caf\u00e9"})", "ssid", ssid, sizeof(ssid)));
}

// Known-network and MQTT passwords precede the access point's, a list row's "type" names no child, and a child's key is its own rather than a nested child's.
TEST_CASE("the config scraper reads a child's key by the child's type, among its own members") {
    const char* json = R"({"Network":{"WiFi":{"type":"WiFiModule","known":[{"ssid":"s","password":"net"}]},"Mqtt":{"type":"MqttModule","password":"mqtt"},)"
                       R"("AccessPoint":{"type":"AccessPointModule","password":"ap-pass"},"Devices":{"type":"DevicesModule","devices":[{"type":"MoonLight"}]},)"
                       R"("Ethernet":{"type":"EthernetModule","Card":{"type":"X","password":"inner"}}}})";
    const auto value = [&](const char* type) { const char* v = mm::configscrape::findChildValue(json, type, "password"); return v ? std::string(v, std::strcspn(v, ",}")) : std::string(); };
    CHECK(value("AccessPointModule") == "\"ap-pass\"");
    CHECK(value("MqttModule") == "\"mqtt\"");
    CHECK(value("MoonLight").empty());
    CHECK(value("EthernetModule").empty());
}

// Temporary, until the release after 2026-10-08: MoonBase can boot before the app has converted its flat file, so the flat form still reads.
TEST_CASE("the config scraper still reads the flat format older builds wrote") {
    const char* json = R"({"0.type":"EthernetModule","0.ethType":3,"0.ipSettings":1,"0.ip":"10.0.0.5","2.type":"AccessPointModule","2.password":"ap-pass"})";
    int t = 0;
    mm::configscrape::findInt(json, "ethType", &t);
    CHECK(t == 3);
    const char* ap = mm::configscrape::findChildValue(json, "AccessPointModule", "password");
    REQUIRE(ap != nullptr);
    CHECK(std::strncmp(ap, "\"ap-pass\"", 9) == 0);
    CHECK(mm::configscrape::findChildIp(json, "EthernetModule").ip[3] == 5);
}

// A row's addressing is its own: one saved without a static address never reads the next row's, and one the app would refuse is not used.
TEST_CASE("the config scraper reads each interface's IP settings, by the app's rule") {
    const char* json = R"({"Network":{"Ethernet":{"type":"EthernetModule","ipSettings":1,"ip":"10.0.0.5","subnet":"255.255.255.0"},)"
                       R"("WiFi":{"type":"WiFiModule","known":[{"id":1,"ssid":"home","password":"h"},)"
                       R"({"id":2,"ssid":"site","password":"s","ipSettings":1,"ip":"10.1.0.9","gateway":"10.1.0.1"},)"
                       R"({"id":3,"ssid":"bad","password":"b","ipSettings":1,"ip":"10.2.0.0","subnet":"255.255.255.0"}]}}})";
    CHECK(mm::configscrape::findChildIp(json, "EthernetModule").usable());
    CHECK_FALSE(mm::configscrape::findNetworkIp(json, 0).usable());   // no keys of its own: DHCP
    const mm::configscrape::SavedIp site = mm::configscrape::findNetworkIp(json, 1);
    CHECK(site.usable());
    CHECK(site.gateway[3] == 1);
    CHECK_FALSE(mm::configscrape::findNetworkIp(json, 2).usable());   // the network address, which the app refuses too
    CHECK_FALSE(mm::configscrape::findNetworkIp(json, 3).usable());   // past the last row
    // The last row ends at its own brace, so a later module's address is not read as its own, and a brace in a password does not end it early.
    const char* tail = R"({"Network":{"WiFi":{"type":"WiFiModule","known":[{"id":1,"ssid":"home","password":"p}w"}]},"Ethernet":{"type":"EthernetModule","ipSettings":1,"ip":"10.0.0.5"}}})";
    CHECK(mm::configscrape::findNetworkIp(tail, 0).mode == 0);
    const char* braced = R"({"Network":{"WiFi":{"type":"WiFiModule","known":[{"id":1,"ssid":"home","password":"p}w","ipSettings":1,"ip":"10.1.0.9"}]}}})";
    CHECK(mm::configscrape::findNetworkIp(braced, 0).usable());
}

// The page keeps calling the same paths across the hand-over to MoonBase, which shares no sources, so a renamed route fails only on a device mid-update.
TEST_CASE("the two boot images serve the OTA routes under the same names, and answer a CORS preflight from one home" * doctest::skip(!mm::sourceTreePresent())) {
    // Resolved from this file rather than the working directory: ctest runs the binary from the build tree, where a relative path finds nothing.
    const std::filesystem::path repo =
        mm::sourceRoot();
    const auto read = [&](const char* rel) {
        std::ifstream f(repo / rel);
        REQUIRE_MESSAGE(f.good(), "cannot open " << rel);
        return std::string((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    };
    const std::string moonbase = read("moonbase/main/moonbase_main.cpp");
    const std::string app      = read("src/core/system/HttpServerModule.cpp");

    // Push an image, and install from a URL: the two routes a browser calls across the handover.
    for (const char* route : {"/api/firmware/upload", "/api/firmware/url"}) {
        CHECK_MESSAGE(moonbase.find(route) != std::string::npos, "MoonBase must serve " << route);
        CHECK_MESSAGE(app.find(route) != std::string::npos, "the app must serve " << route);
    }

    // A CORS preflight, which a page served elsewhere on the network sends before installing, is answered from the one home the app uses.
    CHECK_MESSAGE(moonbase.find("mm::http::preflightResponse(") != std::string::npos, "MoonBase must answer OPTIONS through http::preflightResponse");
    CHECK_MESSAGE(moonbase.find("Access-Control-Allow-Methods") == std::string::npos, "MoonBase keeps no copy of the preflight headers");
    CHECK_MESSAGE(app.find("Access-Control-Allow-Methods") == std::string::npos, "the app keeps no copy of the preflight headers");

    // The old names stay gone: a leftover is a second way to say one thing.
    for (const char* gone : {"\"POST /install\"", "\"POST /install-url\"", "'/install'", "'/install-url'"}) {
        CHECK_MESSAGE(moonbase.find(gone) == std::string::npos, "MoonBase still references " << gone);
    }

    // Each image writes the other's slot, never its own: MoonBase the app slot, the app the factory slot.
    CHECK_MESSAGE(app.find("/api/firmware/moonbase-update") != std::string::npos,
                  "the app must serve the route that installs a new MoonBase");
    CHECK_MESSAGE(moonbase.find("/api/firmware/moonbase-update") == std::string::npos,
                  "MoonBase cannot install itself: it runs from the partition it would erase");

    // An image streams only on the allowlist, else it is refused as too large before its handler runs; checked by name, since a reformat moves the length.
    const size_t allow = app.find("static bool isStreamingUpload");
    REQUIRE(allow != std::string::npos);
    const bool onAllowlist = app.find("moonbase-update", allow) < app.find("\n}\n", allow);
    CHECK_MESSAGE(onAllowlist,
                  "the MoonBase update route must be on the streaming allowlist");

    // A URL the device fetches itself installs a release asset without relaying it through the browser.
    CHECK_MESSAGE(app.find("/api/firmware/moonbase-update-url") != std::string::npos,
                  "the app must also install a MoonBase from a URL");

    // The UI, the Firmware card with the install flow and page helpers it shares with the map's popup, detects MoonBase by a control the module publishes only there.
    const std::string card = read("src/ui/app.js");
    const std::string ui = card + read("src/ui/deviceinstall.js") + read("src/ui/uikit.js");
    CHECK_MESSAGE(ui.find("c.name === \"image\"") != std::string::npos,
                  "the UI must detect MoonBase by the control the module actually publishes");

    // The WiFi coproc tab follows the same contract: routes the app serves and the UI calls, its upload on the allowlist, and one tab name on both sides. Read from source, since the tab is compiled only for a board with the chip.
    const std::string firmware = read("src/core/system/FirmwareUpdateModule.h");
    for (const char* route : {"\"/api/firmware/coprocessor-update-url\"", "\"/api/firmware/coprocessor-update\""}) {
        CHECK_MESSAGE(app.find(route) != std::string::npos, "the app must serve " << route);
        CHECK_MESSAGE(ui.find(route) != std::string::npos, "the UI must call " << route);
    }
    CHECK_MESSAGE(app.find("\"POST /api/firmware/coprocessor-update \"", allow) < app.find("\n}\n", allow),
                  "the radio chip upload must be on the streaming allowlist");
    CHECK(app.find("no radio chip on this device") != std::string::npos);
    CHECK(firmware.find("\"WiFi coproc\"") != std::string::npos);
    CHECK(ui.find("\"WiFi coproc\": \"coprocessor\"") != std::string::npos);
    CHECK_MESSAGE(read("src/core/system/FirmwareUpdateModule.h").find("addSelect(\"image\"") != std::string::npos,
                  "the module must publish that control");

    // Every install shows progress, since one with none looks hung: the card hands each to the shared flow behind its overlay, which reports the device's progress.
    CHECK_MESSAGE(card.find("installFirmware(\"\", kind, source, showUpdateOverlay()") != std::string::npos,
                  "every install on the card must run the shared flow behind the progress overlay");
    for (const char* raiser : {"install({ url })", "install({ file })", "install({ url: \"\" })", "install({ url: binaryUrl"}) {
        CHECK_MESSAGE(card.find(raiser) != std::string::npos,
                      "every install path must show progress: missing " << raiser);
    }
    CHECK_MESSAGE(ui.find("uploadWithProgress(`${base}${route}`") != std::string::npos,
                  "the flow must upload with progress");

    // Progress rides the status in one shape, read once by the app and once by MoonBase's own page, so both readers are pinned.
    CHECK_MESSAGE(ui.find("function installProgress(") != std::string::npos,
                  "the app must parse install progress in ONE place");
    CHECK_MESSAGE(moonbase.find(") of (") != std::string::npos,
                  "MoonBase's page must read the same 'N of M' shape the app writes");

    // Neither image installs as the other: MoonBase in the app slot leaves no way out but a cable, and either image can be the one writing that slot.
    const std::string ota = read("src/platform/esp32/platform_esp32_ota.cpp");
    CHECK_MESSAGE(ota.find("that is a MoonBase image, not an app") != std::string::npos,
                  "the app install must refuse a MoonBase image");
    CHECK_MESSAGE(moonbase.find("that is a MoonBase image, not an app") != std::string::npos,
                  "MoonBase's install must refuse one too: it writes the app slot");
    CHECK_MESSAGE(moonbase.find("this MoonBase is in the app slot") != std::string::npos,
                  "MoonBase must report, not loop, when it is running from the app slot");

    // MoonBase says which MoonBase it is. Without it, two devices running different builds are indistinguishable, which is what turned one bench failure into a git bisect.
    CHECK_MESSAGE(moonbase.find("/api/version") != std::string::npos,
                  "MoonBase must report its own version");
}

// The contract `kHandoffVersion` numbers, read from both images' sources: a change to what one expects of the other fails until the number is raised with the pin.
TEST_CASE("the handoff contract is pinned to its version" * doctest::skip(!mm::sourceTreePresent())) {
    const std::filesystem::path repo = mm::sourceRoot();
    const auto read = [&](const std::filesystem::path& rel) {
        std::ifstream f(repo / rel);
        REQUIRE_MESSAGE(f.good(), "cannot open " << rel.string());
        return std::string((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    };
    const std::string moonbase = read("moonbase/main/moonbase_main.cpp");
    std::string ui;
    for (const auto& e : std::filesystem::directory_iterator(repo / "src/ui"))
        if (e.path().extension() == ".js") ui += read(std::filesystem::relative(e.path(), repo));
    const auto matches = [](const std::string& text, const char* pattern) {
        std::set<std::string> out;
        const std::regex re(pattern);
        for (std::sregex_iterator it(text.begin(), text.end(), re), end; it != end; ++it) out.insert((*it)[1]);
        return out;
    };

    // The routes MoonBase serves that the app's pages call, ended by a quote, a backtick or a query, so a longer route never counts as a shorter one.
    std::set<std::string> routes;
    for (const std::string& r : matches(moonbase, R"re("(?:GET|POST) (/[A-Za-z0-9/_.-]+))re")) {
        if (std::regex_search(ui, std::regex(std::regex_replace(r, std::regex(R"([.])"), R"(\.)") + R"re([`"'?])re"))) routes.insert(r);
    }
    const std::set<std::string> keys  = matches(moonbase, R"re(configscrape::find\w+\(buf, "(\w+)")re");
    const std::set<std::string> files = matches(moonbase, R"re("/fs/\.config/(\w+\.json)")re");

    const std::set<std::string> pinnedRoutes{"/api/firmware/cancel", "/api/firmware/upload", "/api/firmware/url", "/api/system", "/moonbase"};
    const std::set<std::string> pinnedKeys{"EthernetModule", "deviceName", "ethClockExtIn", "ethClockGpio", "ethMdcGpio", "ethMdioGpio",
                                           "ethPhyAddr", "ethRstGpio", "ethType", "firmware", "hardware", "txPowerSetting"};
    const std::set<std::string> pinnedFiles{"NetworkModule.json", "SystemModule.json"};
    const char* bump = "the handoff contract changed: raise kHandoffVersion in FirmwareImage.h and update this pin with it";
    CHECK_MESSAGE(mm::firmware::kHandoffVersion == 3, bump);
    CHECK_MESSAGE(routes == pinnedRoutes, bump);
    CHECK_MESSAGE(keys == pinnedKeys, bump);
    CHECK_MESSAGE(files == pinnedFiles, bump);
    CHECK_MESSAGE(std::string(mm::firmware::kHandoffNvsNamespace) == "moonbase", bump);
    CHECK_MESSAGE(std::string(mm::firmware::kHandoffUrlKey) == "url", bump);
    CHECK_MESSAGE(std::string(mm::firmware::kHandoffTriesKey) == "tries", bump);
    CHECK_MESSAGE(std::string(mm::firmware::kSecretKeyNvsNamespace) == "mm_secret", bump);
    CHECK_MESSAGE(std::string(mm::firmware::kSecretKeyNvsBlob) == "key", bump);
    CHECK_MESSAGE(std::string(mm::firmware::kWifiPasswordSlot) == "WiFi.password", bump);

    // The NVS names have one home, which both images read, so neither keeps a copy that could drift from the pin.
    const std::string ota = read("src/platform/esp32/platform_esp32_ota.cpp") + read("src/platform/esp32/platform_esp32.cpp");
    for (const std::string* image : {&moonbase, &ota}) {
        CHECK_MESSAGE(image->find("nvs_open(\"moonbase\"") == std::string::npos, "an image opens the handoff namespace by a literal");
        CHECK_MESSAGE(image->find(", \"tries\"") == std::string::npos, "an image names the tries key by a literal");
        CHECK_MESSAGE(image->find("\"mm_secret\"") == std::string::npos, "an image names the secret key's namespace by a literal");
    }
}
