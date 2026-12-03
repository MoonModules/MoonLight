/// @module SystemModule

/// The device's secret key: made on first use, kept in a file named after the data folder beside it, and lost with that file ([platform_system.h](../../../src/platform/platform_system.h)).

#include "doctest.h"
#include "core/util/SecretSeal.h"
#include "platform/platform_fs.h"
#include "platform/platform_system.h"

#include <cstring>
#include <filesystem>

namespace p = mm::platform;
namespace fs = std::filesystem;

namespace {
// A data folder inside its own parent, as a host install has: the key lands beside it as `data.key`.
struct Install {
    fs::path parent, root;
    Install(const char* name) {
        parent = fs::temp_directory_path() / (std::string("mm_key_") + name);
        root = parent / "data";
        fs::remove_all(parent);
        fs::create_directories(root);
        p::fsSetRoot(root.string().c_str());
        p::forgetDeviceSecretKey();
    }
    ~Install() {
        p::forgetDeviceSecretKey();
        p::fsSetRoot("");
        fs::remove_all(parent);
    }
};
}  // namespace

TEST_CASE("the device key is 32 bytes that stay the same across calls and across a restart") {
    Install install("same");
    uint8_t a[32], b[32], c[32], zero[32] = {};
    REQUIRE(p::deviceSecretKey(a));
    REQUIRE(p::deviceSecretKey(b));
    p::forgetDeviceSecretKey();   // a restart: the cache is gone, the key file stays
    REQUIRE(p::deviceSecretKey(c));
    CHECK(std::memcmp(a, b, 32) == 0);
    CHECK(std::memcmp(a, c, 32) == 0);
    CHECK(std::memcmp(a, zero, 32) != 0);
}

TEST_CASE("the key file sits beside the served root, so no path the file API names reaches it") {
    Install install("outside");
    uint8_t key[32];
    REQUIRE(p::deviceSecretKey(key));
    CHECK(fs::exists(install.parent / "data.key"));
    CHECK(fs::file_size(install.parent / "data.key") == 32);
    CHECK_FALSE(p::fsExists("/secret.key"));
    CHECK_FALSE(p::fsExists("/../secret.key"));
    for (const auto& entry : fs::recursive_directory_iterator(install.root)) CHECK(entry.path().filename() != "data.key");
}

TEST_CASE("a removed key file makes a new key under which a value sealed with the old key fails to open") {
    Install install("lost");
    uint8_t oldKey[32], newKey[32], nonce[12] = {};
    REQUIRE(p::deviceSecretKey(oldKey));
    char sealed[mm::seal::kSealedChars + 1], back[mm::seal::kMaxSecretBytes + 1];
    REQUIRE(mm::seal::seal(oldKey, nonce, "slot", "wifi password", sealed, sizeof(sealed)));
    REQUIRE(mm::seal::open(oldKey, "slot", sealed, back, sizeof(back)));
    fs::remove(install.parent / "data.key");
    p::forgetDeviceSecretKey();
    REQUIRE(p::deviceSecretKey(newKey));
    CHECK(std::memcmp(oldKey, newKey, 32) != 0);
    CHECK_FALSE(mm::seal::open(newKey, "slot", sealed, back, sizeof(back)));
    CHECK_FALSE(mm::seal::sealedFor(newKey, sealed));
}
