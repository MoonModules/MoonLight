/// @module HttpServerModule
///
/// The state carries a stored password as a fixed mask, so the page learns that one is set and holds none of its content or length; a config file keeps it as typed, which MoonBase reads; writing the mask back keeps the stored password.

#include "doctest.h"
#include "core/module/Scheduler.h"
#include "core/module/StateDocument.h"
#include "core/system/FilesystemModule.h"
#include "core/system/HttpServerModule.h"
#include "core/system/WiFiModule.h"
#include "core/util/JsonSink.h"
#include "http_loopback.h"
#include "platform/platform_fs.h"
#include "unit/system_temp_dir.h"

#include <filesystem>

#include <cstring>
#include <string>

namespace {

using namespace http_loopback;

constexpr uint16_t kTestPort = 18098;   // 18090 to 18097 belong to the other server tests

// A module with one Password control.
struct Vault : public mm::MoonModule {
    char key[32] = "";
    void defineControls() override { controls_.addPassword("key", key, sizeof(key)); }
};

// A scheduler holding a Vault and a WiFi module with one saved network, served on the test port.
struct PasswordServer {
    mm::Scheduler s;
    Vault* vault = new Vault();
    mm::WiFiModule* wifi = new mm::WiFiModule();
    mm::HttpServerModule http;
    mm::FilesystemModule* fs = new mm::FilesystemModule();
    std::string root;
    PasswordServer() {
        static unsigned seq = 0;
        root = mm::systemTempDir() + "/mm_password_test_" + std::to_string(++seq);
        std::filesystem::remove_all(root);
        mm::platform::fsSetRoot(root.c_str());
        fs->setScheduler(&s);
        for (auto [m, name] : {std::pair<mm::MoonModule*, const char*>{fs, "FilesystemModule"}, {vault, "Vault"}, {wifi, "WiFi"}}) {
            m->setTypeName(name);
            if (m != fs) m->setName(name);
        }
        s.addModule(fs);
        s.addModule(vault);
        s.addModule(wifi);
        s.setup();
        uint32_t row = 0;
        REQUIRE(wifi->addListRow(row));
        REQUIRE(wifi->setListRowField(row, "ssid", "{\"value\":\"workshop\"}"));
        REQUIRE(wifi->setListRowField(row, "password", "{\"value\":\"wifi-secret\"}"));
        std::strcpy(vault->key, "vault-secret");
        http.port = kTestPort;
        http.setScheduler(&s);
        http.setup();
    }
    ~PasswordServer() {
        http.release();
        s.deleteTree(vault);
        s.deleteTree(wifi);
        s.deleteTree(fs);
        std::filesystem::remove_all(root);
        mm::platform::fsSetRoot("");   // back to the default root, so a later test reads no deleted folder
    }
    /// The config files as the device saves them.
    void saveConfigFiles() {
        vault->markDirty();
        wifi->markDirty();
        fs->flush();
    }
    /// A file as it sits on the device.
    static std::string stored(const char* path) {
        char* text = mm::FilesystemModule::readWholeFile(path);
        std::string out = text ? text : "";
        mm::platform::free(text);
        return out;
    }
    /// The body of a reply.
    static std::string body(const std::string& reply) {
        const size_t at = reply.find("\r\n\r\n");
        return at == std::string::npos ? "" : reply.substr(at + 4);
    }
    /// A config file of one saved network, its password as given.
    static std::string wifiDoc(const char* ssid, const char* password) {
        return std::string("{\"WiFi\":{\"known\":[{\"id\":1,\"ssid\":\"") + ssid + "\",\"password\":\"" + password + "\"}]}}";
    }
    /// One request on its own connection, read until the server closes it, so a body sent over several ticks arrives whole.
    std::string request(const std::string& req) {
        mm::platform::TcpConnection client;
        if (!connectAndAccept(http, client, kTestPort)) return {};
        if (!client.write(reinterpret_cast<const uint8_t*>(req.data()), req.size())) return {};
        return readUntilClosed(http, client);
    }
    std::string post(const std::string& path, const std::string& body) {
        const std::string reply = request("POST /api/file?path=" + path + " HTTP/1.1\r\nHost: test\r\nContent-Length: "
                                          + std::to_string(body.size()) + "\r\n\r\n" + body);
        fs->tick20ms();   // the render task applies a written config file
        return reply;
    }
    std::string get(const std::string& path) { return request("GET " + path + " HTTP/1.1\r\nHost: test\r\n\r\n"); }
};

}  // namespace

TEST_CASE("the state shows a stored password of any length as the same mask, and an empty one as empty") {
    PasswordServer d;
    const std::string shown = d.get("/api/modules/Vault");
    CHECK(shown.find("\"type\":\"password\",\"value\":\"********\"") != std::string::npos);
    CHECK(shown.find("vault-secret") == std::string::npos);
    std::strcpy(d.vault->key, "abc");
    CHECK(d.get("/api/modules/Vault").find("\"type\":\"password\",\"value\":\"********\"") != std::string::npos);
    std::strcpy(d.vault->key, "a-password-of-20-char");
    CHECK(d.get("/api/modules/Vault").find("\"type\":\"password\",\"value\":\"********\"") != std::string::npos);
    d.vault->key[0] = '\0';
    CHECK(d.get("/api/modules/Vault").find("\"type\":\"password\",\"value\":\"\"") != std::string::npos);
}

TEST_CASE("the full state carries no trace of any stored password") {
    PasswordServer d;
    const std::string state = d.get("/api/state");
    CHECK(state.find("\"value\":\"********\"") != std::string::npos);
    CHECK(state.find("vault-secret") == std::string::npos);
    CHECK(state.find("wifi-secret") == std::string::npos);
}

TEST_CASE("a saved network's password field is the mask") {
    PasswordServer d;
    mm::JsonSink detail;
    d.wifi->writeListRowDetail(detail, 0);
    const std::string shown(detail.data(), detail.size());
    CHECK(shown.find("\"type\":\"password\",\"value\":\"********\"") != std::string::npos);
    CHECK(shown.find("wifi-secret") == std::string::npos);
}

TEST_CASE("the patch changes when a password goes from set to unset, and carries no password text") {
    PasswordServer d;
    d.http.subscribeForTest(0, "{\"subscribe\":[\"*\"]}");
    d.http.baselineLeafHashesForTest();
    mm::JsonSink none;
    CHECK(d.http.buildStatePatchForTest(none) == 0);
    d.vault->key[0] = '\0';
    mm::JsonSink patch;
    CHECK(d.http.buildStatePatchForTest(patch) == 1);
    const std::string sent(patch.data(), patch.size());
    CHECK(sent.find("vault-secret") == std::string::npos);
}

TEST_CASE("a saved config file holds its Password values and the WiFi list's passwords as typed, which MoonBase reads") {
    PasswordServer d;
    d.saveConfigFiles();
    CHECK(PasswordServer::stored("/.config/Vault.json").find("\"key\":\"vault-secret\"") != std::string::npos);
    const std::string wifi = PasswordServer::stored("/.config/WiFi.json");
    CHECK(wifi.find("\"ssid\":\"workshop\"") != std::string::npos);
    CHECK(wifi.find("\"password\":\"wifi-secret\"") != std::string::npos);
}

// A Backup restored onto its device, or a file opened and saved, writes the passwords back as the file holds them.
TEST_CASE("a config file written back as served keeps every password through a load") {
    PasswordServer d;
    d.saveConfigFiles();
    for (const char* name : {"Vault", "WiFi"}) {
        const std::string path = std::string("/.config/") + name + ".json";
        CHECK(d.post(path, PasswordServer::body(d.get("/api/file?path=" + path))).find("200") != std::string::npos);
    }
    d.vault->key[0] = '\0';
    REQUIRE(d.wifi->setListRowField(d.wifi->idAt(0), "password", "{\"value\":\"\"}"));
    REQUIRE(d.fs->applyConfigFile("/.config/Vault.json"));
    REQUIRE(d.fs->applyConfigFile("/.config/WiFi.json"));
    CHECK(std::string(d.vault->key) == "vault-secret");
    CHECK(std::string(d.wifi->passwordAt(0)) == "wifi-secret");
}

TEST_CASE("a config file that is not on the device answers not found") {
    PasswordServer d;
    CHECK(d.get("/api/file?path=/.config/Vault.json").find("404") != std::string::npos);
}

TEST_CASE("writing a config file with the mask keeps the stored passwords and a new value changes them") {
    PasswordServer d;
    d.saveConfigFiles();
    CHECK(d.post("/.config/Vault.json", "{\"Vault\":{\"key\":\"********\"}}").find("200") != std::string::npos);
    CHECK(std::string(d.vault->key) == "vault-secret");
    d.post("/.config/WiFi.json", PasswordServer::wifiDoc("workshop", "********"));
    CHECK(std::string(d.wifi->passwordAt(0)) == "wifi-secret");
    d.post("/.config/Vault.json", "{\"Vault\":{\"key\":\"fresh\"}}");
    CHECK(std::string(d.vault->key) == "fresh");
    d.post("/.config/WiFi.json", PasswordServer::wifiDoc("workshop", "new-wifi"));
    CHECK(std::string(d.wifi->passwordAt(0)) == "new-wifi");
}

TEST_CASE("a masked password for a network the device does not know stays empty") {
    PasswordServer d;
    d.saveConfigFiles();
    d.post("/.config/WiFi.json", PasswordServer::wifiDoc("elsewhere", "********"));
    CHECK(std::string(d.wifi->ssidAt(0)) == "elsewhere");
    CHECK(std::string(d.wifi->passwordAt(0)).empty());
}

// A filesystem resolves "/./" and a backslash to the same file as its plain name, so the path check refuses them: one spelling per file.
TEST_CASE("a file asked for under a second spelling is refused") {
    PasswordServer d;
    d.saveConfigFiles();
    for (const char* spelling : {"/.config/./WiFi.json", "/./.config/WiFi.json", "/.config\\WiFi.json", "./.config/WiFi.json"}) {
        CAPTURE(spelling);
        CHECK(d.get(std::string("/api/file?path=") + spelling).find("400") != std::string::npos);
    }
}

// A file applied unchanged leaves every control as it is, so an MQTT broker stays connected.
TEST_CASE("a config file applied with the passwords it already holds changes no control") {
    PasswordServer d;
    d.saveConfigFiles();
    for (const char* name : {"Vault", "WiFi"}) {
        CAPTURE(name);
        const std::string text = PasswordServer::stored((std::string("/.config/") + name + ".json").c_str());
        const mm::StateDocumentResult r = mm::applyStateDocument(d.s, text.c_str(), mm::StateSource::Stored);
        CHECK(r.ok);
        CHECK(r.changes == 0);
    }
}

// The mask means "keep", which the running module does; the file then holds the password again, so the next boot keeps it too.
TEST_CASE("a config file written with the mask is saved again with the stored password, so a reboot keeps it") {
    PasswordServer d;
    d.saveConfigFiles();
    REQUIRE(d.post("/.config/Vault.json", "{\"Vault\":{\"key\":\"********\"}}").find("200") != std::string::npos);
    d.fs->flush();
    const std::string vault = PasswordServer::stored("/.config/Vault.json");
    CHECK(vault.find("\"key\":\"vault-secret\"") != std::string::npos);
    CHECK(vault.find("********") == std::string::npos);
}

// At boot the control holds its empty default, so the mask has no password to keep: the load reports it, once, as the skipped-at-boot warning shows.
TEST_CASE("a password written as the mask in a file the boot applies is reported once as a skipped member") {
    PasswordServer d;
    d.vault->key[0] = '\0';   // the default a boot starts from
    const mm::StateDocumentResult r = mm::applyStateDocument(d.s, "{\"Vault\":{\"key\":\"********\"}}", mm::StateSource::Boot);
    CHECK(r.skipped == 1);
    CHECK(std::string(r.error) == "value refused");
    CHECK(std::string(d.vault->key).empty());
}

// A mask means "keep the stored password"; with none stored it would keep an empty one, which a stored load reports as it does at boot.
TEST_CASE("a password written as the mask with none stored is reported as a skipped member") {
    PasswordServer d;
    d.vault->key[0] = '\0';
    const mm::StateDocumentResult r = mm::applyStateDocument(d.s, "{\"Vault\":{\"key\":\"********\"}}", mm::StateSource::Stored);
    CHECK(r.skipped == 1);
    CHECK(std::string(d.vault->key).empty());
}

// A file in the flat format of older builds is converted before it applies, as the boot load converts it, so the save after the apply keeps its values.
TEST_CASE("a config file written in the flat format applies its values and is saved as a state document") {
    PasswordServer d;
    REQUIRE(d.post("/.config/Vault.json", "{\"enabled\":true,\"key\":\"flat-key\"}").find("200") != std::string::npos);
    CHECK(std::string(d.vault->key) == "flat-key");
    d.fs->flush();
    CHECK(PasswordServer::stored("/.config/Vault.json").find("\"Vault\"") != std::string::npos);
    CHECK(PasswordServer::stored("/.config/Vault.json").find("flat-key") != std::string::npos);
}
