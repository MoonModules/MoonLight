/// Animated GIF picture source: scans LittleFS and /sd for .gif files and decodes frames on tick20ms().
#include "core/services/picture/GifSource.h"
#include "core/util/format.h"
#include "platform/platform_clock.h"

#include <cstring>

namespace mm {

GifSource::GifSource(MoonModule& owner)
    : decoder_(owner), files_(owner) {}

GifSource::~GifSource() {
    closeStreamAndDecoder();
}

int GifSource::streamReadCb(void* ctx, uint8_t* dst, size_t maxLen) {
    auto* s = static_cast<platform::FsReadStream*>(ctx);
    return platform::fsReadStreamRead(*s, reinterpret_cast<char*>(dst), maxLen);
}

bool GifSource::hasGifExtension(const char* path) {
    return MediaFileList::hasExtension(path, ".gif");
}

void GifSource::defineControls(ControlList& controls, PictureSourceHost& host) {
    if (host.owner().enabled() && files_.needsScan()) files_.rescan(&hasGifExtension, fileIndex_);
    if (files_.count() > 0 && files_.options()) {
        controls.addSelect("file", fileIndex_, files_.options(), files_.count());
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
    if (!host.owner().enabled()) { files_.markStale(); return; }
    files_.rescan(&hasGifExtension, fileIndex_);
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
    files_.release();
}

uint32_t GifSource::scaledDelayMs(uint32_t rawDelayMs) const {
    const uint32_t base = rawDelayMs > 0 ? rawDelayMs : kDefaultDelayMs;
    const uint32_t spd = speed_ >= 10 ? speed_ : 10;
    const uint32_t scaled = (base * 100u + spd / 2u) / spd;
    return scaled < kMinDelayMs ? kMinDelayMs : scaled;
}

void GifSource::updateStatus(PictureSourceHost& host, const char* verb) {
    const char* p = files_.path(fileIndex_);
    const char* name = p ? MediaFileList::baseName(p) : "";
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
    if (files_.needsScan()) files_.rescan(&hasGifExtension, fileIndex_);
    if (files_.count() == 0) {
        host.setSourceStatus("no .gif files found", MoonModule::Severity::Status);
        return false;
    }
    if (fileIndex_ >= files_.count()) fileIndex_ = 0;
    const char* path = files_.path(fileIndex_);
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
    if (!openStreamAtStart(files_.path(fileIndex_), host)) {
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
