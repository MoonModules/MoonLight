/// Multi-channel PictureService orchestrator delegating frame production to per-file registered PictureSources.
#include "core/services/PictureService.h"

#include "core/module/Scheduler.h"
#include "platform/platform_clock.h"
#include "platform/platform_heap.h"
#include "platform/platform_video.h"

#include <cstring>

namespace mm {

PictureService::PictureService() {
    buildVisibleSources();
}

PictureService::~PictureService() {
    stopWorker();
    destroyActiveSource();
}

void PictureService::buildVisibleSources() {
    uint8_t regCount = 0;
    const PictureSourceEntry* reg = pictureSourceRegistry(regCount);
    visibleCount_ = 0;
    for (uint8_t i = 0; i < regCount && visibleCount_ < kMaxSources; i++) {
        if (reg[i].available && reg[i].available()) {
            visibleNames_[visibleCount_] = reg[i].name;
            visibleIds_[visibleCount_] = i;
            visibleCount_++;
        }
    }
}

uint8_t PictureService::resolvedRegistryId() const {
    uint8_t regCount = 0;
    pictureSourceRegistry(regCount);
    if (source < visibleCount_) return visibleIds_[source];
    if (source < regCount) return source;
    return kPictureSourceTestPattern;
}

void PictureService::destroyActiveSource() {
    if (!activeSource_) return;
    activeSource_->close(*this);
    activeSource_->releaseResources();
    if (activeSourceId_ == kPictureSourceUsbCapture) platform::videoCaptureShutdown();
    activeSource_->~PictureSource();
    activeSource_ = nullptr;
    activeSourceId_ = 0xFF;
}

void PictureService::syncSourceSelection() {
    if (visibleCount_ == 0) buildVisibleSources();
    const uint8_t wantedId = resolvedRegistryId();
    if (activeSource_ && activeSourceId_ == wantedId) return;

    stopWorker();
    destroyActiveSource();

    uint8_t regCount = 0;
    const PictureSourceEntry* reg = pictureSourceRegistry(regCount);
    if (wantedId < regCount && reg[wantedId].construct) {
        activeSource_ = reg[wantedId].construct(sourceStorage_, *this);
        activeSourceId_ = wantedId;
    }
}

bool PictureService::selectSourceByName(const char* name) {
    if (!name) return false;
    if (visibleCount_ == 0) buildVisibleSources();
    for (uint8_t i = 0; i < visibleCount_; i++) {
        if (std::strcmp(visibleNames_[i], name) == 0) {
            source = i;
            syncSourceSelection();
            return true;
        }
    }
    uint8_t regCount = 0;
    const PictureSourceEntry* reg = pictureSourceRegistry(regCount);
    for (uint8_t i = 0; i < regCount; i++) {
        if (std::strcmp(reg[i].name, name) == 0) {
            source = i;
            syncSourceSelection();
            return true;
        }
    }
    return false;
}

void PictureService::defineControls() {
    buildVisibleSources();
    syncSourceSelection();

    controls_.addControl("channel", channel, 1, kMaxChannels);
    controls_.addSelect("source", source, visibleNames_, visibleCount_);
    controls_.setPersistLabel(static_cast<uint8_t>(controls_.count() - 1));

    if (activeSource_) activeSource_->defineControls(controls_, *this);

    const bool hideSize = activeSource_ && activeSource_->ownsCanvasSize();
    controls_.addControl("width", width, 1, kMaxSide);
    controls_.setHidden(static_cast<uint8_t>(controls_.count() - 1), hideSize);
    controls_.addControl("height", height, 1, kMaxSide);
    controls_.setHidden(static_cast<uint8_t>(controls_.count() - 1), hideSize);
}

bool PictureService::affectsPrepare(const char* controlName) const {
    if (!controlName) return true;
    if (std::strcmp(controlName, "channel") == 0
        || std::strcmp(controlName, "source") == 0
        || std::strcmp(controlName, "width") == 0
        || std::strcmp(controlName, "height") == 0) {
        return true;
    }
    return activeSource_ ? activeSource_->affectsPrepare(controlName) : true;
}

void PictureService::onControlChanged(const char* controlName) {
    if (!controlName) return;
    if (std::strcmp(controlName, "source") == 0) {
        syncSourceSelection();
        return;
    }
    if (activeSource_) activeSource_->onControlChanged(controlName, *this);
}

void PictureService::onFileChanged(const char* path) {
    if (activeSource_) activeSource_->onFileChanged(path, *this);
}

bool PictureService::shown() const {
    if (shownForTest_) return true;
    const Scheduler* tree = Scheduler::instance();
    return tree && (tree->demandsOf(PictureDemand::kProvider) & PictureDemand::channelBit(channel));
}

void PictureService::onDemandChanged() {
    if (shown() != shownApplied_) prepare();
}

void PictureService::prepare() {
    seat_.claim(channelIndex());
    syncSourceSelection();
    shownApplied_ = shown();
    stopWorker();
    if (activeSource_) activeSource_->close(*this);
    if (activeSourceId_ != kPictureSourceUsbCapture || !shownApplied_) {
        platform::videoCaptureShutdown();
    }
    if (!shownApplied_) {
        freePictures();
        return;
    }
    if (!activeSource_) {
        freePictures();
        return;
    }
    if (!activeSource_->open(*this)) return;
    if (activeSource_->runsInTask()) startWorker();
}

void PictureService::freePictures() {
    a_.resize(0);
    b_.resize(0);
    front_ = back_ = nullptr;
    bufW_ = bufH_ = 0;
    frame_ = PictureFrame{nullptr, 0, 0, frame_.generation + 1};
    setStatus("idle: no Picture effect shows it", Severity::Status);
}

void PictureService::allocateBackBuffer(size_t bytes, bool writerTask) {
    const bool wantBack = writerTask && platform::fitsWithReserve(bytes);
    back_ = (wantBack && b_.resize(bytes)) ? b_.data() : nullptr;
    if (!back_) b_.resize(0);
    if (writerTask && !back_) {
        setStatus("one picture buffer: not enough memory, a capture may skip frames", Severity::Warning);
    } else {
        clearStatus();
    }
}

bool PictureService::prepareBuffers(uint16_t w, uint16_t h, bool writerTask) {
    const bool badSize = (w == 0 || h == 0 || w > kMaxSide || h > kMaxSide);
    const size_t bytes = badSize ? 0 : static_cast<size_t>(w) * h * 3u;
    if (badSize || !a_.resize(bytes)) {
        b_.resize(0);
        front_ = back_ = nullptr;
        frame_ = PictureFrame{nullptr, 0, 0, frame_.generation + 1};
        setStatus(badSize ? "invalid picture size" : "not enough memory for the picture", Severity::Error);
        return false;
    }
    front_ = a_.data();
    bufW_ = w;
    bufH_ = h;
    floor_ = noiseFloor;
    allocateBackBuffer(bytes, writerTask);
    frame_ = PictureFrame{writerTask ? nullptr : front_, w, h, frame_.generation + 1};
    return true;
}

uint8_t* PictureService::beginWrite() {
    if (back_) return back_;
    while (!lock_.tryAcquire()) platform::yield();
    return front_;
}

void PictureService::endWrite(uint16_t w, uint16_t h) {
    if (w > bufW_) w = bufW_;
    if (h > bufH_) h = bufH_;
    if (back_) {
        while (!lock_.tryAcquire()) platform::yield();
        uint8_t* filled = back_;
        back_ = front_;
        front_ = filled;
    }
    frame_ = PictureFrame{front_, w, h, frame_.generation + 1};
    lock_.release();
}

void PictureService::abortWrite() {
    if (!back_) lock_.release();
}

void PictureService::markFrameArrived() {
    lastFrameMs_.store(platform::millis(), std::memory_order_relaxed);
}

void PictureService::requestServicePrepare() {
    if (Scheduler* s = Scheduler::instance()) s->requestPrepare(this);
}

void PictureService::startWorker() {
    stop_.store(false, std::memory_order_release);
    const uint32_t stackBytes = activeSource_ ? activeSource_->workerStackBytes() : 4096u;
    if (!platform::spawnPinnedTask(task_, "mmPicCap", &workerTrampoline, this, stackBytes, 6, 1)) {
        if (activeSource_) activeSource_->close(*this);
        setStatus("no task for the capture", Severity::Error);
    }
}

void PictureService::stopWorker() {
    if (task_.impl) {
        stop_.store(true, std::memory_order_release);
        platform::stopPinnedTask(task_);
    }
}

void PictureService::workerTrampoline(void* self) {
    static_cast<PictureService*>(self)->runWorker();
}

void PictureService::runWorker() {
    while (!stop_.load(std::memory_order_acquire)) {
        if (activeSource_) activeSource_->stepTask(*this, kFrameWaitMs);
        else platform::yield();
    }
}

void PictureService::tick20ms() MM_NONBLOCKING {
    if (!shownApplied_ || !activeSource_ || activeSource_->runsInTask()) return;
    activeSource_->tick20ms(*this);
}

void PictureService::tick1s() MM_NONBLOCKING {
    if (!shownApplied_ || !activeSource_) return;
    if (activeSource_->isLive()) dropStalePicture();
    activeSource_->tick1s(*this);
}

void PictureService::dropStalePicture() MM_NONBLOCKING {
    if (!staleMs || platform::millis() - lastFrameMs_.load(std::memory_order_relaxed) <= staleMs) return;
    if (!lock_.tryAcquire()) return;
    if (frame_.rgb) frame_ = PictureFrame{nullptr, 0, 0, frame_.generation + 1};
    lock_.release();
}

void PictureService::release() {
    stopWorker();
    if (activeSource_) {
        activeSource_->close(*this);
        activeSource_->releaseResources();
    }
    shownApplied_ = false;
    platform::videoCaptureShutdown();
    seat_.vacate();
    MoonModule::release();
}

}  // namespace mm
