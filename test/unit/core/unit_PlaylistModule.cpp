/// @module PlaylistModule
/// @also ControlModule, Scheduler

/// The playlist end to end: items play in order for their durations, shuffle and repeat decide what follows, a step leaves the look unsaved, and a reboot resumes where the wall clock says.

#include "doctest.h"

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
#include "module_tree.h"   // registerLookTypes, addModule
#include "platform/platform_clock.h"   // setTestNowMs, setTestWallSeconds
#include "platform/platform_fs.h"   // fsSetRoot
#include "unit/system_temp_dir.h"   // uniqueTempDir

#include <cstring>
#include <filesystem>
#include <set>
#include <string>
#include <vector>

namespace {

// A device with Effects, Drivers, Control and Playlist on an isolated filesystem, and two looks saved as presets: noise and rainbow.
struct Show {
    mm::Scheduler scheduler;
    mm::FilesystemModule* fs = nullptr;
    mm::MoonModule* effects = nullptr;
    mm::ControlModule* control = nullptr;
    mm::PlaylistModule* playlist = nullptr;
    mm::MoonModule* layer = nullptr;
    std::string root_;
    uint32_t now_ = 1000000;

    Show() {
        root_ = mm::uniqueTempDir("mm_playlist_test");
        std::filesystem::remove_all(root_);
        mm::platform::fsSetRoot(root_.c_str());
        mm::platform::setTestNowMs(now_);
        mm::platform::setTestWallSeconds(1800000000);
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

    ~Show() {
        scheduler.release();
        mm::platform::setTestNowMs(0);
        mm::platform::setTestWallSeconds(0);
        std::filesystem::remove_all(root_);
    }

    static mm::MoonModule* add(mm::MoonModule* parent, const char* type) { return mm::addModule(parent, type); }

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

    /// Load a playlist as a preset brings one: `items` a JSON array, `extra` more members.
    void load(const char* items, const char* extra = "") {
        const std::string doc = std::string("{\"Playlist\":{\"items\":") + items + extra + "}}";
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

    void setPlaying(bool on) { REQUIRE(scheduler.setControl("Playlist", "playing", on ? "{\"value\":true}" : "{\"value\":false}") == mm::Scheduler::SetControlResult::Ok); }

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

    void press(const char* button) { REQUIRE(scheduler.setControl("Playlist", button, "{\"value\":true}") == mm::Scheduler::SetControlResult::Ok); }

    bool playing() const { return readBool("playing"); }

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

constexpr const char* kTwoLooks = "[{\"preset\":\"noise\",\"duration\":2},{\"preset\":\"rainbow\",\"duration\":3}]";

/// The repeat member a playlist document carries, by the option's name.
std::string repeatMember(mm::PlaylistModule::Repeat r) { return ",\"repeat\":" + std::to_string(r); }
/// The same, as the value a control set takes.
std::string repeatValue(mm::PlaylistModule::Repeat r) { return "{\"value\":" + std::to_string(r) + "}"; }

}  // namespace

TEST_CASE("Playlist plays its items in order, each for its duration, and stops after the last with repeat off") {
    Show s;
    s.load(kTwoLooks, repeatMember(mm::PlaylistModule::kRepeatOff).c_str());
    CHECK(s.playing());
    CHECK(s.playlist->playingItem() == 0);
    CHECK(std::strcmp(s.effectType(), "NoiseEffect") == 0);
    CHECK(s.playlist->dynamicBytes() > 0);   // the items count in the memory readout

    s.advance(1999);
    CHECK(std::strcmp(s.effectType(), "NoiseEffect") == 0);
    s.advance(1);
    CHECK(s.playlist->playingItem() == 1);
    CHECK(std::strcmp(s.effectType(), "RainbowEffect") == 0);

    s.advance(3000);
    CHECK_FALSE(s.playing());
    CHECK(s.playlist->playingItem() == -1);
    CHECK(std::strcmp(s.effectType(), "RainbowEffect") == 0);   // a stop leaves the lights as they are
}

TEST_CASE("Playlist with repeat all starts the next pass, and with repeat one keeps its item") {
    Show s;
    s.load(kTwoLooks, repeatMember(mm::PlaylistModule::kRepeatAll).c_str());
    s.advance(2000);
    s.advance(3000);
    CHECK(s.playing());
    CHECK(s.playlist->playingItem() == 0);
    CHECK(std::strcmp(s.effectType(), "NoiseEffect") == 0);

    REQUIRE(s.scheduler.setControl("Playlist", "repeat", repeatValue(mm::PlaylistModule::kRepeatOne).c_str()) == mm::Scheduler::SetControlResult::Ok);
    s.advance(2000);
    s.advance(2000);
    CHECK(s.playlist->playingItem() == 0);
    CHECK(std::strcmp(s.effectType(), "NoiseEffect") == 0);
}

TEST_CASE("Playlist shuffled plays every item once per pass, and a pass opens on another item than the last closed on") {
    Show s;
    s.load("[{\"preset\":\"noise\",\"duration\":1},{\"preset\":\"rainbow\",\"duration\":1},"
           "{\"preset\":\"noise\",\"duration\":1},{\"preset\":\"rainbow\",\"duration\":1}]",
           (",\"shuffle\":true" + repeatMember(mm::PlaylistModule::kRepeatAll)).c_str());
    std::vector<int> seen{s.playlist->playingItem()};
    for (int i = 0; i < 4 * 4 - 1; i++) {
        s.advance(1000);
        seen.push_back(s.playlist->playingItem());
    }
    for (size_t pass = 0; pass < 4; pass++) {
        const std::set<int> items(seen.begin() + static_cast<long>(pass * 4), seen.begin() + static_cast<long>(pass * 4 + 4));
        CHECK_MESSAGE(items.size() == 4, "pass ", pass, " repeats an item");
        if (pass) CHECK(seen[pass * 4] != seen[pass * 4 - 1]);
    }
}

TEST_CASE("Playlist steps by hand: next and previous move the item, stop goes back to the first and pauses") {
    Show s;
    s.load(kTwoLooks);
    s.press("next");
    s.frame();
    CHECK(s.playlist->playingItem() == 1);
    CHECK(std::strcmp(s.effectType(), "RainbowEffect") == 0);
    s.press("previous");
    s.frame();
    CHECK(s.playlist->playingItem() == 0);
    CHECK(std::strcmp(s.effectType(), "NoiseEffect") == 0);
    s.press("stop");
    CHECK_FALSE(s.playing());
    REQUIRE(s.scheduler.setControl("Playlist", "playing", "{\"value\":true}") == mm::Scheduler::SetControlResult::Ok);
    s.frame();
    CHECK(s.playlist->playingItem() == 0);
}

TEST_CASE("Playlist paused keeps its place in the item, and plays on from it") {
    Show s;
    s.load(kTwoLooks);
    s.advance(1500);
    REQUIRE(s.scheduler.setControl("Playlist", "playing", "{\"value\":false}") == mm::Scheduler::SetControlResult::Ok);
    s.advance(10000);
    CHECK(s.playlist->playingItem() == 0);
    REQUIRE(s.scheduler.setControl("Playlist", "playing", "{\"value\":true}") == mm::Scheduler::SetControlResult::Ok);
    s.advance(499);
    CHECK(s.playlist->playingItem() == 0);
    s.advance(1);
    CHECK(s.playlist->playingItem() == 1);
}

// A setControl reacts to every write, so a retained MQTT message or a second click repeats a value: the timer moves on a change of `playing` alone.
TEST_CASE("Playlist acts on a change of playing alone: a pause or a play written again keeps the place in the item") {
    Show s;
    s.load(kTwoLooks);
    s.advance(1500);
    s.setPlaying(false);
    s.advance(60000);
    s.setPlaying(false);   // a retained pause, a minute later
    s.setPlaying(true);
    s.advance(499);
    CHECK(s.playlist->playingItem() == 0);
    s.advance(1);
    CHECK(s.playlist->playingItem() == 1);

    const std::string before = s.ownFile();
    s.advance(1000);
    mm::platform::setTestWallSeconds(1800000000 + 60);
    s.setPlaying(true);   // a play written again while playing
    CHECK(s.ownFile() == before);   // startedAt stays where the item started
    s.advance(1999);
    CHECK(s.playlist->playingItem() == 1);   // item 1's three seconds run from its start
    s.advance(1);
    CHECK(s.playlist->playingItem() == 0);
}

TEST_CASE("Playlist step leaves the look it applies, the presets and the player unmarked for saving") {
    Show s;
    s.load(kTwoLooks);
    for (uint8_t i = 0; i < s.scheduler.moduleCount(); i++) Show::clearAll(s.scheduler.module(i));
    s.advance(2000);
    REQUIRE(std::strcmp(s.effectType(), "RainbowEffect") == 0);
    CHECK_FALSE(Show::anyDirty(s.effects));
    CHECK_FALSE(s.control->dirty());
    CHECK_FALSE(s.playlist->dirty());
}

TEST_CASE("Playlist leaves a change by hand during playback marked for saving, as any change is") {
    Show s;
    s.load(kTwoLooks);
    s.advance(2000);
    for (uint8_t i = 0; i < s.scheduler.moduleCount(); i++) Show::clearAll(s.scheduler.module(i));
    mm::MoonModule* fx = s.effects->child(0)->child(0);
    REQUIRE(fx != nullptr);
    REQUIRE(s.scheduler.setControl(fx->name(), fx->controls()[0].name, "{\"value\":1}") == mm::Scheduler::SetControlResult::Ok);
    CHECK(Show::anyDirty(s.effects));
}

// A step leaves its look unmarked, so a change by hand still inside the save debounce is written before the step replaces it, and the file holds the look the hand set.
TEST_CASE("Playlist saves a change by hand still waiting for its save before the next step replaces the look") {
    Show s;
    s.load(kTwoLooks);
    s.advance(1000);
    mm::MoonModule* fx = s.effects->child(0)->child(0);
    REQUIRE(fx != nullptr);
    REQUIRE(s.scheduler.setControl(fx->name(), fx->controls()[0].name, "{\"value\":1}") == mm::Scheduler::SetControlResult::Ok);
    s.advance(1000);   // item 1 applies, live
    REQUIRE(std::strcmp(s.effectType(), "RainbowEffect") == 0);
    s.fs->flush();
    char path[64];
    REQUIRE(mm::FilesystemModule::pathFor(s.effects, path, sizeof(path)));
    char* text = mm::FilesystemModule::readWholeFile(path);
    REQUIRE(text != nullptr);
    const std::string saved(text);
    mm::platform::free(text);
    CHECK(saved.find("NoiseEffect") != std::string::npos);
    CHECK(saved.find("RainbowEffect") == std::string::npos);
}

// A step is the playlist's look: it lights its pad while the configured look stays what ControlModule.json names, so a reboot with the playlist stopped lights the pad of the look that runs.
TEST_CASE("Playlist lights the pad of the look it plays and leaves the saved active look as it was") {
    Show s;
    s.load(kTwoLooks);
    const std::string configured = s.controlText("activeEffects");
    s.advance(2000);   // item 1 applies, live
    REQUIRE(std::strcmp(s.effectType(), "RainbowEffect") == 0);
    CHECK(s.padActive("rainbow"));
    CHECK_FALSE(s.padActive("noise"));
    CHECK(s.controlText("activeEffects") == configured);
}

TEST_CASE("Playlist lights no pad of its own once a look is applied by hand") {
    Show s;
    s.load(kTwoLooks);
    s.advance(2000);
    REQUIRE(s.padActive("rainbow"));
    REQUIRE(s.control->applyLookByName("noise"));
    CHECK(s.padActive("noise"));
    CHECK_FALSE(s.padActive("rainbow"));
    CHECK(s.controlText("activeEffects") == "noise");
}

TEST_CASE("Playlist keeps the pad of the look it plays when a saved preset sets only another role") {
    Show s;
    s.save("wiring", "Drivers");
    s.load(kTwoLooks);
    s.advance(2000);
    REQUIRE(s.padActive("rainbow"));
    uint32_t id = 0;
    REQUIRE(s.control->listRowNamed("wiring", id));
    REQUIRE(s.control->applyListRow(id));
    CHECK(s.padActive("rainbow"));
    CHECK(s.padActive("wiring"));
}

// The playlist names its presets, so a renamed preset moves every item that played it, and the next step applies it by the new name.
TEST_CASE("Playlist follows a renamed preset in every item that names it") {
    Show s;
    s.load("[{\"preset\":\"noise\",\"duration\":2},{\"preset\":\"rainbow\",\"duration\":3},{\"preset\":\"noise\",\"duration\":2}]");
    for (uint8_t i = 0; i < s.scheduler.moduleCount(); i++) Show::clearAll(s.scheduler.module(i));
    REQUIRE(s.renamePreset("noise", "calm"));
    CHECK(s.playlist->dirty());
    const std::string file = s.ownFile();
    CHECK(file.find("noise") == std::string::npos);
    CHECK(file.find("\"calm\"") != std::string::npos);
    s.advance(2000);   // rainbow
    REQUIRE(std::strcmp(s.effectType(), "RainbowEffect") == 0);
    s.advance(3000);   // the third item, which played noise
    CHECK(std::strcmp(s.effectType(), "NoiseEffect") == 0);
    CHECK(s.playlist->playingItem() == 2);
}

TEST_CASE("Playlist resumes after a reboot where the wall clock says, and at its start item with no clock") {
    Show s;
    s.load(kTwoLooks, repeatMember(mm::PlaylistModule::kRepeatAll).c_str());
    const std::string file = s.ownFile();
    CHECK(file.find("\"playing\":true") != std::string::npos);
    CHECK(file.find("\"startedAt\":1800000000") != std::string::npos);

    // A boot sets each control from the file before setup: 13 s have gone by, 2 of item 0, 3 of item 1, then 5 of a whole pass and 3 into the next.
    auto boot = [](uint32_t wall, const std::string& text) {
        mm::platform::setTestWallSeconds(wall);
        const std::string own = text.substr(text.find(':') + 1, text.rfind('}') - text.find(':') - 1);
        mm::PlaylistModule rebooted;
        rebooted.defineControls();
        const auto& cs = rebooted.controls();
        for (const char* name : {"items", "repeat", "playing", "startItem", "startedAt"})
            for (uint8_t i = 0; i < cs.count(); i++)
                if (std::strcmp(cs[i].name, name) == 0)
                    REQUIRE(mm::applyControlValue(cs[i], own.c_str(), name, mm::ApplyPolicy::Clamp) == mm::ApplyResult::Ok);
        rebooted.setup();
        return rebooted.playingItem();
    };
    CHECK(boot(1800000000 + 13, file) == 1);

    // A board with no wall clock wrote 0: it starts at the item it started from.
    std::string noClock = file;
    noClock.replace(noClock.find("\"startedAt\":1800000000"), std::strlen("\"startedAt\":1800000000"), "\"startedAt\":0");
    noClock.replace(noClock.find("\"startItem\":0"), std::strlen("\"startItem\":0"), "\"startItem\":1");
    CHECK(boot(1800000000 + 13, noClock) == 1);
}

TEST_CASE("Playlist saved as a preset holds its items and leaves the play state out, and applying it starts it") {
    Show s;
    s.load(kTwoLooks);
    s.save("evening", "Playlist");
    const char* path = "/.config/presets/evening.json";
    std::string body(static_cast<size_t>(mm::platform::fsSize(path)) + 1, '\0');
    body.resize(static_cast<size_t>(mm::platform::fsRead(path, body.data(), body.size())));
    CHECK(body.find("\"items\"") != std::string::npos);
    CHECK(body.find("\"playing\"") == std::string::npos);
    CHECK(body.find("\"startedAt\"") == std::string::npos);
    CHECK(body.find("\"startItem\"") == std::string::npos);

    s.press("stop");
    s.load("[]");
    REQUIRE_FALSE(s.playing());
    uint32_t id = 0;
    REQUIRE(s.control->listRowNamed("evening", id));
    REQUIRE(s.control->applyListRow(id));   // as its pad does
    s.frame();
    CHECK(s.playing());
    CHECK(s.playlist->playingItem() == 0);
    CHECK(std::strcmp(s.effectType(), "NoiseEffect") == 0);
}

TEST_CASE("Playlist deleting the item playing plays the next from its start, and an emptied list stops") {
    Show s;
    s.load(kTwoLooks);
    s.advance(1500);
    REQUIRE(s.playlist->deleteListRow(s.itemId(0)));
    s.frame();
    CHECK(s.playlist->playingItem() == 0);
    CHECK(std::strcmp(s.effectType(), "RainbowEffect") == 0);   // the next one, applied at once
    s.advance(2999);
    CHECK(s.playlist->playingItem() == 0);   // its own three seconds, not the deleted item's time left
    REQUIRE(s.playlist->deleteListRow(s.itemId(0)));
    s.frame();
    CHECK_FALSE(s.playing());
    CHECK(s.playlist->playingItem() == -1);
}

TEST_CASE("Playlist keeps the item playing through an add, a move and another item's delete") {
    Show s;
    s.load("[{\"preset\":\"noise\",\"duration\":2},{\"preset\":\"rainbow\",\"duration\":3},{\"preset\":\"noise\",\"duration\":4}]");
    s.advance(2000);
    REQUIRE(s.playlist->playingItem() == 1);
    const uint32_t playing = s.itemId(1);
    uint32_t added = 0;
    REQUIRE(s.playlist->addListRow(added));
    REQUIRE(s.playlist->moveListRow(playing, 0));
    REQUIRE(s.playlist->deleteListRow(s.itemId(1)));
    s.frame();
    CHECK(s.playlist->playingItem() == 0);
    CHECK(s.itemId(0) == playing);
    CHECK(std::strcmp(s.effectType(), "RainbowEffect") == 0);
}

TEST_CASE("Playlist item playing given another preset starts again with it, and a duration change keeps it") {
    Show s;
    s.load(kTwoLooks);
    REQUIRE(s.playlist->setListRowField(s.itemId(0), "duration", "{\"value\":5}"));
    s.advance(4999);
    CHECK(s.playlist->playingItem() == 0);
    REQUIRE(s.playlist->setListRowField(s.itemId(0), "preset", "{\"value\":1}"));   // the second effects preset: rainbow
    s.frame();
    CHECK(std::strcmp(s.effectType(), "RainbowEffect") == 0);
    CHECK_FALSE(s.playlist->setListRowField(s.itemId(0), "duration", "{\"value\":0}"));
}

TEST_CASE("Playlist restored paused applies no item, and plays it as play starts") {
    Show s;
    s.swapEffect("RainbowEffect");
    s.load(kTwoLooks, ",\"playing\":false");
    CHECK_FALSE(s.playing());
    CHECK(std::strcmp(s.effectType(), "RainbowEffect") == 0);
    REQUIRE(s.scheduler.setControl("Playlist", "playing", "{\"value\":true}") == mm::Scheduler::SetControlResult::Ok);
    s.frame();
    CHECK(std::strcmp(s.effectType(), "NoiseEffect") == 0);
}

// The tick asks for the step and the frame boundary runs it, so a pause can fall between the two: the step waits for play.
TEST_CASE("Playlist paused between an item's change and the frame boundary applies that item as play starts, and a step taken while paused too") {
    Show s;
    s.load(kTwoLooks);
    s.clock(2005);
    s.playlist->tick20ms();
    s.setPlaying(false);
    s.scheduler.preparePending();
    CHECK(std::strcmp(s.effectType(), "NoiseEffect") == 0);
    s.setPlaying(true);
    s.frame();
    CHECK(std::strcmp(s.effectType(), "RainbowEffect") == 0);

    s.setPlaying(false);
    s.press("next");
    s.frame();
    CHECK(s.playlist->playingItem() == 0);
    CHECK(std::strcmp(s.effectType(), "RainbowEffect") == 0);
    s.setPlaying(true);
    s.frame();
    CHECK(std::strcmp(s.effectType(), "NoiseEffect") == 0);
}

// The boundary runs after the tick asked, so the playlist may be disabled in between: a disabled playlist changes no look.
TEST_CASE("Playlist disabled before its step reaches the frame boundary applies no item") {
    Show s;
    s.load(kTwoLooks);
    s.clock(2005);
    s.playlist->tick20ms();
    s.playlist->setEnabled(false);
    s.scheduler.preparePending();
    CHECK(std::strcmp(s.effectType(), "NoiseEffect") == 0);
}

// A warning names what went wrong now, so an item that applies takes back the one an earlier item left.
TEST_CASE("Playlist clears an item's did-not-apply warning once a later item applies") {
    Show s;
    s.load(R"([{"preset":"missing","duration":2},{"preset":"noise","duration":2}])");
    REQUIRE(s.playlist->status() != nullptr);
    REQUIRE(std::string(s.playlist->status()).find("did not apply") != std::string::npos);
    s.advance(2000);
    CHECK(s.playlist->status() == nullptr);
}

// The end of a pass stops the player at the frame boundary, unless a new playlist is loaded first: that one plays.
TEST_CASE("Playlist loaded after the last item ended but before the stop plays the new playlist") {
    Show s;
    s.load(kTwoLooks, repeatMember(mm::PlaylistModule::kRepeatOff).c_str());
    s.advance(2000);
    REQUIRE(std::strcmp(s.effectType(), "RainbowEffect") == 0);
    s.clock(3005);
    s.playlist->tick20ms();
    s.load(R"([{"preset":"noise","duration":2}])");
    CHECK(s.playing());
    CHECK(std::strcmp(s.effectType(), "NoiseEffect") == 0);
}

TEST_CASE("Playlist notes where it stands again when repeat changes, so a reboot resumes under it") {
    Show s;
    s.load(kTwoLooks);
    s.advance(2500);
    REQUIRE(s.ownFile().find("\"startItem\":0") != std::string::npos);
    REQUIRE(s.scheduler.setControl("Playlist", "repeat", repeatValue(mm::PlaylistModule::kRepeatOne).c_str()) == mm::Scheduler::SetControlResult::Ok);
    CHECK(s.ownFile().find("\"startItem\":1") != std::string::npos);
}

TEST_CASE("Playlist applies only an effects preset: an item naming a playlist preset or another file is refused, said so") {
    Show s;
    s.load(kTwoLooks);
    s.save("evening", "Playlist");
    for (const char* name : {"evening", "../ControlModule"}) {
        const std::string items = std::string("[{\"preset\":\"") + name + "\",\"duration\":2}]";
        s.load(items.c_str());
        CHECK(std::strcmp(s.effectType(), "NoiseEffect") == 0);
        REQUIRE(s.playlist->status() != nullptr);
        CHECK(std::string(s.playlist->status()).find("did not apply") != std::string::npos);
    }
}

TEST_CASE("Scheduler runs a call asked for at the frame boundary, and skips one whose module left the tree") {
    Show s;
    static int runs = 0;
    runs = 0;
    const auto count = [](mm::MoonModule&) { runs++; };
    REQUIRE(s.scheduler.callAtFrameBoundary(*s.playlist, count));
    CHECK(runs == 0);   // waiting for the boundary
    s.scheduler.preparePending();
    CHECK(runs == 1);
    s.scheduler.preparePending();
    CHECK(runs == 1);   // once

    mm::MoonModule* gone = Show::add(s.layer, "RainbowEffect");
    REQUIRE(s.scheduler.callAtFrameBoundary(*gone, count));
    s.layer->removeChild(gone);
    s.scheduler.preparePending();
    CHECK(runs == 1);
    gone->release();
    mm::Scheduler::deleteTree(gone);
}
