/// Local video picture source: decodes MJPEG (.avi/.mjpeg/.mjpg) on boards and arbitrary containers via host ffmpeg.
#include "core/services/picture/VideoSource.h"
#include "core/util/format.h"
#include "platform/platform_clock.h"
#include "platform/platform_tasks.h"

#include <cstring>

namespace mm {

VideoSource::VideoSource(MoonModule& owner)
    : RecordedPictureSource(owner), demux_(owner) {}

VideoSource::~VideoSource() {
    closeBackend();
}

bool VideoSource::hasVideoExtension(const char* path) {
    if (MediaFileList::hasExtension(path, ".avi")
        || MediaFileList::hasExtension(path, ".mjpeg")
        || MediaFileList::hasExtension(path, ".mjpg")) {
        return true;
    }
    if (!platform::videoFileDecoderAvailable()) return false;
    return MediaFileList::hasExtension(path, ".mp4")
        || MediaFileList::hasExtension(path, ".m4v")
        || MediaFileList::hasExtension(path, ".webm")
        || MediaFileList::hasExtension(path, ".mkv")
        || MediaFileList::hasExtension(path, ".mov");
}

void VideoSource::defineControls(ControlList& controls, PictureSourceHost& host) {
    if (host.owner().enabled() && files_.needsScan()) files_.rescan(&hasVideoExtension, knobs_.fileIndex);
    files_.addPlaybackControls(controls, knobs_.fileIndex, knobs_.speed, knobs_.loop, knobs_.paused);
}

bool VideoSource::affectsPrepare(const char* controlName) const {
    if (controlName && usingExternalDecoder() && std::strcmp(controlName, "loop") == 0) return true;
    return !MediaFileList::isPlaybackControl(controlName);
}

void VideoSource::onControlChanged(const char* controlName, PictureSourceHost& host) {
    if (knobs_.applyControlChange(controlName) && active_) publishStatus(host);
}

void VideoSource::onFileChanged(const char* path, PictureSourceHost& host) {
    if (path && !hasVideoExtension(path)) return;
    if (!host.owner().enabled()) { files_.markStale(); return; }
    files_.rescan(&hasVideoExtension, knobs_.fileIndex);
    host.rebuildServiceControls();
    host.requestServicePrepare();
}

void VideoSource::closeBackend() {
    platform::videoFileClose(video_);
    demux_.close();
    if (streamOpen_) {
        platform::fsReadStreamClose(stream_);
        streamOpen_ = false;
    }
    backend_.store(Backend::None, std::memory_order_relaxed);
}

void VideoSource::close(PictureSourceHost& /*host*/) {
    closeBackend();
    active_ = false;
    finished_ = false;
    dstW_ = dstH_ = 0;
}

void VideoSource::releaseResources() {
    closeBackend();
    active_ = false;
    finished_ = false;
    files_.release();
}

void VideoSource::publishStatus(PictureSourceHost& host) {
    const bool warn = knobs_.formatStateStatus(files_, dstW_, dstH_, "video error: ", status_, sizeof(status_));
    host.setSourceStatus(status_, warn ? MoonModule::Severity::Warning : MoonModule::Severity::Status);
}

bool VideoSource::openExternal(const char* path, const char*& outErr) {
    uint8_t fps = 25;
    const bool wantLoop = knobs_.loopAtom.load(std::memory_order_relaxed);
    if (!platform::videoFileOpen(video_, path, dstW_, dstH_, fps, wantLoop)) {
        outErr = platform::videoFileLastError() ? platform::videoFileLastError() : "could not open file";
        return false;
    }
    frameDelayMs_ = fps > 0 ? (1000u + fps / 2u) / fps : 40u;
    backend_.store(Backend::External, std::memory_order_relaxed);
    return true;
}

bool VideoSource::openDemux(const char* path, VideoDemux::Format fmt, const char*& outErr) {
    if (fmt != VideoDemux::Format::Avi && fmt != VideoDemux::Format::Mjpeg) {
        outErr = "format needs host ffmpeg; use .avi/.mjpg or .gif";
        return false;
    }
    if (!platform::fsReadStreamOpen(stream_, path)) {
        outErr = "video file could not be opened";
        return false;
    }
    streamOpen_ = true;
    const VideoDemux::ByteSource src{&MediaFileList::readFsStream, &stream_};
    if (!demux_.open(src, fmt)) {
        outErr = demux_.error() ? demux_.error() : "invalid video file";
        closeBackend();
        return false;
    }
    if (!platform::jpegDecoderAvailable()) {
        outErr = "no JPEG decoder on this target; use .gif";
        closeBackend();
        return false;
    }
    const uint8_t fps = demux_.nativeFps();
    frameDelayMs_ = fps > 0 ? (1000u + fps / 2u) / fps : 40u;
    backend_.store(Backend::Demux, std::memory_order_relaxed);
    return true;
}

bool VideoSource::reopenCurrent(const char*& outErr) {
    closeBackend();
    const char* path = files_.path(knobs_.fileIndex);
    if (!path) { outErr = "no video file selected"; return false; }
    if (platform::videoFileDecoderAvailable()) return openExternal(path, outErr);
    return openDemux(path, VideoDemux::formatFromPath(path), outErr);
}

bool VideoSource::open(PictureSourceHost& host) {
    close(host);
    knobs_.syncToAtomics();

    if (files_.needsScan()) files_.rescan(&hasVideoExtension, knobs_.fileIndex);
    if (files_.count() == 0) {
        host.setSourceStatus("no video files found", MoonModule::Severity::Status);
        return false;
    }
    if (knobs_.fileIndex >= files_.count()) knobs_.fileIndex = 0;

    dstW_ = host.targetWidth();
    dstH_ = host.targetHeight();
    if (!host.prepareBuffers(dstW_, dstH_, /*writerTask=*/true)) return false;
    const char* err = nullptr;
    if (!reopenCurrent(err)) {
        mm::formatTo(status_, sizeof(status_), "video error: %s", err ? err : "could not open file");
        host.setSourceStatus(status_, MoonModule::Severity::Warning);
        return false;
    }

    active_ = true;
    finished_ = false;
    clipFrameIdx_ = 0;
    clock_.reset(platform::millis());
    publishStatus(host);
    return true;
}

bool VideoSource::decodeDemuxFrame(PictureSourceHost& host, uint8_t* buf, bool& outEof, const char*& outErr) {
    VideoDemux::Frame frame{};
    const VideoDemux::FrameStatus st = demux_.readNextFrame(buf, dstW_, dstH_, frame);
    if (st == VideoDemux::FrameStatus::EndOfFile) {
        outEof = true;
        return false;
    }
    if (st != VideoDemux::FrameStatus::Ok) {
        outErr = demux_.error() ? demux_.error() : "video decode failed";
        return false;
    }
    uint16_t outW = 0, outH = 0;
    if (!platform::jpegDecodeRgb(frame.jpeg, frame.jpegLen, buf, dstW_, dstH_, outW, outH)) {
        outErr = "JPEG frame decode failed";
        return false;
    }
    host.endWrite(outW, outH);
    return true;
}

bool VideoSource::decodeOneFrame(PictureSourceHost& host, bool& outEof, const char*& outErr) {
    outEof = false;
    outErr = nullptr;
    uint8_t* buf = host.beginWrite();
    if (!buf) return false;

    const Backend b = backend_.load(std::memory_order_relaxed);
    if (b == Backend::External) {
        const size_t bytes = static_cast<size_t>(dstW_) * dstH_ * 3u;
        const platform::VideoFrameStatus st = platform::videoFileReadFrame(video_, buf, bytes);
        if (st == platform::VideoFrameStatus::Ok) {
            host.endWrite(dstW_, dstH_);
            return true;
        }
        host.abortWrite();
        outEof = (st == platform::VideoFrameStatus::EndOfFile);
        if (!outEof) outErr = "ffmpeg read error";
        return false;
    }

    if (b == Backend::Demux) {
        if (decodeDemuxFrame(host, buf, outEof, outErr)) return true;
        host.abortWrite();
        return false;
    }

    host.abortWrite();
    return false;
}

void VideoSource::handleEndOfFile(uint64_t posMs, uint32_t now) {
    const uint32_t decoded = knobs_.framesDecoded.load(std::memory_order_relaxed);
    const bool wantLoop = decoded > 1 && knobs_.loopAtom.load(std::memory_order_relaxed);
    const char* err = nullptr;
    if (wantLoop && reopenCurrent(err)) {
        const uint64_t loopDur = clipFrameIdx_ * frameDelayMs_;
        clock_.seek(loopDur > 0 ? (posMs % loopDur) : 0, now);
        clipFrameIdx_ = 0;
        return;
    }
    closeBackend();
    finished_ = true;
    knobs_.stateAtom.store(decoded <= 1 ? PlaybackKnobs::kStill : PlaybackKnobs::kFinished,
                           std::memory_order_relaxed);
}

void VideoSource::stepTask(PictureSourceHost& host, uint32_t waitMs) {
    const uint32_t now = platform::millis();
    const bool idle = !active_ || finished_ || knobs_.pausedAtom.load(std::memory_order_relaxed);
    if (idle) { clock_.hold(now); platform::delayMs(waitMs); return; }

    const uint16_t spd = knobs_.speedAtom.load(std::memory_order_relaxed);
    const uint64_t posMs = clock_.advance(now, spd);
    const uint64_t targetFrame = posMs / frameDelayMs_;
    if (clipFrameIdx_ > 0 && targetFrame < clipFrameIdx_) {
        platform::delayMs(clock_.wallWaitMs(clipFrameIdx_ * frameDelayMs_, spd, waitMs));
        return;
    }

    bool eof = false;
    const char* err = nullptr;
    if (decodeOneFrame(host, eof, err)) {
        clipFrameIdx_++;
        knobs_.framesDecoded.fetch_add(1, std::memory_order_relaxed);
        return;
    }
    if (eof) { handleEndOfFile(posMs, now); return; }
    knobs_.errorAtom.store(err ? err : "video decode failed", std::memory_order_release);
    knobs_.stateAtom.store(PlaybackKnobs::kError, std::memory_order_relaxed);
    closeBackend();
    finished_ = true;
}

void VideoSource::tick1s(PictureSourceHost& host) {
    if (active_) publishStatus(host);
}

}  // namespace mm
