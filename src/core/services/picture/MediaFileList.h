#pragma once

#include "core/util/ScratchBuffer.h"

#include <cstddef>
#include <cstdint>

namespace mm {

class MoonModule;

/// Recursive sorted file list shared by local media PictureSources (GIF, Video).
///
/// Allocates path storage in ScratchBuffers bound to `owner` only while scanned,
/// and frees all dynamic memory on `release()`.
class MediaFileList {
public:
    static constexpr uint8_t kMaxFiles = 64;
    static constexpr size_t kPathCap = 128;
    static constexpr uint8_t kMaxScanDepth = 6;

    using MatchFn = bool (*)(const char* name);

    explicit MediaFileList(MoonModule& owner);

    /// Rescan `/` recursively for files matching `match`, sorting alphabetically and
    /// preserving the previously selected path in `selectedIndex` when it still exists.
    void rescan(MatchFn match, uint8_t& selectedIndex);

    /// Free all dynamic buffers and reset scan state.
    void release();

    /// Mark the list stale so the next enabled defineControls()/open() triggers a rescan.
    void markStale() { scanned_ = false; }

    bool needsScan() const { return !scanned_ || !fileNames_; }
    uint8_t count() const { return fileCount_; }
    bool skipped() const { return scanSkipped_; }
    const char* path(uint8_t index) const;
    const char* const* options() const { return fileOpts_.data(); }

    /// Return the filename component after the last '/'.
    static const char* baseName(const char* path);
    /// Case-insensitive extension check (e.g. `hasExtension(path, ".mp4")`).
    static bool hasExtension(const char* path, const char* ext);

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
