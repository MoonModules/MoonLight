#pragma once

/// The device a playlist test plays on: Effects, Drivers, Control and Playlist on an isolated filesystem, two looks saved as presets, and a clock the test moves.

#include "core/module/Control.h"
#include "core/module/Scheduler.h"
#include "core/module/StateDocument.h"   // applyStateDocument: a playlist arrives as a document, as a preset brings it
#include "core/system/ControlModule.h"
#include "core/system/FilesystemModule.h"
#include "core/system/PlaylistModule.h"
#include "core/util/JsonSink.h"
#include "core/util/JsonUtil.h"   // parseInt: an item's id
#include "core/util/ModuleFactory.h"
#include "light/drivers/Drivers.h"
#include "light/effects/EffectBase.h"   // EndingEffect: a look that reaches its end
#include "module_tree.h"   // registerLookTypes, addModule
#include "platform/platform_clock.h"   // setTestNowMs, delayMs
#include "module_types.h"   // registerModuleTypes
#include "platform/platform_fs.h"   // fsSetRoot, fsWriteAtomic
#include "platform/platform_heap.h"   // free
#include "unit/system_temp_dir.h"   // uniqueTempDir

#include <cstring>
#include <filesystem>
#include <set>
#include <string>
#include <vector>

namespace playlist_test {

/// A device with Effects, Drivers, Control and Playlist on an isolated filesystem, and two looks saved as presets: noise and rainbow.
struct Show {
    mm::Scheduler scheduler;                ///< the device's module tree
    mm::FilesystemModule* fs = nullptr;     ///< the presets' filesystem
    mm::MoonModule* effects = nullptr;      ///< the Effects container the looks play in
    mm::ControlModule* control = nullptr;   ///< the presets
    mm::PlaylistModule* playlist = nullptr; ///< the player under test
    mm::MoonModule* layer = nullptr;        ///< the layer the looks' effects run in
    std::string root_;                      ///< the isolated filesystem's folder
    uint32_t now_ = 1000000;                ///< the test's clock, in ms

    /// The device built, with noise and rainbow saved.
    Show() {
        root_ = mm::uniqueTempDir("mm_playlist_test");
        std::filesystem::remove_all(root_);
        mm::platform::fsSetRoot(root_.c_str());
        mm::platform::setTestNowMs(now_);
        mm::registerModuleTypes();   // the app's types and its hooks, the crossfade's among them, as the app runs with them
        mm::registerLookTypes();
        mm::ModuleFactory::registerType<mm::ControlModule>("ControlModule");
        mm::ModuleFactory::registerType<mm::PlaylistModule>("PlaylistModule");
        mm::ModuleFactory::registerType<mm::Drivers>("Drivers");

        fs = new mm::FilesystemModule();
        fs->setTypeName("FilesystemModule");
        fs->setScheduler(&scheduler);
        effects = mm::ModuleFactory::create("Effects");
        control = static_cast<mm::ControlModule*>(mm::ModuleFactory::create("ControlModule"));
        playlist = static_cast<mm::PlaylistModule*>(mm::ModuleFactory::create("PlaylistModule"));
        scheduler.addModule(fs);
        scheduler.addModule(effects);
        scheduler.addModule(mm::ModuleFactory::create("Drivers"));
        scheduler.addModule(control);
        scheduler.addModule(playlist);
        scheduler.setup();

        layer = add(effects, "Layer");
        add(layer, "NoiseEffect");
        save("noise");
        swapEffect("RainbowEffect");
        save("rainbow");
    }

    /// The device and its folder gone, the clock back.
    ~Show() {
        scheduler.release();
        mm::platform::setTestNowMs(0);
        std::filesystem::remove_all(root_);
    }

    /// Add a module of `type` under `parent`.
    static mm::MoonModule* add(mm::MoonModule* parent, const char* type) { return mm::addModule(parent, type); }

    /// Replace the first layer's effect with one of `type`.
    void swapEffect(const char* type) {
        mm::MoonModule* l = effects->child(0);
        auto* old = l->replaceChildAt(0, mm::ModuleFactory::create(type));
        if (old) { old->release(); mm::Scheduler::deleteTree(old); }
    }

    /// Save `source` as the preset `name`, as the card's save does.
    void save(const char* name, const char* source = "Effects") {
        REQUIRE(scheduler.setControl("Control", "name", (std::string("{\"value\":\"") + name + "\"}").c_str()) == mm::Scheduler::SetControlResult::Ok);
        REQUIRE(scheduler.setControl("Control", "source", (std::string("{\"value\":\"") + source + "\"}").c_str()) == mm::Scheduler::SetControlResult::Ok);
        control->onControlChanged("save");
        REQUIRE(control->status() != nullptr);
        REQUIRE(std::strncmp(control->status(), "saved", 5) == 0);
    }

    /// The effect running in the first layer.
    const char* effectType() const {
        mm::MoonModule* l = effects->child(0);
        mm::MoonModule* fx = l ? l->child(0) : nullptr;
        return fx ? fx->typeName() : "";
    }

    /// Load a playlist as a preset brings one: `items` a JSON array, `extra` more members. It plays in order, the order a test pins, unless `extra` shuffles it.
    void load(const char* items, const char* extra = "") {
        // shuffle before the items, so the first item is the first from the start rather than drawn and then kept
        const std::string doc = std::string("{\"Playlist\":{\"shuffle\":false,\"items\":") + items + extra + "}}";
        const mm::StateDocumentResult r = mm::applyStateDocument(scheduler, doc.c_str());
        REQUIRE_MESSAGE(r.ok, r.error, " at ", r.where);
        frame();
    }

    /// Time passes, then one 20 ms pass and the frame boundary run, as the loop does.
    void advance(uint32_t ms) {
        clock(ms);
        frame();
    }

    /// Moves the clock alone; the tick and the frame stay where they are.
    void clock(uint32_t ms) {
        now_ += ms;
        mm::platform::setTestNowMs(now_);
    }

    /// Start or pause the playlist through its control.
    void setPlaying(bool on) { REQUIRE(scheduler.setControl("Playlist", "playing", on ? "{\"value\":true}" : "{\"value\":false}") == mm::Scheduler::SetControlResult::Ok); }

    /// One 20 ms pass and the frame boundary, at the time the clock stands at.
    void frame() {
        playlist->tick20ms();
        scheduler.preparePending();
    }

    /// The id of item `index`, as the editor addresses it.
    uint32_t itemId(uint8_t index) const {
        mm::JsonSink sink;
        playlist->writeListRow(sink, index);
        return static_cast<uint32_t>(mm::json::parseInt(std::string(sink.data(), sink.size()).c_str(), "id"));
    }

    /// Press one of the playlist's buttons.
    void press(const char* button) { REQUIRE(scheduler.setControl("Playlist", button, "{\"value\":true}") == mm::Scheduler::SetControlResult::Ok); }

    /// Whether the playlist plays.
    bool playing() const { return readBool("playing"); }

    /// The playlist's bool control `name`.
    bool readBool(const char* name) const {
        const auto& cs = playlist->controls();
        for (uint8_t i = 0; i < cs.count(); i++)
            if (std::strcmp(cs[i].name, name) == 0) return *static_cast<const bool*>(cs[i].ptr);
        FAIL("no control named ", name);
        return false;
    }

    /// Whether `m` or anything below it waits to be saved.
    static bool anyDirty(const mm::MoonModule* m) {
        if (m->dirty()) return true;
        for (uint8_t i = 0; i < m->childCount(); i++)
            if (anyDirty(m->child(i))) return true;
        return false;
    }

    /// Mark `m` and everything below it saved.
    static void clearAll(mm::MoonModule* m) {
        m->clearDirty();
        for (uint8_t i = 0; i < m->childCount(); i++) clearAll(m->child(i));
    }

    /// The preset a control of ControlModule names, such as activeEffects, as its file saves it.
    std::string controlText(const char* name) const {
        const auto& cs = control->controls();
        for (uint8_t i = 0; i < cs.count(); i++)
            if (std::strcmp(cs[i].name, name) == 0) return static_cast<const char*>(cs[i].ptr);
        FAIL("no control named ", name);
        return "";
    }

    /// Whether the pad row of preset `name` shows as the active one.
    bool padActive(const char* name) const {
        uint32_t id = 0;
        REQUIRE(control->listRowNamed(name, id));
        for (mm::ListRow i = 0; i < control->listRowCount(); i++) {
            mm::JsonSink sink;
            control->writeListRow(sink, i);
            const std::string row(sink.data(), sink.size());
            if (mm::json::parseInt(row.c_str(), "id") == static_cast<int>(id)) return row.find("\"active\":true") != std::string::npos;
        }
        return false;
    }

    /// Rename preset `from` as the pad editor does.
    bool renamePreset(const char* from, const char* to) {
        uint32_t id = 0;
        REQUIRE(control->listRowNamed(from, id));
        return control->setListRowField(id, "name", (std::string("{\"value\":\"") + to + "\"}").c_str());
    }

    /// The playlist's own file, as the device writes it.
    std::string ownFile() const {
        mm::JsonSink sink;
        sink.append("{");
        mm::writeStateMember(sink, *playlist, /*ownFile=*/true);
        sink.append("}");
        return std::string(sink.data(), sink.size());
    }
};

/// An effect whose end count the test sets, as a recorded show counts the ends of its file; static, so a look applied again starts from the count the last one reached.
struct EndingEffect : mm::EffectBase {
    static inline uint32_t endsSoFar = 0;   ///< the ends the look reached, set by the test
    /// The ends the test set.
    uint32_t ends() const MM_NONBLOCKING override { return endsSoFar; }
};

/// A playlist of the two looks, noise for 2 s and rainbow for 3 s.
inline constexpr const char* kTwoLooks = "[{\"preset\":\"noise\",\"duration\":2},{\"preset\":\"rainbow\",\"duration\":3}]";

/// The repeat member a playlist document carries, by the option's name.
inline std::string repeatMember(mm::PlaylistModule::Repeat r) { return ",\"repeat\":" + std::to_string(r); }
/// The same, as the value a control set takes.
inline std::string repeatValue(mm::PlaylistModule::Repeat r) { return "{\"value\":" + std::to_string(r) + "}"; }

}  // namespace playlist_test
