#pragma once

#include "core/moonlive/MoonLiveScriptFile.h"   // kMaxScriptName: a listed name is a script's file name
#include "core/util/JsonSink.h"   // the picker's option objects
#include "light/util/Palette.h"

#include <cstdint>
#include <cstdio>    // snprintf: the list copies the names it is handed
#include <cstring>
#include <utility>   // swap

namespace mm {

/// The scripted palettes the picker offers after the built-ins: the catalog's at their places, then the user's own `.mlp` files by name.
///
/// The list is held here once, names included, so every reader of it, the picker, the WLED list and a probe of the card, reads the same storage and none can outlive it.
///
/// @technical
///
/// Drivers scans the script folders into it, on its first prepare and on a file change. A scripted palette sorts after the built-ins, whose indices the WLED API and a knob stepping through the list rely on, so adding a script renumbers only the scripted tail.
struct LivePalettes {
    /// The most scripted palettes a device carries, which keeps the picker readable.
    static constexpr uint8_t kMax = 16;

    /// How many scripted palettes the picker offers.
    static uint8_t count() { return list_.count; }
    /// One scripted palette's name, or empty when the index names none.
    static const char* nameAt(uint8_t i) { return i < list_.count ? list_.names[i] : ""; }
    /// What the script declared about itself, for the picker's emoji filter; empty for a script the user wrote.
    static const char* tagsAt(uint8_t i) { return i < list_.count ? list_.tags[i] : ""; }
    /// Whether the device holds this palette's file, which a catalog palette may lack.
    static bool presentAt(uint8_t i) { return i < list_.count && list_.present[i]; }
    /// Whether a scan filled the list, so a probe of the card reads it as it is.
    static bool scanned() { return list_.scanned; }

    /// Empty the list as a scan starts.
    static void restart() { list_.count = 0; list_.scanned = true; }
    /// Forget the list, so its next reader scans.
    static void clear() { list_.count = 0; list_.scanned = false; }
    /// List one palette, its name copied; `tags` is a flash literal. A full list takes no more, and a name is listed once.
    static bool add(const char* name, const char* tags = "", bool present = true) {
        if (list_.count >= kMax) return false;
        for (uint8_t i = 0; i < list_.count; i++)
            if (std::strncmp(list_.names[i], name, moonlive::kMaxScriptName) == 0) return false;
        std::snprintf(list_.names[list_.count], sizeof(list_.names[0]), "%.*s", static_cast<int>(moonlive::kMaxScriptName), name);   // cut to the loader's limit
        list_.tags[list_.count] = tags;
        list_.present[list_.count] = present;
        list_.count++;
        return true;
    }
    /// Order the entries from `first` on by name, case aside: the user's own, after the catalog in its own order.
    static void sortFrom(uint8_t first) {
        for (uint8_t i = static_cast<uint8_t>(first + 1); i < list_.count; i++)
            for (uint8_t j = i; j > first && cmpName(list_.names[j], list_.names[j - 1]) < 0; j--) {
                std::swap(list_.names[j], list_.names[j - 1]);
                std::swap(list_.tags[j], list_.tags[j - 1]);
                std::swap(list_.present[j], list_.present[j - 1]);
            }
    }

    /// Scripted palettes sort LAST, after the built-ins, and the position is the whole point.
    static bool isLive(uint8_t pickerIndex) { return pickerIndex >= palettes::kCount; }

    /// The index into the underlying array (scripted or built-in) behind a picker index.
    static uint8_t sourceIndex(uint8_t pickerIndex) {
        return isLive(pickerIndex) ? static_cast<uint8_t>(pickerIndex - palettes::kCount)
                                   : pickerIndex;
    }

    /// Case-insensitive name order, for sorting the scripted names among themselves.
    static int cmpName(const char* a, const char* b) {
        for (; *a && *b; ++a, ++b) {
            const char la = (*a >= 'A' && *a <= 'Z') ? static_cast<char>(*a + 32) : *a;
            const char lb = (*b >= 'A' && *b <= 'Z') ? static_cast<char>(*b + 32) : *b;
            if (la != lb) return la < lb ? -1 : 1;
        }
        return *a ? 1 : (*b ? -1 : 0);
    }

private:
    /// The list, in one block: static, so it outlives any Drivers instance, a probe's included.
    struct List {
        char        names[kMax][moonlive::kMaxScriptName + 1];   ///< each palette's name, its script's file name
        const char* tags[kMax];      ///< each palette's catalog chips, empty for the user's own
        bool        present[kMax];   ///< whether the device holds the file, which the UI downloads on a pick when it does not
        uint8_t     count;           ///< how many are listed
        bool        scanned;         ///< whether a scan filled it
    };
    static inline List list_{};
};

/// One option object of the picker, its comma before it past the first, and zero bytes past the last. The BUILT-INS come first, keeping the indices every saved selection and the WLED API depend on, then the scripted tail.
inline void paletteOption(JsonSink& sink, int i) {
    if (i < 0) return;
    if (i < palettes::kCount) {
        const Palette p = Palettes::fromBuiltin(static_cast<uint8_t>(i));
        sink.appendf("%s{\"name\":\"%s\",\"tags\":\"%s\",\"colors\":\"", i > 0 ? "," : "",
                     palettes::kBuiltins[i].name, palettes::kBuiltins[i].tags);
        for (uint8_t e = 0; e < Palette::kEntries; e++)
            sink.appendf("%s%02x%02x%02x", e > 0 ? " " : "", p.entry[e].r, p.entry[e].g, p.entry[e].b);
        sink.append("\"}");
        return;
    }
    const int s = i - palettes::kCount;
    if (s >= LivePalettes::count()) return;
    const Palette& p = *Palettes::active();
    // The escaping writer for the NAME: a script names its palette, and a quote in that name would end the string early and cost the UI the whole control frame.
    sink.append(",{\"name\":");
    sink.writeJsonString(LivePalettes::nameAt(static_cast<uint8_t>(s)));
    sink.appendf(",\"live\":true,\"tags\":\"%s\",\"colors\":\"", LivePalettes::tagsAt(static_cast<uint8_t>(s)));
    // One the device does not hold has no colors yet, and the UI downloads it when it is picked.
    if (!LivePalettes::presentAt(static_cast<uint8_t>(s))) { sink.append("\",\"absent\":true}"); return; }
    for (uint8_t e = 0; e < Palette::kEntries; e++)
        sink.appendf("%s%02x%02x%02x", e > 0 ? " " : "", p.entry[e].r, p.entry[e].g, p.entry[e].b);
    sink.append("\"}");
}

/// Emit a palette control's options, the one option or the one name the sink asks for.
inline void paletteOptions(JsonSink& sink) {
    /// A NAME REQUEST rather than an options dump.
    if (sink.nameIndex() >= 0) {
        const uint8_t i = static_cast<uint8_t>(sink.nameIndex());
        const uint8_t src = LivePalettes::sourceIndex(i);
        // A RAW name here, not a JSON string: this path fills a char buffer for the display strip (ControlModule::paletteNameAt), so quoting it would put the quotes on the strip.
        if (LivePalettes::isLive(i)) { sink.append(LivePalettes::nameAt(src)); return; }
        if (src < palettes::kCount) sink.append(palettes::kBuiltins[src].name);
        return;
    }
    if (sink.optionIndex() >= 0) { paletteOption(sink, sink.optionIndex()); return; }
    for (int i = 0; i < palettes::kCount + LivePalettes::count(); i++) paletteOption(sink, i);
}

/// Emit the built-in palette names as a bare JSON string array, the element list WLED's /json
inline void paletteNames(JsonSink& sink) {
    for (uint8_t i = 0; i < palettes::kCount; i++)
        sink.appendf("%s\"%s\"", i > 0 ? "," : "", palettes::kBuiltins[i].name);
    // The scripted tail too, in the SAME order the picker and `seg[0].pal` use.
    for (uint8_t i = 0; i < LivePalettes::count(); i++) {
        // The escaping writer: a user-supplied name with a quote would end the string early.
        sink.append(",");
        sink.writeJsonString(LivePalettes::nameAt(i));
    }
}

/// How many entries paletteNames() writes.
inline uint8_t paletteCount() {
    return static_cast<uint8_t>(palettes::kCount + LivePalettes::count());
}

}  // namespace mm
