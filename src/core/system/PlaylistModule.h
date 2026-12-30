#pragma once

#include "core/module/MoonModule.h"
#include "core/module/Scheduler.h"   // callAtFrameBoundary: a step applies outside the tick
#include "core/system/ControlModule.h"   // the one home of presets: their names, their files, and applying one
#include "core/util/JsonSink.h"
#include "core/util/JsonUtil.h"
#include "core/util/HeapBytes.h"   // heapOf: the items blocks in the memory readout
#include "core/util/format.h"   // formatTo: the now-playing line, nonblocking
#include "core/util/math16.h"   // Random: a fresh shuffle each pass
#include "core/util/ModuleFactory.h"   // the effects a tag item plays, and their tags
#include "platform/platform_clock.h"   // millis
#include "platform/platform_heap.h"   // alloc, free: the items

#include <array>   // the rows a save's check has met
#include <cstdint>
#include <cstdio>    // snprintf: an item's name
#include <cstring>
#include <new>       // placement new: a nested playlist's block
#include <utility>   // std::swap

namespace mm {

/// Presets on a timeline: a list of items, each an effects preset played for its duration or a playlist played whole, in order or shuffled, once or repeating.
/// @card PlaylistModule.png
///
/// @guide
///
/// ## Playing
///
/// Add items: an effects preset and its seconds, or a playlist played whole. `playing` starts and pauses, `next` and `previous` step, `stop` goes back to the first item. A step taken while paused applies as play starts. Applying a playlist preset loads and starts it.
///
/// ## A tag item
///
/// An item given a `tag` plays every effect carrying it, each at its defaults for the item's seconds: ⭐ for the reference effects, or all effects.
///
/// ## Until the look ends
///
/// An item of 0 seconds plays until its look reaches its own end, such as an FSEQ show its last frame or a read failure: @xref{an-item-that-plays-until-its-look-ends|how}. A look that runs forever holds the item until `next`.
///
/// ## Shuffle and repeat
///
/// Shuffle plays each item once per pass, in a fresh order. Repeat `off` stops after the last item, `one` keeps the item playing, `all` starts the next pass.
///
/// ## Saving a playlist
///
/// The card's `{}` saves the playlist as a preset, which a pad starts, its play state left out. A playlist that would play itself, even through another, is refused. Renaming a preset renames it in every item and saved playlist.
///
/// ## Transitions
///
/// Each item comes in by its transition over its `fade` seconds: cut, crossfade, wipe, iris, barn door, dissolve, dip to black, or one drawn at random. `angle` and `in` steer the styles that move.
///
/// ## Skipped items
///
/// An item naming a missing preset, another kind of preset, or a playlist nested more than three deep is skipped, and the status line names it. A playlist whose every item is skipped stops.
///
/// @technical
///
/// Header-only, as main.cpp and module_types.cpp alone include it.
///
/// The cue list of a lighting console (QLC+'s Chaser), with WLED's playlist as the device-side precedent: it knows preset names and time, and the light domain stays its own.
///
/// ## A step applies live
///
/// A step applies its preset live, which leaves the look it sets unmarked for saving: `Effects.json` keeps the look from before the playlist. A change by hand during playback is saved as any change is, and before the next step replaces it.
///
/// A step reaches this device's groups as the look it is, with the transition drawn here, so every member comes in by the same style at the same moment and leaves it unsaved too. One member plays the playlist for its group.
///
/// ## An item that plays until its look ends
///
/// The light domain counts the ends the look playing reached, through `LookPlayer::activeEnds`, and the item moves on once the count passes the one taken when it started. A count, where a flag would stay raised, so a repeated item waits for the next end of its own look.
///
/// ## A step applies at the frame boundary
///
/// The tick only notices that an item's time is up. Walking to the next item may read a nested playlist's file and applying a preset rebuilds the tree, which a tick may not do, so the tick asks for the step through `Scheduler::callAtFrameBoundary`.
///
/// ## Nesting
///
/// The player keeps a stack of positions: the loaded playlist at the bottom, above it each nested playlist being played, read from its preset when its item comes up and freed when its pass ends.
///
/// A walk to the next item steps the top of the stack, hands a finished pass back to the playlist that named it, and enters a playlist item. A walk that goes around the loaded playlist twice, every item skipped, stops the player.
///
/// Nesting repeated at every level multiplies: 100 items naming a playlist of 100 naming another is ten thousand files. A walk reads at most `kMaxNestedReads` playlists and past it stops, said so.
///
/// The check a save makes reads each playlist once per depth it meets it at, since a playlist checked at a depth was checked for every one below it. A nested playlist the check cannot read refuses the save, as it may play the one saved.
///
/// ## A tag item's pass
///
/// A tag item is entered as a nested playlist is: a block on the stack whose pass counts the effects the tag names in the registry, ordered as the playlist it stands in is. It holds one item, the tag item's copy, made the effect under the player at each step.
///
/// ## The next look read ahead
///
/// After each step the player names the look that comes next where the order already says it, and Control reads its file ahead, off the render loop, as ControlModule.h's Reading a look ahead says. A next item that is a playlist has its first look found by the walk, so that step reads its file itself.
///
/// ## After a reboot
///
/// `playing` is device state, written when the user plays, pauses or stops, and when the last item ends, so a playlist playing at a reboot plays again from its first item. Where it stands is volatile: a step, by hand or by time, leaves flash as it is, which a write every few seconds would wear and stall.
///
/// A disabled playlist frees the nested playlists it stood in, as a disabled module holds no runtime memory, and enabled again it plays from its first item, as after a reboot.
class PlaylistModule : public MoonModule, public ListSource {
public:
    /// Most items one playlist holds: a byte indexes an item, as it does a registered type. Memory follows the items held.
    static constexpr uint8_t kMaxItems = 255;
    /// How many playlists deep an item may nest below the loaded one.
    static constexpr uint8_t kMaxDepth = 3;
    /// How many nested playlists one walk reads: a step that plays enters at most kMaxDepth, so only nesting whose items all skip meets it, @xref{nesting}.
    static constexpr uint8_t kMaxNestedReads = 64;
    /// How the player goes on at the end of an item, index-aligned with the `repeat` options.
    enum Repeat : uint8_t { kRepeatOff, kRepeatOne, kRepeatAll, kRepeatCount };

    /// The items and the nested playlists are the module's own heap blocks.
    ~PlaylistModule() override {
        popTo(0);
        platform::free(items_);
    }

    /// The items, the shuffle and repeat that are the playlist, then the transport and the device state a preset leaves out.
    void defineControls() override {
        /// The presets in play order, each with how long it plays and how it comes in.
        /// @field tag None for an item that plays its preset; a tag, or all effects, for one that plays each effect carrying it.
        /// @field preset The effects preset or playlist this item plays.
        /// @field duration How many seconds an effects preset or an effect plays, 0 until its look ends; a playlist plays its whole pass.
        /// @field transition How the item's look comes in: one of the transitions below.
        /// @field fade How many seconds the transition takes.
        /// @field angle Which way a wipe moves and a barn door opens, in degrees: 0 along x, 90 along y.
        /// @field in An iris or a barn door closes from the edges, and a wipe runs back.
        controls_.addList("items", *this);
        /// Plays every item once per pass, in a fresh order each pass.
        controls_.addControl("shuffle", shuffle_);
        /// After an item: stop at the end (off), play it again (one), or start the next pass (all).
        controls_.addSelect("repeat", repeat_, kRepeatOptions, kRepeatCount);
        /// Starts and pauses the playlist.
        controls_.addControl("playing", playing_);
        controls_.setDeviceState(controls_.count() - 1);   // @xref{after-a-reboot}
        /// Back to the first item, the lights left as they are.
        controls_.addButton("stop");
        controls_.setLive(controls_.count() - 1);   // a press drives the player: @xref{after-a-reboot}
        /// The item before this one.
        controls_.addButton("previous");
        controls_.setLive(controls_.count() - 1);
        /// The item after this one.
        controls_.addButton("next");
        controls_.setLive(controls_.count() - 1);
        /// The item playing and the time it has left, or why the player is idle.
        controls_.addReadOnly("nowPlaying", nowPlaying_, sizeof(nowPlaying_));
        MoonModule::defineControls();
    }

    /// A playlist the file says was playing plays from its first item: @xref{after-a-reboot}.
    void setup() override {
        MoonModule::setup();
        setUp_ = true;
        playing_ = playing_ && count_;   // an empty playlist stays stopped
        actedPlaying_ = playing_;   // the file's play state is the one setup acts on
        rng_.seed(platform::micros());   // a different shuffle each boot
        if (playing_) startFrom(0);
        showNowPlaying();
    }

    /// Enabled again after a release: a playing playlist plays from its first item, as after a reboot.
    void prepare() override {
        MoonModule::prepare();
        if (setUp_ && playing_ && !positioned_) startFrom(0);
    }

    /// Disabled: the nested playlists it stood in go, so the next enable starts afresh.
    void release() override {
        popTo(0);
        positioned_ = false;
        applyDue_ = false;
        MoonModule::release();
    }

    /// The transport, and the play state a restore wrote.
    void onControlChanged(const char* name) override {
        if (transport(name)) return;
        if (std::strcmp(name, "shuffle") == 0 && positioned_) orderTop(current());   // the new order starts at the item playing
    }

    /// Play, pause, stop and step, by control name; false for any other control.
    bool transport(const char* name) {
        if (std::strcmp(name, "playing") == 0) {
            if (playing_ != actedPlaying_) playing_ ? play() : pause();   // setControl reacts to every write, so a value written again, such as a retained message, is no edge
            actedPlaying_ = playing_;
            return true;
        }
        if (std::strcmp(name, "stop") == 0) { stop(); return true; }
        if (std::strcmp(name, "next") == 0) { step(+1); return true; }
        if (std::strcmp(name, "previous") == 0) { step(-1); return true; }
        return false;
    }

    /// Ask for a step when the item's time is up or an item waits to be applied.
    void tick20ms() MM_NONBLOCKING override {
        if (const uint32_t ends = LookPlayer::activeEnds(); ends < endsAtStart_) endsAtStart_ = ends;   // a look changed by hand counts its ends afresh
        if (timeUp() || (applyDue_ && playing_)) askForStep();
    }

    /// Refresh the now-playing line.
    void tick1s() MM_NONBLOCKING override { showNowPlaying(); }

    // ---- ListSource: one row per item ----

    /// Items are added, edited, moved and deleted on the card.
    bool isEditableList() const override { return true; }
    /// How many items the playlist holds.
    ListRow listRowCount() const override { return count_; }

    /// One item's summary: its preset and its duration.
    void writeListRow(JsonSink& sink, ListRow row) const override {
        if (row >= count_) { sink.append("{}"); return; }
        sink.appendf("{\"id\":%lu,", static_cast<unsigned long>(items_[row].id));
        writeItem(sink, items_[row]);
    }

    /// One item as a preset and the file keep it: no row id, which a load assigns afresh.
    void writeListRowSaved(JsonSink& sink, ListRow row) const override {
        if (row >= count_) return;
        sink.append("{");
        writeItem(sink, items_[row]);
    }

    /// The editable fields: the preset, from the effects presets and playlists on the device, the duration, and the transition with the fade, angle and side its style uses.
    void writeListRowDetail(JsonSink& sink, ListRow row) const override {
        if (row >= count_) { sink.append("{}"); return; }
        const Item& it = items_[row];
        const auto style = static_cast<Transition>(it.transition);
        sink.appendf("{\"fields\":[{\"name\":\"tag\",\"type\":\"select\",\"optionsRef\":\"tags\",\"value\":%d,\"reshapes\":true},", tagIndex(it.tag));
        // The preset on an item that plays one; a tag item plays effects.
        if (!it.tag[0]) sink.appendf("{\"name\":\"preset\",\"type\":\"select\",\"optionsRef\":\"presets\",\"value\":%d},", optionIndex(it.preset));
        sink.appendf("{\"name\":\"duration\",\"type\":\"uint16\",\"value\":%u,\"min\":0,\"max\":65535},"
                     "{\"name\":\"transition\",\"type\":\"select\",\"optionsRef\":\"transitions\",\"value\":%u,\"reshapes\":true}",
                     static_cast<unsigned>(it.duration), static_cast<unsigned>(it.transition));
        // A field only where the style uses it, as a conditional control is hidden; the transition redraws the row.
        if (style != Transition::Cut)
            sink.appendf(",{\"name\":\"fade\",\"type\":\"uint8\",\"value\":%u,\"min\":1,\"max\":%u}", static_cast<unsigned>(it.fade), static_cast<unsigned>(kMaxFadeSeconds));
        if (hasAngle(style))
            sink.appendf(",{\"name\":\"angle\",\"type\":\"uint16\",\"value\":%u,\"min\":0,\"max\":%u}", static_cast<unsigned>(it.angle), static_cast<unsigned>(kMaxAngle));
        if (hasSide(style)) sink.appendf(",{\"name\":\"in\",\"type\":\"bool\",\"value\":%s}", it.in ? "true" : "false");
        sink.append("]}");
    }

    /// The effects presets and playlists an item may name, the tags an item may play, and the transitions, shared by every row.
    void writeListOptionSets(JsonSink& sink) const override {
        sink.append("\"presets\":[");
        for (int k = 0; const char* name = optionAt(k); k++) {
            if (k) sink.append(",");
            sink.writeJsonString(name);
        }
        sink.append("],\"tags\":[\"none\",\"all effects\"");
        eachTag([&](int, const char* tag) { sink.append(","); sink.writeJsonString(tag); return false; });
        sink.append("],\"transitions\":[");
        for (uint8_t t = 0; t < kTransitionCount; t++) sink.appendf("%s\"%s\"", t ? "," : "", kTransitionNames[t]);
        sink.append("]");
    }

    /// A new item plays the look applied last, for the default duration.
    bool addListRow(uint32_t& outId) override {
        if (!reserve(count_ + 1)) return false;
        const uint32_t playingId = currentId();
        Item& it = items_[count_++];
        it = Item{};
        it.id = nextId_++;
        if (const ControlModule* c = ControlModule::active()) copyName(it.preset, c->currentLook());
        outId = it.id;
        edited(playingId);
        return true;
    }

    /// Remove one item; the next one takes the place of an item removed while it plays.
    bool deleteListRow(uint32_t id) override {
        const int at = indexOf(id);
        if (at < 0) return false;
        const uint32_t playingId = currentId();
        const uint32_t nextId = count_ > 1 ? items_[(at + 1) % count_].id : 0;   // after the last comes the first
        for (uint8_t j = static_cast<uint8_t>(at); j + 1 < count_; j++) items_[j] = items_[j + 1];
        count_--;
        if (playingId == id) edited(nextId, true);
        else edited(playingId);
        return true;
    }

    /// Move one item to another place in the order.
    bool moveListRow(uint32_t id, uint8_t to) override {
        const int at = indexOf(id);
        if (at < 0) return false;
        if (to >= count_) to = static_cast<uint8_t>(count_ - 1);
        const uint32_t playingId = currentId();
        const Item moving = items_[at];
        if (to > at) for (uint8_t j = static_cast<uint8_t>(at); j < to; j++) items_[j] = items_[j + 1];
        else for (uint8_t j = static_cast<uint8_t>(at); j > to; j--) items_[j] = items_[j - 1];
        items_[to] = moving;
        edited(playingId);
        return true;
    }

    /// Set an item's preset or tag, by its place among the choices, or another of its fields; the item playing, given another preset or tag, starts again with it.
    bool setListRowField(uint32_t id, const char* field, const char* valueJson) override {
        const int at = indexOf(id);
        if (at < 0 || !setField(items_[at], field, valueJson)) return false;
        const bool plays = std::strcmp(field, "preset") == 0 || std::strcmp(field, "tag") == 0;   // what the item plays changed
        // The item playing as a tag's pass shows its effects through a copy, which takes the new field.
        if (!plays && id == currentId() && depth_ && nested_[0]->tagged) nested_[0]->items()[0].take(items_[at]);
        edited(currentId(), plays && id == currentId());
        return true;
    }

    /// A renamed preset keeps its place in every item that played it, in a nested playlist being played too.
    void onPresetRenamed(const char* from, const char* to) override {
        bool changed = false;
        for (uint8_t i = 0; i < count_; i++)
            if (std::strcmp(items_[i].preset, from) == 0) { copyName(items_[i].preset, to); changed = true; }
        for (uint8_t d = 1; d <= depth_; d++)
            for (uint8_t i = 0; i < nested_[d - 1]->held(); i++)
                if (std::strcmp(nested_[d - 1]->items()[i].preset, from) == 0) copyName(nested_[d - 1]->items()[i].preset, to);
        if (!changed) return;
        markDirty();
        showNowPlaying();
    }

    /// Refuse a save as a preset the playlist would play: @xref{saving-a-playlist}.
    const char* refuseSaveAs(const char* presetName) override {
        Checked checked;
        checked.shallowest.fill(kMaxDepth);   // none checked yet
        for (uint8_t i = 0; i < count_; i++)
            if (const char* why = items_[i].tag[0] ? nullptr : playsTarget(items_[i].preset, presetName, 0, checked)) return why;   // a tag item plays effects, whatever preset it held
        return nullptr;
    }
    /// The shallowest depth each preset row was checked at, so a check reads a playlist again only when it meets it higher up.
    struct Checked {
        std::array<uint8_t, 256> shallowest;   ///< one per row ControlModule can hold, kMaxDepth for none
    };

    /// Load a playlist: before setup the one the file holds, after it a new one, which starts from its first item.
    bool restoreList(const json::JsonDoc& doc, const json::JsonNode* rows) override {
        count_ = 0;
        bool full = false;
        json::forEachObject(doc, rows, [&](const json::JsonNode* el) {
            if (!reserve(count_ + 1)) { full = true; return; }
            Item& it = items_[count_++];
            it = Item{};
            it.id = nextId_++;
            readItem(doc, el, it);
        });
        if (full) setStatus("the playlist holds more items than fit; the rest are left out", Severity::Warning);
        if (setUp_) startDue();
        return true;
    }

    /// The item playing in the loaded playlist, as its index in the list, or -1 when none is.
    int playingItem() const { return positioned_ && count_ ? current() : -1; }

    /// The preset playing, a nested playlist's item included, or "" when none is.
    const char* playingPreset() const { return positioned_ && count_ ? leaf().preset : ""; }

private:
    /// The registry index of no effect: an item that plays a preset.
    static constexpr uint8_t kNoType = 0xFF;
    /// The tag naming every effect, as a tag item saves it.
    static constexpr const char* kAllEffects = "*";

    /// One item: the preset it plays, or the tag whose effects it plays, how long and how its look comes in.
    struct Item {
        uint32_t id = 0;   ///< the handle the editor addresses the item by
        char preset[ControlModule::kMaxNameLen] = {};   ///< the preset; in a tag's pass the effect playing, by the name its card takes
        char tag[ModuleFactory::kTagLen] = {};   ///< a tag item's tag, kAllEffects for every effect; "" on an item that plays its preset
        uint16_t duration = kDefaultSeconds;   ///< seconds
        uint8_t transition = static_cast<uint8_t>(Transition::Random);   ///< a new item comes in by a style drawn each time
        uint8_t fade = kDefaultFadeSeconds;   ///< seconds the transition takes
        uint16_t angle = 0;   ///< degrees a wipe moves toward and a barn door opens along
        bool in = false;      ///< an iris or a barn door closes, a wipe runs back
        uint8_t type = kNoType;   ///< in a tag's pass, the registry index of the effect playing
        /// Take `from`'s fields, the effect playing kept: an edit of the tag item reaching its pass.
        void take(const Item& from) {
            const Item was = *this;
            *this = from;
            type = was.type;
            copyName(preset, was.preset);
        }
    };

    /// A playlist, the top one or one played as an item, varies its order unless it says otherwise.
    static constexpr bool kDefaultShuffle = true;

    /// A nested playlist being played, in one heap block sized to it: its items after it, then its pass's order, and where in that the player stands.
    struct alignas(Item) Nested {
        uint8_t count = 0;
        uint8_t pos = 0;
        bool shuffle = kDefaultShuffle;
        bool tagged = false;   ///< a tag item's pass: `count` effects played through the one item held, @xref{a-tag-items-pass}
        /// How many items the block holds.
        uint8_t held() const { return tagged ? 1 : count; }
        Item* items() { return reinterpret_cast<Item*>(this + 1); }
        /// The pass's play order: `count` item indexes after the items.
        uint8_t* order() { return reinterpret_cast<uint8_t*>(items() + held()); }
        /// The bytes of a block holding `held` items in a pass of `count`.
        static size_t bytes(uint8_t held, uint8_t count) { return sizeof(Nested) + sizeof(Item) * held + count; }
    };

    static constexpr uint16_t kDefaultSeconds = 30;
    static constexpr uint8_t kDefaultFadeSeconds = 2;
    static constexpr uint8_t kMaxFadeSeconds = 60;
    static constexpr uint16_t kMaxAngle = 359;
    static constexpr uint8_t kTransitionCount = static_cast<uint8_t>(Transition::Count);
    /// A number field of an item: its name, its range, and how it is stored.
    struct NumberField {
        const char* name;
        int lo;
        int hi;
        void (*set)(Item& it, int v);
    };
    static constexpr NumberField kNumberFields[] = {
        {"duration", 0, UINT16_MAX, [](Item& it, int v) { it.duration = static_cast<uint16_t>(v); }},
        {"transition", 0, kTransitionCount - 1, [](Item& it, int v) { it.transition = static_cast<uint8_t>(v); }},
        {"fade", 1, kMaxFadeSeconds, [](Item& it, int v) { it.fade = static_cast<uint8_t>(v); }},
        {"angle", 0, kMaxAngle, [](Item& it, int v) { it.angle = static_cast<uint16_t>(v); }},
    };
    static constexpr const char* kRepeatOptions[] = {"off", "one", "all"};

    static void writeItem(JsonSink& sink, const Item& it) {
        sink.append(it.tag[0] ? "\"tag\":" : "\"preset\":");   // what the item plays
        sink.writeJsonString(it.tag[0] ? it.tag : it.preset);
        sink.appendf(",\"duration\":%u,\"transition\":\"%s\",\"fade\":%u,\"angle\":%u,\"in\":%s}", static_cast<unsigned>(it.duration),
                     kTransitionNames[it.transition], static_cast<unsigned>(it.fade), static_cast<unsigned>(it.angle), it.in ? "true" : "false");
    }

    /// One item of a playlist document, a missing or out-of-range field read as its default.
    static void readItem(const json::JsonDoc& doc, const json::JsonNode* el, Item& it) {
        json::readString(json::member(doc, el, "preset"), it.preset, sizeof(it.preset));
        json::readString(json::member(doc, el, "tag"), it.tag, sizeof(it.tag));
        const json::JsonNode* dn = json::member(doc, el, "duration");
        const long d = dn ? json::readInt(dn) : -1;
        it.duration = static_cast<uint16_t>(d < 0 ? kDefaultSeconds : d > UINT16_MAX ? UINT16_MAX : d);   // 0 plays until the look ends
        char transition[16] = {};
        it.transition = static_cast<uint8_t>(Transition::Cut);   // a row that names no transition comes in by a cut
        json::readString(json::member(doc, el, "transition"), transition, sizeof(transition));
        for (uint8_t t = 0; t < kTransitionCount; t++)
            if (std::strcmp(transition, kTransitionNames[t]) == 0) it.transition = t;
        const long f = json::readInt(json::member(doc, el, "fade"));
        it.fade = static_cast<uint8_t>(f < 1 ? kDefaultFadeSeconds : f > kMaxFadeSeconds ? kMaxFadeSeconds : f);
        const long a = json::readInt(json::member(doc, el, "angle"));
        it.angle = static_cast<uint16_t>(a < 0 || a > kMaxAngle ? 0 : a);
        it.in = json::readBool(json::member(doc, el, "in"));
    }

    /// Set field `field` of `it` from `valueJson`: a tag or a preset by its place among the choices, the side, or a number; false for a value out of range.
    static bool setField(Item& it, const char* field, const char* valueJson) {
        const int v = json::parseInt(valueJson, "value");
        if (std::strcmp(field, "tag") == 0) return tagOption(v, it.tag);
        if (std::strcmp(field, "in") == 0) { it.in = json::parseBool(valueJson, "value"); return true; }
        if (std::strcmp(field, "preset") != 0) return setNumber(it, field, v);
        const char* name = optionAt(v);
        if (name) copyName(it.preset, name);
        return name != nullptr;
    }

    /// Set a number field of `it` to `v`: false for another field, or a value outside the field's range.
    static bool setNumber(Item& it, const char* field, int v) {
        for (const NumberField& f : kNumberFields) {
            if (std::strcmp(field, f.name) != 0) continue;
            if (v < f.lo || v > f.hi) return false;
            f.set(it, v);
            return true;
        }
        return false;
    }

    static void copyName(char (&to)[ControlModule::kMaxNameLen], const char* from) {
        std::snprintf(to, sizeof(to), "%s", from ? from : "");
    }

    /// Whether preset row `row` can be an item: an effects preset or a playlist.
    static bool playable(const ControlModule& c, uint8_t row) {
        const uint8_t role = c.roleOf(row);
        return role == ControlModule::kEffectsRole || role == ControlModule::kPlaylistRole;
    }

    /// The `k`th effects preset or playlist on the device, or null.
    static const char* optionAt(int k) {
        const ControlModule* c = ControlModule::active();
        for (uint8_t i = 0; c && k >= 0 && i < c->presetCount(); i++)
            if (playable(*c, i) && k-- == 0) return c->presetName(i);
        return nullptr;
    }

    /// Where `name` stands among the options, or -1 when it is none of them.
    static int optionIndex(const char* name) {
        for (int k = 0; const char* n = optionAt(k); k++)
            if (std::strcmp(n, name) == 0) return k;
        return -1;
    }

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

    /// What an item plays, as the card names it: its tag, or its preset.
    static const char* label(const Item& it) MM_NONBLOCKING {
        if (it.type != kNoType || !it.tag[0]) return it.preset;
        return std::strcmp(it.tag, kAllEffects) == 0 ? "all effects" : it.tag;
    }

    /// The Playlist container of the playlist preset `name`, parsed into `doc`, or null when it holds none.
    static const json::JsonNode* parsePlaylist(const char* name, json::JsonDoc& doc) {
        char* body = ControlModule::readPreset(name);
        const bool parsed = body && json::parse(body, doc);   // the document keeps its own copy of the text
        platform::free(body);
        return parsed ? json::member(doc, doc.rootNode(), "Playlist") : nullptr;
    }

    /// Why playing the preset `name`, at nesting `depth`, refuses a save as `target`: it is the target or a playlist playing it, or a nested playlist cannot be read; null when none does.
    static const char* playsTarget(const char* name, const char* target, uint8_t depth, Checked& checked) {
        if (std::strcmp(name, target) == 0) return "the playlist would play itself";
        const ControlModule* c = ControlModule::active();
        if (depth >= kMaxDepth || !c || c->roleNamed(name) != ControlModule::kPlaylistRole) return nullptr;
        uint8_t row = 0;
        while (row < c->presetCount() && std::strcmp(c->presetName(row), name) != 0) row++;
        if (checked.shallowest[row] <= depth) return nullptr;   // checked already, at least as high up
        checked.shallowest[row] = depth;
        json::JsonDoc doc;
        const json::JsonNode* container = parsePlaylist(name, doc);
        if (!container) return "a playlist it plays cannot be read";
        const char* why = nullptr;
        json::forEachObject(doc, json::member(doc, container, "items"), [&](const json::JsonNode* el) {
            if (why) return;
            char next[ControlModule::kMaxNameLen] = {};
            json::readString(json::member(doc, el, "preset"), next, sizeof(next));
            why = playsTarget(next, target, static_cast<uint8_t>(depth + 1), checked);
        });
        return why;
    }

    /// Room for `n` items and their play order behind them, one block grown by doubling up to kMaxItems.
    bool reserve(uint16_t n) {
        if (n > kMaxItems) return false;
        if (n <= cap_) return true;
        uint16_t cap = cap_ ? cap_ : 4;
        while (cap < n) cap = static_cast<uint16_t>(cap * 2 > kMaxItems ? kMaxItems : cap * 2);
        auto* grown = static_cast<Item*>(platform::alloc((sizeof(Item) + 1) * cap));
        if (!grown) return false;
        auto* order = reinterpret_cast<uint8_t*>(grown + cap);
        std::memset(order, 0, cap);   // an item added since the pass began reads as the first until the next order
        for (uint8_t i = 0; i < count_; i++) { grown[i] = items_[i]; order[i] = order_[i]; }
        platform::free(items_);
        items_ = grown;
        order_ = order;
        cap_ = static_cast<uint8_t>(cap);
        countBytes();
        return true;
    }

    /// The items and the nested playlists in the card's memory readout.
    void countBytes() {
        HeapBytes bytes = heapOf(items_, (sizeof(Item) + 1) * cap_);
        for (uint8_t d = 0; d < depth_; d++) {
            const HeapBytes b = heapOf(nested_[d], Nested::bytes(nested_[d]->held(), nested_[d]->count));
            bytes.total += b.total;
            bytes.psram += b.psram;
        }
        setDynamicBytes(bytes);
    }

    int indexOf(uint32_t id) const {
        for (uint8_t i = 0; i < count_; i++) if (items_[i].id == id) return i;
        return -1;
    }

    // ---- The stack of positions: depth 0 is the loaded playlist, each depth above a nested one ----

    uint8_t countAt(uint8_t d) const MM_NONBLOCKING { return d ? nested_[d - 1]->count : count_; }
    bool shuffleAt(uint8_t d) const MM_NONBLOCKING { return d ? nested_[d - 1]->shuffle : shuffle_; }
    uint8_t* orderAt(uint8_t d) MM_NONBLOCKING { return d ? nested_[d - 1]->order() : order_; }
    const uint8_t* orderAt(uint8_t d) const MM_NONBLOCKING { return d ? nested_[d - 1]->order() : order_; }
    uint8_t& posAt(uint8_t d) MM_NONBLOCKING { return d ? nested_[d - 1]->pos : pos_; }
    uint8_t posAt(uint8_t d) const MM_NONBLOCKING { return d ? nested_[d - 1]->pos : pos_; }
    const Item& itemAt(uint8_t d) const MM_NONBLOCKING {
        const Item* items = d ? nested_[d - 1]->items() : items_;
        return items[d && nested_[d - 1]->tagged ? 0 : orderAt(d)[posAt(d)]];   // a tag's pass plays through its one item
    }
    /// The item that plays: the top of the stack.
    const Item& leaf() const MM_NONBLOCKING { return itemAt(depth_); }

    /// The item playing in the loaded playlist, as its index in the list.
    uint8_t current() const MM_NONBLOCKING { return pos_ < cap_ ? order_[pos_] : 0; }
    uint32_t currentId() const { return positioned_ && count_ ? items_[current()].id : 0; }
    uint32_t leafMs() const MM_NONBLOCKING { return static_cast<uint32_t>(leaf().duration) * 1000u; }

    /// Whether the item playing has played its duration, or, at duration 0, its look reached an end since the item started.
    bool timeUp() const MM_NONBLOCKING {
        if (!playing_ || !positioned_ || !count_) return false;
        if (leaf().duration == 0) return LookPlayer::activeEnds() > endsAtStart_;   // an end reached since the item started
        return platform::millis() - itemStartMs_ >= leafMs();
    }

    /// A fresh pass's order at depth `d` from its start: list order, or a Fisher-Yates shuffle of it.
    void newOrder(uint8_t d) MM_NONBLOCKING {
        const uint8_t n = countAt(d);
        uint8_t* order = orderAt(d);
        for (uint8_t i = 0; i < n; i++) order[i] = i;
        posAt(d) = 0;
        if (shuffleAt(d))
            for (uint8_t i = n; i > 1; i--) std::swap(order[i - 1], order[rng_.below(i)]);
    }

    /// The loaded playlist's order for a pass starting at item `first`: in list order from it, or shuffled with it first. The nested playlists being played stay.
    void orderTop(uint8_t first) {
        newOrder(0);
        positioned_ = count_ > 0;
        for (uint8_t i = 0; i < count_; i++) {
            if (order_[i] != first) continue;
            if (shuffle_) std::swap(order_[0], order_[i]);
            else pos_ = i;
            return;
        }
    }

    /// A pass of the loaded playlist starting at item `first`, the stack popped down to it.
    void startPass(uint8_t first) {
        popTo(0);
        orderTop(first);
    }

    /// The next pass, a shuffled one opening on another item than the one that closed the last.
    void nextPass() MM_NONBLOCKING {
        const uint8_t last = current();
        newOrder(0);
        if (shuffle_ && count_ > 1 && order_[0] == last) std::swap(order_[0], order_[1]);
    }

    /// Enter the playlist preset `name`, at its first item or with `fromEnd` its last, @xref{nesting}; false, said so, when it is empty or out of memory.
    bool push(const char* name, bool fromEnd) {
        json::JsonDoc doc;
        const json::JsonNode* container = parsePlaylist(name, doc);
        const json::JsonNode* rows = json::member(doc, container, "items");
        uint8_t room = 0;   // the items the block holds: the array's objects, up to kMaxItems
        json::forEachObject(doc, rows, [&](const json::JsonNode*) { if (room < kMaxItems) room++; });
        if (room == 0) { skipped(name, "has no items"); return false; }
        void* block = platform::alloc(Nested::bytes(room, room));
        if (!block) { skipped(name, "does not fit in memory"); return false; }
        Nested* f = new (block) Nested{};
        json::forEachObject(doc, rows, [&](const json::JsonNode* el) {
            if (f->count < room) readItem(doc, el, *new (&f->items()[f->count++]) Item{});
        });
        f->shuffle = json::readBool(json::member(doc, container, "shuffle"), kDefaultShuffle);
        nested_[depth_++] = f;
        newOrder(depth_);
        if (fromEnd) f->pos = static_cast<uint8_t>(f->count - 1);
        countBytes();
        return true;
    }

    /// Enter tag item `item`'s pass, at its first effect or with `fromEnd` its last, @xref{a-tag-items-pass}; false, said so, when it names no effect, nests too deep or memory refuses.
    bool pushTag(const Item& item, bool fromEnd) {
        uint8_t n = 0;
        taggedAt(item.tag, 0, &n);
        if (n == 0) { skipped(label(item), "names no effect"); return false; }
        if (depth_ >= kMaxDepth) { skipped(label(item), "nests too deep"); return false; }
        void* block = platform::alloc(Nested::bytes(1, n));
        if (!block) { skipped(label(item), "does not fit in memory"); return false; }
        Nested* f = new (block) Nested{};
        f->tagged = true;
        f->count = n;
        f->shuffle = shuffleAt(depth_);   // as the playlist it stands in
        new (&f->items()[0]) Item{item};
        nested_[depth_++] = f;
        newOrder(depth_);
        if (fromEnd) f->pos = static_cast<uint8_t>(n - 1);
        countBytes();
        return true;
    }

    /// Make the one item of the tag's pass on top the effect under the player: its type, and the name its card takes; false when the tag names no effect there.
    bool showTagged() {
        Nested& f = *nested_[depth_ - 1];
        Item& it = f.items()[0];
        it.type = taggedAt(it.tag, f.order()[f.pos]);
        copyName(it.preset, it.type == kNoType ? "" : ModuleFactory::defaultNameOf(ModuleFactory::typeName(it.type)));
        return it.type != kNoType;
    }

    /// Leave the nested playlist on top of the stack.
    void pop() {
        platform::free(nested_[--depth_]);
        nested_[depth_] = nullptr;
        countBytes();
    }

    void popTo(uint8_t d) { while (depth_ > d) pop(); }

    /// One place on from the item under the player, `dir` forward or back; false at the end of the loaded playlist. `skipping` moves past a skipped item, as repeat one holds only an item that played.
    bool stepOnce(int dir, bool byHand, bool skipping) { return dir > 0 ? stepForward(byHand, skipping) : stepBack(); }

    /// One place forward: a finished nested pass hands back to the playlist that named it. False at the end of the loaded playlist; by hand, repeat one moves on and the end starts the next pass.
    bool stepForward(bool byHand, bool skipping) {
        while (depth_ && posAt(depth_) + 1 >= countAt(depth_)) pop();
        if (depth_) { posAt(depth_)++; return true; }
        if (!byHand && !skipping && repeat_ == kRepeatOne) { passes_++; return true; }
        if (pos_ + 1 < count_) { pos_++; return true; }
        if (!byHand && repeat_ != kRepeatAll) return false;
        nextPass();
        passes_++;
        return true;
    }

    /// One place back, from a nested pass's first item to the item before the playlist that named it, and from the first item to the last.
    bool stepBack() {
        while (depth_ && posAt(depth_) == 0) pop();
        if (depth_) { posAt(depth_)--; return true; }
        if (pos_ > 0) pos_--;
        else { pos_ = static_cast<uint8_t>(count_ - 1); passes_++; }
        return true;
    }

    /// Settle on the item under the player: enter each playlist item, at its start or coming from `dir` < 0 its end; true on an effects preset, false, said so, on an item it skips.
    bool enter(int dir) {
        const ControlModule* c = ControlModule::active();
        for (;;) {
            if (depth_ && nested_[depth_ - 1]->tagged) return showTagged();   // an effect at its defaults always plays
            if (leaf().tag[0]) {
                if (!pushTag(leaf(), dir < 0)) return false;
                continue;
            }
            const char* name = leaf().preset;
            const uint8_t role = c ? c->roleNamed(name) : ControlModule::kNoPreset;
            if (role == ControlModule::kEffectsRole) return true;
            if (role == ControlModule::kNoPreset) { skipped(name, "is missing"); return false; }
            if (role != ControlModule::kPlaylistRole) { skipped(name, "is no effects preset or playlist"); return false; }
            if (depth_ >= kMaxDepth) { skipped(name, "nests too deep"); return false; }
            if (++walkReads_ > kMaxNestedReads) return false;   // walk() stops, said so
            if (!push(name, dir < 0)) return false;
        }
    }

    /// Walk to an item that plays, `dir` forward or back, moving first or with `moveFirst` false starting at the item under the player. False at the end of the playlist, or when two passes skip every item.
    bool walk(int dir, bool byHand, bool moveFirst) {
        if (status() == statusText_) clearStatus();   // a skip stays named until the next walk
        if (!count_) return false;
        const uint32_t from = passes_;
        walkReads_ = 0;
        bool skipping = !moveFirst;
        if (skipping && enter(dir)) return true;
        for (;;) {
            if (walkReads_ > kMaxNestedReads) {
                formatTo(statusText_, sizeof(statusText_), "no item plays within %u nested playlists", static_cast<unsigned>(kMaxNestedReads));
                setStatus(statusText_, Severity::Warning);
                return false;
            }
            if (!stepOnce(dir, byHand, skipping)) return false;
            if (enter(dir)) return true;
            skipping = true;
            if (passes_ - from >= 2) {
                formatTo(statusText_, sizeof(statusText_), "no item of the playlist plays");
                setStatus(statusText_, Severity::Warning);
                return false;
            }
        }
    }

    /// Name an item the walk skips, and why.
    void skipped(const char* name, const char* why) {
        formatTo(statusText_, sizeof(statusText_), "%s %s, skipped", name[0] ? name : "(no preset)", why);
        setStatus(statusText_, Severity::Warning);
    }

    /// Ask the loop for the step at the frame boundary, where walking and applying may block: @xref{a-step-applies-at-the-frame-boundary}.
    void askForStep() MM_NONBLOCKING {
        if (Scheduler* s = Scheduler::instance(); s && !stepAsked_ && s->callAtFrameBoundary(*this, &stepAtBoundary))
            stepAsked_ = true;
    }

    static void stepAtBoundary(MoonModule& m) { static_cast<PlaylistModule&>(m).runStep(); }

    /// The step asked for: one item on when the item's time is up, then apply the item that plays when it changed; a disabled or paused playlist keeps it for later.
    void runStep() {
        stepAsked_ = false;
        if (!effectivelyEnabled() || !playing_ || !count_) return;
        if (!positioned_) startFrom(0);   // a playlist loaded whole starts here, after the rest of its document, its shuffle among it
        if (!positioned_) return;
        const uint8_t wasItem = current();
        const uint8_t wasDepth = depth_;
        if (!applyDue_ && timeUp()) {   // an item waiting to apply plays first, whatever the look before it reached
            const uint32_t now = platform::millis();
            const uint32_t ended = leaf().duration ? itemStartMs_ + leafMs() : now;   // an item that plays until its look ends ends now
            if (!walk(+1, false, true)) { stop(); return; }   // the last item played: paused at the first, as a stop leaves it
            itemStartMs_ = now - ended < leafMs() ? ended : now;   // on time from where the last ended; a step more than an item late, after a disable, starts now
            if (!onSameTopItem(wasItem, wasDepth)) applyDue_ = true;   // a repeated item plays on
        }
        if (applyDue_) {
            applyDue_ = false;
            applyCurrent();
        }
        endsAtStart_ = LookPlayer::activeEnds();   // the look's ends counted from here, the item's own look applied
    }

    /// Whether the player stands on loaded item `item` as it did, both at the top of the stack, outside any nested playlist.
    bool onSameTopItem(uint8_t item, uint8_t depth) const { return depth == 0 && depth_ == 0 && current() == item; }

    /// Apply the item that plays, live, so the step leaves the look unmarked for saving: @xref{a-step-applies-live}. The walk settles on effects presets and a tag's effects only, so an item is always a look.
    void applyCurrent() {
        if (!positioned_ || !count_) return;
        ControlModule* c = ControlModule::active();
        const Item& it = leaf();
        const char* name = it.preset;
        const LookTransition way{static_cast<Transition>(it.transition), it.fade * 1000u, it.angle, it.in};
        if (!c || !(it.type == kNoType ? c->applyLookByName(name, StateSource::Live, way) : c->applyEffectLook(ModuleFactory::typeName(it.type), way))) {
            formatTo(statusText_, sizeof(statusText_), "%s did not apply", name[0] ? name : "(no preset)");
            setStatus(statusText_, Severity::Warning);
        }
        if (c) c->readAhead(peekNext());   // @xref{the-next-look-read-ahead}
        showNowPlaying();
    }

    /// The preset the next step plays where the order says it: the next item of a pass, after a nested pass ends too, or the first of an unshuffled next pass. Null where only the walk can tell: repeat one, a shuffled pass, the end.
    const char* peekNext() const {
        for (uint8_t d = depth_; d > 0; d--)
            if (posAt(d) + 1 < countAt(d)) return nested_[d - 1]->tagged ? nullptr : nested_[d - 1]->items()[orderAt(d)[posAt(d) + 1]].preset;   // an effect has no file
        const Item* next = repeat_ == kRepeatOne ? nullptr : pos_ + 1 < count_ ? &items_[order_[pos_ + 1]] : repeat_ == kRepeatAll && !shuffle_ ? &items_[0] : nullptr;
        return next && !next->tag[0] ? next->preset : nullptr;   // a tag item plays effects, which have no file
    }

    /// Start a newly loaded playlist, or one the file says was playing, from `item`.
    void startFrom(uint8_t item) {
        startPass(item);
        itemStartMs_ = platform::millis();
        pausedMs_ = 0;
        if (!walk(+1, false, false)) { stop(); return; }
        playing_ = true;
        actedPlaying_ = true;
        applyDue_ = true;
        showNowPlaying();
    }

    /// A loaded playlist plays from its first item once the document that loaded it is applied whole: the next step starts it, so a setting after the items, such as `shuffle`, orders its first pass.
    void startDue() {
        if (!count_) { stop(); return; }
        popTo(0);
        positioned_ = false;
        playing_ = true;
        applyDue_ = true;
    }

    /// Play: on from where it paused, or from the first item.
    void play() {
        if (!count_) { playing_ = false; return; }
        const uint32_t now = platform::millis();
        if (!positioned_) {
            startPass(0);
            itemStartMs_ = now;
            if (!walk(+1, false, false)) { stop(); return; }
            applyDue_ = true;
        } else {
            itemStartMs_ = now - pausedMs_;   // a step taken while paused is still due, and applies now
        }
        showNowPlaying();
    }

    /// Pause, keeping the place in the item.
    void pause() {
        if (positioned_) pausedMs_ = platform::millis() - itemStartMs_;
        showNowPlaying();
    }

    /// Back to the first item, paused; a playlist that played saves that it stopped, so a reboot leaves it stopped.
    void stop() {
        if (playing_) markDirty();
        playing_ = false;
        actedPlaying_ = false;
        positioned_ = false;
        popTo(0);
        pausedMs_ = 0;
        applyDue_ = false;
        showNowPlaying();
    }

    /// One item forward or back, by hand: a next past the last starts the next pass whatever the repeat.
    void step(int by) {
        if (!count_) return;
        itemStartMs_ = platform::millis();
        bool ok;
        if (!positioned_) {
            startPass(0);
            ok = walk(+1, false, false);
        } else {
            ok = walk(by, true, true);
        }
        if (!ok) { stop(); return; }
        pausedMs_ = 0;
        applyDue_ = true;
        showNowPlaying();
    }

    /// After an edit of the list: item `keep` plays on, or with `fresh` starts now; an emptied list stops.
    void edited(uint32_t keep, bool fresh = false) {
        markDirty();
        if (!positioned_) return;
        if (!count_) { stop(); return; }
        const int at = indexOf(keep);
        if (fresh || at < 0) {
            startPass(static_cast<uint8_t>(at >= 0 ? at : 0));
            itemStartMs_ = platform::millis();
            pausedMs_ = 0;
            if (!walk(+1, false, false)) { stop(); return; }
            applyDue_ = true;   // while paused, it applies as play starts
        } else {
            orderTop(static_cast<uint8_t>(at));
        }
        showNowPlaying();
    }

    /// What the card shows: the item playing, the playlist it plays in when nested, and the time it has left, or why the player is idle.
    void showNowPlaying() MM_NONBLOCKING {
        if (!count_) { formatTo(nowPlaying_, sizeof(nowPlaying_), "no items"); return; }
        if (!positioned_) { formatTo(nowPlaying_, sizeof(nowPlaying_), "stopped"); return; }
        const Item& it = leaf();
        const char* in = depth_ ? label(items_[current()]) : nullptr;
        if (!playing_) {
            formatTo(nowPlaying_, sizeof(nowPlaying_), in ? "paused at %u/%u %s in %s" : "paused at %u/%u %s", current() + 1u, unsigned{count_}, it.preset, in);
            return;
        }
        if (it.duration == 0) {
            if (in) formatTo(nowPlaying_, sizeof(nowPlaying_), "%u/%u %s in %s, until it ends", current() + 1u, unsigned{count_}, it.preset, in);
            else formatTo(nowPlaying_, sizeof(nowPlaying_), "%u/%u %s, until it ends", current() + 1u, unsigned{count_}, it.preset);
            return;
        }
        const uint32_t played = (platform::millis() - itemStartMs_) / 1000u;
        const unsigned long left = it.duration > played ? it.duration - played : 0;
        if (in) formatTo(nowPlaying_, sizeof(nowPlaying_), "%u/%u %s in %s, %lu s left", current() + 1u, unsigned{count_}, it.preset, in, left);
        else formatTo(nowPlaying_, sizeof(nowPlaying_), "%u/%u %s, %lu s left", current() + 1u, unsigned{count_}, it.preset, left);
    }

    Item* items_ = nullptr;
    uint8_t count_ = 0;
    uint8_t cap_ = 0;
    uint32_t nextId_ = 1;
    bool shuffle_ = kDefaultShuffle;
    uint8_t repeat_ = kRepeatAll;
    bool playing_ = false;
    uint32_t endsAtStart_ = 0;   ///< the look's ends when the item started, which an item playing until its look ends waits past
    char nowPlaying_[2 * ControlModule::kMaxNameLen + 32] = {};   ///< two names, the place and the time left
    char statusText_[ControlModule::kMaxNameLen + 48] = {};   ///< the status line, which MoonModule points at: a name and why it is skipped

    uint8_t* order_ = nullptr;        ///< this pass's play order of the loaded playlist, as item indexes: cap_ bytes behind items_
    uint8_t pos_ = 0;                 ///< where in order_ the player stands
    Nested* nested_[kMaxDepth] = {};  ///< the nested playlists being played, outermost first
    uint8_t depth_ = 0;               ///< how many of them: the top of the stack
    uint8_t walkReads_ = 0;           ///< nested playlists the walk under way read, bounded by kMaxNestedReads
    uint32_t passes_ = 0;             ///< passes started, and repeats of an item, so a walk knows when it went around
    bool positioned_ = false;         ///< a pass is under way, playing or paused
    bool setUp_ = false;              ///< a load after this is a new playlist, not the file's
    uint32_t itemStartMs_ = 0;        ///< millis() when the item that plays started
    uint32_t pausedMs_ = 0;           ///< how far into the item a pause stopped
    bool applyDue_ = false;           ///< the item that plays waits to be applied; the tick and the boundary both run on the loop task
    bool stepAsked_ = false;          ///< a step waits at the frame boundary
    bool actedPlaying_ = false;       ///< the play state play() or pause() last acted on, so only a change of `playing` moves the timer
    Random rng_{0x9E3779B9u};
};

}  // namespace mm
