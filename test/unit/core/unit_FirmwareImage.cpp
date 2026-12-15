/// Reading a firmware image's own header, which is what stands between a mistyped URL and a board with no recovery image.
///
/// @technical
///
/// The MoonBase update ERASES the factory partition before it can know whether a stream is any good, so these tests decide everything that can reject an image from its first chunk.
///
/// ## Real binaries, not only synthetic ones
///
/// The offsets are pinned against REAL binaries wherever the build tree has them: the layout is the ESP32 toolchain's, and synthetic bytes alone would agree with themselves.
///
/// Every image found is checked, and a found image that cannot be parsed FAILS rather than being skipped, since the unparseable ones are exactly what this catches.
///
/// ## Empty means not built, not passed
///
/// A checkout that has not built for ESP32 has no images, and that stays distinguishable from "present but not checked": a loop that asserts no check looks like a test that ran.

#include "doctest.h"
#include "unit/source_tree.h"

#include "core/util/FirmwareImage.h"
#include "core/system/FirmwareUpdateModule.h"   // g_otaStatus: the buffer a refusal is shown in

#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <algorithm>
#include <vector>

using namespace mm::firmware;

namespace {

std::filesystem::path repoRoot() {
    // test/unit/core/<this file> -> repo root
    return mm::sourceRoot();
}

/// A synthetic image head: magic, chip id, and a descriptor naming a project.
std::vector<uint8_t> makeImage(uint8_t magic, uint16_t chip, const char* project,
                               const char* version = "4.0.0-dev", bool withDesc = true) {
    std::vector<uint8_t> b(kIdentifyBytes, 0);
    b[0] = magic;
    b[kChipIdOffset] = static_cast<uint8_t>(chip & 0xFF);
    b[kChipIdOffset + 1] = static_cast<uint8_t>(chip >> 8);
    if (withDesc) {
        const uint32_t m = kDescMagic;
        std::memcpy(b.data() + kDescOffset, &m, 4);
        std::memcpy(b.data() + kDescOffset + 16, version, std::strlen(version));
        std::memcpy(b.data() + kDescOffset + 48, project, std::strlen(project));
    }
    return b;
}

std::vector<uint8_t> readHead(const std::filesystem::path& p) {
    std::ifstream f(p, std::ios::binary);
    if (!f) return {};
    std::vector<uint8_t> b(kHandoffBytes);   // through the handoff record, which lies past the descriptor
    f.read(reinterpret_cast<char*>(b.data()), static_cast<std::streamsize>(b.size()));
    b.resize(static_cast<size_t>(f.gcount()));
    return b;
}

} // namespace

namespace {

/// The built images present in the tree, as (path, expected project name) pairs: @xref{empty-means-not-built-not-passed}.
std::vector<std::pair<std::filesystem::path, std::string>> builtImages() {
    std::vector<std::pair<std::filesystem::path, std::string>> out;
    const auto build = repoRoot() / "build";
    if (!std::filesystem::exists(build)) return out;
    for (const auto& e : std::filesystem::directory_iterator(build)) {
        if (!e.is_directory()) continue;
        // The ESP32 builds' directories: a Teensy build writes a MoonLight.bin too, an image of another format.
        const std::string dir = e.path().filename().string();
        if (dir.rfind("esp32-", 0) != 0 && dir.rfind("moonbase-", 0) != 0) continue;
        for (const auto& [file, project] :
             {std::pair<const char*, const char*>{"MoonLight-moonbase.bin", "MoonLight-moonbase"},
              std::pair<const char*, const char*>{"MoonLight.bin", "MoonLight"}}) {
            const auto p = e.path() / file;
            if (std::filesystem::exists(p)) out.emplace_back(p, project);
        }
    }
    return out;
}

} // namespace

TEST_CASE("every built image identifies as what it is") {
    // THE PIN THAT MATTERS: our offsets against images the ESP32 toolchain actually produced: @xref{real-binaries-not-only-synthetic-ones}.
    const auto images = builtImages();
    if (images.empty()) {
        MESSAGE("no built ESP32 images in the tree; run build_esp32.py to exercise this");
        return;                     // a fresh checkout, not a failure
    }
    for (const auto& [path, project] : images) {
        CAPTURE(path.string());
        const auto head = readHead(path);
        REQUIRE(head.size() >= kIdentifyBytes);
        const auto info = identify(head.data(), head.size());
        CHECK(info.valid);                                  // begins with the image magic
        CHECK(info.described);                              // carries a readable descriptor
        CHECK(info.chip != ChipId::Invalid);                // names a chip we know
        CHECK(std::string(info.project) == project);
        // And the rule the install path runs: a MoonBase image is accepted for its own chip, an app image is refused whatever the chip. Both directions, against real binaries.
        const char* verdict = moonBaseRejection(info, info.chip);
        if (project == "MoonLight-moonbase") CHECK(verdict == nullptr);
        else CHECK(verdict == std::string("not a MoonBase image"));
        // A MoonBase built from this tree carries this tree's handoff record where the app reads it; an older build left in the tree predates the record.
        const std::string version(info.version);   // `<version>+<build id>`: the build id says which commit built it, where a version spans several
        if (project == "MoonLight-moonbase" && version == std::string(mm::kVersion) + "+" + mm::kBuildId) {
            REQUIRE(head.size() >= kHandoffBytes);
            CHECK(handoffVersion(head.data(), head.size()) == kHandoffVersion);
        }
    }
    MESSAGE("checked ", images.size(), " built image(s)");
}

// @covers rule:moonbase#updating-moonbase-itself
TEST_CASE("an HTML error page is refused before anything is erased") {
    // What a wrong URL actually delivers: a 404 body or a login page, with a 200 status.
    const char* html = "<!DOCTYPE html><html><head><title>404 Not Found</title></head>";
    const auto info = identify(reinterpret_cast<const uint8_t*>(html), std::strlen(html));
    CHECK_FALSE(info.valid);
    CHECK(moonBaseRejection(info, ChipId::Esp32S3) == std::string("not a firmware image"));
}

// @covers rule:moonbase#updating-moonbase-itself
TEST_CASE("an image for the wrong chip is refused") {
    // There is one MoonBase per chip and they are one paste apart. A checksum does NOT catch this: the image is perfectly valid, it just cannot execute on this silicon.
    const auto classic = makeImage(kImageMagic, 0x0000, "MoonLight-moonbase");
    const auto info = identify(classic.data(), classic.size());
    CHECK(info.valid);
    CHECK(info.chip == ChipId::Esp32);
    CHECK(moonBaseRejection(info, ChipId::Esp32) == nullptr);            // right chip: accepted
    CHECK(moonBaseRejection(info, ChipId::Esp32S3) == std::string("image is for another chip"));
}

TEST_CASE("an image with no description is refused") {
    const auto bare = makeImage(kImageMagic, 0x0009, "", "", /*withDesc=*/false);
    const auto info = identify(bare.data(), bare.size());
    CHECK(info.valid);
    CHECK_FALSE(info.described);
    CHECK(moonBaseRejection(info, ChipId::Esp32S3) == std::string("image carries no description"));
}

TEST_CASE("a truncated stream reports what it can rather than reading past its buffer") {
    // The first chunk can arrive short. Reading a fixed 128 bytes from a 40-byte buffer is how a vetting check becomes the vulnerability it was added to prevent.
    const auto full = makeImage(kImageMagic, 0x0009, "MoonLight-moonbase");
    for (size_t n : {size_t{0}, size_t{1}, size_t{12}, size_t{13}, size_t{31}, size_t{40},
                     kDescOffset + 95}) {
        const auto info = identify(full.data(), n);         // must not read past n
        if (n == 0) { CHECK_FALSE(info.valid); continue; }
        CHECK(info.valid);                                   // the magic is there
        CHECK_FALSE(info.described);                         // but the descriptor is not complete
        CHECK(moonBaseRejection(info, ChipId::Esp32S3) != nullptr);
    }
}

TEST_CASE("the handoff record after the descriptor is read, and an image lacking one reads as none") {
    std::vector<uint8_t> b = makeImage(kImageMagic, 0x0005, "MoonLight-moonbase");
    b.resize(kHandoffBytes, 0);
    CHECK(handoffVersion(b.data(), b.size()) == 0);             // an image from before the record: zeros where it would be
    const HandoffRecord rec{kHandoffMagic, 7};
    std::memcpy(b.data() + kHandoffOffset, &rec, sizeof(rec));
    CHECK(handoffVersion(b.data(), b.size()) == 7);
    CHECK(handoffVersion(b.data(), kHandoffBytes - 1) == 0);    // a buffer stopping short of it reads as none, within its end
    CHECK(handoffVersion(nullptr, kHandoffBytes) == 0);
    const HandoffRecord stray{0x12345678, 7};                   // whatever bytes follow an older image's descriptor
    std::memcpy(b.data() + kHandoffOffset, &stray, sizeof(stray));
    CHECK(handoffVersion(b.data(), b.size()) == 0);
}

TEST_CASE("a 32-character project name that fills its field stays terminated") {
    // IDF leaves a name that exactly fills its 32 bytes unterminated. Copying all 32 into a 32-byte buffer would leave no NUL, and every later strcmp would run off the end.
    auto b = makeImage(kImageMagic, 0x0009, "MoonLight-moonbase");
    std::memset(b.data() + kDescOffset + 48, 'x', 32);       // no terminator in the field
    const auto info = identify(b.data(), b.size());
    CHECK(std::strlen(info.project) == 31);                  // truncated, and NUL-terminated
    CHECK(moonBaseRejection(info, ChipId::Esp32S3) == std::string("not a MoonBase image"));
}

TEST_CASE("an app image is accepted under the name it ships with and the name v6.0.0 shipped with") {
    // The new name ships, and the old one stays accepted so a device can still go back to the release that bridged them.
    CHECK(isAppImage("MoonLight"));
    CHECK(isAppImage("projectMM"));
    CHECK(std::string(kAppImageNames[0]) == "MoonLight");
}

TEST_CASE("the migration image is known by its own name, apart from the app and MoonBase") {
    // An app slot takes it as an update, which moves a two-slot board to the MoonBase layout.
    CHECK(isMigrateImage("MoonLight-migrate"));
    CHECK_FALSE(isMigrateImage("MoonLight"));
    CHECK_FALSE(isAppImage("MoonLight-migrate"));
    CHECK_FALSE(isMoonBaseImage("MoonLight-migrate"));
}

TEST_CASE("a stranger's image is refused, however close its name") {
    CHECK_FALSE(isAppImage("WLED"));
    CHECK_FALSE(isAppImage(""));
    CHECK_FALSE(isAppImage("MoonLight2"));        // a longer name that merely begins the same
    CHECK_FALSE(isAppImage("MoonLigh"));          // and a shorter one
    CHECK_FALSE(isAppImage("moonlight"));         // the descriptor is case-sensitive
}

TEST_CASE("a recovery image is recognized under both names and never passes as an app") {
    // The guard that keeps a recovery image out of the app slot has to know the next name too: one it does not recognize is written over the app.
    for (const char* name : {"projectMM-moonbase", "MoonLight-moonbase"}) {
        CAPTURE(name);
        CHECK(isMoonBaseImage(name));
        CHECK_FALSE(isAppImage(name));
        const auto image = makeImage(kImageMagic, 0x0009, name);
        CHECK(moonBaseRejection(identify(image.data(), image.size()), ChipId::Esp32S3) == nullptr);
    }
    for (const char* name : {"projectMM", "MoonLight"}) {
        CAPTURE(name);
        CHECK_FALSE(isMoonBaseImage(name));
    }
}

TEST_CASE("a name that fills its descriptor field unterminated is still compared within the field") {
    // ESP-IDF's own descriptor field is 32 bytes and may carry no terminator, so the compare is bounded by the field.
    char field[32];
    std::memset(field, 'x', sizeof(field));
    CHECK_FALSE(isAppImage(field, sizeof(field)));
    std::memcpy(field, "MoonLight", 10);          // terminated inside the field, junk after it
    CHECK(isAppImage(field, sizeof(field)));
}

TEST_CASE("a radio chip image is accepted for the C6 when its ESP-Hosted major.minor matches the host's") {
    const auto c6 = makeImage(kImageMagic, 0x000D, "network_adapter", "2.12.13");
    const auto info = identify(c6.data(), c6.size());
    CHECK(coprocessorRejection(info, ChipId::Esp32C6, "2.12.13") == nullptr);
    CHECK(coprocessorRejection(info, ChipId::Esp32C6, "2.12.0") == nullptr);   // the patch level is free
}

TEST_CASE("a radio chip image is refused for another chip, as another project, or at another ESP-Hosted major.minor") {
    const auto c6 = makeImage(kImageMagic, 0x000D, "network_adapter", "2.12.13");
    const auto info = identify(c6.data(), c6.size());
    CHECK(coprocessorRejection(info, ChipId::Esp32C5, "2.12.13") == std::string("image is for another chip"));
    CHECK(coprocessorRejection(info, ChipId::Esp32C6, "2.13.0") == std::string("image's ESP-Hosted version differs from this firmware's"));
    CHECK(coprocessorRejection(info, ChipId::Esp32C6, "") == std::string("image's ESP-Hosted version differs from this firmware's"));
    // The refusal lands on the Firmware card after "error: " in its 64-byte status, so a longer one loses its end, as this one once lost its last letter.
    CHECK(std::strlen("error: ") + std::strlen(coprocessorRejection(info, ChipId::Esp32C6, "2.13.0")) < sizeof(mm::g_otaStatus));
    const auto app = makeImage(kImageMagic, 0x000D, "MoonLight", "2.12.13");
    const auto appInfo = identify(app.data(), app.size());
    CHECK(coprocessorRejection(appInfo, ChipId::Esp32C6, "2.12.13") == std::string("not a radio chip image"));
}

TEST_CASE("versions compare on major and minor only, whole numbers rather than prefixes") {
    CHECK(sameMajorMinor("2.12.13", "2.12.0"));
    CHECK(sameMajorMinor("2.12", "2.12.9"));
    CHECK_FALSE(sameMajorMinor("2.1.0", "2.12.0"));
    CHECK_FALSE(sameMajorMinor("2.12.0", "3.12.0"));
    CHECK_FALSE(sameMajorMinor("0.0.0", "2.12.13"));
    CHECK_FALSE(sameMajorMinor("2", "2.12.0"));
}
