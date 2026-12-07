/// @module HttpServerModule
///
/// The state carries a stored password as a fixed mask, so the page learns that one is set and holds none of its content or length; a config file keeps it sealed under the device key and is served as stored; writing the mask back keeps the stored password.

#include "doctest.h"
#include "core/module/Scheduler.h"
#include "core/module/StateDocument.h"
#include "core/system/FilesystemModule.h"
#include "core/system/HttpServerModule.h"
#include "core/system/WiFiModule.h"
#include "core/util/JsonSink.h"
#include "core/util/SecretSeal.h"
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
        std::filesystem::remove(root + ".key");   // the device key beside the data folder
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
    /// "intruder" sealed for `slot` under another device's key, which this device cannot open.
    static std::string foreignSeal(const char* slot) {
        char sealed[mm::seal::kSealedChars + 1] = {};
        uint8_t otherKey[32] = {1, 2, 3}, nonce[12] = {};
        mm::seal::seal(otherKey, nonce, slot, "intruder", sealed, sizeof(sealed));
        return sealed;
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

TEST_CASE("a saved config file holds its Password values and the WiFi list's passwords sealed, with no trace of the text") {
    PasswordServer d;
    d.saveConfigFiles();
    const std::string vault = PasswordServer::stored("/.config/Vault.json");
    CHECK(vault.find("\"key\":\"enc1:") != std::string::npos);
    CHECK(vault.find("vault-secret") == std::string::npos);
    const std::string wifi = PasswordServer::stored("/.config/WiFi.json");
    CHECK(wifi.find("\"ssid\":\"workshop\"") != std::string::npos);
    CHECK(wifi.find("\"password\":\"enc1:") != std::string::npos);
    CHECK(wifi.find("wifi-secret") == std::string::npos);
}

TEST_CASE("a config file is served as stored, its passwords sealed") {
    PasswordServer d;
    d.saveConfigFiles();
    const std::string served = PasswordServer::body(d.get("/api/file?path=/.config/WiFi.json"));
    CHECK(served == PasswordServer::stored("/.config/WiFi.json"));
    CHECK(served.find("wifi-secret") == std::string::npos);
}

// A Backup restored onto its own device, or a file opened and saved, writes the sealed values back; the device opens them at its next load, so no password is lost.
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

// A sealed value differs on every save (a fresh nonce), so a change is judged on the password itself: a file applied unchanged sets nothing, and an MQTT broker is left connected.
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

// A value that fails to open here, sealed by another device or for another place, is refused like a malformed one: the stored password stays.
TEST_CASE("a Password write that fails to open keeps the stored password") {
    PasswordServer d;
    const std::string doc = "{\"Vault\":{\"key\":\"" + PasswordServer::foreignSeal("key") + "\"}}";
    mm::applyStateDocument(d.s, doc.c_str(), mm::StateSource::Request);
    CHECK(std::string(d.vault->key) == "vault-secret");
}

// A Backup restored onto another device writes its saved networks' values as they are; the device keeps its own password for one it cannot open.
TEST_CASE("a WiFi file whose row password was sealed by another device keeps the password the device holds") {
    PasswordServer d;
    char slot[mm::seal::kMaxSlotChars];
    mm::firmware::wifiPasswordSlot("workshop", slot, sizeof(slot));
    REQUIRE(d.post("/.config/WiFi.json", PasswordServer::wifiDoc("workshop", PasswordServer::foreignSeal(slot).c_str())).find("200") != std::string::npos);
    CHECK(std::string(d.wifi->passwordAt(0)) == "wifi-secret");
}

// A file written through the file API is sealed before anything reads it back, so a restore's typed WiFi password, or a hand-edited one, is plain on disk only for the write.
TEST_CASE("a config file written with plain passwords lands sealed") {
    PasswordServer d;
    REQUIRE(d.post("/.config/WiFi.json", PasswordServer::wifiDoc("workshop", "typed-secret")).find("200") != std::string::npos);
    const std::string wifi = PasswordServer::stored("/.config/WiFi.json");
    CHECK(wifi.find("typed-secret") == std::string::npos);
    CHECK(wifi.find("\"password\":\"enc1:") != std::string::npos);
    CHECK(std::string(d.wifi->passwordAt(0)) == "typed-secret");
    REQUIRE(d.post("/.config/Vault.json", "{\"Vault\":{\"key\":\"typed-key\"}}").find("200") != std::string::npos);
    CHECK(PasswordServer::stored("/.config/Vault.json").find("typed-key") == std::string::npos);
    CHECK(std::string(d.vault->key) == "typed-key");
}

TEST_CASE("a config file repeating a password member lands with every copy sealed") {
    PasswordServer d;
    REQUIRE(d.post("/.config/Vault.json", "{\"Vault\":{\"key\":\"first-key\",\"key\":\"second-key\"}}").find("200") != std::string::npos);
    const std::string vault = PasswordServer::stored("/.config/Vault.json");
    CHECK(vault.find("first-key") == std::string::npos);
    CHECK(vault.find("second-key") == std::string::npos);
    REQUIRE(d.post("/.config/WiFi.json", "{\"WiFi\":{\"known\":[{\"id\":1,\"ssid\":\"workshop\",\"password\":\"one-secret\",\"password\":\"two-secret\"}]}}").find("200") != std::string::npos);
    const std::string wifi = PasswordServer::stored("/.config/WiFi.json");
    CHECK(wifi.find("one-secret") == std::string::npos);
    CHECK(wifi.find("two-secret") == std::string::npos);
}

TEST_CASE("a config file whose password cannot be sealed is refused, removed, and saved again from the running values") {
    PasswordServer d;
    const std::string tooLong(100, 'k');   // past the 79 bytes a seal holds
    const std::string reply = d.post("/.config/Vault.json", ("{\"Vault\":{\"key\":\"" + tooLong + "\"}}").c_str());
    CHECK(reply.find("500") != std::string::npos);
    CHECK(reply.find("could not be sealed") != std::string::npos);
    CHECK(PasswordServer::stored("/.config/Vault.json").find(tooLong) == std::string::npos);
    CHECK(std::string(d.vault->key) == "vault-secret");   // the running value stays
    d.fs->flush();   // the module was marked for saving by the refusal itself
    const std::string vault = PasswordServer::stored("/.config/Vault.json");
    CHECK(vault.find("\"key\":\"enc1:") != std::string::npos);
}

TEST_CASE("a config file holding another device's sealed password is saved again with the password the device holds") {
    PasswordServer d;
    const std::string foreign = PasswordServer::foreignSeal("key");
    REQUIRE(d.post("/.config/Vault.json", "{\"Vault\":{\"key\":\"" + foreign + "\"}}").find("200") != std::string::npos);
    CHECK(std::string(d.vault->key) == "vault-secret");
    d.fs->flush();   // marked for saving by the value the device did not take
    const std::string vault = PasswordServer::stored("/.config/Vault.json");
    CHECK(vault.find(foreign) == std::string::npos);
    CHECK(vault.find("\"key\":\"enc1:") != std::string::npos);
}

TEST_CASE("a config file repeating its module's object lands with every copy's password sealed") {
    PasswordServer d;
    REQUIRE(d.post("/.config/Vault.json", "{\"Vault\":{\"key\":\"first-key\"},\"Vault\":{\"key\":\"second-key\"}}").find("200") != std::string::npos);
    const std::string vault = PasswordServer::stored("/.config/Vault.json");
    CHECK(vault.find("first-key") == std::string::npos);
    CHECK(vault.find("second-key") == std::string::npos);
}

TEST_CASE("a config file that does not parse is refused and not kept, since its passwords cannot be found") {
    PasswordServer d;
    const std::string reply = d.post("/.config/Vault.json", "{\"Vault\":{\"key\":\"loose-key\"}} trailing");
    CHECK(reply.find("500") != std::string::npos);
    CHECK(PasswordServer::stored("/.config/Vault.json").find("loose-key") == std::string::npos);
}

TEST_CASE("a config file written under another case of its path lands sealed") {
    PasswordServer d;
    REQUIRE(d.post("/.CONFIG/vault.JSON", "{\"Vault\":{\"key\":\"cased-key\"}}").find("200") != std::string::npos);
    CHECK(PasswordServer::stored("/.CONFIG/vault.JSON").find("cased-key") == std::string::npos);
}
