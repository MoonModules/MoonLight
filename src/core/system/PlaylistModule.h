#pragma once

#include "core/module/MoonModule.h"
#include "core/module/Scheduler.h"   // callAtFrameBoundary: a step applies outside the tick
#include "core/system/ControlModule.h"   // the one home of presets: their names, and applying one
#include "core/util/JsonSink.h"
#include "core/util/JsonUtil.h"
#include "core/util/HeapBytes.h"   // heapOf: the items block in the memory readout
#include "core/util/format.h"   // formatTo: the now-playing line, nonblocking
#include "core/util/math8.h"   // Random8: a fresh shuffle each pass
#include "platform/platform_clock.h"   // millis, wallSeconds
#include "platform/platform_heap.h"   // alloc, free: the items

#include <cstdint>
#include <cstring>
#include <utility>   // std::swap

namespace mm {

/// Presets on a timeline: a list of items, each an effects preset played for its duration, in order or shuffled, once or repeating.
/// @card PlaylistModule.png
///
/// The cue list of a lighting console (QLC+'s Chaser), with WLED's playlist as the device-side precedent: it knows preset names and time, and the light domain stays its own.
///
/// @guide
///
/// ## Playing
///
/// Add items, each an effects preset and how many seconds it plays. `playing` starts and pauses, `next` and `previous` step, `stop` goes back to the first item. A step taken while paused applies as play starts. Applying a playlist preset loads it here and starts it.
///
/// ## Shuffle and repeat
///
/// Shuffle plays every item once per pass, in a fresh order each pass. Repeat `off` stops after the last item, `one` keeps the item playing, `all` starts the next pass.
///
/// ## Saving a playlist
///
/// The card's `{}` saves the playlist as a preset, which a pad starts. Play state stays on the device and out of the preset. A renamed preset moves the items of this playlist, and a playlist saved as a preset keeps the names it was saved with: an item naming a missing preset warns when it plays.
///
/// @technical
///
/// Header-only, as main.cpp and module_types.cpp alone include it.
///
/// ## A step applies live
///
/// A step applies its preset live, which leaves the look it sets unmarked for saving and keeps it on this device: `Effects.json` keeps the look from before the playlist, and a device group's peers run their own playlists. A change by hand during playback is saved as any change is, and before the next step replaces it.
///
/// ## A step applies at the frame boundary
///
/// Applying a preset reads a file and rebuilds the tree, which a tick may not do, so the tick asks for the step through `Scheduler::callAtFrameBoundary`.
///
/// ## Resuming after a reboot
///
/// `playing`, `startItem` and `startedAt` are device state, written when the user starts, pauses, steps or stops, and by no step. A reboot replays the time since `startedAt` from `startItem` through the durations; with no wall clock it starts at `startItem`. A shuffled pass reshuffles after a reboot.
class PlaylistModule : public MoonModule, public ListSource {
public:
    /// Most items one playlist holds, so an item index fits a byte.
    static constexpr uint8_t kMaxItems = 64;
    /// How the player goes on at the end of an item, index-aligned with the `repeat` options.
    enum Repeat : uint8_t { kRepeatOff, kRepeatOne, kRepeatAll, kRepeatCount };

    /// The items are the module's own heap block.
    ~PlaylistModule() override { platform::free(items_); }

    /// The items, the shuffle and repeat that are the playlist, then the transport and the device state a preset leaves out.
    void defineControls() override {
        /// The presets in play order, each with how long it plays.
        /// @field preset The effects preset this item applies.
        /// @field duration How many seconds the item plays.
        controls_.addList("items", *this);
        /// Plays every item once per pass, in a fresh order each pass.
        controls_.addControl("shuffle", shuffle_);
        /// After an item: stop at the end (off), play it again (one), or start the next pass (all).
        controls_.addSelect("repeat", repeat_, kRepeatOptions, kRepeatCount);
        /// Starts and pauses the playlist.
        controls_.addControl("playing", playing_);
        controls_.setDeviceState(controls_.count() - 1);
        /// Back to the first item, the lights left as they are.
        controls_.addButton("stop");
        /// The item before this one.
        controls_.addButton("previous");
        /// The item after this one.
        controls_.addButton("next");
        /// The item playing and the time it has left, or why the player is idle.
        controls_.addReadOnly("nowPlaying", nowPlaying_, sizeof(nowPlaying_));
        /// The item playback started from, so a reboot resumes it: @xref{resuming-after-a-reboot}.
        controls_.addControl("startItem", startItem_, 0, kMaxItems - 1);
        controls_.setHidden(controls_.count() - 1, true);
        controls_.setDeviceState(controls_.count() - 1);
        /// When that item started, in wall-clock seconds, 0 with no clock.
        controls_.addControl("startedAt", startedAt_, 0, INT32_MAX);
        controls_.setHidden(controls_.count() - 1, true);
        controls_.setDeviceState(controls_.count() - 1);
        MoonModule::defineControls();
    }

    /// Resume what the file says was playing.
    void setup() override {
        MoonModule::setup();
        setUp_ = true;
        actedPlaying_ = playing_;   // the file's play state is the one setup acts on
        rng_.seed(platform::micros());   // a different shuffle each boot
        if (playing_ && count_) resume();
        showNowPlaying();
    }

    /// The transport, and the play state a restore wrote.
    void onControlChanged(const char* name) override {
        if (transport(name)) return;
        if (std::strcmp(name, "shuffle") == 0 && positioned_) { startPass(current()); stamp(); return; }   // the new order starts at the item playing
        if (std::strcmp(name, "repeat") == 0 && positioned_) { stamp(); return; }   // a reboot resumes under the repeat now set
        if ((std::strcmp(name, "startItem") == 0 || std::strcmp(name, "startedAt") == 0) && playing_ && count_) resume();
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

    /// Move to the next item when this one's time is up, and ask for any step due.
    void tick20ms() MM_NONBLOCKING override {
        if (playing_ && positioned_ && count_ && !ended_) {
            const uint32_t now = platform::millis();
            const uint8_t was = current();
            while (now - itemStartMs_ >= durationMs(current())) {
                itemStartMs_ += durationMs(current());
                if (!stepOn()) { ended_ = true; break; }
            }
            if (!ended_ && current() != was) applyDue_ = true;
        }
        if (ended_ || (applyDue_ && playing_)) askForStep();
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

    /// The editable fields: the preset, from the effects presets on the device, and the duration.
    void writeListRowDetail(JsonSink& sink, ListRow row) const override {
        if (row >= count_) { sink.append("{}"); return; }
        sink.appendf("{\"fields\":[{\"name\":\"preset\",\"type\":\"select\",\"optionsRef\":\"presets\",\"value\":%d},"
                     "{\"name\":\"duration\",\"type\":\"uint16\",\"value\":%u,\"min\":1,\"max\":65535}]}",
                     lookIndex(items_[row].preset), static_cast<unsigned>(items_[row].duration));
    }

    /// The effects presets an item may name, shared by every row.
    void writeListOptionSets(JsonSink& sink) const override {
        sink.append("\"presets\":[");
        const ControlModule* c = ControlModule::active();
        bool first = true;
        for (uint8_t i = 0; c && i < c->presetCount(); i++) {
            if (!c->isLookOnly(i)) continue;
            if (!first) sink.append(",");
            sink.writeJsonString(c->presetName(i));
            first = false;
        }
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

    /// Set an item's preset, by its place in the presets option set, or its duration; the item playing, given another preset, starts again with it.
    bool setListRowField(uint32_t id, const char* field, const char* valueJson) override {
        const int at = indexOf(id);
        if (at < 0) return false;
        Item& it = items_[at];
        const bool preset = std::strcmp(field, "preset") == 0;
        if (preset) {
            const char* name = lookAt(json::parseInt(valueJson, "value"));
            if (!name) return false;
            copyName(it.preset, name);
        } else if (std::strcmp(field, "duration") == 0) {
            const int v = json::parseInt(valueJson, "value");
            if (v < 1 || v > UINT16_MAX) return false;
            it.duration = static_cast<uint16_t>(v);
        } else {
            return false;
        }
        edited(currentId(), preset && id == currentId());
        return true;
    }

    /// A renamed preset keeps its place in every item that played it.
    void onPresetRenamed(const char* from, const char* to) override {
        bool changed = false;
        for (uint8_t i = 0; i < count_; i++)
            if (std::strcmp(items_[i].preset, from) == 0) { copyName(items_[i].preset, to); changed = true; }
        if (!changed) return;
        markDirty();
        showNowPlaying();
    }

    /// Load a playlist: before setup the one the file holds, after it a new one, which starts from its first item.
    bool restoreList(const json::JsonDoc& doc, const json::JsonNode* rows) override {
        count_ = 0;
        bool full = false;
        json::forEachObject(doc, rows, [&](const json::JsonNode* el) {
            if (!reserve(count_ + 1)) { full = true; return; }
            Item& it = items_[count_++];
            it = Item{};
            it.id = nextId_++;
            json::readString(json::member(doc, el, "preset"), it.preset, sizeof(it.preset));
            const int d = json::readInt(json::member(doc, el, "duration"));
            it.duration = static_cast<uint16_t>(d < 1 ? kDefaultSeconds : d > UINT16_MAX ? UINT16_MAX : d);
        });
        if (full) setStatus("the playlist holds more items than fit; the rest are left out", Severity::Warning);
        if (setUp_) startFrom(0);
        return true;
    }

    /// The item playing, as its index in the list, or -1 when none is.
    int playingItem() const { return positioned_ && count_ ? current() : -1; }

private:
    /// One item: the preset it applies and how long it plays.
    struct Item {
        uint32_t id = 0;   ///< the handle the editor addresses the item by
        char preset[ControlModule::kMaxNameLen] = {};
        uint16_t duration = kDefaultSeconds;   ///< seconds
    };

    static constexpr uint16_t kDefaultSeconds = 30;
    static constexpr const char* kRepeatOptions[] = {"off", "one", "all"};

    static void writeItem(JsonSink& sink, const Item& it) {
        sink.append("\"preset\":");
        sink.writeJsonString(it.preset);
        sink.appendf(",\"duration\":%u}", static_cast<unsigned>(it.duration));
    }

    static void copyName(char (&to)[ControlModule::kMaxNameLen], const char* from) {
        std::snprintf(to, sizeof(to), "%s", from ? from : "");
    }

    /// The `k`th effects preset on the device, or null.
    static const char* lookAt(int k) {
        const ControlModule* c = ControlModule::active();
        for (uint8_t i = 0; c && k >= 0 && i < c->presetCount(); i++)
            if (c->isLookOnly(i) && k-- == 0) return c->presetName(i);
        return nullptr;
    }

    /// Where `name` stands among the effects presets, or -1 when it is not one.
    static int lookIndex(const char* name) {
        for (int k = 0; const char* n = lookAt(k); k++)
            if (std::strcmp(n, name) == 0) return k;
        return -1;
    }

    /// Room for `n` items, grown by doubling up to kMaxItems.
    bool reserve(uint8_t n) {
        if (n > kMaxItems) return false;
        if (n <= cap_) return true;
        uint8_t cap = cap_ ? cap_ : 4;
        while (cap < n) cap = static_cast<uint8_t>(cap * 2 > kMaxItems ? kMaxItems : cap * 2);
        auto* grown = static_cast<Item*>(platform::alloc(sizeof(Item) * cap));
        if (!grown) return false;
        for (uint8_t i = 0; i < count_; i++) grown[i] = items_[i];
        platform::free(items_);
        items_ = grown;
        cap_ = cap;
        setDynamicBytes(heapOf(items_, sizeof(Item) * cap_));   // the card's memory readout counts it
        return true;
    }

    int indexOf(uint32_t id) const {
        for (uint8_t i = 0; i < count_; i++) if (items_[i].id == id) return i;
        return -1;
    }

    uint8_t current() const MM_NONBLOCKING { return order_[pos_]; }
    uint32_t currentId() const { return positioned_ && count_ ? items_[current()].id : 0; }
    uint32_t durationMs(uint8_t item) const MM_NONBLOCKING { return static_cast<uint32_t>(items_[item].duration) * 1000u; }

    /// A fresh pass's order from its start: list order, or a Fisher-Yates shuffle of it.
    void newOrder() MM_NONBLOCKING {
        for (uint8_t i = 0; i < count_; i++) order_[i] = i;
        pos_ = 0;
        if (shuffle_)
            for (uint8_t i = count_; i > 1; i--) std::swap(order_[i - 1], order_[rng_.below(i)]);
    }

    /// A pass's order, starting at item `first`: in list order from it, or shuffled with it first. A negative `first` starts where the order does.
    void startPass(int first) {
        newOrder();
        ended_ = false;
        positioned_ = count_ > 0;
        if (first < 0) return;
        for (uint8_t i = 0; i < count_; i++) {
            if (order_[i] != first) continue;
            if (shuffle_) std::swap(order_[0], order_[i]);
            else pos_ = i;
            return;
        }
    }

    /// The next pass, a shuffled one opening on another item than the one that closed the last.
    void nextPass() MM_NONBLOCKING {
        const uint8_t last = current();
        newOrder();
        if (shuffle_ && count_ > 1 && order_[0] == last) std::swap(order_[0], order_[1]);
    }

    /// The end of an item: the same one again, the next, or the end of the playlist (false).
    bool stepOn() MM_NONBLOCKING {
        if (repeat_ == kRepeatOne) return true;
        if (pos_ + 1 < count_) { pos_++; return true; }
        if (repeat_ != kRepeatAll) return false;
        nextPass();
        return true;
    }

    /// Ask the loop for the step at the frame boundary, where applying a preset may block: @xref{a-step-applies-at-the-frame-boundary}.
    void askForStep() MM_NONBLOCKING {
        if (Scheduler* s = Scheduler::instance(); s && !stepAsked_ && s->callAtFrameBoundary(*this, &stepAtBoundary))
            stepAsked_ = true;
    }

    static void stepAtBoundary(MoonModule& m) { static_cast<PlaylistModule&>(m).runStep(); }

    /// The step asked for: the playlist's end, or the item now due; a disabled or paused playlist keeps it for later.
    void runStep() {
        stepAsked_ = false;
        if (!effectivelyEnabled()) return;
        if (ended_) { stop(); return; }   // the last item played: paused at the first, as a stop leaves it
        if (!applyDue_ || !playing_) return;
        applyDue_ = false;
        applyCurrent();
    }

    /// Apply the item playing, live, so the step leaves the look unmarked for saving: @xref{a-step-applies-live}. Only an effects preset applies, so an item is always a look.
    void applyCurrent() {
        if (!positioned_ || !count_) return;
        ControlModule* c = ControlModule::active();
        const char* name = items_[current()].preset;
        if (!c || !c->applyLookByName(name, StateSource::Live)) {
            formatTo(statusText_, sizeof(statusText_), "%s did not apply", name[0] ? name : "(no preset)");
            setStatus(statusText_, Severity::Warning);
        } else if (status() == statusText_) {
            clearStatus();   // an item that applies clears the warning an earlier one left
        }
        showNowPlaying();
    }

    /// Start a newly loaded playlist from `item`.
    void startFrom(uint8_t item) {
        startPass(item);
        itemStartMs_ = platform::millis();
        playing_ = positioned_;
        actedPlaying_ = playing_;
        stamp();
        applyDue_ = positioned_;
    }

    /// Play: on from where it paused, or from the item it started at.
    void play() {
        if (!count_) { playing_ = false; return; }
        if (!positioned_) {
            startPass(startItem_ < count_ ? startItem_ : 0);
            itemStartMs_ = platform::millis();
            applyDue_ = true;
        } else {
            itemStartMs_ = platform::millis() - pausedMs_;   // a step taken while paused is still due, and applies now
        }
        stamp();
    }

    /// Pause, keeping the place in the item.
    void pause() {
        if (positioned_) pausedMs_ = platform::millis() - itemStartMs_;
        stamp();
    }

    /// Back to the first item, paused.
    void stop() {
        playing_ = false;
        actedPlaying_ = false;
        positioned_ = false;
        pausedMs_ = 0;
        applyDue_ = false;
        ended_ = false;
        startItem_ = 0;
        startedAt_ = 0;
        markDirty();
        showNowPlaying();
    }

    /// One item forward or back, by hand: a next past the last starts the next pass whatever the repeat.
    void step(int by) {
        if (!count_) return;
        if (!positioned_) startPass(startItem_ < count_ ? startItem_ : 0);
        else if (by > 0) { if (pos_ + 1 < count_) pos_++; else nextPass(); }
        else pos_ = pos_ > 0 ? static_cast<uint8_t>(pos_ - 1) : static_cast<uint8_t>(count_ - 1);
        itemStartMs_ = platform::millis();
        pausedMs_ = 0;
        ended_ = false;
        stamp();
        applyDue_ = true;
    }

    /// Note where playback stands, for a reboot to resume from: the item playing and when it started by the wall clock, 0 with none.
    void stamp() {
        startItem_ = positioned_ && count_ ? current() : 0;
        const uint32_t wall = platform::wallSeconds();
        const uint32_t inItem = playing_ ? (platform::millis() - itemStartMs_) / 1000u : 0;
        startedAt_ = playing_ && wall > inItem ? static_cast<int32_t>(wall - inItem) : 0;
        markDirty();
        showNowPlaying();
    }

    /// After a reboot or a restore: at `startItem`, moved on by the wall-clock time since `startedAt`.
    void resume() {
        startPass(startItem_ < count_ ? startItem_ : 0);
        itemStartMs_ = platform::millis();
        pausedMs_ = 0;
        const uint32_t wall = platform::wallSeconds();
        if (wall && startedAt_ > 0 && wall >= static_cast<uint32_t>(startedAt_)) skip(static_cast<uint64_t>(wall - static_cast<uint32_t>(startedAt_)) * 1000u);
        applyDue_ = playing_;
    }

    /// Move on by `ms` of playing time, a whole pass or a repeated item at once.
    void skip(uint64_t ms) {
        uint64_t pass = 0;
        for (uint8_t i = 0; i < count_; i++) pass += durationMs(i);
        while (ms >= durationMs(current())) {
            if (repeat_ == kRepeatOne) { ms %= durationMs(current()); break; }
            ms -= durationMs(current());
            if (!stepOn()) { stop(); return; }
            if (pos_ == 0) ms %= pass;   // at a pass's start, whole passes go at once
        }
        itemStartMs_ = platform::millis() - static_cast<uint32_t>(ms);
    }

    /// After an edit of the list: item `keep` plays on, or with `fresh` starts now; an emptied list stops. Stamped, so a reboot resumes the list as edited.
    void edited(uint32_t keep, bool fresh = false) {
        markDirty();
        if (!positioned_) return;
        if (!count_) { stop(); return; }
        const int at = indexOf(keep);
        startPass(at >= 0 ? at : 0);
        if (fresh || at < 0) {
            itemStartMs_ = platform::millis();
            pausedMs_ = 0;
            applyDue_ = true;   // while paused, it applies as play starts
        }
        stamp();
    }

    /// What the card shows: the item playing and the time it has left, or why the player is idle.
    void showNowPlaying() MM_NONBLOCKING {
        if (!count_) { formatTo(nowPlaying_, sizeof(nowPlaying_), "no items"); return; }
        if (!positioned_) { formatTo(nowPlaying_, sizeof(nowPlaying_), "stopped"); return; }
        const Item& it = items_[current()];
        if (!playing_) { formatTo(nowPlaying_, sizeof(nowPlaying_), "paused at %u/%u %s", current() + 1u, unsigned{count_}, it.preset); return; }
        const uint32_t in = (platform::millis() - itemStartMs_) / 1000u;
        const uint32_t left = it.duration > in ? it.duration - in : 0;
        formatTo(nowPlaying_, sizeof(nowPlaying_), "%u/%u %s, %lu s left", current() + 1u, unsigned{count_}, it.preset, static_cast<unsigned long>(left));
    }

    Item* items_ = nullptr;
    uint8_t count_ = 0;
    uint8_t cap_ = 0;
    uint32_t nextId_ = 1;
    bool shuffle_ = false;
    uint8_t repeat_ = kRepeatAll;
    bool playing_ = false;
    uint8_t startItem_ = 0;
    int32_t startedAt_ = 0;   ///< wall-clock seconds, 0 when unknown
    char nowPlaying_[64] = {};
    char statusText_[64] = {};   ///< the status line, which MoonModule points at

    uint8_t order_[kMaxItems] = {};   ///< this pass's play order, as item indexes
    uint8_t pos_ = 0;                 ///< where in order_ the player stands
    bool positioned_ = false;         ///< a pass is under way, playing or paused
    bool setUp_ = false;              ///< a load after this is a new playlist, not the file's
    uint32_t itemStartMs_ = 0;        ///< millis() when the item playing started
    uint32_t pausedMs_ = 0;           ///< how far into the item a pause stopped
    bool applyDue_ = false;           ///< the item playing waits to be applied; the tick and the boundary both run on the loop task
    bool ended_ = false;              ///< the last item played out, which the boundary turns into a stop
    bool stepAsked_ = false;          ///< a step waits at the frame boundary
    bool actedPlaying_ = false;       ///< the play state play() or pause() last acted on, so only a change of `playing` moves the timer
    Random8 rng_{0x9E3779B9u};
};

}  // namespace mm
