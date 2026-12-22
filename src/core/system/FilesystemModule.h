#pragma once


#include "core/module/MoonModule.h"

#include <atomic>

#include <cstddef>
#include <cstdint>

namespace mm {

class Scheduler;

/// The persistence engine: it writes control values to `/.config/*.json` and restores them on boot, so settings survive a reboot.
/// @card FilesystemModule.png
///
/// It is always loaded and runs first, so its load hook fires before any other module sets up. File Manager browses the stored files.
///
/// @technical
///
/// ## One state document per module, applied at load
///
/// A file is the same document a preset or `PATCH /api/state` carries, secrets included. Boot applies it as a stored file: unknown keys are skipped and logged, values clamp, and a wired module stays when the file predates it.
///
/// A script's own controls take their values once it has compiled. A flat-format file from older builds is read as the document it describes and saved as one until the release after next (see MIGRATING).
///
/// ## Saving is debounced, and bounded
///
/// Every successful mutation marks its module dirty, tree-shape changes included. A save waits for quiet, then writes each dirty subtree to a temporary file and renames it. A flag clears once its write succeeds, so a failure is retried.
///
/// ## Conditional controls, and the first boot
///
/// A module binds its whole control set and hides what does not apply; `defineControls()` reruns when a Select changes mode, so a conditional `hidden` flag re-evaluates. On the first boot no file exists, so each module keeps its defaults.
class FilesystemModule : public MoonModule {
public:
    static constexpr const char* CONFIG_DIR = "/.config";   ///< where every config file lives
    static constexpr size_t MAX_PATH = 64;                  ///< the longest path this module builds
    static constexpr uint32_t DEBOUNCE_MS = 2000;           ///< how long a save waits for quiet
    /// The ceiling on a deferred save, so a continuous writer cannot starve one forever.
    static constexpr uint32_t MAX_DEFER_MS = 10000;

    /// Age the ceiling clock, so a test need not sleep through it.
    void ageDirtyForTest(uint32_t ms) { firstDirtyMs_ -= ms; }

    /// The constructor leaves the singleton alone, which `setScheduler` registers.
    FilesystemModule() = default;
    /// Clear the singleton when this is the instance that registered it.
    ~FilesystemModule() override;

    /// Keep flushing whatever the enabled toggle says, so disabling this module cannot lose changes.
    bool respectsEnabled() const MM_NONBLOCKING override { return false; }

    /// Stay out of the UI: this is a pure engine, and FileManagerModule shows its status. @xref{conditional-controls-and-the-first-boot}
    bool appearsInUi() const override { return false; }

    /// Adopt the scheduler, register the singleton, wire the persistence hooks and mount the storage: before the lifecycle's first phase, since a module binding its controls may list its scripts.
    void setScheduler(Scheduler* s);
    /// Report whether the storage mounted, once.
    void setup() override;
    /// Once the debounce or the ceiling expires, write every dirty subtree. @xref{saving-is-debounced-and-bounded}
    void tick1s() MM_NONBLOCKING override;

    /// The live "last saved" buffer, which FileManagerModule binds its own control straight at.
    char* lastSavedStr() { return lastSaveStr_; }
    /// The first module boot could not place and why, which FileManagerModule shows as its status; null when every file loaded whole.
    const char* skippedAtBoot() const { return skippedStr_; }

    /// The live singleton, or null before the boot wiring registers it.
    static FilesystemModule* instance() { return instance_; }

    /// Save every dirty subtree now, which is the same work the debounce eventually does.
    void flush();

    /// Force the pending saves through from a static context, as the reboot handler does.
    static void flushPending();

    /// Write every file whose change waits for its save, unless a save an earlier live document triggered is younger than the debounce window; the save hook core calls once before a live document applies.
    static void saveWaiting();

    /// Delete `path` and everything under it, `depth` bounding the walk.
    static bool removeTree(const char* path, uint8_t depth = 0);

    /// A whole file in a heap buffer sized to it, null-terminated, which the caller frees; null when absent, empty, over `maxBytes` or out of memory. One open: on LittleFS each lookup by path walks the folder, about 17 ms on an ESP32-S3.
    static char* readWholeFile(const char* path, size_t maxBytes = SIZE_MAX);

    /// Build the config path for one top-level module.
    static bool pathFor(MoonModule* m, char* out, size_t n);

    /// Apply a written config file onto the running tree, so a restored backup needs no reboot.
    bool applyConfigFile(const char* path);

    /// Queue a written config file, which the next tick applies on the render task.
    bool requestConfigApply(const char* path);

    /// Apply any config file the upload path queued.
    void tick20ms() MM_NONBLOCKING override;

private:
    /// Record that something changed, which starts the debounce: MoonModule::markDirty() reaches it through its dirty hook, the one way a change asks for a save.
    static void noteDirty() MM_NONBLOCKING;
    static inline FilesystemModule* instance_ = nullptr;
    Scheduler* scheduler_ = nullptr;
    bool mounted_ = false;
    bool dirtyPending_ = false;
    /// Which top-level module a config path names, or a negative number for none.
    int moduleIndexForConfigPath(const char* path);
    std::atomic<uint32_t> pendingApplyMask_{0};   ///< one bit per module; the web task sets, the render tick consumes
    bool everSaved_ = false;       ///< false until the first successful save
    uint32_t lastDirtyMs_ = 0;     ///< when the most recent mark arrived, which the debounce measures from
    /// When the pending save first became dirty, stamped by the first mark after a flush.
    uint32_t firstDirtyMs_ = 0;
    bool liveSaved_ = false;       ///< a live document has triggered a save
    uint32_t lastLiveSaveMs_ = 0;  ///< when a live document last triggered a save, which the save-first window counts from
    uint32_t lastSaveMs_ = 0;      ///< when the last save landed, which the status string ages from
    char lastSaveStr_[24] = "never";  ///< the status string FileManagerModule reads
    char* skippedStr_ = nullptr;      ///< what skippedAtBoot() reads, allocated by the first boot load that skips
    bool skipSeen_ = false;           ///< a boot load skipped something, whether or not its message found memory

    // The module holds no standing buffer: each operation allocates and frees its own.

    /// Mount the storage and create the config directory, latched on success; false leaves persistence off.
    bool mountStorage();
    /// Refresh the status string from the age of the last save.
    void updateLastSavedStr();
    /// The C hook the scheduler calls, which forwards to the load below.
    static void loadAllHookTrampoline_(Scheduler* s);
    /// Read every module's file and apply it as boot's load. @xref{one-state-document-per-module-applied-at-load}
    void loadAll(Scheduler* s);
    /// Read one top-level module's file and apply it to that subtree.
    void loadSubtree(Scheduler& s, MoonModule* m);
    /// Serialize one subtree to its own file, atomically.
    bool saveSubtree(MoonModule* m);
    /// Save one top-level subtree when it is dirty, clearing its marks once the file is written; false when the write failed and the change still waits.
    bool saveIfDirty(MoonModule* m);
    /// Whether anything in this subtree is marked dirty.
    static bool subtreeDirty(MoonModule* m);
    /// Clear the dirty mark across a subtree, once its write has succeeded.
    static void clearSubtreeDirty(MoonModule* m);
};

} // namespace mm
