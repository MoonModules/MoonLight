#pragma once

#include "core/util/ScratchBuffer.h"

#include <cstddef>
#include <cstdint>

namespace mm {

class ControlList;
class MoonModule;

/// Recursive sorted file list shared by local media PictureSources (GIF, Video).
///
/// Allocates path storage in ScratchBuffers bound to `owner` only while scanned, and frees all dynamic memory on `release()`.
class MediaFileList {
public:
    /// Maximum number of matching files kept in the list.
    static constexpr uint8_t kMaxFiles = 64;
    /// Maximum byte length of a stored file path, including NUL.
    static constexpr size_t kPathCap = 128;
    /// Maximum directory recursion depth during a filesystem scan.
    static constexpr uint8_t kMaxScanDepth = 6;

    /// Predicate selecting filenames to include in the scan.
    using MatchFn = bool (*)(const char* name);

    /// Construct an empty file list bound to `owner`.
    explicit MediaFileList(MoonModule& owner);

    /// Rescan `/` for files matching `match`, sort alphabetically, and preserve `selectedIndex` when the prior path still exists.
    void rescan(MatchFn match, uint8_t& selectedIndex);

    /// Free all dynamic buffers and reset scan state.
    void release();

    /// Mark the list stale so the next enabled defineControls()/open() triggers a rescan.
    void markStale() { scanned_ = false; }

    /// Return true when the list has yet to be scanned or was released.
    bool needsScan() const { return !scanned_ || !fileNames_; }
    /// Return the number of files stored in the list.
    uint8_t count() const { return fileCount_; }
    /// Return true when a scan hit `kMaxFiles` and skipped additional entries.
    bool skipped() const { return scanSkipped_; }
    /// Return the full path at `index`, or nullptr when out of range.
    const char* path(uint8_t index) const;
    /// Return the array of display option labels matching `count()`.
    const char* const* options() const { return fileOpts_.data(); }

    /// Return the filename component after the last '/'.
    static const char* baseName(const char* path);
    /// Case-insensitive extension check (e.g. `hasExtension(path, ".mp4")`).
    static bool hasExtension(const char* path, const char* ext);
    /// Register file selector plus speed, loop, and paused controls for a local media source.
    void addPlaybackControls(ControlList& controls, uint8_t& fileIndex, uint16_t& speed, bool& loop, bool& paused);
    /// Return true when `controlName` is a live playback knob (speed, loop, or paused).
    static bool isPlaybackControl(const char* controlName);
    /// ByteSource read callback forwarding to `platform::fsReadStreamRead`.
    static int readFsStream(void* ctx, uint8_t* dst, size_t maxLen);

private:
    void visitEntry(const char* dir, const char* name, bool isDir, uint8_t depth, MatchFn match);
    void scanDir(const char* dir, uint8_t depth, MatchFn match);
    void restoreSelection(const char* previous, uint8_t& selectedIndex) const;

    ScratchBuffer<char> fileNames_;
    ScratchBuffer<const char*> fileOpts_;
    uint8_t fileCount_ = 0;
    bool scanned_ = false;
    bool scanSkipped_ = false;
};

}  // namespace mm
