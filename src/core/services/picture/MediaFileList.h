#pragma once

#include "core/module/Control.h"   // ControlList: the playback controls the recorded sources publish
#include "core/services/picture/PictureSource.h"
#include "core/util/ScratchBuffer.h"

#include <atomic>
#include <cstddef>
#include <cstdint>

namespace mm {

class MoonModule;

/// Recursive sorted file list shared by local media PictureSources (GIF, Video).
///
/// Path storage grows in ScratchBuffers bound to `owner` as a scan finds files, so it holds what the folders hold, and `release()` frees it all.
class MediaFileList {
public:
    /// Maximum number of matching files kept in the list.
    static constexpr uint8_t kMaxFiles = 64;
    /// Maximum byte length of a stored file path, including NUL.
    static constexpr size_t kPathCap = 128;
    /// A listed path is a select's label, so it fits one.
    static_assert(kPathCap - 1 <= kMaxLabel, "a listed path is a select's label, saved and matched whole");
    /// Maximum directory recursion depth during a filesystem scan.
    static constexpr uint8_t kMaxScanDepth = 6;

    /// Predicate selecting filenames to include in the scan.
    using MatchFn = bool (*)(const char* name);

    /// Construct an empty file list bound to `owner`.
    explicit MediaFileList(MoonModule& owner);

    /// Rescan `/` for files matching `match`, sort alphabetically, and keep `selectedIndex` on its file: the one kept, else the one held. A pick the scan misses stays listed.
    void rescan(MatchFn match, uint8_t& selectedIndex);

    /// Free all dynamic buffers and reset scan state, keeping the path at `selectedIndex` as the selection a disabled service shows, saves and returns to.
    void release(uint8_t selectedIndex);

    /// Mark the list stale so the next enabled defineControls()/open() triggers a rescan.
    void markStale() { scanned_ = false; }

    /// Return true when the list has yet to be scanned, was released, or lost its storage to the module's release.
    bool needsScan() const { return !scanned_ || (fileCount_ > 0 && !fileNames_); }
    /// Return the number of files stored in the list.
    uint8_t count() const { return fileCount_; }
    /// Return true when a scan left an entry out: a path of `kPathCap` bytes or more, or a matching file past `kMaxFiles`.
    bool skipped() const { return scanSkipped_; }
    /// Return the full path at `index`, or nullptr when out of range.
    const char* path(uint8_t index) const MM_NONBLOCKING;
    /// Return the array of display option labels matching `count()`.
    const char* const* options() const { return fileOpts_.data(); }
    /// The path the next scan selects: kept at the release, loaded from the saved state while the list is gone, or a label no option names; the `file` control holds it while the list is gone.
    char* keptPath() { return kept_; }

    /// Return the filename component after the last '/'.
    static const char* baseName(const char* path) MM_NONBLOCKING;
    /// Case-insensitive extension check (e.g. `hasExtension(path, ".mp4")`).
    static bool hasExtension(const char* path, const char* ext);
    /// Return true when `controlName` is a live playback knob (speed, loop, or paused).
    static bool isPlaybackControl(const char* controlName);
    /// ByteSource read callback forwarding to `platform::fsReadStreamRead`.
    static int readFsStream(void* ctx, uint8_t* dst, size_t maxLen);

private:
    struct ScanLevel;
    /// Take one entry of the folder being listed: a matching file joins the list, a folder waits for the walk after the listing.
    static void collectEntry(const char* name, bool isDir, uint32_t size, void* user);
    /// Add a file's path, false when memory refuses or the list is full.
    bool addFile(const char* path);
    void scanDir(const char* dir, uint8_t depth, MatchFn match);
    void restoreSelection(const char* previous, uint8_t& selectedIndex) const;
    /// List the pick the scan missed, so a pick that is away stays the selection and fails to open rather than another file playing in its place.
    void keepAway(const char* previous);

    MoonModule& owner_;   ///< what the scan's folder lists are accounted to
    ScratchBuffer<char> fileNames_;
    ScratchBuffer<const char*> fileOpts_;
    char kept_[kPathCap] = {};
    uint8_t fileCount_ = 0;
    bool scanned_ = false;
    bool scanSkipped_ = false;
};

/// Monotonic playback clock for recorded media sources so frame index, loop, and seek are arithmetic.
struct MediaClock {
    /// Reset media position to 0 ms anchored at wall-clock `nowMs`.
    void reset(uint32_t nowMs) {
        mediaMs_ = 0;
        lastWallMs_ = nowMs;
        accumRem_ = 0;
    }
    /// Anchor wall clock to `nowMs` while paused so media position stays frozen.
    void hold(uint32_t nowMs) { lastWallMs_ = nowMs; }
    /// Advance media time from `nowMs` scaled by `speedPct` (10..400) and return elapsed media milliseconds.
    uint64_t advance(uint32_t nowMs, uint16_t speedPct) {
        const uint32_t dt = nowMs - lastWallMs_;
        lastWallMs_ = nowMs;
        const uint32_t spd = speedPct >= 10u ? speedPct : 10u;
        const uint64_t num = static_cast<uint64_t>(dt) * spd + accumRem_;
        mediaMs_ += num / 100u;
        accumRem_ = static_cast<uint32_t>(num % 100u);
        return mediaMs_;
    }
    /// Return current elapsed media time in milliseconds.
    uint64_t positionMs() const { return mediaMs_; }
    /// Seek directly to `posMs` media milliseconds anchored at `nowMs`.
    void seek(uint64_t posMs, uint32_t nowMs) {
        mediaMs_ = posMs;
        lastWallMs_ = nowMs;
        accumRem_ = 0;
    }
    /// Compute wall-clock milliseconds to sleep until `targetMediaMs` at `speedPct`, capped at `maxWaitMs`.
    uint32_t wallWaitMs(uint64_t targetMediaMs, uint16_t speedPct, uint32_t maxWaitMs) const {
        if (targetMediaMs <= mediaMs_) return 0;
        const uint64_t remMedia = targetMediaMs - mediaMs_;
        const uint32_t spd = speedPct >= 10u ? speedPct : 10u;
        const uint64_t wait = (remMedia * 100u - accumRem_ + spd - 1u) / spd;   // less the fraction of a media millisecond the clock already holds
        return wait < maxWaitMs ? static_cast<uint32_t>(wait) : maxWaitMs;
    }

private:
    uint64_t mediaMs_ = 0;
    uint32_t lastWallMs_ = 0;
    uint32_t accumRem_ = 0;
};

/// Shared playback control values and worker-safe atomic mirrors for recorded PictureSources.
struct PlaybackKnobs {
    /// Worker lifecycle states mirrored to the main thread for status display.
    enum State : uint8_t { kPlaying, kPaused, kStill, kFinished, kError };

    /// The media file to play, from the filesystem.
    /// @guide The list holds the matching files under the filesystem root, sorted by name: up to 64 files, in folders up to six deep, each path under 128 characters. A file added or removed shows on the next rescan, and the selection follows its file; a picked file that is gone stays listed, so its open fails rather than another file playing. A disabled service lists the picked file alone and plays it again once enabled.
    uint8_t fileIndex = 0;
    /// Playback speed in percent of the file's own.
    uint16_t speed = 100;
    /// Start again from the first frame after the last.
    bool loop = true;
    /// Hold the current frame.
    bool paused = false;

    /// Atomic mirror of `speed` read by the worker task.
    std::atomic<uint16_t> speedAtom{100};
    /// Atomic mirror of `loop` read by the worker task.
    std::atomic<bool> loopAtom{true};
    /// Atomic mirror of `paused` read by the worker task.
    std::atomic<bool> pausedAtom{false};
    /// Atomic worker playback state read on the main thread in `tick1s()`.
    std::atomic<uint8_t> stateAtom{kPlaying};
    /// Atomic error message pointer published by the worker task on decode failure.
    std::atomic<const char*> errorAtom{nullptr};
    /// Total frames decoded since the latest `open()`.
    std::atomic<uint32_t> framesDecoded{0};

    /// Copy control values into their atomic mirrors at the start of `open()`.
    void syncToAtomics();
    /// Propagate a live speed, loop, or paused control change into its atomic mirror.
    bool applyControlChange(const char* controlName);
    /// Format status text for the current state into `out` and return severity warning flag.
    bool formatStateStatus(const MediaFileList& files, uint16_t w, uint16_t h,
                           const char* errPrefix, char* out, size_t outCap) const MM_NONBLOCKING;
};

/// Shared base for recorded file PictureSources (GIF, Video) owning the file scanner, clock, and playback knobs.
class RecordedPictureSource : public PictureSource {
public:
    /// Construct recorded-source helpers bound to `owner` for ScratchBuffer accounting.
    explicit RecordedPictureSource(MoonModule& owner) : files_(owner) {}

    /// Runs on the pinned worker task rather than the nonblocking render loop.
    bool runsInTask() const override { return true; }
    /// Recorded file source rather than a live capture stream.
    bool isLive() const MM_NONBLOCKING override { return false; }
    /// Worker stack size in bytes for streaming file reads and frame decoding.
    uint32_t workerStackBytes() const override { return 6144; }

    /// Return the selected file index in the scanned file list.
    uint8_t fileIndex() const { return knobs_.fileIndex; }
    /// Return the playback speed percentage (10..400).
    uint16_t speed() const { return knobs_.speed; }
    /// Return true when looping is enabled.
    bool loop() const { return knobs_.loop; }
    /// Return true when playback is paused.
    bool paused() const { return knobs_.paused; }
    /// Return the total number of frames decoded since open().
    uint32_t framesDecoded() const { return knobs_.framesDecoded.load(std::memory_order_relaxed); }
    /// Return the number of discovered media files.
    uint8_t scannedFileCount() const { return files_.count(); }
    /// Return the scanned file path at `idx`, or nullptr if out of range.
    const char* scannedFile(uint8_t idx) const { return files_.path(idx); }

    /// Set the selected file index directly in unit tests.
    void setFileIndexForTest(uint8_t idx) { knobs_.fileIndex = idx; }
    /// Set playback speed percentage directly in unit tests.
    void setSpeedForTest(uint16_t pct) { knobs_.speed = pct; knobs_.speedAtom.store(pct, std::memory_order_relaxed); }
    /// Set loop mode directly in unit tests.
    void setLoopForTest(bool on) { knobs_.loop = on; knobs_.loopAtom.store(on, std::memory_order_relaxed); }
    /// Set paused state directly in unit tests.
    void setPausedForTest(bool on) { knobs_.paused = on; knobs_.pausedAtom.store(on, std::memory_order_relaxed); }

protected:
    /// A matching file changed: the list is scanned again, here while no worker reads it, else at the prepare this asks for, which stops the worker first.
    void onMediaFileChanged(PictureSourceHost& host, MediaFileList::MatchFn match) {
        files_.markStale();
        if (!host.owner().effectivelyEnabled()) return;
        if (!host.workerRunning()) rescanIfStale(host, match);
        host.requestServicePrepare();
    }
    /// Scan a stale list as the source opens, its worker stopped, and publish the file options again.
    void rescanIfStale(PictureSourceHost& host, MediaFileList::MatchFn match) {
        if (!files_.needsScan()) return;
        files_.rescan(match, knobs_.fileIndex);
        host.rebuildServiceControls();
    }

    /// Publish the file selector and the speed, loop and paused controls, the knobs every recorded source plays by.
    void addPlaybackControls(ControlList& controls) {
        if (files_.count() > 0 && files_.options()) {
            controls.addSelect("file", knobs_.fileIndex, files_.options(), files_.count());
            controls.setPersistLabel(static_cast<uint8_t>(controls.count() - 1));
        } else {
            // The path itself, read-only, in the form a saved label takes: a state loaded while the list is gone lands here, and the next scan returns to it.
            controls.addText("file", files_.keptPath(), MediaFileList::kPathCap);
            controls.setReadOnly(static_cast<uint8_t>(controls.count() - 1), true);
        }
        controls.addControl("speed", knobs_.speed, 10, 400);
        controls.setUnit(controls.count() - 1, "%");
        controls.addControl("loop", knobs_.loop);
        controls.addControl("paused", knobs_.paused);
    }

    /// Recursive sorted file list scanned for matching media extensions.
    MediaFileList files_;
    /// Monotonic playback clock for arithmetic frame timing and looping.
    MediaClock clock_{};
    /// Playback controls and worker-safe atomic mirrors.
    PlaybackKnobs knobs_{};
};

}  // namespace mm
