/// PictureService orchestrator delegating frame production to self-registered PictureSources.
#include "core/services/PictureService.h"

#include "core/module/Scheduler.h"
#include "platform/platform_clock.h"

#include <cstring>
#include <utility>   // std::exchange in prepare

namespace mm {

namespace {

PictureService::SourceEntry g_sourceRegistry[PictureService::kMaxSources] = {};
uint8_t g_sourceRegistryCount = 0;
PictureService* g_instancesHead = nullptr;

bool entryComesAfter(const PictureService::SourceEntry& e, uint8_t order, const char* label) {
    return e.order > order || (e.order == order && std::strcmp(e.label, label) > 0);
}

}  // namespace

bool PictureService::registerSource(const char* label, SourceFactory make,
                                    SourceAvailable available, uint8_t order) {
    if (!label || !make || g_sourceRegistryCount >= kMaxSources) return false;
    for (uint8_t i = 0; i < g_sourceRegistryCount; i++) {
        if (std::strcmp(g_sourceRegistry[i].label, label) == 0) return false;
    }
    uint8_t pos = g_sourceRegistryCount;
    while (pos > 0 && entryComesAfter(g_sourceRegistry[pos - 1], order, label)) {
        g_sourceRegistry[pos] = g_sourceRegistry[pos - 1];
        pos--;
    }
    g_sourceRegistry[pos] = {label, available, make, order};
    g_sourceRegistryCount++;
    return true;
}

uint8_t PictureService::registeredSourceCount() {
    return g_sourceRegistryCount;
}

const PictureService::SourceEntry* PictureService::registeredSource(uint8_t index) {
    return index < g_sourceRegistryCount ? &g_sourceRegistry[index] : nullptr;
}

void PictureService::linkInstance() {
    nextInstance_ = nullptr;
    PictureService** cur = &g_instancesHead;
    while (*cur) cur = &(*cur)->nextInstance_;
    *cur = this;
}

void PictureService::unlinkInstance() {
    PictureService** cur = &g_instancesHead;
    while (*cur) {
        if (*cur == this) {
            *cur = nextInstance_;
            nextInstance_ = nullptr;
            return;
        }
        cur = &(*cur)->nextInstance_;
    }
}

uint8_t PictureService::instanceCount() MM_NONBLOCKING {
    uint8_t n = 0;
    for (PictureService* p = g_instancesHead; p; p = p->nextInstance_) {
        if (n < 255) n++;
    }
    return n;
}

PictureService* PictureService::instanceAt(uint8_t index) MM_NONBLOCKING {
    uint8_t i = 0;
    for (PictureService* p = g_instancesHead; p; p = p->nextInstance_, i++) {
        if (i == index) return p;
    }
    return nullptr;
}

PictureService* PictureService::findByName(const char* target) MM_NONBLOCKING {
    if (!target || !target[0]) return g_instancesHead;
    for (PictureService* p = g_instancesHead; p; p = p->nextInstance_) {
        if (std::strcmp(p->displayName(), target) == 0) return p;
    }
    return nullptr;
}

PictureService::PictureService() {
    linkInstance();
    buildVisibleSources();
}

PictureService::~PictureService() {
    stopWorkerAndWait();
    destroyActiveSource();
    unlinkInstance();
    // The next instance may be the default one now, which serves the readers naming none: the instances count again.
    if (Scheduler* tree = Scheduler::instance()) tree->demandChanged(PictureDemand::kProvider);
}

void PictureService::buildVisibleSources() {
    visibleCount_ = 0;
    for (uint8_t i = 0; i < g_sourceRegistryCount && visibleCount_ < kMaxSources; i++) {
        const SourceEntry& e = g_sourceRegistry[i];
        if (!e.available || e.available()) {
            visibleNames_[visibleCount_] = e.label;
            visibleIds_[visibleCount_] = i;
            visibleCount_++;
        }
    }
}

uint8_t PictureService::resolvedRegistryId() const {
    if (forcedSourceId_ < g_sourceRegistryCount) return forcedSourceId_;
    if (source < visibleCount_) return visibleIds_[source];
    if (visibleCount_ > 0) return visibleIds_[0];
    return 0xFF;
}

void PictureService::destroyActiveSource() {
    if (!activeSource_) return;
    activeSource_->close(*this);
    activeSource_->releaseResources();
    clearStatus();   // a source's status text lives in the source, and the slot holds only its pointer
    clearControlsRecursive();   // its controls point into the source and its file list: dropped before they go, so the next rebuild reads none of them
    activeSource_->~PictureSource();
    activeSource_ = nullptr;
    activeSourceId_ = 0xFF;
}

void PictureService::syncSourceSelection() {
    if (visibleCount_ == 0) buildVisibleSources();
    const uint8_t wantedId = resolvedRegistryId();
    if (activeSource_ && activeSourceId_ == wantedId) return;

    if (!stopWorker()) return;   // the old source stays until the worker is gone: tick1s retries
    destroyActiveSource();

    if (wantedId < g_sourceRegistryCount && g_sourceRegistry[wantedId].make) {
        activeSource_ = g_sourceRegistry[wantedId].make(sourceStorage_, *this);
        activeSourceId_ = wantedId;
    }
}

bool PictureService::selectSourceByName(const char* name) {
    if (!name) return false;
    buildVisibleSources();
    for (uint8_t i = 0; i < visibleCount_; i++) {
        if (std::strcmp(visibleNames_[i], name) == 0) {
            source = i;
            forcedSourceId_ = 0xFF;
            syncSourceSelection();
            return true;
        }
    }
    for (uint8_t i = 0; i < g_sourceRegistryCount; i++) {
        if (std::strcmp(g_sourceRegistry[i].label, name) == 0) {
            forcedSourceId_ = i;
            syncSourceSelection();
            return true;
        }
    }
    return false;
}

bool PictureService::affectsPrepare(const char* controlName) const {
    if (!controlName) return true;
    if (std::strcmp(controlName, "source") == 0
        || std::strcmp(controlName, "width") == 0
        || std::strcmp(controlName, "height") == 0) {
        return true;
    }
    return activeSource_ ? activeSource_->affectsPrepare(controlName) : true;
}

void PictureService::onControlChanged(const char* controlName) {
    if (!controlName) return;
    if (std::strcmp(controlName, "source") == 0) {
        forcedSourceId_ = 0xFF;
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
    // Only the instance a reader names, or the first one for a reader naming none, as the Reader finds it.
    return tree && (tree->demandsOf(PictureDemand::kProvider, displayName(), findByName(nullptr) == this) & PictureDemand::kPicture);
}

void PictureService::onDemandChanged() {
    if (shown() != shownApplied_) prepare();
}

void PictureService::prepare() {
    const uint8_t sourceBefore = activeSourceId_;
    syncSourceSelection();
    // A source switch that waited for its worker lands here, after the controls were last built: they publish the source now active, as its descriptors point into the storage the two share.
    if (activeSourceId_ != sourceBefore) rebuildControls();
    shownApplied_ = shown();
    if (!stopWorker()) return;   // tick1s retries once the worker is gone
    if (activeSource_) activeSource_->close(*this);
    const bool trim = std::exchange(trimAsked_, false);
    parkedShort_ = trim;
    if (!shownApplied_ || trim || !activeSource_) {
        parkSource(trim);
        return;
    }
    // A source that failed to open, or to get a task to run in, has no frame to fill the pictures with: its status stays and the pictures go.
    if (!openSource() || (activeSource_->runsInTask() && !startWorker())) dropPictures();
}

bool PictureService::openSource() {
    const bool held = a_.data() != nullptr;   // the source before held its pictures through the open, room a smaller one may need
    if (activeSource_->open(*this)) return true;
    if (!held) return false;   // no room to give back, so one more try fails the same way
    dropPictures();
    return activeSource_->open(*this);
}

void PictureService::parkSource(bool trimmed) {
    if (activeSource_) {
        clearControlsRecursive();   // the file select's option strings live in the list released next
        activeSource_->releaseResources();
        rebuildControls();
    }
    freePictures();
    if (trimmed) setStatus("stopped: the board ran short of memory; a change opens it again", Severity::Error);
}

void PictureService::dropPictures() {
    a_.resize(0);
    b_.resize(0);
    front_ = back_ = nullptr;
    bufW_ = bufH_ = 0;
    frame_ = PictureFrame{nullptr, 0, 0, frame_.generation + 1};
}

void PictureService::freePictures() {
    dropPictures();
    setStatus("idle: no Picture effect shows it", Severity::Status);
}

void PictureService::allocateBackBuffer(size_t bytes, bool writerTask) {
    const bool wantBack = writerTask && !onePictureForTest_;   // the resize checks the service's tier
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
    allocateBackBuffer(bytes, writerTask);
    frame_ = PictureFrame{writerTask ? nullptr : front_, w, h, frame_.generation + 1};
    return true;
}

bool PictureService::waitForLock() {
    // A sleep, not a yield: a yield reaches only equal priorities and above, and the reader holding the lock may run below the worker.
    while (!lock_.tryAcquire()) {
        lockWaiting_.store(true, std::memory_order_relaxed);
        if (stop_.load(std::memory_order_acquire)) { lockWaiting_.store(false, std::memory_order_relaxed); return false; }   // a stop cancels the wait, so a held lock cannot outlast the teardown
        platform::delayMs(1);
    }
    lockWaiting_.store(false, std::memory_order_relaxed);
    return true;
}

uint8_t* PictureService::beginWrite() {
    if (back_) return back_;
    return waitForLock() ? front_ : nullptr;
}

void PictureService::endWrite(uint16_t w, uint16_t h) {
    if (w > bufW_) w = bufW_;
    if (h > bufH_) h = bufH_;
    if (back_) {
        if (!waitForLock()) return;   // stopping: the frame is dropped, and the lock was not taken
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

void PictureService::requestServicePrepare() MM_NONBLOCKING {
    if (Scheduler* s = Scheduler::instance()) s->requestPrepare(this);
}

bool PictureService::startWorker() {
    stop_.store(false, std::memory_order_release);
    workerExited_.store(false, std::memory_order_release);
    const uint32_t stackBytes = activeSource_ ? activeSource_->workerStackBytes() : 4096u;
    if (platform::spawnPinnedTask(task_, "mmPicCap", &workerTrampoline, this, stackBytes, platform::TaskPriority::Picture, 1)) return true;
    workerExited_.store(true, std::memory_order_release);
    if (activeSource_) activeSource_->close(*this);
    setStatus("no task for the capture", Severity::Error);
    return false;
}

bool PictureService::stopWorker() {
    if (task_.impl) {
        stop_.store(true, std::memory_order_release);
        platform::stopPinnedTask(task_);   // detaches after its deadline, and a detached worker keeps running its step
    }
    stopPending_ = !workerExited_.load(std::memory_order_acquire);
    if (stopPending_) setStatus("picture task did not stop: the source stays open until it does", Severity::Error);
    else stop_.store(false, std::memory_order_release);   // gone: a lock wait on this thread, as an open's first frame, takes no stale stop
    return !stopPending_;
}

void PictureService::stopWorkerAndWait() {
    stopWorker();
    // The destructor frees the memory the worker reads, so it waits for the worker's last act, the last resort a release defers to: the stop cancels the lock wait, leaving at most the step it is in.
    while (!workerExited_.load(std::memory_order_acquire)) platform::delayMs(1);
}

void PictureService::workerTrampoline(void* self) {
    static_cast<PictureService*>(self)->runWorker();
}

void PictureService::runWorker() {
    while (!stop_.load(std::memory_order_acquire)) {
        if (activeSource_) activeSource_->stepTask(*this, kFrameWaitMs);
        // A tick of sleep per pass, whatever the source did: a decoder running behind keeps decoding, and a loop running straight on starves every task under it on its core.
        platform::delayMs(1);
    }
    workerExited_.store(true, std::memory_order_release);   // the last access to this: a stop that timed out keeps the source and buffers until it is set
}

void PictureService::tick1s() MM_NONBLOCKING {
    if (stopPending_ && workerExited_.load(std::memory_order_acquire)) {
        stopPending_ = false;
        stop_.store(false, std::memory_order_release);
        clearStatus();
        requestServicePrepare();
        return;
    }
    if (!shownApplied_ || !activeSource_) return;
    if (activeSource_->isLive()) dropStalePicture();
    activeSource_->tick1s(*this);
}

void PictureService::onLowMemory() MM_NONBLOCKING {
    if (!shownApplied_ || !activeSource_ || parkedShort_) return;   // a closed source holds only its file list, which the card's menu needs
    trimAsked_ = true;
    requestServicePrepare();
}

void PictureService::dropStalePicture() MM_NONBLOCKING {
    if (!staleMs) return;
    // The lock first, then the age: a source marks its frame before it publishes under this lock, so the age read here is the age of the frame cleared.
    const LockGuard held(lock_);
    if (!held) return;
    const uint32_t last = lastFrameMs_.load(std::memory_order_relaxed);   // read before the clock, so a mark landing between the two reads as fresh
    if (platform::millis() - last <= staleMs) return;
    if (frame_.rgb) frame_ = PictureFrame{nullptr, 0, 0, frame_.generation + 1};
}

void PictureService::release() {
    // The stop cancels the worker's lock wait, so it leaves within its step; a step past the grace keeps what it reads until the next prepare or the destructor, which no watchdog trips.
    if (!stopWorker()) {
        for (uint32_t waited = 0; !workerExited_.load(std::memory_order_acquire) && waited < kExitGraceMs; waited++) platform::delayMs(1);
        if (!stopWorker()) return;
    }
    if (activeSource_) {
        activeSource_->close(*this);
        clearControlsRecursive();   // the file select's option strings live in the list released next
        activeSource_->releaseResources();
    }
    shownApplied_ = false;
    trimAsked_ = parkedShort_ = false;   // what memory asked of the source it held: the next enable opens it afresh
    freePictures();
    MoonModule::release();
    // A disabled service stays, so its card publishes again, with the list empty until it opens; a removed one is deleted next.
    if (activeSource_ && !effectivelyEnabled()) rebuildControls();
}

}  // namespace mm
