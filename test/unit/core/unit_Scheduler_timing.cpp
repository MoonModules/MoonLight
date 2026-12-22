/// @module Scheduler

#include "doctest.h"
#include "core/module/Scheduler.h"
#include "core/module/MoonModule.h"
#include "platform/platform_clock.h"   // setTestNowMs: the one-second window follows millis, the frames follow micros
#include "platform/platform_heap.h"    // setTestFreeHeap, setTestMaxAllocBlock, HEAP_RESERVE, MIN_FREE_BLOCK

// The scheduler publishes the second's longest frame beside its average, so one slow frame a second shows as the stutter it is.

namespace {

// A module whose tick spins for `spinUs` while asked to, as a frame that runs long holds the loop.
struct Spinner : public mm::MoonModule {
    uint32_t spinUs = 0;
    void tick() MM_NONBLOCKING override {
        const uint32_t t0 = mm::platform::micros();
        while (mm::platform::micros() - t0 < spinUs) {}
    }
};

struct ClockGuard { ~ClockGuard() { mm::platform::setTestNowMs(0); mm::platform::setTestFreeHeap(0); mm::platform::setTestMaxAllocBlock(0); } };

// Counts the times it was asked to give back memory.
struct Trimmed : public mm::MoonModule {
    int asked = 0;
    void onLowMemory() MM_NONBLOCKING override { asked++; }
};

}  // namespace

TEST_CASE("Scheduler: the second's longest frame shows beside its average, and the next second starts over") {
    ClockGuard guard;
    mm::Scheduler s;
    auto* m = new Spinner();
    s.addModule(m);

    mm::platform::setTestNowMs(500);
    for (int i = 0; i < 4; i++) s.tick();
    m->spinUs = 5000;   // one long frame among short ones
    s.tick();
    m->spinUs = 0;
    for (int i = 0; i < 4; i++) s.tick();
    mm::platform::setTestNowMs(1600);   // the window closes on this tick
    s.tick();

    CHECK(s.worstFrameUs() >= 5000u);
    CHECK(s.frameUs() < s.worstFrameUs());   // the average spreads the long frame over ten
    CHECK(m->worstTimeUs() >= 5000u);        // and the module that ran long says so too

    for (int i = 0; i < 4; i++) s.tick();
    mm::platform::setTestNowMs(2700);
    s.tick();
    CHECK(s.worstFrameUs() < 5000u);
    CHECK(m->worstTimeUs() < 5000u);

    s.deleteTree(m);
}

// Bench (2026-12-22): a GIF playing while the layout grew took a classic ESP32's heap to 17 KB, and the UI stopped loading. The heap staying under its reserve asks the modules to give back what is optional.
TEST_CASE("Scheduler: a heap under its reserve or in pieces under the minimum block asks every module, children included, every two seconds while it lasts") {
    ClockGuard guard;
    mm::Scheduler s;
    auto* parent = new mm::MoonModule();
    auto* child = new Trimmed();
    parent->addChild(child);
    s.addModule(parent);
    const auto second = [&](uint32_t t, size_t free) {
        mm::platform::setTestFreeHeap(free);
        mm::platform::setTestNowMs(t * 1000);
        s.tick();
        s.preparePending();   // the frame boundary, where the heap is read
    };
    const size_t low = mm::platform::HEAP_RESERVE / 2, plenty = 4 * mm::platform::HEAP_RESERVE;

    second(1, low);
    CHECK(child->asked == 0);   // one second short is a passing peak
    second(2, low);
    CHECK(child->asked == 1);
    second(3, low);
    CHECK(child->asked == 1);
    second(4, low);
    CHECK(child->asked == 2);   // still short: asked again, so a module that opened since gives back too
    second(5, plenty);
    second(6, low);
    CHECK(child->asked == 2);   // a recovery starts the count over
    second(7, 0);
    second(8, 0);
    CHECK(child->asked == 2);   // a platform that reports no figure sets no limit
    mm::platform::setTestMaxAllocBlock(mm::platform::MIN_FREE_BLOCK / 2);   // plenty free, in small pieces
    second(9, 0);
    second(10, 0);
    CHECK(child->asked == 3);   // a heap in small pieces is short too

    s.deleteTree(parent);
}
