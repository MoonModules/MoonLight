/// The bodies of Effects.h with logic beyond a line: the crossfade's cold path, which steps a look aside, puts it back and lets it go.

#include "light/layers/Effects.h"

#include <cstdio>   // snprintf: the transition on the card

#include "light/powerfunctions/transition.h"   // keyed: whether a style needs a key per light
#include "platform/platform_heap.h"   // fitsWithReserve: whether a fade fits, in the optional tier

namespace mm {

namespace {

/// The heap `m` and its descendants report, as their cards show it.
size_t treeBytes(const MoonModule& m) {
    size_t bytes = m.heapBytes().total;
    for (uint8_t i = 0; i < m.childCount(); i++) bytes += treeBytes(*m.child(i));
    return bytes;
}
}  // namespace

bool Effects::holdOutgoing(const LookTransition& t) {
    endFade();   // a fade under way ends: its look goes
    if (status() == kFadeShort) clearStatus();
    const Layer* top = firstEnabledLayer();
    if (!top || t.style == Transition::Cut || t.fadeMs == 0) return false;
    // The incoming look needs about what this one holds, and the mix one output-sized frame more, in one block, and a positional style a key per light.
    const size_t lights = top->physicalLightCount();
    const size_t frame = lights * top->channelsPerLight();
    size_t need = frame + (transition::keyed(t.style) ? lights : 0);
    for (uint8_t i = 0; i < childCount(); i++) need += treeBytes(*child(i));
    if (!platform::fitsWithReserve(need, platform::MemoryTier::Optional, frame)) {   // a fade is optional: the incoming look and the mix frame, which is the one block
        setStatus(kFadeShort, Severity::Warning);
        return false;
    }
    // Bottom to top, as they stacked; the holder takes layers alone, since this container holds layers alone.
    while (childCount()) {
        MoonModule* c = child(0);
        removeChild(c);
        outgoing_.addChild(c);
    }
    heldEnabled_ = enabledSetting();
    transition_ = t;
    showTransition();
    fadeStarted_ = false;
    fadeEndAsked_ = false;
    fadeLevel_ = 0;
    return true;
}

void Effects::restoreOutgoing() {
    while (childCount()) {   // what the failed look built before it stopped
        MoonModule* c = child(0);
        removeChild(c);
        c->release();
        Scheduler::deleteTree(c);
    }
    while (outgoing_.childCount()) {
        MoonModule* c = outgoing_.child(0);
        outgoing_.removeChild(c);
        addChild(c);
    }
    endFade();
    if (Scheduler* s = Scheduler::instance()) {
        s->setEnabled(this, heldEnabled_, /*live=*/true);   // the look comes back whole, Effects' own switch included, and as it was saved
        s->requestPrepareTree();
    }
}

void Effects::endFade() {
    while (outgoing_.childCount()) {
        MoonModule* c = outgoing_.child(0);
        outgoing_.removeChild(c);
        c->release();
        Scheduler::deleteTree(c);
    }
    fadeEndAsked_ = false;
    fadeLevel_ = 0;
    if (status() == fadeStatus_) clearStatus();
}

void Effects::showTransition() {
    const Transition s = transition_.style;
    const bool directed = hasAngle(s);
    const bool sided = hasSide(s);
    int n = std::snprintf(fadeStatus_, sizeof(fadeStatus_), "%s", kTransitionNames[static_cast<uint8_t>(s)]);
    if (directed && n > 0) n += std::snprintf(fadeStatus_ + n, sizeof(fadeStatus_) - n, " %u°", static_cast<unsigned>(transition_.angle));
    if (sided && n > 0) std::snprintf(fadeStatus_ + n, sizeof(fadeStatus_) - n, "%s", transition_.in ? " in" : " out");
    setStatus(fadeStatus_);
}

}  // namespace mm
