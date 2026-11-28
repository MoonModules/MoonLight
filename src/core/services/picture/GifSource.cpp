/// Animated GIF picture source: scans LittleFS and /sd for .gif files and decodes frames on tick20ms().
#include "core/services/picture/GifSource.h"
#include "core/util/format.h"
#include "platform/platform_clock.h"
#include "platform/platform_heap.h"

#include <cstdio>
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

GifSource::GifSource(MoonModule& owner)
    : decoder_(owner), fileNames_(owner), fileOpts_(owner) {}

GifSource::~GifSource() {
    closeStreamAndDecoder();
}

int GifSource::streamReadCb(void* ctx, uint8_t* dst, size_t maxLen) {
    auto* s = static_cast<platform::FsReadStream*>(ctx);
    return platform::fsReadStreamRead(*s, reinterpret_cast<char*>(dst), maxLen);
}

bool GifSource::hasGifExtension(const char* path) {
    if (!path) return false;
    const size_t n = std::strlen(path);
    if (n < 4) return false;
    const char* ext = path + n - 4;
    return ext[0] == '.'
        && (ext[1] == 'g' || ext[1] == 'G')
        && (ext[2] == 'i' || ext[2] == 'I')
        && (ext[3] == 'f' || ext[3] == 'F');
}

const char* GifSource::baseName(const char* path) {
    if (!path) return "";
    const char* slash = std::strrchr(path, '/');
    return slash ? slash + 1 : path;
}

const char* GifSource::fileName(uint8_t i) const {
    return fileNames_.data() + static_cast<size_t>(i) * kPathCap;
}

void GifSource::scanDir(const char* dir, uint8_t depth) {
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
        char child[kPathCap];
        if (!joinPath(dir, lvl.names[i], child, sizeof(child))) { scanSkipped_ = true; continue; }
        if (lvl.isDir[i]) {
            scanDir(child, static_cast<uint8_t>(depth + 1));
        } else if (hasGifExtension(lvl.names[i])) {
            copyBounded(fileNames_.data() + static_cast<size_t>(fileCount_) * kPathCap, kPathCap, child);
            fileCount_++;
        }
    }
}

void GifSource::restoreSelection(const char* previous) {
    if (previous[0]) {
        for (uint8_t i = 0; i < fileCount_; i++) {
            if (std::strcmp(fileName(i), previous) == 0) { fileIndex_ = i; return; }
        }
    }
    if (fileCount_ > 0 && fileIndex_ >= fileCount_) fileIndex_ = 0;
}

void GifSource::rescanFiles() {
    char previous[kPathCap] = {};
    if (fileNames_ && fileCount_ > 0 && fileIndex_ < fileCount_) {
        copyBounded(previous, sizeof(previous), fileName(fileIndex_));
    }
    fileCount_ = 0;
    scanSkipped_ = false;
    scanned_ = true;
    if (!fileNames_.resize(static_cast<size_t>(kMaxFiles) * kPathCap) || !fileOpts_.resize(kMaxFiles)) {
        fileNames_.resize(0);
        fileOpts_.resize(0);
        return;
    }
    scanDir("/", 0);
    if (fileCount_ > 1) {
        std::qsort(fileNames_.data(), fileCount_, kPathCap,
                   [](const void* a, const void* b) {
                       return std::strcmp(static_cast<const char*>(a), static_cast<const char*>(b));
                   });
    }
    for (uint8_t i = 0; i < fileCount_; i++) fileOpts_[i] = fileName(i);
    restoreSelection(previous);
}

void GifSource::defineControls(ControlList& controls, PictureSourceHost& host) {
    if (host.owner().enabled() && (!scanned_ || !fileNames_)) rescanFiles();
    if (fileCount_ > 0 && fileOpts_) {
        controls.addSelect("file", fileIndex_, fileOpts_.data(), fileCount_);
        controls.setPersistLabel(static_cast<uint8_t>(controls.count() - 1));
    } else {
        static constexpr const char* kNoGifs[] = {"none"};
        fileIndex_ = 0;
        controls.addSelect("file", fileIndex_, kNoGifs, 1);
        controls.setPersistLabel(static_cast<uint8_t>(controls.count() - 1));
    }
    controls.addControl("speed", speed_, 10, 400);
    controls.addControl("loop", loop_);
    controls.addControl("paused", paused_);
}

bool GifSource::affectsPrepare(const char* controlName) const {
    if (!controlName) return true;
    if (std::strcmp(controlName, "speed") == 0
        || std::strcmp(controlName, "loop") == 0
        || std::strcmp(controlName, "paused") == 0) {
        return false;
    }
    return true;
}

void GifSource::onControlChanged(const char* controlName, PictureSourceHost& host) {
    if (!controlName) return;
    if (std::strcmp(controlName, "paused") == 0 && active_) {
        if (!paused_) nextFrameDueMs_ = platform::millis();
        updateStatus(host, paused_ ? "paused" : "playing");
    }
}

void GifSource::onFileChanged(const char* path, PictureSourceHost& host) {
    if (path && !hasGifExtension(path)) return;
    if (!host.owner().enabled()) { scanned_ = false; return; }
    rescanFiles();
    host.rebuildServiceControls();
    host.requestServicePrepare();
}

void GifSource::closeStreamAndDecoder() {
    decoder_.close();
    if (streamOpen_) {
        platform::fsReadStreamClose(stream_);
        streamOpen_ = false;
    }
}

void GifSource::close(PictureSourceHost& /*host*/) {
    closeStreamAndDecoder();
    active_ = false;
    isStatic_ = false;
    loopsDone_ = 0;
    gifW_ = gifH_ = 0;
}

void GifSource::releaseResources() {
    closeStreamAndDecoder();
    active_ = false;
    isStatic_ = false;
    scanned_ = false;
    fileCount_ = 0;
    fileNames_.resize(0);
    fileOpts_.resize(0);
}

uint32_t GifSource::scaledDelayMs(uint32_t rawDelayMs) const {
    const uint32_t base = rawDelayMs > 0 ? rawDelayMs : kDefaultDelayMs;
    const uint32_t spd = speed_ >= 10 ? speed_ : 10;
    const uint32_t scaled = (base * 100u + spd / 2u) / spd;
    return scaled < kMinDelayMs ? kMinDelayMs : scaled;
}

void GifSource::updateStatus(PictureSourceHost& host, const char* verb) {
    const char* name = (fileCount_ > 0 && fileIndex_ < fileCount_) ? baseName(fileName(fileIndex_)) : "";
    mm::formatTo(status_, sizeof(status_), "%s %s (%ux%u)",
                 verb, name, static_cast<unsigned>(gifW_), static_cast<unsigned>(gifH_));
    host.setSourceStatus(status_, MoonModule::Severity::Status);
}

bool GifSource::openStreamAtStart(const char* path, PictureSourceHost& host) {
    closeStreamAndDecoder();
    if (!platform::fsReadStreamOpen(stream_, path)) {
        host.setSourceStatus("GIF file could not be opened", MoonModule::Severity::Warning);
        return false;
    }
    streamOpen_ = true;
    const GifDecoder::ByteSource src{&streamReadCb, &stream_};
    if (!decoder_.open(src, kMaxSide, kMaxSide)) {
        const char* err = decoder_.error();
        mm::formatTo(status_, sizeof(status_), "GIF error: %s", err ? err : "invalid file");
        closeStreamAndDecoder();
        host.setSourceStatus(status_, MoonModule::Severity::Warning);
        return false;
    }
    return true;
}

bool GifSource::open(PictureSourceHost& host) {
    close(host);
    if (!scanned_ || !fileNames_) rescanFiles();
    if (fileCount_ == 0) {
        host.setSourceStatus("no .gif files found", MoonModule::Severity::Status);
        return false;
    }
    if (fileIndex_ >= fileCount_) fileIndex_ = 0;
    const char* path = fileName(fileIndex_);
    if (!openStreamAtStart(path, host)) return false;

    gifW_ = decoder_.width();
    gifH_ = decoder_.height();
    if (!host.prepareBuffers(gifW_, gifH_, /*writerTask=*/false)) {
        closeStreamAndDecoder();
        return false;
    }

    uint8_t* canvas = host.beginWrite();
    std::memset(canvas, 0, static_cast<size_t>(gifW_) * gifH_ * 3u);
    GifDecoder::FrameInfo info{};
    const GifDecoder::FrameStatus st = decoder_.decodeNextFrame(canvas, gifW_, gifH_, info);
    if (st != GifDecoder::FrameStatus::Ok) {
        host.abortWrite();
        const char* err = decoder_.error();
        mm::formatTo(status_, sizeof(status_), "GIF error: %s", err ? err : "empty GIF");
        closeStreamAndDecoder();
        host.setSourceStatus(status_, MoonModule::Severity::Warning);
        return false;
    }
    host.endWrite(info.width, info.height);
    active_ = true;
    isStatic_ = false;
    loopsDone_ = 0;
    nextFrameDueMs_ = platform::millis() + scaledDelayMs(info.delayMs);
    updateStatus(host, paused_ ? "paused" : "playing");
    return true;
}

void GifSource::handleEndOfFile(PictureSourceHost& host, uint8_t* canvas, uint32_t now) {
    if (decoder_.frameCount() <= 1) {
        // Single-frame static GIF: keep the rendered frame and free all decoder RAM.
        host.abortWrite();
        closeStreamAndDecoder();
        isStatic_ = true;
        updateStatus(host, "still");
        return;
    }
    const bool keepLooping = loop_
        || (decoder_.hasLoopExtension()
            && (decoder_.loopCount() == 0 || loopsDone_ < decoder_.loopCount()));
    if (!keepLooping) {
        host.abortWrite();
        closeStreamAndDecoder();
        isStatic_ = true;
        updateStatus(host, "finished");
        return;
    }
    loopsDone_++;
    if (!openStreamAtStart(fileName(fileIndex_), host)) {
        host.abortWrite();
        active_ = false;
        return;
    }
    std::memset(canvas, 0, static_cast<size_t>(gifW_) * gifH_ * 3u);
    GifDecoder::FrameInfo info{};
    if (decoder_.decodeNextFrame(canvas, gifW_, gifH_, info) == GifDecoder::FrameStatus::Ok) {
        host.endWrite(info.width, info.height);
        nextFrameDueMs_ = now + scaledDelayMs(info.delayMs);
        return;
    }
    host.abortWrite();
    failDecode(host);
}

void GifSource::failDecode(PictureSourceHost& host) {
    const char* err = decoder_.error();
    mm::formatTo(status_, sizeof(status_), "GIF error: %s", err ? err : "decode failed");
    closeStreamAndDecoder();
    active_ = false;
    host.setSourceStatus(status_, MoonModule::Severity::Warning);
}

void GifSource::tick20ms(PictureSourceHost& host) {
    if (!active_ || paused_ || isStatic_) return;
    const uint32_t now = platform::millis();
    if (static_cast<int32_t>(now - nextFrameDueMs_) < 0) return;

    uint8_t* canvas = host.beginWrite();
    GifDecoder::FrameInfo info{};
    const GifDecoder::FrameStatus st = decoder_.decodeNextFrame(canvas, gifW_, gifH_, info);
    if (st == GifDecoder::FrameStatus::Ok) {
        host.endWrite(info.width, info.height);
        nextFrameDueMs_ = now + scaledDelayMs(info.delayMs);
        return;
    }
    if (st == GifDecoder::FrameStatus::EndOfFile) {
        handleEndOfFile(host, canvas, now);
        return;
    }
    host.abortWrite();
    failDecode(host);
}

}  // namespace mm
