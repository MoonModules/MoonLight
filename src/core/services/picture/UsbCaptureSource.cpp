/// USB/HDMI MJPEG capture picture source with self-owned capture controls and teardown.
#include "core/services/picture/UsbCaptureSource.h"
#include "core/util/format.h"

namespace mm {

UsbCaptureSource::~UsbCaptureSource() {
    releaseResources();
}

void UsbCaptureSource::defineControls(ControlList& controls, PictureSourceHost& host) {
    controls.addControl("fps", fps, 1, 120);
    controls.addControl("noiseFloor", noiseFloor, 0, 64);
    controls.addControl("staleMs", host.staleMsControl(), 100, 10000);
}

bool UsbCaptureSource::open(PictureSourceHost& host) {
    if (!host.prepareBuffers(host.targetWidth(), host.targetHeight(), /*writerTask=*/true)) return false;
    floor_.store(noiseFloor, std::memory_order_relaxed);
    openedGen_ = platform::videoCaptureFormatGeneration();
    if (platform::videoCaptureSettling()) {
        host.setSourceStatus("looking for a grabber", MoonModule::Severity::Status);
        return false;
    }
    if (!platform::videoCaptureInit(capture_, host.targetWidth(), host.targetHeight(), fps)) {
        const char* why = platform::videoCaptureFault();
        host.setSourceStatus(why ? why : "no grabber attached", MoonModule::Severity::Warning);
        return false;
    }
    if (host.twoBuffers()) host.clearSourceStatus();
    lastDecoded_ = lastDropped_ = lastFailed_ = 0;
    host.markFrameArrived();
    return true;
}

void UsbCaptureSource::close(PictureSourceHost& /*host*/) {
    if (capture_.impl) platform::videoCaptureDeinit(capture_);
}

void UsbCaptureSource::releaseResources() {
    if (capture_.impl) platform::videoCaptureDeinit(capture_);
    platform::videoCaptureShutdown();
}

void UsbCaptureSource::stepTask(PictureSourceHost& host, uint32_t waitMs) {
    if (!platform::videoCaptureAwaitFrame(capture_, waitMs)) return;
    uint16_t w = 0, h = 0;
    uint8_t* px = host.beginWrite();
    const uint8_t fl = floor_.load(std::memory_order_relaxed);
    if (platform::videoCaptureDecodeInto(capture_, px, host.bufWidth(), host.bufHeight(), w, h, fl)) {
        host.markFrameArrived();
        host.endWrite(w, h);
    } else {
        host.abortWrite();
    }
}

namespace {

struct CaptureMetrics {
    unsigned w;
    unsigned h;
    uint32_t used;
    uint32_t skipped;
    uint32_t failed;
    bool one;
};

void formatCaptureStatus(char* out, size_t outCap, const platform::VideoCaptureStats& st, const CaptureMetrics& m) {
    char skipText[24] = {};
    char tail[56] = {};
    if (m.skipped) mm::formatTo(skipText, sizeof(skipText), ", %u skipped", static_cast<unsigned>(m.skipped));
    mm::formatTo(tail, sizeof(tail), "%s%s%s", skipText, m.failed ? ", frames failing" : "",
                 m.one ? ", one picture" : "");
    char from[24] = {};
    if (st.stream.width) {
        mm::formatTo(from, sizeof(from), " from %ux%u",
                     static_cast<unsigned>(st.stream.width), static_cast<unsigned>(st.stream.height));
    }
    if (m.used) {
        mm::formatTo(out, outCap, "live, %u x %u%s at %u fps%s",
                     m.w, m.h, from, static_cast<unsigned>(m.used), tail);
    } else {
        mm::formatTo(out, outCap, "no frames, %u x %u%s%s", m.w, m.h, from, tail);
    }
}

}  // namespace

void UsbCaptureSource::tick1s(PictureSourceHost& host) {
    const uint32_t gen = platform::videoCaptureFormatGeneration();
    if (gen != openedGen_) {
        openedGen_ = gen;
        host.requestServicePrepare();
        return;
    }
    if (!host.workerRunning()) {
        if (platform::videoCaptureSettling()) host.requestServicePrepare();
        return;
    }
    const platform::VideoCaptureStats st = platform::videoCaptureStats();
    const CaptureMetrics m{
        host.bufWidth(), host.bufHeight(),
        st.decoded - lastDecoded_, st.dropped - lastDropped_, st.failed - lastFailed_,
        !host.twoBuffers()
    };
    lastDecoded_ = st.decoded;
    lastDropped_ = st.dropped;
    lastFailed_ = st.failed;

    formatCaptureStatus(status_, sizeof(status_), st, m);
    host.setSourceStatus(status_, (m.failed || m.one || !m.used) ? MoonModule::Severity::Warning : MoonModule::Severity::Status);
}

}  // namespace mm
