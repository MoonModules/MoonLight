/// The bodies of Effects.h with logic beyond a line: the crossfade's cold path, which steps a look aside, puts it back and lets it go.

#include "light/layers/Effects.h"

#include "platform/platform_heap.h"   // freeHeap, fitsWithReserve: whether a fade fits

namespace mm {

namespace {

/// The heap `m` and its descendants report, as their cards show it.
size_t treeBytes(const MoonModule& m) {
    size_t bytes = m.heapBytes().total;
    for (uint8_t i = 0; i < m.childCount(); i++) bytes += treeBytes(*m.child(i));
    return bytes;
}
}  // namespace

bool Effects::holdOutgoing(uint32_t fadeMs) {
    endFade();   // a fade under way ends: its look goes
    if (status() == kFadeShort) clearStatus();
    const Layer* top = firstEnabledLayer();
    if (!top || fadeMs == 0) return false;
    // The incoming look needs about what this one holds, and the mix one output-sized frame more, in one block.
    const size_t frame = static_cast<size_t>(top->physicalLightCount()) * top->channelsPerLight();
    size_t need = frame;
    for (uint8_t i = 0; i < childCount(); i++) need += treeBytes(*child(i));
    const size_t free = platform::freeHeap();
    if (!platform::fitsWithReserve(frame) || (free != 0 && free < platform::HEAP_RESERVE + need)) {
        setStatus(kFadeShort, Severity::Warning);
        return false;
    }
    // Bottom to top, as they stacked; the holder takes layers alone, since this container holds layers alone.
    while (childCount()) {
        MoonModule* c = child(0);
        removeChild(c);
        outgoing_.addChild(c);
    }
    fadeMs_ = fadeMs;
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
    if (Scheduler* s = Scheduler::instance()) s->requestPrepareTree();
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
}

}  // namespace mm
