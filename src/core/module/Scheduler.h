#pragma once

#include "core/module/MoonModule.h"
#include "core/module/StateDocument.h"   // what a live document's apply answers
#include "platform/platform_heap.h"   // alloc

#include <array>
#include <atomic>
#include <cstdint>

namespace mm {

/// The domain-neutral orchestrator: it owns the top-level modules, boots them, and drives every tick.
///
/// It also carries the tree-walk utilities, so deleting a subtree and uniquifying a name live once; the bodies and the boot phases are in Scheduler.cpp.
///
/// @technical
///
/// ## Three cadences cover every module
///
/// `tick` is the hot path, paced by yielding between iterations, with two slower ticks after it. Each top-level module ticks inline and drives its children, and effects animate off one clock, so their speed holds at any frame rate.
///
/// ## Rebuilding derived state
///
/// A rebuild walks the tree, rebuilding buffers, mappings and compiled scripts. Prefer `requestPrepareTree`, at the next frame boundary, to `prepareTree`, which runs compiled code on the calling task's stack.
///
/// Each walk ends by setting the controls a script declared as it compiled.
///
/// A change rebuilds as far as its module's `prepareScope` reaches, whether a control, `enabled` or a document's structure changed. That is the whole tree unless the module knows its change stays closer; a reader of what it reshaped re-prepares itself in `onTreePrepared`.
///
/// ## Driving one control from anywhere
///
/// `setControl` names a module and a control, and applies the whole control-change reaction: it parses, rebuilds the control list, fires the hook, marks dirty, and rebuilds what the change reaches.
///
/// `getControlWide` reads at the control's own width and `getControl` converts that to a byte. Clamping suits a surface and breaks arithmetic, so an input mapping reads the wide one.
class Scheduler {
public:
    /// The persistence hook's type, kept as a function pointer so Scheduler needs no include.
    using LoadAllFn = void(*)(Scheduler*);
    /// Install the hook that overlays persisted values onto bound variables before any setup runs.
    void setLoadAllHook(LoadAllFn fn) { loadAllHook_ = fn; }

    /// Tell every module in the tree that a file changed, so one that keeps something read from files updates it.
    void notifyFileChanged(const char* path);

    /// Tell every module in the tree that `owner`'s list rows changed, so one resolving from that list re-resolves.
    void notifyListChanged(const MoonModule& owner);

    /// Tell every module in the tree that a module was renamed, so one keeping the old name rewrites it.
    void notifyModuleRenamed(const char* from, const char* to);

    /// Tell every module in the tree that a preset was renamed, so one keeping the old name rewrites it.
    void notifyPresetRenamed(const char* from, const char* to);

    /// Register a top-level module, which the boot then walks in declared order; false, with a log line, when the array is full.
    bool addModule(MoonModule* mod);
    /// Run the boot phases over every registered module.
    void setup();
    /// One pass: tick every top-level module, then pace and publish the timing: @xref{three-cadences-cover-every-module}.
    void tick() MM_NONBLOCKING;
    /// Release every module, in reverse of the order they were added.
    void release();

    /// Milliseconds since setup, which is the clock every effect animates against.
    uint32_t elapsed() const;

    /// Ask every module to quiesce, which a rebuild walk and a teardown do first, so each buffer they free or move has no reader left; a module with no work in flight returns at once.
    void quiesceTree();

    /// Rebuild derived state across the whole tree, immediately, on the calling thread: @xref{rebuilding-derived-state}.
    void prepareTree();

    /// Ask for a rebuild at the next frame boundary, which is safe from any task.
    void requestPrepareTree() MM_NONBLOCKING { prepareRequested_.store(true, std::memory_order_relaxed); }
    /// Ask for one subtree's rebuild at the next frame boundary, safe from any task: a few subtrees per frame, one more widening the request to the tree.
    void requestPrepare(MoonModule* scope) MM_NONBLOCKING {
        if (!scope) { requestPrepareTree(); return; }
        for (auto& slot : preparePending_) {
            MoonModule* expected = nullptr;
            if (slot.compare_exchange_strong(expected, scope, std::memory_order_relaxed) || expected == scope) return;
        }
        requestPrepareTree();
    }
    /// Ask for the rebuild a change to `target` needs, as far as its prepareScope reaches: @xref{rebuilding-derived-state}.
    void requestPrepareFor(MoonModule* target) MM_NONBLOCKING;
    /// Ask for the rebuild switching `target` on or off needs: as far as its prepareScope reaches, and its container at least, which composes one module more or less.
    void requestPrepareForFlip(MoonModule* target) MM_NONBLOCKING;
    /// Ask for one module's own prepare at the next frame boundary, its children left as they are, safe from any task; a full set of slots widens to its subtree.
    void requestPrepareSelf(MoonModule* m) MM_NONBLOCKING {
        for (auto& slot : prepareSelfPending_) {
            MoonModule* expected = nullptr;
            if (slot.compare_exchange_strong(expected, m, std::memory_order_relaxed) || expected == m) return;
        }
        requestPrepare(m);
    }
    /// Rebuild these subtrees now, then let every top module react once, so a reader of what they reshaped re-prepares itself; the whole tree when one has left it.
    void prepareSubtrees(MoonModule* const* scopes, uint8_t count);
    /// Whether `m` is in the tree, so a request made before a removal reaches no freed module.
    bool inTree(const MoonModule* m) const;
    /// The same for one subtree.
    void prepareSubtree(MoonModule* scope) { prepareSubtrees(&scope, 1); }
    /// Run what was asked for since the last frame, at the frame boundary: the calls, the queued documents, then the rebuild of the tree or the subtrees.
    void preparePending();
    /// Rebuild what was asked for, the tree, the subtrees or a module's own state, now, then settle the demands, as a document applied outside the boundary needs at once.
    void prepareRequested();

    /// What a document queued for the frame boundary reports, with the tag its caller gave.
    using BoundaryDone = void (*)(uintptr_t tag, const StateDocumentResult& result);
    /// Apply a state document at the next frame boundary, where no module is mid-tick, as a live source unless `source` says otherwise. The queue frees `text`, from platform::alloc; false when full, the text then still the caller's.
    bool applyAtFrameBoundary(char* text, BoundaryDone done = nullptr, uintptr_t tag = 0, StateSource source = StateSource::Live);
    /// Apply the documents queued for the frame boundary, in the order they came.
    void applyPendingAtBoundary();
    /// Work a module's tick asks for and may not do itself.
    using BoundaryCall = void (*)(MoonModule& m);
    /// Run `fn(m)` at the next frame boundary, where blocking work is allowed, as an event loop runs a posted task; from the loop's own task, false when every slot is taken. A module gone from the tree by then is skipped.
    bool callAtFrameBoundary(MoonModule& m, BoundaryCall fn) MM_NONBLOCKING {
        for (auto& c : callsAtBoundary_)
            if (!c.fn) { c = {fn, &m}; return true; }
        return false;
    }
    /// Run the calls asked for since the last frame, in slot order.
    void runCallsAtBoundary();

    /// Average microseconds per tick over the last second, which is the primary performance metric.
    uint32_t tickTimeUs() const { return tickTimeUs_; }
    /// Wall-clock microseconds per frame over the last second: the tick and the loop's pause after it, the total the tick time balance sheet splits.
    uint32_t frameUs() const { return frameUs_; }
    /// The longest wall-clock frame of the last second, which the average above hides: one long frame a second is a visible stutter.
    uint32_t worstFrameUs() const { return worstFrameUs_; }
    /// The tree's modification count, moved by every structural change: a reader keeping pointers into the tree rebuilds them once it moves, as a textbook iterator checks its collection's count.
    uint32_t structureVersion() const { return structureVersion_; }
    /// Move the count, which MoonModule::quiesceForMutation does for every structural change.
    void bumpStructureVersion() { structureVersion_++; }
    /// Frames a second, derived from the tick time above.
    uint32_t fps() const { return tickTimeUs_ > 0 ? 1000000 / tickTimeUs_ : 0; }
    /// How many top-level modules are registered.
    uint8_t moduleCount() const { return moduleCount_; }
    /// One top-level module by index, or null past the end.
    MoonModule* module(uint8_t i) const { return i < moduleCount_ ? modules_[i] : nullptr; }

    /// Release and delete a whole subtree, children first.
    static void deleteTree(MoonModule* mod);

    /// `base`, or the first of `base-2`, `base-3`... no module holds, into `out`, the base shortened where the name would not fit; false for an empty base or past `base-99`. `alsoTaken` counts more names as held, such as a document's own.
    bool freeName(const char* base, char* out, size_t cap, bool (*alsoTaken)(const char* name, void* context) = nullptr, void* context = nullptr);

    /// The first module in tree-walk order with this name, or null.
    MoonModule* firstByName(const char* name);

    /// The top-level module of this type, or null: how a container finds a peer main.cpp registers beside it.
    MoonModule* topOfType(const char* typeName) const;

    /// What the tree's modules demand of the providers of type `provider`, a bit per feature, of the one named `instance` when given (`isDefault`: it serves needs naming none).
    uint8_t demandsOf(const char* provider, const char* instance = nullptr, bool isDefault = true) const;
    /// Mark that a demand on the modules of type `provider` changed; they count them again at the next frame boundary, so a release and a prepare in one frame settle once and every switch happens off the render path: Demand.h.
    void demandChanged(const char* provider);
    /// Tell every provider a demand changed on since the last frame boundary, which `preparePending` runs.
    void settleDemands();
    /// Tell every module of type `provider`, or every module with null, that a demand on it changed.
    void tellProvidersOf(const char* provider);

    /// The single live Scheduler, reachable so a factory-created module can drive a control.
    static Scheduler* instance() MM_NONBLOCKING { return instance_; }
    /// A Scheduler that ends without release() still stops being the live one, so instance() never dangles.
    ~Scheduler() { if (instance_ == this) instance_ = nullptr; }

    /// What `setControl` did, which each transport maps onto its own status codes.
    enum class SetControlResult : uint8_t {
        Ok,
        ModuleNotFound,   ///< no module with that name in the tree
        ControlNotFound,  ///< module exists but has no such control
        OutOfRange,       ///< numeric value outside the control's bounds
        Malformed,        ///< value didn't parse
        ReadOnly,         ///< tried to write a display-only control
    };

    /// Set one control by module and control name, applying the whole control-change reaction: @xref{driving-one-control-from-anywhere}.
    SetControlResult setControl(const char* moduleName, const char* controlName, const char* valueJson, bool live = false);
    /// The module-level `enabled` pseudo-control: a flip rebuilds what it reaches, the same value leaves the tree as it is; a `live` write leaves it unsaved.
    SetControlResult setEnabled(MoonModule* target, bool on, bool live = false);

    /// The reaction to a control that changed: visibility rebuilt, the module told, and what it reshapes re-prepared, as far as its module reaches.
    void reactToControlChange(MoonModule* target, const char* controlName);

    /// Read one control as a byte, in the units a surface speaks, or false when there is none.
    bool getControl(const char* moduleName, const char* controlName, uint8_t& out) const;

    /// Read one control at its own width, signed, or false when there is no numeric reading.
    bool getControlWide(const char* moduleName, const char* controlName, int32_t& out) const;

private:
    /// The first node in this subtree with the given name, or null.
    static MoonModule* firstInTree(MoonModule* mod, const char* name);

    static inline Scheduler* instance_ = nullptr;
    std::array<MoonModule*, 32> modules_{};
    uint8_t moduleCount_ = 0;
    /// A rebuild request, atomic because a lost request means a script edit silently never applies.
    std::atomic<bool> prepareRequested_{false};
    /// How many subtree rebuilds wait at once: a show moves two or three containers a frame, and one more than fits widens to the tree.
    static constexpr uint8_t kPendingScopes = 4;
    /// Pending subtree rebuilds, null where free.
    std::array<std::atomic<MoonModule*>, kPendingScopes> preparePending_{};
    /// Pending prepares of one module alone, null where free.
    std::array<std::atomic<MoonModule*>, kPendingScopes> prepareSelfPending_{};
    /// The providers a demand changed on since the last frame boundary, null where free; one more than fits tells every provider.
    std::array<std::atomic<const char*>, kPendingScopes> demandPending_{};
    /// Set when a demand changed with every slot taken, so the next boundary tells every module.
    std::atomic<bool> demandOverflow_{false};
    /// A live write is under way, so a write it makes in turn, a slot driving its target, is live too and leaves the configuration unsaved.
    bool liveWrite_ = false;
    /// Documents waiting for the frame boundary, from the loop's own task only: a show builds a look in one or two, a group member takes one.
    struct PendingAtBoundary { char* text = nullptr; BoundaryDone done = nullptr; uintptr_t tag = 0; StateSource source = StateSource::Live; };
    std::array<PendingAtBoundary, 4> pendingAtBoundary_{};
    /// Calls waiting for the frame boundary, from the loop's own task only.
    struct CallAtBoundary { BoundaryCall fn = nullptr; MoonModule* m = nullptr; };
    std::array<CallAtBoundary, 4> callsAtBoundary_{};
    LoadAllFn loadAllHook_ = nullptr;
    uint32_t startTime_ = 0;
    uint32_t lastLoop20ms_ = 0;
    uint32_t lastLoop1s_ = 0;
    uint32_t tickTimeUs_ = 0;
    uint32_t frameUs_ = 0;
    uint32_t worstFrameUs_ = 0;
    /// Once a second, at the frame boundary: a heap under HEAP_RESERVE, or a largest block under MIN_FREE_BLOCK, for kLowMemorySeconds asks every module to give back what is optional, and again every kLowMemorySeconds while it lasts.
    void checkLowMemory();
    bool lowMemoryCheckDue_ = false;   ///< the tick's second came round; the boundary checks the heap
    static constexpr uint8_t kLowMemorySeconds = 2;   ///< one second short is a passing peak, as an HTTP response being sent
    uint8_t lowMemorySeconds_ = 0;   ///< how long the heap has been short since the modules were last asked
    /// Keep the longest frame of the window, the one ending at `tickEnd` included.
    void notePeakFrame(uint32_t tickEnd) MM_NONBLOCKING;
    uint32_t peakFrameUs_ = 0;       ///< the longest frame in the current window
    uint32_t lastTickEndUs_ = 0;     ///< where the previous frame ended, 0 before the first
    uint32_t structureVersion_ = 0;  ///< see structureVersion()
    uint32_t tickAccumUs_ = 0;
    uint32_t frameCount_ = 0;        ///< frames in the current window, which the average divides by
    uint32_t lastTimingUpdate_ = 0;  ///< when that window opened
    uint32_t windowStartUs_ = 0;     ///< the same instant in microseconds, taken where the tick sum closes, so the frame always holds the ticks in it
};

/// Whether the lights are on, defaulting to on where the control is absent; a Drivers master-state read, whose default lives here once per consumer.
inline bool driversOn(Scheduler* s) {
    MoonModule* d = s ? s->firstByName("Drivers") : nullptr;
    return d ? d->readBool("on", true) : true;   // absent → on
}
/// The master brightness, defaulting to zero where the control is absent.
inline uint8_t driversBrightness(Scheduler* s) {
    MoonModule* d = s ? s->firstByName("Drivers") : nullptr;
    return d ? d->readUint8("brightness", 0) : 0;
}
/// The selected palette index, defaulting to zero where the control is absent.
inline uint8_t driversPalette(Scheduler* s) {
    MoonModule* d = s ? s->firstByName("Drivers") : nullptr;
    return d ? d->readUint8("palette", 0) : 0;
}

} // namespace mm
