/// The module tree's owner: registration, naming, the tick order and control routing; the public surface lives in Scheduler.h.
#include "core/module/Scheduler.h"
#include "core/module/StateDocument.h"

#include "core/module/Control.h"    // applyControlValue + ApplyResult in setControl
#include "core/util/JsonUtil.h"   // mm::json::parseBool for the "enabled" pseudo-control
#include "platform/platform_clock.h"   // millis, micros
#include "platform/platform_heap.h"   // free

#include <cstdio>   // std::snprintf in freeName, std::printf in addModule
#include <cstring>  // std::strcmp in firstInTree

namespace mm {

bool Scheduler::addModule(MoonModule* mod) {
    if (!mod) return false;
    if (moduleCount_ >= modules_.size()) {
        std::printf("scheduler: no room for module %s, %u top-level modules is the limit\n", mod->name(), static_cast<unsigned>(modules_.size()));
        return false;
    }
    modules_[moduleCount_++] = mod;
    return true;
}

void Scheduler::setup() {
    instance_ = this;   // the one live Scheduler, reachable via Scheduler::instance()
    startTime_ = platform::millis();

    // Phase 1: bind each module's controls from scratch, so the persistence hook can apply file values to (name → variable pointer) descriptors.
    for (uint8_t i = 0; i < moduleCount_; i++) {
        modules_[i]->rebuildControls();
    }

    // Phase 2: persistence load. No-op if no hook is set.
    if (loadAllHook_) loadAllHook_(this);

    // Phase 2b: re-run defineControls with persisted values in place, so conditional hidden flags see the loaded state rather than the default.
    if (loadAllHook_) {
        for (uint8_t i = 0; i < moduleCount_; i++) {
            modules_[i]->rebuildControls();
        }
    }

    // Phase 3: each module's own init, with the persisted values already in its members.
    for (uint8_t i = 0; i < moduleCount_; i++) {
        modules_[i]->setup();
    }

    // Phase 4: build derived state, buffers/peripherals, via the applyState() router, which per node builds when effectively-enabled and releases (release) when not, recursing the tree.
    for (uint8_t i = 0; i < moduleCount_; i++) {
        modules_[i]->applyState();
    }

    // Phase 5: a MoonLive script's declared controls exist only once phase 4 has compiled it, so the values the load held for them land now.
    applyDeferredControls(*this);

    lastLoop20ms_ = platform::millis();
    lastLoop1s_ = platform::millis();
    lastTimingUpdate_ = platform::millis();
    windowStartUs_ = platform::micros();
}

namespace {
// Disabled modules do not tick, except system modules that override `respectsEnabled()` to return false so users can re-enable others through them.
bool shouldRun(const MoonModule* m) { return !m->respectsEnabled() || m->enabled(); }
}  // namespace

void Scheduler::tick() MM_NONBLOCKING {
    uint32_t now = platform::millis();
    uint32_t tickStart = platform::micros();
    if (windowStartUs_ == 0) windowStartUs_ = tickStart;   // a scheduler a test ticks before any setup() starts its first window at its first tick

    // A requested rebuild runs here at a frame boundary; the analyzer reports it transitively and that finding stays on purpose, the only signal if the gate is lost.
    preparePending();

    for (uint8_t i = 0; i < moduleCount_; i++) {
        if (!shouldRun(modules_[i])) continue;
        uint32_t modStart = platform::micros();
        modules_[i]->tick();
        modules_[i]->addAccumUs(platform::micros() - modStart);
    }

    if (now - lastLoop20ms_ >= 20) {
        lastLoop20ms_ = now;
        for (uint8_t i = 0; i < moduleCount_; i++) {
            if (!shouldRun(modules_[i])) continue;
            uint32_t modStart = platform::micros();
            modules_[i]->tick20ms();
            modules_[i]->addAccumUs(platform::micros() - modStart);
        }
    }

    if (now - lastLoop1s_ >= 1000) {
        lastLoop1s_ = now;
        for (uint8_t i = 0; i < moduleCount_; i++) {
            if (!shouldRun(modules_[i])) continue;
            uint32_t modStart = platform::micros();
            modules_[i]->tick1s();
            modules_[i]->addAccumUs(platform::micros() - modStart);
        }
        lowMemoryCheckDue_ = true;   // reading the heap takes its lock, so the check runs at the frame boundary
    }

    const uint32_t tickEnd = platform::micros();
    tickAccumUs_ += tickEnd - tickStart;
    frameCount_++;
    notePeakFrame(tickEnd);

    // Every 1 second: compute averages, recurse into children
    if (now - lastTimingUpdate_ >= 1000) {
        tickTimeUs_ = frameCount_ > 0 ? tickAccumUs_ / frameCount_ : 0;
        // The window closes where the tick sum does, in microseconds, so every tick counted lies inside it.
        frameUs_ = frameCount_ > 0 ? (tickEnd - windowStartUs_) / frameCount_ : 0;
        windowStartUs_ = tickEnd;
        worstFrameUs_ = peakFrameUs_;
        peakFrameUs_ = 0;

        for (uint8_t i = 0; i < moduleCount_; i++) {
            modules_[i]->publishTiming(frameCount_);
        }

        tickAccumUs_ = 0;
        frameCount_ = 0;
        lastTimingUpdate_ = now;
    }
}

void Scheduler::checkLowMemory() {
    if (!platform::shortOfMemory()) {
        lowMemorySeconds_ = 0;
        return;
    }
    if (++lowMemorySeconds_ < kLowMemorySeconds) return;
    lowMemorySeconds_ = 0;   // asked again while it lasts: a module that opened since gives back too
    for (uint8_t i = 0; i < moduleCount_; i++)
        if (shouldRun(modules_[i])) modules_[i]->onLowMemory();
}

void Scheduler::notePeakFrame(uint32_t tickEnd) MM_NONBLOCKING {
    // A frame runs from one tick's end to the next, the loop's pause included, which is the interval a viewer sees.
    if (lastTickEndUs_ != 0 && tickEnd - lastTickEndUs_ > peakFrameUs_) peakFrameUs_ = tickEnd - lastTickEndUs_;
    lastTickEndUs_ = tickEnd;
}

void Scheduler::release() {
    quiesceTree();   // a layer may free its buffer before the driver that reads it releases
    // Two passes: release every module first so a release can still observe its siblings, then delete the trees.
    for (uint8_t i = moduleCount_; i > 0; i--) {
        modules_[i - 1]->release();
    }
    for (uint8_t i = moduleCount_; i > 0; i--) {
        deleteTree(modules_[i - 1]);
    }
    moduleCount_ = 0;
    instance_ = nullptr;
    callsAtBoundary_ = {};   // a call still waiting goes with the tree it was meant for
    // A document never applied goes with the tree it was meant for, and is answered as refused, so whoever queued it stops waiting.
    for (auto& slot : pendingAtBoundary_) {
        if (!slot.text) continue;
        const PendingAtBoundary entry = slot;
        slot = {};
        platform::free(entry.text);
        if (entry.done) {
            StateDocumentResult refused;
            refused.ok = false;
            refused.error = "the device stopped before applying it";
            entry.done(entry.tag, refused);
        }
    }
}

uint32_t Scheduler::elapsed() const {
    return platform::millis() - startTime_;
}

void Scheduler::preparePending() {
    if (lowMemoryCheckDue_) { lowMemoryCheckDue_ = false; checkLowMemory(); }   // before the calls, so what a module asks for runs in this frame
    // The calls first, against the tree they were asked for: a queued document may delete a module and build another at its address. Both come before the rebuild, so what they ask for runs in this same frame.
    runCallsAtBoundary();
    applyPendingAtBoundary();
    prepareRequested();
}

void Scheduler::prepareRequested() {
    MoonModule* scopes[kPendingScopes];
    uint8_t scopeCount = 0;
    for (auto& slot : preparePending_)
        if (MoonModule* m = slot.exchange(nullptr, std::memory_order_relaxed)) scopes[scopeCount++] = m;
    if (prepareRequested_.exchange(false, std::memory_order_relaxed)) prepareTree();   // the tree covers every scope
    else if (scopeCount) prepareSubtrees(scopes, scopeCount);
    bool quiesced = false;
    for (auto& slot : prepareSelfPending_) {
        MoonModule* m = slot.exchange(nullptr, std::memory_order_relaxed);
        if (!m || !inTree(m) || !m->effectivelyEnabled()) continue;   // a module gone since the request is skipped
        if (!quiesced) { quiesceTree(); quiesced = true; }   // as prepareTree does, so each buffer the prepare frees or moves has no reader left
        m->prepare();
    }
    settleDemands();   // last, so the demands these prepares changed settle in this same frame
}

void Scheduler::runCallsAtBoundary() {
    for (auto& slot : callsAtBoundary_) {
        const CallAtBoundary call = slot;
        slot = {};   // free before the call, so it may ask for the next one
        if (call.fn && inTree(call.m)) call.fn(*call.m);   // a module deleted since the call was asked for is skipped
    }
}

bool Scheduler::applyAtFrameBoundary(char* text, BoundaryDone done, uintptr_t tag, StateSource source) {
    if (!text) return false;
    for (auto& slot : pendingAtBoundary_) {
        if (slot.text) continue;
        slot = {text, done, tag, source};
        return true;
    }
    return false;
}

void Scheduler::applyPendingAtBoundary() {
    for (auto& slot : pendingAtBoundary_) {
        if (!slot.text) continue;
        const PendingAtBoundary entry = slot;
        slot = {};   // free before the apply, so a done callback may queue the next one
        const StateDocumentResult r = applyStateDocument(*this, entry.text, entry.source);
        platform::free(entry.text);
        if (entry.done) entry.done(entry.tag, r);
    }
}

namespace {
// One walk for every tree-wide notification, so each hook reaches the same set of modules.
template <class F>
void forEachInTree(MoonModule* m, F&& f) {
    f(*m);
    for (uint8_t i = 0; i < m->childCount(); i++)
        if (MoonModule* c = m->child(i)) forEachInTree(c, f);
}
}  // namespace

void Scheduler::quiesceTree() {
    for (uint8_t i = 0; i < moduleCount_; i++)
        if (modules_[i]) forEachInTree(modules_[i], [](MoonModule& m) { m.quiesce(); });
}

void Scheduler::prepareTree() {
    quiesceTree();   // before the first applyState, so every buffer the walk frees or moves has no reader left
    // This walk is the one a pending request asked for, and it covers every subtree and module asked for before it; a request made during it still stands.
    prepareRequested_.store(false, std::memory_order_relaxed);
    for (auto& slot : preparePending_) slot.store(nullptr, std::memory_order_relaxed);
    for (auto& slot : prepareSelfPending_) slot.store(nullptr, std::memory_order_relaxed);
    for (uint8_t i = 0; i < moduleCount_; i++) {
        modules_[i]->applyState();
    }
    // Controls a state document named before their script compiled; this prepare compiled it.
    applyDeferredControls(*this);
    // Last, so a module reading across the tree sees every script's controls.
    for (uint8_t i = 0; i < moduleCount_; i++)
        if (modules_[i]) forEachInTree(modules_[i], [](MoonModule& m) { m.onTreePrepared(); });
}

namespace {
// Whether `m` is `root` or below it, so a pending scope removed since it was requested is never touched.
bool holds(const MoonModule* root, const MoonModule* m) {
    if (root == m) return true;
    for (uint8_t i = 0; i < root->childCount(); i++)
        if (const MoonModule* c = root->child(i); c && holds(c, m)) return true;
    return false;
}
}  // namespace

bool Scheduler::inTree(const MoonModule* m) const {
    for (uint8_t i = 0; i < moduleCount_; i++)
        if (modules_[i] && holds(modules_[i], m)) return true;
    return false;
}

void Scheduler::prepareSubtrees(MoonModule* const* scopes, uint8_t count) {
    for (uint8_t s = 0; s < count; s++) {
        if (!inTree(scopes[s])) { prepareTree(); return; }   // gone since the request: the tree it changed is rebuilt whole
    }
    quiesceTree();   // as prepareTree does, before the first applyState
    for (uint8_t s = 0; s < count; s++) scopes[s]->applyState();
    applyDeferredControls(*this);
    for (uint8_t i = 0; i < moduleCount_; i++)
        if (modules_[i]) forEachInTree(modules_[i], [](MoonModule& m) { m.onTreePrepared(); });
}

void Scheduler::notifyFileChanged(const char* path) {
    for (uint8_t i = 0; i < moduleCount_; i++)
        if (modules_[i]) forEachInTree(modules_[i], [path](MoonModule& m) { m.onFileChanged(path); });
}

void Scheduler::notifyListChanged(const MoonModule& owner) {
    for (uint8_t i = 0; i < moduleCount_; i++)
        if (modules_[i]) forEachInTree(modules_[i], [&owner](MoonModule& m) { m.onListChanged(owner); });
}

void Scheduler::notifyModuleRenamed(const char* from, const char* to) {
    for (uint8_t i = 0; i < moduleCount_; i++)
        if (modules_[i]) forEachInTree(modules_[i], [from, to](MoonModule& m) { m.onModuleRenamed(from, to); });
}

void Scheduler::notifyPresetRenamed(const char* from, const char* to) {
    for (uint8_t i = 0; i < moduleCount_; i++)
        if (modules_[i]) forEachInTree(modules_[i], [from, to](MoonModule& m) { m.onPresetRenamed(from, to); });
}

void Scheduler::deleteTree(MoonModule* mod) {
    if (!mod) return;
    for (uint8_t i = 0; i < mod->childCount(); i++) {
        deleteTree(mod->child(i));
    }
    delete mod;
}

MoonModule* Scheduler::topOfType(const char* typeName) const {
    for (uint8_t i = 0; typeName && i < moduleCount_; i++)
        if (modules_[i] && std::strcmp(modules_[i]->typeName(), typeName) == 0) return modules_[i];
    return nullptr;
}

namespace {
/// What `m`'s resources and its descendants' demand of `provider`, of its instance `instance` when one is named.
uint8_t demandsIn(const MoonModule& m, const char* provider, const char* instance, bool isDefault) {
    uint8_t d = 0;
    for (const ModuleResource* r = m.resources(); r; r = r->nextResource()) d = static_cast<uint8_t>(d | r->demandsOf(provider, instance, isDefault));
    for (uint8_t i = 0; i < m.childCount(); i++) if (const MoonModule* c = m.child(i)) d = static_cast<uint8_t>(d | demandsIn(*c, provider, instance, isDefault));
    if (const MoonModule* h = m.hosted()) d = static_cast<uint8_t>(d | demandsIn(*h, provider, instance, isDefault));
    return d;
}
/// Tell `m` and its descendants of type `provider`, or every one with no provider named, that a demand on them changed.
void tellProviders(MoonModule& m, const char* provider) {
    if (m.respectsEnabled() && !m.enabled()) return;   // a disabled subtree prepares nothing, as applyState's router keeps it; it counts afresh when enabled
    if (!provider || std::strcmp(m.typeName(), provider) == 0) m.onDemandChanged();
    for (uint8_t i = 0; i < m.childCount(); i++) if (MoonModule* c = m.child(i)) tellProviders(*c, provider);
}
}  // namespace

uint8_t Scheduler::demandsOf(const char* provider, const char* instance, bool isDefault) const {
    uint8_t d = 0;
    for (uint8_t i = 0; i < moduleCount_; i++) if (modules_[i]) d = static_cast<uint8_t>(d | demandsIn(*modules_[i], provider, instance, isDefault));
    return d;
}

void Scheduler::demandChanged(const char* provider) {
    for (auto& slot : demandPending_) {
        const char* expected = nullptr;
        if (slot.compare_exchange_strong(expected, provider, std::memory_order_relaxed) || (expected && std::strcmp(expected, provider) == 0)) return;
    }
    demandOverflow_.store(true, std::memory_order_relaxed);
}

void Scheduler::settleDemands() {
    const bool all = demandOverflow_.exchange(false, std::memory_order_relaxed);
    for (auto& slot : demandPending_) {
        const char* provider = slot.exchange(nullptr, std::memory_order_relaxed);
        if (provider && !all) tellProvidersOf(provider);
    }
    if (all) tellProvidersOf(nullptr);   // more providers than slots: every module hears
}

void Scheduler::tellProvidersOf(const char* provider) {
    for (uint8_t i = 0; i < moduleCount_; i++) if (modules_[i]) tellProviders(*modules_[i], provider);
}

// The separator is '-' because the name is a URL path segment. A base too long for a name, or for its suffix, is shortened to make room, as 8.3 file names shorten (PROGRA~1), so every type can be added again.
namespace {
// How many of `base`'s bytes fit in `room`, cut before a character rather than inside one, so a shortened name stays valid UTF-8.
int fitBytes(const char* base, int room) {
    int n = 0;
    while (n <= room && base[n]) n++;
    if (n <= room) return n;
    n = room;
    while (n > 0 && (static_cast<unsigned char>(base[n]) & 0xC0) == 0x80) n--;   // base[n] continues a character: start the cut before it
    return n;
}
}  // namespace

bool Scheduler::freeName(const char* base, char* out, size_t cap) {
    if (!base || !base[0] || cap < MoonModule::kNameLen) return false;
    constexpr int kMaxChars = MoonModule::kNameLen - 1;
    char candidate[MoonModule::kNameLen];
    std::snprintf(candidate, sizeof(candidate), "%.*s", fitBytes(base, kMaxChars), base);
    for (int suffix = 2; firstByName(candidate); suffix++) {
        if (suffix >= 100) return false;
        char tail[4];
        const int t = std::snprintf(tail, sizeof(tail), "-%d", suffix);
        std::snprintf(candidate, sizeof(candidate), "%.*s%s", fitBytes(base, kMaxChars - t), base, tail);
    }
    std::snprintf(out, cap, "%s", candidate);
    return true;
}


MoonModule* Scheduler::firstByName(const char* name) {
    if (!name || name[0] == 0) return nullptr;   // firstInTree strcmps name; a null would be UB
    for (uint8_t i = 0; i < moduleCount_; i++) {
        if (auto* m = firstInTree(modules_[i], name)) return m;
    }
    return nullptr;
}

Scheduler::SetControlResult Scheduler::setControl(const char* moduleName,
                                                 const char* controlName,
                                                 const char* valueJson, bool live) {
    MoonModule* target = firstByName(moduleName);
    if (!target) return SetControlResult::ModuleNotFound;
    // Restored however this returns, so only the writes this one makes inherit it.
    struct LiveScope {
        bool& flag; bool was;
        LiveScope(bool& f, bool l) : flag(f), was(f) { flag = flag || l; }
        ~LiveScope() { flag = was; }
    } liveScope(liveWrite_, live);

    if (std::strcmp(controlName, "enabled") == 0) return setEnabled(target, mm::json::parseBool(valueJson, "value"));

    auto& ctrls = target->controls();
    for (uint8_t i = 0; i < ctrls.count(); i++) {
        auto& c = ctrls[i];
        if (std::strcmp(c.name, controlName) != 0) continue;

        // Per-type parse, validate and apply live in Control.cpp; a non-Ok result leaves the storage untouched.
        switch (applyControlValue(c, valueJson, "value")) {
            case ApplyResult::Ok:         break;
            case ApplyResult::OutOfRange:
            case ApplyResult::Unlisted:   return SetControlResult::OutOfRange;   // Strict reports a label it lists no option for as out of range
            case ApplyResult::Malformed:  return SetControlResult::Malformed;
            case ApplyResult::ReadOnly:   return SetControlResult::ReadOnly;
        }
        // Read before the reaction: it rebuilds the controls, which may move their array, so `c` is not read after it.
        const bool liveControl = c.live;
        reactToControlChange(target, controlName);
        // A live control (ControlDescriptor::live), or a live write such as a service's, is driven rather than configured, so it never marks the tree dirty.
        if (!liveControl && !liveWrite_) {
            target->markDirty();
            // Every other page shows a configured write on the next transport tick rather than the next second; a driven one rides the second's walk.
            target->notifyValuesChanged();
        }
        return SetControlResult::Ok;
    }
    return SetControlResult::ControlNotFound;
}

void Scheduler::reactToControlChange(MoonModule* target, const char* controlName) {
    // The list rebuilds first, so defineControls() re-evaluates conditional visibility for the new value.
    target->rebuildControls();
    target->onControlChanged(controlName);
    if (target->affectsPrepare(controlName)) requestPrepareFor(target);
}

Scheduler::SetControlResult Scheduler::setEnabled(MoonModule* target, bool on, bool live) {
    const bool saved = !live && !liveWrite_;
    if (on == target->enabledSetting()) {   // the same value: the tree stays as it is, and a configured write is still the intent to save, after a live one changed it
        if (saved) target->markDirty();
        return SetControlResult::Ok;
    }
    target->setEnabled(on);
    if (saved) target->markDirty();   // a service flipping a look is driving it, as for any other control
    requestPrepareForFlip(target);   // the switched subtree stops or starts ticking
    // `enabled` rides the FULL state, not the per-leaf patch, so a full resync (the schema-change signal) is what tells the client.
    MoonModule::notifySchemaChanged();
    return SetControlResult::Ok;
}

void Scheduler::requestPrepareFor(MoonModule* target) MM_NONBLOCKING {
    switch (target->prepareScope()) {
        case PrepareScope::Self:   requestPrepare(target); break;
        case PrepareScope::Parent: requestPrepare(target->parent()); break;   // a top module has none: the tree
        case PrepareScope::Tree:   requestPrepareTree(); break;
    }
}

void Scheduler::requestPrepareForFlip(MoonModule* target) MM_NONBLOCKING {
    if (target->prepareScope() == PrepareScope::Self) requestPrepare(target->parent());
    else requestPrepareFor(target);
}

namespace {

/// Is this control a Bool (or the `enabled` pseudo-control), the one type the byte reader scales to full range?
bool boolTyped(MoonModule* target, const char* controlName) {
    if (std::strcmp(controlName, "enabled") == 0) return true;
    auto& ctrls = target->controls();
    for (uint8_t i = 0; i < ctrls.count(); i++)
        if (std::strcmp(ctrls[i].name, controlName) == 0)
            return ctrls[i].type == ControlType::Bool;
    return false;
}

}  // namespace

bool Scheduler::getControl(const char* moduleName, const char* controlName,
                           uint8_t& out) const {
    // Derived from the wide reader: a surface has 8 bits of travel, so a wider value clamps and a Bool reads back 255.
    int32_t wide = 0;
    if (!getControlWide(moduleName, controlName, wide)) return false;

    // A Bool is 0/1 at its own width; the surface wants it at full scale.
    MoonModule* target = const_cast<Scheduler*>(this)->firstByName(moduleName);
    if (target && boolTyped(target, controlName)) { out = wide ? 255 : 0; return true; }

    out = static_cast<uint8_t>(wide < 0 ? 0 : (wide > 255 ? 255 : wide));
    return true;
}

bool Scheduler::getControlWide(const char* moduleName, const char* controlName,
                               int32_t& out) const {
    if (!moduleName || !controlName) return false;
    MoonModule* target = const_cast<Scheduler*>(this)->firstByName(moduleName);
    if (!target) return false;

    // 0/1 here, not the byte reader's 0/255: this answers in the control's own units.
    if (std::strcmp(controlName, "enabled") == 0) {
        out = target->enabled() ? 1 : 0;
        return true;
    }

    auto& ctrls = target->controls();
    for (uint8_t i = 0; i < ctrls.count(); i++) {
        const auto& c = ctrls[i];
        if (std::strcmp(c.name, controlName) != 0) continue;
        if (!c.ptr) return false;
        switch (c.type) {
            case ControlType::Bool:
                out = *static_cast<const bool*>(c.ptr) ? 1 : 0;
                return true;
            case ControlType::Uint8:
            case ControlType::Select:
            case ControlType::Palette:
                out = *static_cast<const uint8_t*>(c.ptr);
                return true;
            case ControlType::Uint16:
                out = *static_cast<const uint16_t*>(c.ptr);
                return true;
            case ControlType::Int16:
                out = *static_cast<const int16_t*>(c.ptr);
                return true;
            case ControlType::Int32:
                out = *static_cast<const int32_t*>(c.ptr);
                return true;
            // A Pin is int8_t storage (ControlList::addPin), so it cannot share the Int32 case.
            case ControlType::Pin:
                out = *static_cast<const int8_t*>(c.ptr);
                return true;
            // Text, a file path, a password and a button hold no number.
            default:
                return false;
        }
    }
    return false;
}


MoonModule* Scheduler::firstInTree(MoonModule* mod, const char* name) {
    if (!mod) return nullptr;
    if (mod->name() && std::strcmp(mod->name(), name) == 0) return mod;
    for (uint8_t i = 0; i < mod->childCount(); i++) {
        if (auto* m = firstInTree(mod->child(i), name)) return m;
    }
    return nullptr;
}

} // namespace mm
