#pragma once

#include "platform/platform_base.h"    // MM_NONBLOCKING
#include "platform/platform_tasks.h"   // WorkerTask: the read runs off the render loop

#include <atomic>
#include <cstddef>
#include <cstdint>

namespace mm {

/// One file read ahead on a background task, so the caller that applies it next takes it from memory instead of reading flash: the read-ahead a media player does for the next track.
///
/// A hint, as `posix_fadvise(WILLNEED)` is: a request that misses, a file read ahead under another path or still being read, costs the caller its own read and no more. The worker starts at the first request and stays until `stop`, so only a device that asks carries its stack; where no task starts (Teensy) every request misses.
///
/// The loop and the worker hand over through one atomic state, single producer, single consumer: the loop writes the path and owns a finished body, the worker owns both while it reads.
class PresetPrefetch {
public:
    /// The worker's stack: a file read through the filesystem driver, with room above its measured need.
    static constexpr size_t kStackBytes = 3072;

    /// Idle, its worker started by the first request.
    PresetPrefetch() = default;
    /// One owner: the worker holds `this`.
    PresetPrefetch(const PresetPrefetch&) = delete;
    /// One owner: the worker holds `this`.
    PresetPrefetch& operator=(const PresetPrefetch&) = delete;
    /// The worker stops before the object goes.
    ~PresetPrefetch() { stop(); }

    /// Read the file at `path` ahead, up to `maxBytes`, dropping what was read before; false, left out, while a read is under way, while the heap is short (platform::shortOfMemory), or when the worker cannot start.
    bool request(const char* path, size_t maxBytes);
    /// The body read ahead for `path`, handed over (caller frees), or null when none is ready for it; one read under another path is dropped.
    char* take(const char* path);
    /// Stop the worker, waiting until it has returned, its stack and any body freed with it; the next request starts it again.
    void stop();
    /// Whether the worker runs, so a low-memory signal knows there is a stack to give back.
    bool running() const MM_NONBLOCKING { return running_.load(std::memory_order_acquire); }
    /// Whether a body waits to be taken, for a test.
    bool ready() const { return state_.load(std::memory_order_acquire) == kReady; }

private:
    enum State : uint8_t { kIdle, kRequested, kReading, kReady };

    static void worker(void* self);
    /// Free a body read ahead and not taken.
    void dropBody();

    std::atomic<uint8_t> state_{kIdle};
    std::atomic<bool> running_{false};
    std::atomic<bool> exited_{true};   ///< the worker's last act, which a stop waits for: a join on the ESP32 gives up after a bound
    platform::WorkerTask task_;
    char path_[128] = {};
    size_t maxBytes_ = 0;
    char* body_ = nullptr;
};

}  // namespace mm
