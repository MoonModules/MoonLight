#pragma once

#include "core/util/ModuleFactory.h"   // the registry: each type's role, its tags, and whether the user may add it

#include <cstdint>
#include <cstdio>    // snprintf: a tag into an item's field
#include <cstring>

namespace mm {

/// The tags a playlist item chooses from, and the effects a tag names: the registry read as a tag item reads it.
///
/// An item's tag is one of the choices, in this order: none, every effect, then each tag an effect carries, once, in registry order. A tag names the effects the user may add that carry it.
struct PlaylistTags {
    /// The registry index of no effect: an item that plays a preset.
    static constexpr uint8_t kNoType = 0xFF;
    /// The tag naming every effect, as a tag item saves it.
    static constexpr const char* kAllEffects = "*";

    /// Whether registered type `i` is an effect a tag item of `tag` plays: one the user may add that carries the tag, or any for kAllEffects.
    static bool tagged(uint8_t i, const char* tag) {
        return ModuleFactory::typeRole(i) == ModuleRole::Effect && ModuleFactory::typeUserEditable(i)
            && (std::strcmp(tag, kAllEffects) == 0 || std::strstr(ModuleFactory::typeTags(i), tag));
    }

    /// The registry index of the `nth` effect `tag` names, kNoType past the last; with `count`, how many it names.
    static uint8_t taggedAt(const char* tag, uint8_t nth, uint8_t* count = nullptr) {
        uint8_t n = 0, found = kNoType;
        for (uint8_t i = 0; i < ModuleFactory::typeCount(); i++) {
            if (!tagged(i, tag)) continue;
            if (n++ == nth) found = i;
        }
        if (count) *count = n;
        return found;
    }

    /// Visit each tag an effect carries as a choice, in registry order from choice 2, once by the first effect carrying it, until `fn(k, tag)` says stop; whether it did.
    template <typename Fn>
    static bool eachTag(Fn fn) {
        char tag[ModuleFactory::kTagLen];
        int k = 2;
        for (uint8_t i = 0; i < ModuleFactory::typeCount(); i++) {
            size_t pos = 0;
            while (ModuleFactory::typeRole(i) == ModuleRole::Effect && ModuleFactory::nextTag(ModuleFactory::typeTags(i), pos, tag)) {
                uint8_t first = 0;   // the first effect carrying it lists it, so each tag is offered once
                while (first < i && !(ModuleFactory::typeRole(first) == ModuleRole::Effect && std::strstr(ModuleFactory::typeTags(first), tag))) first++;
                if (first == i && fn(k++, tag)) return true;
            }
        }
        return false;
    }

    /// The `k`th choice of an item's tag into `out`, which a refused `k` leaves as it is: none, every effect, then each tag `eachTag` visits; false past the last.
    static bool tagOption(int k, char (&out)[ModuleFactory::kTagLen]) {
        if (k == 0 || k == 1) { std::snprintf(out, sizeof(out), "%s", k ? kAllEffects : ""); return true; }
        return eachTag([&](int at, const char* tag) { return at == k && std::snprintf(out, sizeof(out), "%s", tag) >= 0; });
    }

    /// Where `tag` stands among the tag choices, 0 for none of them.
    static int tagIndex(const char* tag) {
        int found = tag[0] && std::strcmp(tag, kAllEffects) == 0;
        if (tag[0] && !found) eachTag([&](int at, const char* t) { found = std::strcmp(t, tag) == 0 ? at : 0; return found != 0; });
        return found;
    }
};

}  // namespace mm
