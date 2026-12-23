/// The handover and the worker behind PresetPrefetch.h.

#include "core/system/PresetPrefetch.h"

#include "core/system/FilesystemModule.h"   // readWholeFile: one open per read
#include "platform/platform_clock.h"        // delayMs: the stop waits for the worker
#include "platform/platform_heap.h"         // free, fitsWithReserve, shortOfMemory

#include <cstdio>
#include <cstring>

namespace mm {

bool PresetPrefetch::request(const char* path, size_t maxBytes) {
    uint8_t s = state_.load(std::memory_order_acquire);
    if (s == kReading) return false;   // the worker holds the path: this request misses
    if (s == kRequested) {
        // Taken back before the worker starts on it; a worker that got there first keeps it.
        if (!state_.compare_exchange_strong(s, kIdle, std::memory_order_acq_rel)) return false;
    }
    dropBody();
    if (platform::shortOfMemory()) return false;   // what is read ahead is optional memory, which a short heap keeps
    if (!running_.load(std::memory_order_acquire)) {
        if (!platform::fitsWithReserve(kStackBytes, platform::MemoryTier::Optional)) return false;
        running_.store(true, std::memory_order_release);
        exited_.store(false, std::memory_order_release);
        if (!platform::spawnPinnedTask(task_, "mmPrefetch", &worker, this, kStackBytes, platform::TaskPriority::Background, -1)) {
            running_.store(false, std::memory_order_release);
            exited_.store(true, std::memory_order_release);
            return false;
        }
    }
    std::snprintf(path_, sizeof(path_), "%s", path);
    maxBytes_ = maxBytes;
    state_.store(kRequested, std::memory_order_release);
    platform::notifyTask(task_);
    return true;
}

char* PresetPrefetch::take(const char* path) {
    if (state_.load(std::memory_order_acquire) != kReady) return nullptr;
    char* body = std::strcmp(path_, path) == 0 ? body_ : nullptr;
    if (!body) platform::free(body_);
    body_ = nullptr;
    state_.store(kIdle, std::memory_order_release);
    return body;
}

void PresetPrefetch::dropBody() {
    if (state_.load(std::memory_order_acquire) != kReady) return;
    platform::free(body_);
    body_ = nullptr;
    state_.store(kIdle, std::memory_order_release);
}

void PresetPrefetch::stop() {
    if (running_.exchange(false, std::memory_order_acq_rel)) {
        platform::stopPinnedTask(task_);
        // A join gives up after a bound and leaves the task running, and the worker holds `this`: it is waited for, a file read being what it can be in.
        while (!exited_.load(std::memory_order_acquire)) platform::delayMs(1);
    }
    // The worker has returned: what it read is the loop's.
    platform::free(body_);
    body_ = nullptr;
    state_.store(kIdle, std::memory_order_release);
}

void PresetPrefetch::worker(void* self) {
    auto& p = *static_cast<PresetPrefetch*>(self);
    while (p.running_.load(std::memory_order_acquire)) {
        uint8_t s = kRequested;
        if (!p.state_.compare_exchange_strong(s, kReading, std::memory_order_acq_rel)) {
            platform::waitNotify(p.task_, 1000);
            continue;
        }
        p.body_ = FilesystemModule::readWholeFile(p.path_, p.maxBytes_);
        p.state_.store(kReady, std::memory_order_release);
    }
    p.exited_.store(true, std::memory_order_release);   // the last touch of `p`
}

}  // namespace mm
