/// Recursive sorted file scanner shared by local media PictureSources (GIF, Video).
#include "core/services/picture/MediaFileList.h"
#include "core/module/Control.h"
#include "core/util/format.h"
#include "platform/platform_fs.h"
#include "platform/platform_heap.h"

#include <cstdlib>
#include <cstring>

namespace mm {

namespace {

void copyBounded(char* dst, size_t dstCap, const char* src) {
    if (dstCap == 0) return;
    size_t n = std::strlen(src);
    if (n >= dstCap) n = dstCap - 1;
    std::memcpy(dst, src, n);
    dst[n] = '\0';
}

bool joinPath(const char* dir, const char* name, char* out, size_t outCap) {
    const size_t dirLen = std::strlen(dir);
    const size_t needsSlash = (dirLen == 0 || dir[dirLen - 1] != '/') ? 1 : 0;
    const bool fits = dirLen + needsSlash + std::strlen(name) < outCap;
    size_t n = dirLen < outCap ? dirLen : (outCap > 0 ? outCap - 1 : 0);
    std::memcpy(out, dir, n);
    if (needsSlash && n < outCap) { out[n] = '/'; n++; }
    if (n < outCap) copyBounded(out + n, outCap - n, name);
    else if (outCap > 0) out[outCap - 1] = '\0';
    return fits;
}

char toLowerAscii(char c) {
    return (c >= 'A' && c <= 'Z') ? static_cast<char>(c + ('a' - 'A')) : c;
}

}  // namespace

/// One folder being listed: its path, what matches, and its subfolders' paths packed one after the other, sized to what it holds.
struct MediaFileList::ScanLevel {
    MediaFileList& list;
    const char* dir;
    MatchFn match;
    ScratchBuffer<char> subdirs;
    size_t used = 0;
};

MediaFileList::MediaFileList(MoonModule& owner)
    : owner_(owner), fileNames_(owner), fileOpts_(owner) {}

const char* MediaFileList::baseName(const char* path) MM_NONBLOCKING {
    if (!path) return "";
    const char* slash = std::strrchr(path, '/');
    return slash ? slash + 1 : path;
}

bool MediaFileList::hasExtension(const char* path, const char* ext) {
    if (!path || !ext) return false;
    const size_t pathLen = std::strlen(path);
    const size_t extLen = std::strlen(ext);
    if (pathLen < extLen || extLen == 0) return false;
    const char* tail = path + (pathLen - extLen);
    for (size_t i = 0; i < extLen; i++) {
        if (toLowerAscii(tail[i]) != toLowerAscii(ext[i])) return false;
    }
    return true;
}

const char* MediaFileList::path(uint8_t index) const MM_NONBLOCKING {
    if (!fileNames_ || index >= fileCount_) return nullptr;
    return fileNames_.data() + static_cast<size_t>(index) * kPathCap;
}

bool MediaFileList::addFile(const char* path) {
    if (fileCount_ >= kMaxFiles) { scanSkipped_ = true; return false; }
    if (!fileNames_.ensure((static_cast<size_t>(fileCount_) + 1) * kPathCap)) { scanned_ = false; return false; }   // memory refused: the list stays stale, so the next open scans again
    copyBounded(fileNames_.data() + static_cast<size_t>(fileCount_) * kPathCap, kPathCap, path);
    fileCount_++;
    return true;
}

void MediaFileList::collectEntry(const char* name, bool isDir, uint32_t, void* user) {
    auto& lvl = *static_cast<ScanLevel*>(user);
    if (!name || name[0] == '.') return;
    if (!isDir && !(lvl.match && lvl.match(name))) return;   // a folder full of other files costs a name compare each
    char child[kPathCap];
    if (!joinPath(lvl.dir, name, child, sizeof(child))) { lvl.list.scanSkipped_ = true; return; }
    if (!isDir) { lvl.list.addFile(child); return; }
    // A folder is walked once this listing closes, since a listing open inside another is what a filesystem may refuse.
    const size_t len = std::strlen(child) + 1;
    if (!lvl.subdirs.ensure(lvl.used + len)) { lvl.list.scanned_ = false; return; }
    std::memcpy(lvl.subdirs.data() + lvl.used, child, len);
    lvl.used += len;
}

void MediaFileList::scanDir(const char* dir, uint8_t depth, MatchFn match) {
    if (depth > kMaxScanDepth || fileCount_ >= kMaxFiles) return;
    ScanLevel lvl{*this, dir, match, ScratchBuffer<char>(owner_)};
    platform::fsList(dir, &collectEntry, &lvl);
    for (size_t at = 0; at < lvl.used && fileCount_ < kMaxFiles; at += std::strlen(lvl.subdirs.data() + at) + 1)
        scanDir(lvl.subdirs.data() + at, static_cast<uint8_t>(depth + 1), match);
}

void MediaFileList::restoreSelection(const char* previous, uint8_t& selectedIndex) const {
    if (previous[0]) {
        for (uint8_t i = 0; i < fileCount_; i++) {
            const char* p = path(i);
            if (p && std::strcmp(p, previous) == 0) { selectedIndex = i; return; }
        }
    }
    if (fileCount_ > 0 && selectedIndex >= fileCount_) selectedIndex = 0;
}

void MediaFileList::keepAway(const char* previous) {
    if (!previous[0]) return;
    for (uint8_t i = 0; i < fileCount_; i++)
        if (std::strcmp(path(i), previous) == 0) return;
    if (fileCount_ >= kMaxFiles) { fileCount_--; scanSkipped_ = true; }   // a full list gives its last place to the pick, and says a file is left out
    addFile(previous);
}

void MediaFileList::rescan(MatchFn match, uint8_t& selectedIndex) {
    char previous[kPathCap] = {};
    const char* cur = path(selectedIndex);
    copyBounded(previous, sizeof(previous), kept_[0] ? kept_ : cur ? cur : "");
    fileCount_ = 0;
    scanSkipped_ = false;
    scanned_ = true;
    fileNames_.resize(0);
    fileOpts_.resize(0);
    scanDir("/", 0, match);
    keepAway(previous);
    if (fileCount_ > 0 && !fileOpts_.resize(fileCount_)) {   // one label per file found
        fileNames_.resize(0);
        fileCount_ = 0;
        scanned_ = false;
        return;
    }
    if (fileCount_ > 1) {
        std::qsort(fileNames_.data(), fileCount_, kPathCap,
                   [](const void* a, const void* b) {
                       return std::strcmp(static_cast<const char*>(a), static_cast<const char*>(b));
                   });
    }
    for (uint8_t i = 0; i < fileCount_; i++) fileOpts_[i] = path(i);
    restoreSelection(previous, selectedIndex);
    if (scanned_) kept_[0] = '\0';   // the list holds the pick now; a scan memory cut short keeps it for the retry
}

void MediaFileList::release(uint8_t selectedIndex) {
    if (const char* cur = path(selectedIndex)) copyBounded(kept_, sizeof(kept_), cur);
    scanned_ = false;
    scanSkipped_ = false;
    fileCount_ = 0;
    fileNames_.resize(0);
    fileOpts_.resize(0);
}

bool MediaFileList::isPlaybackControl(const char* controlName) {
    if (!controlName) return false;
    return std::strcmp(controlName, "speed") == 0
        || std::strcmp(controlName, "loop") == 0
        || std::strcmp(controlName, "paused") == 0;
}

int MediaFileList::readFsStream(void* ctx, uint8_t* dst, size_t maxLen) {
    auto* s = static_cast<platform::FsReadStream*>(ctx);
    return platform::fsReadStreamRead(*s, reinterpret_cast<char*>(dst), maxLen);
}

void PlaybackKnobs::syncToAtomics() {
    speedAtom.store(speed, std::memory_order_relaxed);
    loopAtom.store(loop, std::memory_order_relaxed);
    pausedAtom.store(paused, std::memory_order_relaxed);
    framesDecoded.store(0, std::memory_order_relaxed);
    errorAtom.store(nullptr, std::memory_order_relaxed);
    stateAtom.store(paused ? kPaused : kPlaying, std::memory_order_relaxed);
}

bool PlaybackKnobs::applyControlChange(const char* controlName) {
    if (!controlName) return false;
    if (std::strcmp(controlName, "speed") == 0) {
        speedAtom.store(speed, std::memory_order_relaxed);
        return false;
    }
    if (std::strcmp(controlName, "loop") == 0) {
        loopAtom.store(loop, std::memory_order_relaxed);
        return false;
    }
    if (std::strcmp(controlName, "paused") == 0) {
        pausedAtom.store(paused, std::memory_order_relaxed);
        // Compare-and-exchange, so a state the worker stores meanwhile (an error, the end) stays.
        const uint8_t want = paused ? kPaused : kPlaying;
        uint8_t cur = stateAtom.load(std::memory_order_relaxed);
        while ((cur == kPlaying || cur == kPaused)
               && !stateAtom.compare_exchange_weak(cur, want, std::memory_order_relaxed)) {}
        return true;
    }
    return false;
}

bool PlaybackKnobs::formatStateStatus(const MediaFileList& files, uint16_t w, uint16_t h,
                                      const char* errPrefix, char* out, size_t outCap) const MM_NONBLOCKING {
    const uint8_t st = stateAtom.load(std::memory_order_relaxed);
    if (st == kError) {
        const char* err = errorAtom.load(std::memory_order_acquire);
        mm::formatTo(out, outCap, "%s%s", errPrefix ? errPrefix : "", err ? err : "decode failed");
        return true;
    }
    const char* verb = "playing";
    if (st == kPaused) verb = "paused";
    else if (st == kStill) verb = "still";
    else if (st == kFinished) verb = "finished";
    const char* p = files.path(fileIndex);
    const char* name = p ? MediaFileList::baseName(p) : "";
    mm::formatTo(out, outCap, "%s %s (%ux%u)", verb, name, static_cast<unsigned>(w), static_cast<unsigned>(h));
    return false;
}

}  // namespace mm
