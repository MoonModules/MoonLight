/// Local video picture source: decodes MP4/WebM/MKV/MOV/AVI/MJPEG/PPM on PictureService's worker task.
#include "core/services/picture/VideoSource.h"
#include "core/util/format.h"
#include "platform/platform_clock.h"

#include <cstring>

namespace mm {

VideoSource::VideoSource(MoonModule& owner)
    : demux_(owner), files_(owner) {}

VideoSource::~VideoSource() {
    closeBackend();
}

int VideoSource::streamReadCb(void* ctx, uint8_t* dst, size_t maxLen) {
    auto* s = static_cast<platform::FsReadStream*>(ctx);
    return platform::fsReadStreamRead(*s, reinterpret_cast<char*>(dst), maxLen);
}

bool VideoSource::hasVideoExtension(const char* path) {
    return MediaFileList::hasExtension(path, ".mp4")
        || MediaFileList::hasExtension(path, ".m4v")
        || MediaFileList::hasExtension(path, ".avi")
        || MediaFileList::hasExtension(path, ".mjpeg")
        || MediaFileList::hasExtension(path, ".mjpg")
        || MediaFileList::hasExtension(path, ".webm")
        || MediaFileList::hasExtension(path, ".mkv")
        || MediaFileList::hasExtension(path, ".mov")
        || MediaFileList::hasExtension(path, ".ppm");
}

void VideoSource::setSpeedForTest(uint16_t pct) {
    speed_ = pct;
    speedAtom_.store(pct, std::memory_order_relaxed);
}

void VideoSource::setLoopForTest(bool on) {
    loop_ = on;
    loopAtom_.store(on, std::memory_order_relaxed);
}

void VideoSource::setPausedForTest(bool on) {
    paused_ = on;
    pausedAtom_.store(on, std::memory_order_relaxed);
}

void VideoSource::defineControls(ControlList& controls, PictureSourceHost& host) {
    if (host.owner().enabled() && files_.needsScan()) files_.rescan(&hasVideoExtension, fileIndex_);
    if (files_.count() > 0 && files_.options()) {
        controls.addSelect("file", fileIndex_, files_.options(), files_.count());
        controls.setPersistLabel(static_cast<uint8_t>(controls.count() - 1));
    } else {
        static constexpr const char* kNoVideos[] = {"none"};
        fileIndex_ = 0;
        controls.addSelect("file", fileIndex_, kNoVideos, 1);
        controls.setPersistLabel(static_cast<uint8_t>(controls.count() - 1));
    }
    controls.addControl("speed", speed_, 10, 400);
    controls.addControl("loop", loop_);
    controls.addControl("paused", paused_);
}

bool VideoSource::affectsPrepare(const char* controlName) const {
    if (!controlName) return true;
    if (std::strcmp(controlName, "speed") == 0
        || std::strcmp(controlName, "loop") == 0
        || std::strcmp(controlName, "paused") == 0) {
        return false;
    }
    return true;
}

void VideoSource::onControlChanged(const char* controlName, PictureSourceHost& host) {
    if (!controlName) return;
    if (std::strcmp(controlName, "speed") == 0) {
        speedAtom_.store(speed_, std::memory_order_relaxed);
        return;
    }
    if (std::strcmp(controlName, "loop") == 0) {
        loopAtom_.store(loop_, std::memory_order_relaxed);
        return;
    }
    if (std::strcmp(controlName, "paused") == 0) {
        pausedAtom_.store(paused_, std::memory_order_relaxed);
        if (active_) setStatusFormatted(host, paused_ ? "paused" : "playing", MoonModule::Severity::Status);
    }
}

void VideoSource::onFileChanged(const char* path, PictureSourceHost& host) {
    if (path && !hasVideoExtension(path)) return;
    if (!host.owner().enabled()) { files_.markStale(); return; }
    files_.rescan(&hasVideoExtension, fileIndex_);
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

uint32_t VideoSource::scaledDelayMs(uint32_t rawDelayMs) const {
    const uint32_t base = rawDelayMs > 0 ? rawDelayMs : 40u;
    const uint16_t rawSpd = speedAtom_.load(std::memory_order_relaxed);
    const uint32_t spd = rawSpd >= 10u ? rawSpd : 10u;
    const uint32_t scaled = (base * 100u + spd / 2u) / spd;
    return scaled < kMinDelayMs ? kMinDelayMs : scaled;
}

void VideoSource::setStatusFormatted(PictureSourceHost& host, const char* verb, MoonModule::Severity sev) {
    const char* p = files_.path(fileIndex_);
    const char* name = p ? MediaFileList::baseName(p) : "";
    mm::formatTo(status_, sizeof(status_), "%s %s (%ux%u)",
                 verb, name, static_cast<unsigned>(dstW_), static_cast<unsigned>(dstH_));
    host.setSourceStatus(status_, sev);
}

bool VideoSource::openExternal(const char* path, PictureSourceHost& host) {
    uint8_t fps = 25;
    if (!platform::videoFileOpen(video_, path, dstW_, dstH_, fps)) {
        const char* err = platform::videoFileLastError();
        mm::formatTo(status_, sizeof(status_), "video error: %s", err ? err : "could not open file");
        host.setSourceStatus(status_, MoonModule::Severity::Warning);
        return false;
    }
    frameDelayMs_ = fps > 0 ? (1000u + fps / 2u) / fps : 40u;
    backend_.store(Backend::External, std::memory_order_relaxed);
    return true;
}

bool VideoSource::openDemux(const char* path, VideoDemux::Format fmt, PictureSourceHost& host) {
    if (fmt == VideoDemux::Format::Unknown) {
        host.setSourceStatus("format needs host ffmpeg; use .avi/.mjpg/.ppm or .gif", MoonModule::Severity::Warning);
        return false;
    }
    if (!platform::fsReadStreamOpen(stream_, path)) {
        host.setSourceStatus("video file could not be opened", MoonModule::Severity::Warning);
        return false;
    }
    streamOpen_ = true;
    const VideoDemux::ByteSource src{&streamReadCb, &stream_};
    if (!demux_.open(src, fmt)) {
        const char* err = demux_.error();
        host.setSourceStatus(err ? err : "invalid video file", MoonModule::Severity::Warning);
        closeBackend();
        return false;
    }
    if (fmt != VideoDemux::Format::Ppm && !platform::jpegDecoderAvailable()) {
        host.setSourceStatus("no JPEG decoder on this target; use .ppm or .gif", MoonModule::Severity::Warning);
        closeBackend();
        return false;
    }
    const uint8_t fps = demux_.nativeFps();
    frameDelayMs_ = fps > 0 ? (1000u + fps / 2u) / fps : 40u;
    backend_.store(Backend::Demux, std::memory_order_relaxed);
    return true;
}

bool VideoSource::reopenCurrent(PictureSourceHost& host) {
    closeBackend();
    const char* path = files_.path(fileIndex_);
    if (!path) return false;
    const VideoDemux::Format fmt = VideoDemux::formatFromPath(path);
    if (fmt == VideoDemux::Format::Ppm) return openDemux(path, fmt, host);
    if (platform::videoFileDecoderAvailable()) return openExternal(path, host);
    return openDemux(path, fmt, host);
}

bool VideoSource::open(PictureSourceHost& host) {
    close(host);
    speedAtom_.store(speed_, std::memory_order_relaxed);
    loopAtom_.store(loop_, std::memory_order_relaxed);
    pausedAtom_.store(paused_, std::memory_order_relaxed);
    framesDecoded_.store(0, std::memory_order_relaxed);

    if (files_.needsScan()) files_.rescan(&hasVideoExtension, fileIndex_);
    if (files_.count() == 0) {
        host.setSourceStatus("no video files found", MoonModule::Severity::Status);
        return false;
    }
    if (fileIndex_ >= files_.count()) fileIndex_ = 0;

    dstW_ = host.targetWidth();
    dstH_ = host.targetHeight();
    if (!host.prepareBuffers(dstW_, dstH_, /*writerTask=*/true)) return false;
    if (!reopenCurrent(host)) return false;

    active_ = true;
    finished_ = false;
    nextFrameDueMs_ = platform::millis();
    setStatusFormatted(host, paused_ ? "paused" : "playing", MoonModule::Severity::Status);
    return true;
}

bool VideoSource::decodeDemuxFrame(PictureSourceHost& host, uint8_t* buf, uint32_t& outDelayMs, bool& outEof) {
    VideoDemux::Frame frame{};
    const VideoDemux::FrameStatus st = demux_.readNextFrame(buf, dstW_, dstH_, frame);
    if (st == VideoDemux::FrameStatus::EndOfFile) {
        outEof = true;
        return false;
    }
    if (st != VideoDemux::FrameStatus::Ok) {
        const char* err = demux_.error();
        host.setSourceStatus(err ? err : "video decode failed", MoonModule::Severity::Warning);
        return false;
    }
    outDelayMs = frame.delayMs > 0 ? frame.delayMs : frameDelayMs_;
    if (frame.payload == VideoDemux::FramePayload::RgbReady) {
        host.endWrite(frame.width, frame.height);
        return true;
    }
    uint16_t outW = 0, outH = 0;
    if (!platform::jpegDecodeRgb(frame.jpeg, frame.jpegLen, buf, dstW_, dstH_, outW, outH)) {
        host.setSourceStatus("JPEG frame decode failed", MoonModule::Severity::Warning);
        return false;
    }
    host.endWrite(outW, outH);
    return true;
}

bool VideoSource::decodeOneFrame(PictureSourceHost& host, uint32_t& outDelayMs, bool& outEof) {
    outDelayMs = frameDelayMs_;
    outEof = false;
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
        return false;
    }

    if (b == Backend::Demux) {
        if (decodeDemuxFrame(host, buf, outDelayMs, outEof)) return true;
        host.abortWrite();
        return false;
    }

    host.abortWrite();
    return false;
}

void VideoSource::handleEndOfFile(PictureSourceHost& host) {
    const uint32_t decoded = framesDecoded_.load(std::memory_order_relaxed);
    const bool wantLoop = decoded > 1 && loopAtom_.load(std::memory_order_relaxed);
    if (wantLoop && reopenCurrent(host)) {
        nextFrameDueMs_ = platform::millis();
        return;
    }
    closeBackend();
    finished_ = true;
    setStatusFormatted(host, decoded <= 1 ? "still" : "finished", MoonModule::Severity::Status);
}

void VideoSource::stepTask(PictureSourceHost& host, uint32_t waitMs) {
    const bool idle = !active_ || finished_ || pausedAtom_.load(std::memory_order_relaxed);
    if (idle) { platform::delayMs(waitMs); return; }

    const int32_t rem = static_cast<int32_t>(nextFrameDueMs_ - platform::millis());
    if (rem > 0) {
        const uint32_t nap = static_cast<uint32_t>(rem) < waitMs ? static_cast<uint32_t>(rem) : waitMs;
        platform::delayMs(nap);
        return;
    }

    uint32_t delayMs = frameDelayMs_;
    bool eof = false;
    if (decodeOneFrame(host, delayMs, eof)) {
        framesDecoded_.fetch_add(1, std::memory_order_relaxed);
        nextFrameDueMs_ = platform::millis() + scaledDelayMs(delayMs);
        return;
    }
    if (eof) { handleEndOfFile(host); return; }
    closeBackend();
    finished_ = true;
}

}  // namespace mm
