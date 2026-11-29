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

struct ScanLevel {
    static constexpr uint8_t kMax = 64;
    static constexpr size_t kCap = 128;
    char names[kMax][kCap];
    bool isDir[kMax];
    uint8_t count = 0;
    bool skipped = false;
};

void collectScanEntry(const char* name, bool isDir, uint32_t, void* user) {
    auto* lvl = static_cast<ScanLevel*>(user);
    if (lvl->count >= ScanLevel::kMax) return;
    if (!name || name[0] == '.') return;
    if (std::strlen(name) >= sizeof(lvl->names[0])) { lvl->skipped = true; return; }
    copyBounded(lvl->names[lvl->count], sizeof(lvl->names[0]), name);
    lvl->isDir[lvl->count] = isDir;
    lvl->count++;
}

}  // namespace

MediaFileList::MediaFileList(MoonModule& owner)
    : fileNames_(owner), fileOpts_(owner) {}

const char* MediaFileList::baseName(const char* path) {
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

const char* MediaFileList::path(uint8_t index) const {
    if (!fileNames_ || index >= fileCount_) return nullptr;
    return fileNames_.data() + static_cast<size_t>(index) * kPathCap;
}

void MediaFileList::visitEntry(const char* dir, const char* name, bool isDir, uint8_t depth, MatchFn match) {
    char child[kPathCap];
    if (!joinPath(dir, name, child, sizeof(child))) { scanSkipped_ = true; return; }
    if (isDir) { scanDir(child, static_cast<uint8_t>(depth + 1), match); return; }
    if (match && match(name)) {
        copyBounded(fileNames_.data() + static_cast<size_t>(fileCount_) * kPathCap, kPathCap, child);
        fileCount_++;
    }
}

void MediaFileList::scanDir(const char* dir, uint8_t depth, MatchFn match) {
    if (depth > kMaxScanDepth || fileCount_ >= kMaxFiles) return;
    void* raw = platform::alloc(sizeof(ScanLevel));
    if (!raw) return;
    auto& lvl = *static_cast<ScanLevel*>(raw);
    lvl.count = 0;
    lvl.skipped = false;
    struct Freer { void* p; ~Freer() { platform::free(p); } } freer{raw};

    platform::fsList(dir, &collectScanEntry, &lvl);
    if (lvl.skipped) scanSkipped_ = true;

    for (uint8_t i = 0; i < lvl.count && fileCount_ < kMaxFiles; i++) {
        visitEntry(dir, lvl.names[i], lvl.isDir[i], depth, match);
    }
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

void MediaFileList::rescan(MatchFn match, uint8_t& selectedIndex) {
    char previous[kPathCap] = {};
    if (const char* cur = path(selectedIndex)) {
        copyBounded(previous, sizeof(previous), cur);
    }
    fileCount_ = 0;
    scanSkipped_ = false;
    scanned_ = true;
    if (!fileNames_.resize(static_cast<size_t>(kMaxFiles) * kPathCap) || !fileOpts_.resize(kMaxFiles)) {
        fileNames_.resize(0);
        fileOpts_.resize(0);
        return;
    }
    scanDir("/", 0, match);
    if (fileCount_ > 1) {
        std::qsort(fileNames_.data(), fileCount_, kPathCap,
                   [](const void* a, const void* b) {
                       return std::strcmp(static_cast<const char*>(a), static_cast<const char*>(b));
                   });
    }
    for (uint8_t i = 0; i < fileCount_; i++) fileOpts_[i] = path(i);
    restoreSelection(previous, selectedIndex);
}

void MediaFileList::release() {
    scanned_ = false;
    scanSkipped_ = false;
    fileCount_ = 0;
    fileNames_.resize(0);
    fileOpts_.resize(0);
}

void MediaFileList::addPlaybackControls(ControlList& controls, uint8_t& fileIndex,
                                        uint16_t& speed, bool& loop, bool& paused) {
    if (fileCount_ > 0 && fileOpts_.data()) {
        controls.addSelect("file", fileIndex, fileOpts_.data(), fileCount_);
    } else {
        static constexpr const char* kEmpty[] = {"none"};
        fileIndex = 0;
        controls.addSelect("file", fileIndex, kEmpty, 1);
    }
    controls.setPersistLabel(static_cast<uint8_t>(controls.count() - 1));
    controls.addControl("speed", speed, 10, 400);
    controls.addControl("loop", loop);
    controls.addControl("paused", paused);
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
        const uint8_t cur = stateAtom.load(std::memory_order_relaxed);
        if (cur == kPlaying || cur == kPaused) {
            stateAtom.store(paused ? kPaused : kPlaying, std::memory_order_relaxed);
        }
        return true;
    }
    return false;
}

bool PlaybackKnobs::formatStateStatus(const MediaFileList& files, uint16_t w, uint16_t h,
                                      const char* errPrefix, char* out, size_t outCap) const {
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
