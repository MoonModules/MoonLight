#pragma once

/// The FilesystemModule tests' fixture: a settings folder of its own per test, `<temp>/mm_<tag>_<millis>`, with the filesystem pointed at it for the test's life and removed after.

#include "core/module/Scheduler.h"
#include "core/system/FilesystemModule.h"
#include "platform/platform_clock.h"   // millis
#include "platform/platform_fs.h"   // fsSetRoot
#include "platform/platform_heap.h"   // alloc, free
#include "unit/system_temp_dir.h"   // mm::systemTempDir: the system temp folder, which Android and Windows place elsewhere than /tmp

#include <cstdio>
#include <cstring>   // strlen, memcpy
#include <filesystem>
#include <string>

namespace {
struct TempRoot {
    std::string path;   ///< the folder, `<temp>/mm_<tag>_<millis>`
    /// Make the folder, `/.config` in it when `withConfig`, and point the filesystem at it.
    explicit TempRoot(const char* tag, bool withConfig = false) {
        path = mm::systemTempDir() + "/mm_" + tag + "_" + std::to_string(mm::platform::millis());
        std::filesystem::remove_all(path);
        if (withConfig) std::filesystem::create_directories(path + "/.config");
        mm::platform::fsSetRoot(path.c_str());
    }
    /// Point the filesystem back at its default and remove the folder.
    ~TempRoot() {
        mm::platform::fsSetRoot("");
        std::filesystem::remove_all(path);
    }
    /// Non-copyable: one test owns one folder.
    TempRoot(const TempRoot&) = delete;
    /// Non-assignable, for the same reason.
    TempRoot& operator=(const TempRoot&) = delete;
};

/// A FilesystemModule and one top-level `Knob` with a `level` control, set up over a settings folder of its own: the bench a live write meeting a waiting save is measured on.
struct KnobBench {
    /// The top-level module whose file the bench reads.
    struct Knob : public mm::MoonModule {
        uint8_t level = 0;   ///< the one control, configured or live
        /// Its one control, level.
        void defineControls() override { controls_.addControl("level", level, 0, 255); }
    };
    TempRoot temp;               ///< the data folder the bench writes into
    mm::Scheduler scheduler;     ///< runs the filesystem module and the knob
    Knob* knob = new Knob();     ///< the scheduler owns it once added
    Knob* other = new Knob();    ///< a second top-level module, `Other`, with a file of its own
    /// A filesystem module and the knob, set up in a data folder named by tag.
    explicit KnobBench(const char* tag) : temp(tag, true) {
        auto* fs = new mm::FilesystemModule();
        fs->setTypeName("FilesystemModule");
        fs->setScheduler(&scheduler);
        knob->setTypeName("Knob");
        knob->setName("Knob");
        scheduler.addModule(fs);
        other->setTypeName("KnobTwo");
        other->setName("Other");
        scheduler.addModule(knob);
        scheduler.addModule(other);
        scheduler.setup();
    }
    /// Releases the modules, so the filesystem module writes what still waits.
    ~KnobBench() { scheduler.release(); }
    /// The live document a show sends: a level the configured one is not.
    static constexpr const char* kLiveLevel = R"({"Knob":{"level":200}})";
    /// Set the level as a configured edit, which waits for its save; true once it took.
    bool configureLevel() { return scheduler.setControl("Knob", "level", "{\"value\":7}") == mm::Scheduler::SetControlResult::Ok; }
    /// Whether the knob's file holds the configured level and leaves the live one out.
    bool fileKeepsConfigured() {
        const std::string file = saved();
        return file.find("\"level\":7") != std::string::npos && file.find("200") == std::string::npos;
    }
    /// Send the live document as a hub does, applied at the next frame boundary; true once it took.
    bool sendLive() {
        const size_t n = std::strlen(kLiveLevel) + 1;
        char* text = static_cast<char*>(mm::platform::alloc(n));
        if (!text) return false;
        std::memcpy(text, kLiveLevel, n);
        if (!scheduler.applyAtFrameBoundary(text, nullptr, 0, mm::StateSource::Live)) return false;
        scheduler.applyPendingAtBoundary();
        return true;
    }
    /// The knob's file once every waiting save is written, empty when it has none.
    std::string saved() {
        mm::FilesystemModule::flushPending();
        return onDisk();
    }
    /// The knob's file as it stands, with the waiting saves still waiting; empty when it has none.
    std::string onDisk() {
        char path[64];
        if (!mm::FilesystemModule::pathFor(knob, path, sizeof(path))) return {};
        char* text = mm::FilesystemModule::readWholeFile(path);
        const std::string out = text ? text : "";
        mm::platform::free(text);
        return out;
    }
};
}  // namespace
