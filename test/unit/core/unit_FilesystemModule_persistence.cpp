/// @module FilesystemModule
/// @also Scheduler, Layer

#include "doctest.h"
#include "core/system/FilesystemModule.h"
#include "core/util/ModuleFactory.h"
#include "core/module/Scheduler.h"
#include "core/module/StateDocument.h"
#include "core/system/SystemModule.h"
#include "light/effects/NoiseEffect.h"
#include "light/effects/GradientEffect.h"
#include "light/modifiers/MultiplyModifier.h"
#include "light/modifiers/RegionModifier.h"
#include "light/layers/Layer.h"
#include "light/drivers/FixtureProfilesModule.h"
#include "platform/platform_clock.h"   // millis
#include "platform/platform_fs.h"   // fsSetRoot, fsMount, fsRootPath
#include "filesystem_fixture.h"
#include "unit/system_temp_dir.h"   // mm::systemTempDir: the system temp folder, which Android and Windows place elsewhere than /tmp

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <string>
#include <fstream>
#include <iterator>

namespace {
/// A FilesystemModule and a Layer named "Layer" on `scheduler`, set up: the boot a saved Layer.json is read into.
void bootLayer(mm::Scheduler& scheduler, mm::FilesystemModule*& fs, mm::Layer*& layer) {
    fs = new mm::FilesystemModule();
    fs->setTypeName("FilesystemModule");
    fs->setScheduler(&scheduler);
    layer = new mm::Layer();
    layer->setTypeName("Layer");
    layer->setName("Layer");
    scheduler.addModule(fs);
    scheduler.addModule(layer);
    scheduler.setup();
}

}  // namespace

// A root typed with a trailing separator, as a shell's tab completion leaves it, is the same directory: every file under it resolves.
TEST_CASE("A settings directory given with a trailing separator serves its files") {
    const std::string root = mm::systemTempDir() + "/mm_root_slash_" + std::to_string(mm::platform::millis());
    mm::platform::fsSetRoot((root + "/").c_str());
    REQUIRE(mm::platform::fsMount());
    CHECK(std::string(mm::platform::fsRootPath()) == root);
    CHECK(mm::platform::fsWriteAtomic("/a/b.txt", "x", 1));
    CHECK(mm::platform::fsExists("/a/b.txt"));

    mm::platform::fsSetRoot("");
    std::filesystem::remove_all(root);
}

// A preset apply reads its file through one open, since each lookup by path walks the folder on an ESP32 (about 17 ms on an S3): the size comes from the open handle.
TEST_CASE("A whole file reads in one piece, sized from its open handle, and one past its ceiling reads as absent") {
    const std::string root = mm::systemTempDir() + "/mm_root_whole_" + std::to_string(mm::platform::millis());
    mm::platform::fsSetRoot(root.c_str());
    REQUIRE(mm::platform::fsMount());
    const std::string text(5000, 'x');
    REQUIRE(mm::platform::fsWriteAtomic("/w.json", text.data(), text.size()));

    char* whole = mm::FilesystemModule::readWholeFile("/w.json");
    REQUIRE(whole);
    CHECK(std::string(whole) == text);   // past any one chunk, terminated
    mm::platform::free(whole);
    CHECK(mm::FilesystemModule::readWholeFile("/w.json", 4999) == nullptr);   // one byte over the ceiling
    char* atCeiling = mm::FilesystemModule::readWholeFile("/w.json", 5000);
    CHECK(atCeiling != nullptr);
    mm::platform::free(atCeiling);
    CHECK(mm::FilesystemModule::readWholeFile("/absent.json") == nullptr);

    mm::platform::fsSetRoot("");
    std::filesystem::remove_all(root);
}

// The settings directory is created when the filesystem mounts, so a shipped binary that starts in a fresh directory succeeds on its first write and every write after it.
TEST_CASE("A settings directory that does not exist yet is created when the filesystem mounts") {
    const std::string root = mm::systemTempDir() + "/mm_root_new_" + std::to_string(mm::platform::millis());
    std::filesystem::remove_all(root);
    REQUIRE_FALSE(std::filesystem::exists(root));

    mm::platform::fsSetRoot(root.c_str());
    CHECK(mm::platform::fsMount());
    CHECK(std::filesystem::is_directory(root));
    // Reported back, so a failure can name the directory it actually tried.
    CHECK(std::string(mm::platform::fsRootPath()) == root);

    mm::platform::fsSetRoot("");
    std::filesystem::remove_all(root);
}

// A root that exists and is a directory can still reject writes (a read-only extraction): a DIRECTORY where the probe file belongs blocks its creation and reaches the probe, past the is_directory check the case below covers.
TEST_CASE("A settings directory that rejects a write fails the mount, not just a missing one") {
    const std::string root = mm::systemTempDir() + "/mm_root_probe_" + std::to_string(mm::platform::millis());
    std::filesystem::remove_all(root);
    std::error_code ec;
    const auto blocker = std::filesystem::path(root) / ".mm-write-probe";
    std::filesystem::create_directories(blocker, ec);
    // Non-empty, so the pre-remove cannot clear it out of the way either.
    { std::ofstream f(blocker / "occupied.txt"); f << "x"; }
    REQUIRE(std::filesystem::is_directory(root));
    REQUIRE(std::filesystem::is_directory(blocker));

    mm::platform::fsSetRoot(root.c_str());
    CHECK_FALSE(mm::platform::fsMount());

    mm::platform::fsSetRoot("");
    std::filesystem::remove_all(root);
}

// MM_DATA_DIR wins over every other rule. This is the contract the test suite itself relies on: ctest sets it so a test can never write into the developer's real settings directory.
TEST_CASE("MM_DATA_DIR chooses the settings directory over any other rule") {
    const char* prior = std::getenv("MM_DATA_DIR");
    const std::string saved = prior ? prior : "";

    const std::string want = mm::systemTempDir() + "/mm_root_env_" + std::to_string(mm::platform::millis());
#ifdef _WIN32
    _putenv_s("MM_DATA_DIR", want.c_str());
#else
    setenv("MM_DATA_DIR", want.c_str(), 1);
#endif
    // Empty restores the DEFAULT, which is where the resolution rule is applied.
    mm::platform::fsSetRoot("");
    CHECK(std::string(mm::platform::fsRootPath()) == want);

    // Restore what ctest pinned. Leaving this set would hand every later case a root of its own choosing, quietly undoing the isolation this very case exists to prove.
#ifdef _WIN32
    _putenv_s("MM_DATA_DIR", saved.c_str());
#else
    if (saved.empty()) unsetenv("MM_DATA_DIR");
    else                setenv("MM_DATA_DIR", saved.c_str(), 1);
#endif
    mm::platform::fsSetRoot("");
    // Not an equality check against `saved`: with the variable unset the root correctly falls through to the next rule, so the thing worth asserting is that the override is gone.
    CHECK(std::string(mm::platform::fsRootPath()) != want);
    std::filesystem::remove_all(want);
}

// An unusable location is refused at mount, so the caller says "persistence disabled" once instead of a failed save per module per change; a plain file where the directory belongs stands in for read-only and protected folders.
TEST_CASE("A settings location that cannot be written to fails the mount, not every later save") {
    const std::string root = mm::systemTempDir() + "/mm_root_blocked_" + std::to_string(mm::platform::millis());
    std::filesystem::remove_all(root);
    // ofstream does not create parents, and on Windows "/tmp" is <drive>:\tmp, which need not exist. Without this the case depends on another test having created it first.
    std::error_code ec;
    std::filesystem::create_directories(std::filesystem::path(root).parent_path(), ec);
    { std::ofstream f(root); f << "a file, not a directory"; }
    REQUIRE(std::filesystem::is_regular_file(root));

    mm::platform::fsSetRoot(root.c_str());
    CHECK_FALSE(mm::platform::fsMount());

    mm::platform::fsSetRoot("");
    std::filesystem::remove_all(root);
}

// A module listing its scripts while binding its controls, as Drivers does so a saved palette resolves at load, needs the files: storage mounts when persistence attaches, before the first phase.
TEST_CASE("the storage mounts when persistence attaches, before any module binds its controls") {
    TempRoot temp("mount_early");
    const std::string config = std::string(temp.path) + mm::FilesystemModule::CONFIG_DIR;
    mm::Scheduler scheduler;
    auto* fs = new mm::FilesystemModule();
    fs->setTypeName("FilesystemModule");
    CHECK_FALSE(std::filesystem::exists(config));
    fs->setScheduler(&scheduler);
    CHECK(std::filesystem::is_directory(config));   // mounted, before the scheduler's first phase
    scheduler.addModule(fs);
    scheduler.setup();
    scheduler.release();
}

// Persistence round-trip: set deviceName, save with flush(), recreate Scheduler and modules on the same fsSetRoot path, load, assert; isolated from any real /.config/.
// @covers rule:moonmodule#persistence
TEST_CASE("FilesystemModule round-trip") {
    TempRoot temp("persist_test");
    const char* tmpRoot = temp.path.c_str();

    // Scheduler::release() deletes its modules, so they are heap-allocated. First run: set deviceName, save.
    {
        mm::Scheduler scheduler;
        auto* fs = new mm::FilesystemModule();
        auto* sys = new mm::SystemModule();
        sys->setTypeName("SystemModule");
        sys->setName("System");
        fs->setTypeName("FilesystemModule");
        fs->setScheduler(&scheduler);
        sys->setScheduler(&scheduler);
        scheduler.addModule(fs);
        scheduler.addModule(sys);
        scheduler.setup();

        // setup() derived MAC-based default; mutate it as if the UI did:
        for (uint8_t i = 0; i < sys->controls().count(); i++) {
            auto& c = sys->controls()[i];
            if (std::strcmp(c.name, "deviceName") == 0) {
                std::snprintf(static_cast<char*>(c.ptr), 9, "%s", "MM-ROUND");
                sys->markDirty();
                break;
            }
        }

        // flush() does the same work as tick1s() does once the debounce expires, but synchronously, used here to keep the test deterministic without wall-clock waits.
        fs->flush();

        char path[512];
        std::snprintf(path, sizeof(path), "%s/.config/SystemModule.json", tmpRoot);
        CHECK(std::filesystem::exists(path));

        scheduler.release();
    }

    // --- Second run: fresh modules, load from disk ---
    {
        mm::Scheduler scheduler;
        auto* fs = new mm::FilesystemModule();
        auto* sys = new mm::SystemModule();
        sys->setTypeName("SystemModule");
        sys->setName("System");
        fs->setTypeName("FilesystemModule");
        fs->setScheduler(&scheduler);
        sys->setScheduler(&scheduler);
        scheduler.addModule(fs);
        scheduler.addModule(sys);
        scheduler.setup();

        CHECK(std::strcmp(sys->deviceName(), "MM-ROUND") == 0);

        scheduler.release();
    }

    std::filesystem::remove_all(tmpRoot);
    mm::platform::fsSetRoot("."); // restore default
}

// Structural persistence: a hand-written Layer.json lists a module's children exactly (`$patch` replace, keyed by name), so a named child is created and children it leaves out are removed.
TEST_CASE("FilesystemModule structural load makes the live tree match the document") {
    TempRoot temp("struct_test", /*withConfig=*/true);
    const char* tmpRoot = temp.path.c_str();

    // ModuleFactory must know the types before reconciliation can construct them.
    mm::ModuleFactory::registerType<mm::Layer>("Layer");
    mm::ModuleFactory::registerType<mm::NoiseEffect>("NoiseEffect");
    mm::ModuleFactory::registerType<mm::GradientEffect>("GradientEffect");
    mm::ModuleFactory::registerType<mm::MultiplyModifier>("MultiplyModifier");

    // Write a Layer.json that asks for one child (GradientEffect at position 0).
    {
        std::ofstream f(std::string(tmpRoot) + "/.config/Layer.json");
        f << "{\"Layer\":{\"$patch\":\"replace\",\"channelsPerLight\":3,\"enabled\":true,"
             "\"Gradient\":{\"type\":\"GradientEffect\",\"enabled\":true}}}";
    }

    mm::Scheduler scheduler;
    auto* fs = new mm::FilesystemModule();
    fs->setTypeName("FilesystemModule");
    fs->setScheduler(&scheduler);

    // Build a live tree: Layer with Noise and Multiply. The document lists only Gradient, so we expect both removed and Gradient created.
    auto* layer = new mm::Layer();
    layer->setTypeName("Layer");
    layer->setName("Layer");
    auto* noise = new mm::NoiseEffect();
    noise->setTypeName("NoiseEffect");
    noise->setName("Noise");
    auto* mirror = new mm::MultiplyModifier();
    mirror->setTypeName("MultiplyModifier");
    mirror->setName("Multiply");
    layer->addChild(noise);
    layer->addChild(mirror);

    scheduler.addModule(fs);
    scheduler.addModule(layer);
    scheduler.setup();

    REQUIRE(layer->childCount() == 1);
    CHECK(std::strcmp(layer->child(0)->typeName(), "GradientEffect") == 0);

    scheduler.release();
    std::filesystem::remove_all(tmpRoot);
    mm::platform::fsSetRoot(".");
}

// A code-wired child (markWiredByCode) survives a load from older JSON that does not mention it, so a new firmware revision adding one (e.g. ImprovProvisioning under NetworkModule) is not trimmed for existing users.
TEST_CASE("FilesystemModule preserves code-wired children when JSON predates them") {
    TempRoot temp("wired_test", /*withConfig=*/true);
    const char* tmpRoot = temp.path.c_str();

    mm::ModuleFactory::registerType<mm::Layer>("Layer");
    mm::ModuleFactory::registerType<mm::GradientEffect>("GradientEffect");

    // Saved file: Layer with no children, the "old release" state.
    {
        std::ofstream f(std::string(tmpRoot) + "/.config/Layer.json");
        f << "{\"Layer\":{\"$patch\":\"replace\",\"channelsPerLight\":3,\"enabled\":true}}";
    }

    mm::Scheduler scheduler;
    auto* fs = new mm::FilesystemModule();
    fs->setTypeName("FilesystemModule");
    fs->setScheduler(&scheduler);

    // Live tree: Layer with a code-wired GradientEffect child. This mirrors what main.cpp does for NetworkModule + ImprovProvisioningModule.
    auto* layer = new mm::Layer();
    layer->setTypeName("Layer");
    layer->setName("Layer");
    auto* gradient = new mm::GradientEffect();
    gradient->setTypeName("GradientEffect");
    gradient->setName("Gradient");
    layer->addChild(gradient);
    gradient->markWiredByCode();

    scheduler.addModule(fs);
    scheduler.addModule(layer);
    scheduler.setup();

    // The code-wired GradientEffect must still be there after persistence load.
    REQUIRE(layer->childCount() == 1);
    CHECK(std::strcmp(layer->child(0)->typeName(), "GradientEffect") == 0);
    CHECK(layer->child(0)->isWiredByCode() == true);

    scheduler.release();
    std::filesystem::remove_all(tmpRoot);
    mm::platform::fsSetRoot(".");
}

// Companion to the wiredByCode case: a document naming a different type under a code-wired child's name keeps the wired child; the next save re-writes the file with the actual tree shape.
TEST_CASE("FilesystemModule does not replace code-wired child on type mismatch") {
    TempRoot temp("wired_replace_test", /*withConfig=*/true);
    const char* tmpRoot = temp.path.c_str();

    mm::ModuleFactory::registerType<mm::Layer>("Layer");
    mm::ModuleFactory::registerType<mm::GradientEffect>("GradientEffect");
    mm::ModuleFactory::registerType<mm::NoiseEffect>("NoiseEffect");

    // Saved file: a NoiseEffect under the name the firmware now wires a GradientEffect to, a stale shape from before the firmware moved a code-wired effect there.
    {
        std::ofstream f(std::string(tmpRoot) + "/.config/Layer.json");
        f << "{\"Layer\":{\"$patch\":\"replace\",\"channelsPerLight\":3,\"enabled\":true,"
             "\"Gradient\":{\"type\":\"NoiseEffect\",\"enabled\":true}}}";
    }

    mm::Scheduler scheduler;
    auto* fs = new mm::FilesystemModule();
    fs->setTypeName("FilesystemModule");
    fs->setScheduler(&scheduler);

    auto* layer = new mm::Layer();
    layer->setTypeName("Layer");
    layer->setName("Layer");
    auto* gradient = new mm::GradientEffect();
    gradient->setTypeName("GradientEffect");
    gradient->setName("Gradient");
    layer->addChild(gradient);
    gradient->markWiredByCode();

    scheduler.addModule(fs);
    scheduler.addModule(layer);
    scheduler.setup();

    // Code-wired child stays, the type mismatch did not trigger a replacement.
    REQUIRE(layer->childCount() == 1);
    CHECK(std::strcmp(layer->child(0)->typeName(), "GradientEffect") == 0);
    CHECK(layer->child(0)->isWiredByCode() == true);

    scheduler.release();
    std::filesystem::remove_all(tmpRoot);
    mm::platform::fsSetRoot(".");
}

// The board leaves migration to MIGRATING: a module it cannot place is named with where to look, and the entry says per release whether a backup is worth taking; the board itself prescribes no remedy.
TEST_CASE("the first module skipped at boot is named with its reason and a pointer to MIGRATING") {
    TempRoot temp("skipped_at_boot_test", /*withConfig=*/true);

    mm::ModuleFactory::registerType<mm::Layer>("Layer");
    mm::ModuleFactory::registerType<mm::NoiseEffect>("NoiseEffect");

    // Saved file: a child of a type this build does not carry, as a release that renamed it leaves behind.
    std::ofstream(std::string(temp.path) + "/.config/Layer.json") << "{\"Layer\":{\"$patch\":\"replace\",\"enabled\":true,\"Old\":{\"type\":\"NoSuchEffectXyz\",\"enabled\":true},\"Noise\":{\"type\":\"NoiseEffect\",\"enabled\":true}}}";

    mm::Scheduler scheduler;
    mm::FilesystemModule* fs = nullptr;
    mm::Layer* layer = nullptr;
    bootLayer(scheduler, fs, layer);

    REQUIRE(layer->childCount() == 1);   // the rest of the file applied
    REQUIRE(fs->skippedAtBoot() != nullptr);
    CHECK(std::strcmp(fs->skippedAtBoot(), "Layer.Old skipped at boot: unknown type; MIGRATING says what to do, before anything is saved") == 0);

    scheduler.release();
}

// The file keeps what boot skipped, for a backup to carry, until its module next saves; that save, after any one change, drops it, so the following boot names nothing.
TEST_CASE("a module skipped at boot stays named at every boot until its module saves once") {
    TempRoot temp("skipped_until_saved", /*withConfig=*/true);
    mm::ModuleFactory::registerType<mm::Layer>("Layer");
    mm::ModuleFactory::registerType<mm::NoiseEffect>("NoiseEffect");
    const std::string file = temp.path + "/.config/Layer.json";
    std::ofstream(file) << "{\"Layer\":{\"$patch\":\"replace\",\"enabled\":true,\"Old\":{\"type\":\"NoSuchEffectXyz\",\"enabled\":true},\"Noise\":{\"type\":\"NoiseEffect\",\"enabled\":true}}}";
    auto boot = [](bool change) {
        mm::Scheduler scheduler;
        mm::FilesystemModule* fs = nullptr;
        mm::Layer* layer = nullptr;
        bootLayer(scheduler, fs, layer);
        const bool named = fs->skippedAtBoot() != nullptr;
        if (change) { layer->markDirty(); fs->flush(); }
        scheduler.release();
        return named;
    };
    CHECK(boot(false));
    CHECK(boot(true));   // still in the file at the second boot, then the change saves the module
    CHECK_FALSE(boot(false));
    std::ifstream in(file);
    const std::string saved((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    CHECK(saved.find("NoSuchEffectXyz") == std::string::npos);
}

// Round-trip persistence with children: a saved Layer with several children reads back as valid JSON, with a comma between each child's "type" and its first member (regression: "type":"X""$patch").
TEST_CASE("FilesystemModule writes valid JSON with children") {
    TempRoot temp("write_test", /*withConfig=*/true);
    const char* tmpRoot = temp.path.c_str();

    mm::ModuleFactory::registerType<mm::Layer>("Layer");
    mm::ModuleFactory::registerType<mm::NoiseEffect>("NoiseEffect");
    mm::ModuleFactory::registerType<mm::MultiplyModifier>("MultiplyModifier");

    mm::Scheduler scheduler;
    auto* fs = new mm::FilesystemModule();
    fs->setTypeName("FilesystemModule");
    fs->setScheduler(&scheduler);
    auto* layer = new mm::Layer();
    layer->setTypeName("Layer");
    layer->setName("Layer");
    auto* mirror = new mm::MultiplyModifier();
    mirror->setTypeName("MultiplyModifier");
    mirror->setName("Multiply");
    auto* noise = new mm::NoiseEffect();
    noise->setTypeName("NoiseEffect");
    noise->setName("Noise");
    layer->addChild(mirror);
    layer->addChild(noise);

    scheduler.addModule(fs);
    scheduler.addModule(layer);
    scheduler.setup();

    // Mark dirty and flush so the file appears immediately.
    layer->markDirty();
    fs->flush();

    // Read back the raw file and verify both child "type" fields are followed by a comma before the next field.
    std::ifstream f(std::string(tmpRoot) + "/.config/Layer.json");
    std::string content((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    f.close();  // Windows holds an exclusive lock on open files — close before remove_all.
    CHECK(content.find("\"MultiplyModifier\",") != std::string::npos);
    CHECK(content.find("\"NoiseEffect\",") != std::string::npos);
    // The file is one document rooted at the module's name.
    CHECK(content.rfind("{\"Layer\":{", 0) == 0);
    // And the catastrophic "}{ or "X""Y syntactic shape must not appear.
    CHECK(content.find("\"\"") == std::string::npos);

    scheduler.release();
    std::filesystem::remove_all(tmpRoot);
    mm::platform::fsSetRoot(".");
}

// No size cap: a config larger than the old fixed 2 KB save buffer round-trips in full, because save serializes into a growable JsonSink and load reads a file-sized heap buffer.
TEST_CASE("FilesystemModule round-trips a config larger than the old 2 KB cap") {
    TempRoot temp("bigcfg_test", /*withConfig=*/true);
    const char* tmpRoot = temp.path.c_str();
    mm::ModuleFactory::registerType<mm::FixtureProfilesModule>("FixtureProfilesModule");

    uint32_t markerId = 0;
    {
        mm::Scheduler scheduler;
        auto* fs = new mm::FilesystemModule();
        fs->setTypeName("FilesystemModule");
        fs->setScheduler(&scheduler);
        auto* lp = new mm::FixtureProfilesModule();
        lp->setTypeName("FixtureProfilesModule");
        lp->setName("FixtureProfiles");
        scheduler.addModule(fs);
        scheduler.addModule(lp);
        scheduler.setup();   // seeds the built-ins

        // 15 wide (24-channel) custom profiles serialize far past the old 2 KB cap, and fit beside the built-ins under kMaxProfiles.
        for (int k = 0; k < 15; k++) {
            uint32_t id = 0;
            REQUIRE(lp->addListRow(id));
            lp->setListRowField(id, "channels", "{\"value\":24}");
            if (k == 0) {
                markerId = id;
                lp->setListRowField(id, "name", "{\"value\":\"MARKER\"}");
                lp->setListRowField(id, "ch5", "{\"value\":5}");   // Pan at ch5 — a distinctive pick
            }
        }
        lp->markDirty();
        fs->flush();

        // The saved file must exist AND be larger than the old 2048 cap (proving the cap is gone).
        const std::string path = std::string(tmpRoot) + "/.config/FixtureProfilesModule.json";
        REQUIRE(std::filesystem::exists(path));
        CHECK(std::filesystem::file_size(path) > 2048u);
        scheduler.release();
    }
    {
        // Fresh boot: load the big file (file-sized heap read) and confirm the wiring survived.
        mm::Scheduler scheduler;
        auto* fs = new mm::FilesystemModule();
        fs->setTypeName("FilesystemModule");
        fs->setScheduler(&scheduler);
        auto* lp = new mm::FixtureProfilesModule();
        lp->setTypeName("FixtureProfilesModule");
        lp->setName("FixtureProfiles");
        scheduler.addModule(fs);
        scheduler.addModule(lp);
        scheduler.setup();

        CHECK(lp->listRowCount() == 35);   // 20 built-ins + 15 custom, all restored
        mm::Correction c;
        REQUIRE(lp->deriveCorrection(markerId, 255, c));   // the marker profile resolves after reload
        CHECK(c.outChannels == 24);                        // its 24-channel width survived
        scheduler.release();
    }

    std::filesystem::remove_all(tmpRoot);
    mm::platform::fsSetRoot(".");
}

// Singleton survives the probe lifecycle: /api/types factory-creates and deletes a probe FilesystemModule, and its destructor must not clear the singleton, which setScheduler() registers rather than the constructor.
TEST_CASE("FilesystemModule singleton survives probe construct+destruct") {
    TempRoot temp("singleton_test", /*withConfig=*/true);
    const char* tmpRoot = temp.path.c_str();

    mm::ModuleFactory::registerType<mm::FilesystemModule>("FilesystemModule");
    mm::ModuleFactory::registerType<mm::Layer>("Layer");
    mm::ModuleFactory::registerType<mm::NoiseEffect>("NoiseEffect");

    mm::Scheduler scheduler;

    // 1) Real FS instance, registered via setScheduler (this is the singleton-binding path).
    auto* fs = new mm::FilesystemModule();
    fs->setTypeName("FilesystemModule");
    fs->setScheduler(&scheduler);

    auto* layer = new mm::Layer();
    layer->setTypeName("Layer");
    layer->setName("Layer");
    scheduler.addModule(fs);
    scheduler.addModule(layer);
    scheduler.setup();

    // 2) Mimic /api/types: factory-construct a probe FilesystemModule, then delete it. Before the fix, the probe's destructor cleared the static singleton because `instance_ == this` for the probe at destruction time.
    {
        auto* probe = mm::ModuleFactory::create("FilesystemModule");
        REQUIRE(probe != nullptr);
        delete probe;
    }

    // 3) After the probe died, noteDirty() must still reach the real singleton: mark Layer dirty + flush and the Layer.json file appears (a lost singleton makes flushPending() return early).
    layer->markDirty();
    mm::FilesystemModule::flushPending();

    std::ifstream f(std::string(tmpRoot) + "/.config/Layer.json");
    CHECK(f.is_open());
    f.close();  // Windows holds an exclusive lock on open files — close before remove_all.

    scheduler.release();
    std::filesystem::remove_all(tmpRoot);
    mm::platform::fsSetRoot(".");
}

// Int16 controls (GridLayout width/height, RegionModifier start/end) keep their saved value across load: a uint8 min/max defaulting to 0,0 would clamp them to 0 and load a 128x128 grid as 0x0.
TEST_CASE("FilesystemModule Int16 controls round-trip preserves the saved value") {
    TempRoot temp("int16_test", /*withConfig=*/true);
    const char* tmpRoot = temp.path.c_str();

    // Hand-write a RegionModifier.json with non-zero Int16 values (including negatives, which are legal on the wire) so the load path is exercised without needing a save-side step.
    std::ofstream out(std::string(tmpRoot) + "/.config/RegionModifier.json");
    out << "{\"Region\":{\"enabled\":true,\"startX\":42,\"startY\":-17,\"startZ\":0,"
        << "\"endX\":100,\"endY\":-100,\"endZ\":0}}";
    out.close();

    mm::Scheduler scheduler;
    auto* fs = new mm::FilesystemModule();
    fs->setTypeName("FilesystemModule");
    fs->setScheduler(&scheduler);
    auto* region = new mm::RegionModifier();
    region->setTypeName("RegionModifier");
    region->setName("Region");
    scheduler.addModule(fs);
    scheduler.addModule(region);
    scheduler.setup();

    CHECK(region->startX == 42);
    CHECK(region->startY == -17);
    CHECK(region->endX == 100);
    CHECK(region->endY == -100);

    scheduler.release();
    std::filesystem::remove_all(tmpRoot);
    mm::platform::fsSetRoot(".");
}

// A hub's look arrives as a live document at the frame boundary; the configured edit still waiting for its save goes to flash first, so the file keeps it and the live value stays in memory alone.
TEST_CASE("a live document a hub sends saves the configured edit still waiting first, so the file keeps the configured value") {
    KnobBench b("live_hub");
    REQUIRE(b.configureLevel());
    REQUIRE(b.sendLive());
    CHECK(b.knob->level == 200);
    CHECK(b.fileKeepsConfigured());
}

// A script pushing live documents while a slider on the same root is dragged would write flash on every push: a save an earlier live document triggered within the debounce window already took the file, and the live value lands in the pending save.
TEST_CASE("two live documents within the debounce window write the root's file once") {
    KnobBench b("live_rate");
    const auto configure = [&](int level) {
        REQUIRE(b.scheduler.setControl("Knob", "level", ("{\"value\":" + std::to_string(level) + "}").c_str()) == mm::Scheduler::SetControlResult::Ok);
    };
    mm::platform::setTestNowMs(1000000);
    configure(7);
    REQUIRE(b.sendLive());                                    // saves the configured 7
    CHECK(b.onDisk().find("\"level\":7") != std::string::npos);
    mm::platform::setTestNowMs(1000500);
    configure(9);
    REQUIRE(b.sendLive());                                    // inside the window: the live value lands in the debounced save
    CHECK(b.onDisk().find("\"level\":7") != std::string::npos);
    mm::platform::setTestNowMs(1000000 + mm::FilesystemModule::DEBOUNCE_MS + 100);
    configure(11);
    REQUIRE(b.sendLive());                                    // the window has passed: saves again
    CHECK(b.onDisk().find("\"level\":11") != std::string::npos);
    mm::platform::setTestNowMs(0);
}

// The window counts from the last save a live document triggered: a configured edit made after an ordinary save is still waiting when the next live document arrives, and goes to flash first.
TEST_CASE("a live document right after an ordinary save still saves the configured edit made since") {
    KnobBench b("live_after_ordinary");
    mm::platform::setTestNowMs(1000000);
    REQUIRE(b.scheduler.setControl("Knob", "level", "{\"value\":5}") == mm::Scheduler::SetControlResult::Ok);
    mm::FilesystemModule::flushPending();                     // an ordinary save
    CHECK(b.onDisk().find("\"level\":5") != std::string::npos);
    mm::platform::setTestNowMs(1000500);
    REQUIRE(b.configureLevel());                              // a configured 7 after it
    REQUIRE(b.sendLive());                                    // inside two seconds of the ordinary save
    CHECK(b.knob->level == 200);
    CHECK(b.fileKeepsConfigured());
    mm::platform::setTestNowMs(0);
}

// A live stream finding every file clean skips the save and its window, so an edit made during the stream is saved before the next live document overlays it.
TEST_CASE("a live document finding every file clean leaves the save window closed") {
    KnobBench b("live_nothing_waiting");
    mm::platform::setTestNowMs(1000000);
    REQUIRE(b.sendLive());                                    // every file clean: the save is skipped
    mm::platform::setTestNowMs(1000500);
    REQUIRE(b.configureLevel());                              // a configured 7 during the stream
    REQUIRE(b.sendLive());
    CHECK(b.knob->level == 200);
    CHECK(b.fileKeepsConfigured());
    mm::platform::setTestNowMs(0);
}

// One save-first window serves the whole document: the first root's save must not hide the second root's waiting edit from the save, or its live value reaches flash.
TEST_CASE("a live document naming two modules saves the waiting edit of each") {
    KnobBench b("live_two");
    REQUIRE(b.configureLevel());
    REQUIRE(b.scheduler.setControl("Other", "level", "{\"value\":9}") == mm::Scheduler::SetControlResult::Ok);
    const char* doc = R"({"Knob":{"level":200},"Other":{"level":201}})";
    const size_t n = std::strlen(doc) + 1;
    char* text = static_cast<char*>(mm::platform::alloc(n));
    REQUIRE(text);
    std::memcpy(text, doc, n);
    REQUIRE(b.scheduler.applyAtFrameBoundary(text, nullptr, 0, mm::StateSource::Live));
    b.scheduler.applyPendingAtBoundary();
    CHECK(b.other->level == 201);
    CHECK(b.fileKeepsConfigured());
    char path[64];
    REQUIRE(mm::FilesystemModule::pathFor(b.other, path, sizeof(path)));
    char* file = mm::FilesystemModule::readWholeFile(path);
    REQUIRE(file);
    const std::string other(file);
    mm::platform::free(file);
    CHECK(other.find("\"level\":9") != std::string::npos);
    CHECK(other.find("201") == std::string::npos);
}
