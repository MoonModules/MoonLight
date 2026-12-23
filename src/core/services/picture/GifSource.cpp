/// Animated GIF picture source: decodes GIF87a/GIF89a files on the worker task paced by MediaClock.
#include "core/services/picture/GifSource.h"
#include "core/util/format.h"
#include "platform/platform_clock.h"
#include "platform/platform_heap.h"   // fitsWithReserve, in the optional tier
#include "platform/platform_tasks.h"

#include <cstring>

namespace mm {

GifSource::GifSource(MoonModule& owner)
    : RecordedPictureSource(owner), decoder_(owner), canvas_(owner) {}

GifSource::~GifSource() {
    closeStreamAndDecoder();
}

bool GifSource::hasGifExtension(const char* path) {
    return MediaFileList::hasExtension(path, ".gif");
}

uint32_t GifSource::clampedDelayMs(uint32_t rawDelayMs) {
    const uint32_t base = rawDelayMs > 0 ? rawDelayMs : kDefaultDelayMs;
    return base < kMinDelayMs ? kMinDelayMs : base;
}

bool GifSource::affectsPrepare(const char* controlName) const {
    return !MediaFileList::isPlaybackControl(controlName);
}

void GifSource::onControlChanged(const char* controlName, PictureSourceHost& host) {
    if (knobs_.applyControlChange(controlName) && active_) publishStatus(host);
}

void GifSource::onFileChanged(const char* path, PictureSourceHost& host) {
    if (path && !hasGifExtension(path)) return;
    onMediaFileChanged(host, &hasGifExtension);
}

void GifSource::closeStreamAndDecoder() {
    decoder_.close();
    workspaceBytes_.store(0, std::memory_order_release);
    closeStream();
}

void GifSource::closeStream() {
    if (streamOpen_) {
        platform::fsReadStreamClose(stream_);
        streamOpen_ = false;
    }
}

void GifSource::close(PictureSourceHost& /*host*/) {
    closeStreamAndDecoder();
    canvas_.resize(0);
    active_ = false;
    finished_ = false;
    isStatic_.store(false, std::memory_order_release);
    gifW_ = gifH_ = 0;
}

void GifSource::releaseResources() {
    closeStreamAndDecoder();
    canvas_.resize(0);
    active_ = false;
    finished_ = false;
    isStatic_.store(false, std::memory_order_release);
    files_.release(knobs_.fileIndex);
}

void GifSource::publishStatus(PictureSourceHost& host) MM_NONBLOCKING {
    const bool warn = knobs_.formatStateStatus(files_, gifW_, gifH_, "GIF error: ", status_, sizeof(status_));
    host.setSourceStatus(status_, warn ? MoonModule::Severity::Warning : MoonModule::Severity::Status);
}

bool GifSource::openStreamAtStart(const char* path, const char*& outErr) {
    closeStream();   // the decoder keeps its workspace, which the open reuses
    if (!platform::fsReadStreamOpen(stream_, path)) {
        outErr = "GIF file could not be opened";
        return false;
    }
    streamOpen_ = true;
    const GifDecoder::ByteSource src{&MediaFileList::readFsStream, &stream_};
    if (!decoder_.open(src, kMaxSide, kMaxSide)) {
        outErr = decoder_.error() ? decoder_.error() : "invalid file";
        closeStreamAndDecoder();
        return false;
    }
    workspaceBytes_.store(decoder_.workspaceBytes(), std::memory_order_release);
    return true;
}

void GifSource::publishCanvas(PictureSourceHost& host, uint16_t w, uint16_t h) {
    uint8_t* dst = host.beginWrite();
    if (!dst) return;
    const size_t bytes = static_cast<size_t>(gifW_) * gifH_ * 3u;
    std::memcpy(dst, canvas_.data(), bytes);
    host.endWrite(w, h);
}

bool GifSource::sizeCanvas(PictureSourceHost& host) {
    const size_t canvasBytes = static_cast<size_t>(gifW_) * gifH_ * 3u;
    if (!canvas_.resize(canvasBytes)) {   // in the service's optional tier, as the picture it needs next is
        // The canvas is the GIF's own logical screen, so a file larger than the free memory says so rather than staying dark.
        mm::formatTo(status_, sizeof(status_), "not enough memory for a %ux%u GIF",
                     static_cast<unsigned>(gifW_), static_cast<unsigned>(gifH_));
        close(host);
        host.setSourceStatus(status_, MoonModule::Severity::Error);
        return false;
    }
    if (!host.prepareBuffers(gifW_, gifH_, /*writerTask=*/true)) {   // it sets its own status
        close(host);
        return false;
    }
    return true;
}

bool GifSource::open(PictureSourceHost& host) {
    close(host);
    knobs_.syncToAtomics();
    rescanIfStale(host, &hasGifExtension);
    if (files_.count() == 0) {
        host.setSourceStatus("no .gif files found", MoonModule::Severity::Status);
        return false;
    }
    if (knobs_.fileIndex >= files_.count()) knobs_.fileIndex = 0;
    // A GIF is optional memory, so one too large for the board says so here rather than taking the room the lights need.
    if (!platform::fitsWithReserve(GifDecoder::workspaceNeed(), platform::MemoryTier::Optional)) {
        host.setSourceStatus("not enough memory for the GIF decoder", MoonModule::Severity::Error);
        return false;
    }
    const char* err = nullptr;
    if (!openStreamAtStart(files_.path(knobs_.fileIndex), err)) {
        mm::formatTo(status_, sizeof(status_), "GIF error: %s", err ? err : "invalid file");
        host.setSourceStatus(status_, MoonModule::Severity::Warning);
        return false;
    }

    gifW_ = decoder_.width();
    gifH_ = decoder_.height();
    if (!sizeCanvas(host)) return false;

    GifDecoder::FrameInfo info{};
    const GifDecoder::FrameStatus st = decoder_.decodeNextFrame(canvas_.data(), gifW_, gifH_, info);
    if (st != GifDecoder::FrameStatus::Ok) {
        const char* decErr = decoder_.error();
        mm::formatTo(status_, sizeof(status_), "GIF error: %s", decErr ? decErr : "empty GIF");
        close(host);
        host.setSourceStatus(status_, MoonModule::Severity::Warning);
        return false;
    }
    publishCanvas(host, info.width, info.height);
    workspaceBytes_.store(decoder_.workspaceBytes(), std::memory_order_release);
    knobs_.framesDecoded.store(1, std::memory_order_relaxed);
    active_ = true;
    finished_ = false;
    isStatic_.store(false, std::memory_order_release);
    clock_.reset(platform::millis());
    nextFrameMediaMs_ = clampedDelayMs(info.delayMs);
    publishStatus(host);
    return true;
}

void GifSource::failWorker(const char* err) {
    knobs_.errorAtom.store(err ? err : "decode failed", std::memory_order_release);
    knobs_.stateAtom.store(PlaybackKnobs::kError, std::memory_order_relaxed);
    closeStreamAndDecoder();
    canvas_.resize(0);
    finished_ = true;
}

void GifSource::handleEndOfFile(PictureSourceHost& host, uint64_t posMs, uint32_t now) {
    if (decoder_.frameCount() <= 1) {
        closeStreamAndDecoder();
        canvas_.resize(0);
        isStatic_.store(true, std::memory_order_release);
        finished_ = true;
        knobs_.stateAtom.store(PlaybackKnobs::kStill, std::memory_order_relaxed);
        return;
    }
    if (!knobs_.loopAtom.load(std::memory_order_relaxed)) {   // the loop control decides, whatever loop count the file carries
        closeStreamAndDecoder();
        canvas_.resize(0);
        isStatic_.store(true, std::memory_order_release);
        finished_ = true;
        knobs_.stateAtom.store(PlaybackKnobs::kFinished, std::memory_order_relaxed);
        return;
    }

    const uint64_t loopDur = nextFrameMediaMs_ > 0 ? nextFrameMediaMs_ : kDefaultDelayMs;
    clock_.seek(posMs % loopDur, now);

    const char* err = nullptr;
    if (!openStreamAtStart(files_.path(knobs_.fileIndex), err)) {
        failWorker(err);
        return;
    }
    if (decoder_.width() != gifW_ || decoder_.height() != gifH_) {
        // The file was replaced by one of another size. The canvas and the pictures are sized at prepare, so playback rests until the prepare asked for here opens the new file.
        closeStreamAndDecoder();
        finished_ = true;
        host.requestServicePrepare();
        return;
    }
    std::memset(canvas_.data(), 0, canvas_.bytes());
    GifDecoder::FrameInfo info{};
    if (decoder_.decodeNextFrame(canvas_.data(), gifW_, gifH_, info) == GifDecoder::FrameStatus::Ok) {
        publishCanvas(host, info.width, info.height);
        workspaceBytes_.store(decoder_.workspaceBytes(), std::memory_order_release);
        knobs_.framesDecoded.fetch_add(1, std::memory_order_relaxed);
        nextFrameMediaMs_ = clampedDelayMs(info.delayMs);
        return;
    }
    failWorker(decoder_.error());
}

void GifSource::stepTask(PictureSourceHost& host, uint32_t waitMs) {
    const uint32_t now = platform::millis();
    if (!active_ || finished_ || knobs_.pausedAtom.load(std::memory_order_relaxed)) {
        clock_.hold(now);
        platform::delayMs(waitMs);
        return;
    }

    const uint16_t spd = knobs_.speedAtom.load(std::memory_order_relaxed);
    const uint64_t posMs = clock_.advance(now, spd);
    if (posMs < nextFrameMediaMs_) {
        const uint32_t nap = clock_.wallWaitMs(nextFrameMediaMs_, spd, waitMs);
        if (nap > 0) platform::delayMs(nap);
        return;
    }

    GifDecoder::FrameInfo info{};
    const GifDecoder::FrameStatus st = decoder_.decodeNextFrame(canvas_.data(), gifW_, gifH_, info);
    if (st == GifDecoder::FrameStatus::Ok) {
        publishCanvas(host, info.width, info.height);
        workspaceBytes_.store(decoder_.workspaceBytes(), std::memory_order_release);
        knobs_.framesDecoded.fetch_add(1, std::memory_order_relaxed);
        nextFrameMediaMs_ += clampedDelayMs(info.delayMs);
        return;
    }
    if (st == GifDecoder::FrameStatus::EndOfFile) {
        handleEndOfFile(host, posMs, now);
        return;
    }
    failWorker(decoder_.error());
}

void GifSource::tick1s(PictureSourceHost& host) MM_NONBLOCKING {
    if (active_) publishStatus(host);
}

}  // namespace mm
