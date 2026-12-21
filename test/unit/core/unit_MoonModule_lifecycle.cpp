/// Pins MoonModule's base tick, tick20ms and tick1s: each walks its children, gated by `!respectsEnabled() || enabled()`, and times each child.
///
/// A change to MoonModule::tickChildren fails here rather than in a container subtree.

/// @module MoonModule

#include "doctest.h"
#include "core/module/MoonModule.h"
#include "platform/platform_clock.h"   // micros
#include "platform/platform_system.h"   // setTestBootRecord

namespace {

// Test module that counts each tick callback. Default ctor; no extra behavior beyond accounting. Used for both parents and children below.
class Counting : public mm::MoonModule {
public:
    uint32_t loopCalls = 0;
    uint32_t tick20msCalls = 0;
    uint32_t tick1sCalls = 0;

    void tick() MM_NONBLOCKING override {
        loopCalls++;
        mm::MoonModule::tick();   // chain so this counter doubles as a parent too
    }
    void tick20ms() MM_NONBLOCKING override {
        tick20msCalls++;
        mm::MoonModule::tick20ms();
    }
    void tick1s() MM_NONBLOCKING override {
        tick1sCalls++;
        mm::MoonModule::tick1s();
    }
};

// Variant that opts out of the enabled gate, same behavior as NetworkModule / SystemModule / FirmwareUpdateModule today.
class AlwaysOn : public Counting {
public:
    bool respectsEnabled() const MM_NONBLOCKING override { return false; }
};

} // namespace

// A switched-off module reports nothing: a status from while it ran would read as current.
TEST_CASE("switching a module off clears its status, and its children's") {
    Counting parent, child;
    parent.addChild(&child);
    parent.setStatus("running", mm::MoonModule::Severity::Warning);
    child.setStatus("child running");
    parent.setEnabled(false);
    parent.applyState();
    CHECK(parent.status() == nullptr);
    CHECK(child.status() == nullptr);
}

// A parent's default tick() fans out to every enabled child, no per-container boilerplate needed.
// @covers rule:moonmodule#lifecycle-propagation-to-children
TEST_CASE("tick default propagates to enabled children") {
    Counting parent;
    Counting a, b;
    parent.addChild(&a);
    parent.addChild(&b);

    parent.tick();

    CHECK(parent.loopCalls == 1);
    CHECK(a.loopCalls == 1);
    CHECK(b.loopCalls == 1);
}

// Disabled children are skipped during propagation (the universal enable-gate).
// @covers rule:moonmodule#lifecycle-propagation-to-children
TEST_CASE("tick default skips disabled children") {
    Counting parent;
    Counting a, b;
    parent.addChild(&a);
    parent.addChild(&b);
    b.setEnabled(false);

    parent.tick();

    CHECK(a.loopCalls == 1);
    CHECK(b.loopCalls == 0);
}

// Modules that override respectsEnabled() to false (NetworkModule, SystemModule, …) tick regardless of their enable bit.
TEST_CASE("tick default still ticks children that opt out of the enabled gate") {
    Counting parent;
    AlwaysOn a;
    parent.addChild(&a);
    a.setEnabled(false);   // would normally skip, but respectsEnabled() == false

    parent.tick();

    CHECK(a.loopCalls == 1);
}

// tick20ms / tick1s use the same gate-and-propagate rule as tick().
TEST_CASE("tick20ms and tick1s follow the same gating + dispatch rules") {
    Counting parent;
    Counting a, b;
    parent.addChild(&a);
    parent.addChild(&b);
    b.setEnabled(false);

    parent.tick20ms();
    parent.tick1s();

    CHECK(a.tick20msCalls == 1);
    CHECK(a.tick1sCalls == 1);
    CHECK(b.tick20msCalls == 0);
    CHECK(b.tick1sCalls == 0);
}

// A leaf module (no children) ticks safely as a no-op with no accumulated timing.
TEST_CASE("leaf module tick default is a safe no-op (childCount_ == 0)") {
    // Direct MoonModule (no override): default loop / tick20ms / tick1s should iterate over zero children and return without side effects.
    mm::MoonModule leaf;
    leaf.tick();
    leaf.tick20ms();
    leaf.tick1s();

    CHECK(leaf.childCount() == 0);
    CHECK(leaf.tickTimeUs() == 0);  // no timing accumulated either
}

// Each child's tickTimeUs() reflects its own accumulated cost (Scheduler reads per-child timing, not the parent's sum).
TEST_CASE("per-child timing accumulates on the child, not the parent") {
    // Inject a known accumulation via addAccumUs(), since two adjacent platform::micros() reads on a fast host can round to 0 and make the assertion tautological.
    Counting parent;
    Counting a;
    parent.addChild(&a);

    // Tick once via the parent to exercise the propagation path, then add a deterministic contribution for a known per-frame average.
    parent.tick();
    a.addAccumUs(40);   // 40us across 2 frames = average 20us/frame

    parent.publishTiming(2);

    CHECK(a.loopCalls == 1);
    // 40us across 2 frames bounds the averaged tickTimeUs() at 20 or more; a broken publishTiming would drop to 0.
    CHECK(a.tickTimeUs() >= 20u);
}

// The longest tick of the second shows beside its average, and the next second starts over.
TEST_CASE("a module's longest tick of the second shows beside its average") {
    Counting m;
    m.addAccumUs(5);
    m.addAccumUs(40);
    m.addAccumUs(15);
    m.publishTiming(3);
    CHECK(m.tickTimeUs() == 20u);
    CHECK(m.worstTimeUs() == 40u);
    m.publishTiming(1);
    CHECK(m.worstTimeUs() == 0u);
}

namespace {
// A child whose tick takes a measurable while.
class Slow : public Counting {
public:
    void tick() MM_NONBLOCKING override { const uint32_t t0 = mm::platform::micros(); while (mm::platform::micros() - t0 < 3000) {} }   // a spin, as a render tick holds its thread
};
}  // namespace

// A parent's own time leaves out the child it ticks inline, while its total keeps it.
TEST_CASE("own time excludes a child ticked inline") {
    Counting root, parent;
    Slow child;
    root.addChild(&parent);
    parent.addChild(&child);
    root.tick();
    root.publishTiming(1);

    CHECK(child.tickTimeUs() >= 3000u);
    CHECK(child.ownTimeUs() == child.tickTimeUs());   // a leaf's own time is its total
    CHECK(parent.tickTimeUs() >= 3000u);
    CHECK(parent.ownTimeUs() < parent.tickTimeUs() / 2);
}

// Two crashes or brownouts in a row hold a module that can crash the device or overload its supply: it counts as disabled, and its saved flag stays as set.
TEST_CASE("two crashes in a row hold a module that asks for it and keep its saved flag, one crash does not") {
    struct Risky : Counting { bool heldInSafeMode() const override { return true; } };
    struct Record { ~Record() { mm::platform::setTestBootRecord({}); } } guard;
    {
        mm::platform::setTestBootRecord({0, 1});
        Counting parent;
        Risky risky;
        parent.addChild(&risky);
        CHECK(risky.enabled());
        parent.removeChild(&risky);
    }
    mm::platform::setTestBootRecord({0, 2});
    Counting parent;
    Risky risky;
    Counting plain;
    parent.addChild(&risky);
    parent.addChild(&plain);
    CHECK(mm::MoonModule::safeMode());
    CHECK_FALSE(risky.enabled());
    CHECK(risky.enabledSetting());
    CHECK(risky.held());
    CHECK_FALSE(plain.held());
    parent.tick();
    CHECK(risky.loopCalls == 0);
    CHECK(plain.loopCalls == 1);
    parent.removeChild(&plain);
    parent.removeChild(&risky);
}

namespace {
// A module whose own worker counts each park, the way a module that ticks a subtree on a task parks it before the subtree changes.
class Parking : public Counting {
public:
    uint32_t parks = 0;
    void quiesce() override { parks++; }
};
} // namespace

// A worker on another core may be in the module's tick, and onEnabled may release what it uses, so a switch parks the workers first.
// @covers rule:moonmodule#event-triggering-between-modules
TEST_CASE("switching a module parks its workers first, and setting the same flag parks nothing") {
    Parking m;
    m.setEnabled(true);
    CHECK(m.parks == 0);
    m.setEnabled(false);
    CHECK(m.parks == 1);
    CHECK_FALSE(m.enabled());
    m.setEnabled(false);
    CHECK(m.parks == 1);
    m.setEnabled(true);
    CHECK(m.parks == 2);
}
