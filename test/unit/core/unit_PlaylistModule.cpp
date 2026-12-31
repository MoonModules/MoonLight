/// @module PlaylistModule
/// @also ControlModule, Scheduler

/// The playlist end to end: items play in order for their durations, shuffle and repeat decide what follows, a step leaves the look and the player unsaved, and a reboot plays a playing playlist from its first item.

#include "doctest.h"

#include "unit/core/playlist_show.h"   // Show: the device a playlist plays on

using namespace playlist_test;   // the fixture, named in every test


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
    CHECK(std::strcmp(s.effectType(), "GradientEffect") == 0);

    s.advance(3000);
    CHECK_FALSE(s.playing());
    CHECK(s.playlist->playingItem() == -1);
    CHECK(std::strcmp(s.effectType(), "GradientEffect") == 0);   // a stop leaves the lights as they are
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

/// A saved preset's file as the device holds it.
static std::string presetText(const char* name) {
    char* body = mm::ControlModule::readPreset(name);
    REQUIRE(body != nullptr);
    const std::string text(body);
    mm::platform::free(body);
    return text;
}

TEST_CASE("Playlist shuffles by default, every item once per pass, and a pass opens on another item than the last closed on") {
    Show s;
    // Applied whole rather than through load(), which pins the order, so the default decides.
    const std::string doc = "{\"Playlist\":{\"items\":[{\"preset\":\"noise\",\"duration\":1},{\"preset\":\"gradient\",\"duration\":1},"
                            "{\"preset\":\"noise\",\"duration\":1},{\"preset\":\"gradient\",\"duration\":1}]" +
                            repeatMember(mm::PlaylistModule::kRepeatAll) + "}}";
    REQUIRE(mm::applyStateDocument(s.scheduler, doc.c_str()).ok);
    s.frame();
    s.save("defaults", "Playlist");
    CHECK(presetText("defaults").find(R"("shuffle":true)") != std::string::npos);   // the default itself, which an in-order pass would also satisfy below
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
    CHECK(std::strcmp(s.effectType(), "GradientEffect") == 0);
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
    s.setPlaying(true);   // a play written again while playing
    CHECK(s.ownFile() == before);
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
    REQUIRE(std::strcmp(s.effectType(), "GradientEffect") == 0);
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
    REQUIRE(std::strcmp(s.effectType(), "GradientEffect") == 0);
    s.fs->flush();
    char path[64];
    REQUIRE(mm::FilesystemModule::pathFor(s.effects, path, sizeof(path)));
    char* text = mm::FilesystemModule::readWholeFile(path);
    REQUIRE(text != nullptr);
    const std::string saved(text);
    mm::platform::free(text);
    CHECK(saved.find("NoiseEffect") != std::string::npos);
    CHECK(saved.find("GradientEffect") == std::string::npos);
}

// A step is the playlist's look: it lights its pad while the configured look stays what ControlModule.json names, so a reboot with the playlist stopped lights the pad of the look that runs.
TEST_CASE("Playlist lights the pad of the look it plays and leaves the saved active look as it was") {
    Show s;
    s.load(kTwoLooks);
    const std::string configured = s.controlText("activeEffects");
    s.advance(2000);   // item 1 applies, live
    REQUIRE(std::strcmp(s.effectType(), "GradientEffect") == 0);
    CHECK(s.padActive("gradient"));
    CHECK_FALSE(s.padActive("noise"));
    CHECK(s.controlText("activeEffects") == configured);
}

TEST_CASE("Playlist lights no pad of its own once a look is applied by hand") {
    Show s;
    s.load(kTwoLooks);
    s.advance(2000);
    REQUIRE(s.padActive("gradient"));
    REQUIRE(s.control->applyLookByName("noise"));
    CHECK(s.padActive("noise"));
    CHECK_FALSE(s.padActive("gradient"));
    CHECK(s.controlText("activeEffects") == "noise");
}

TEST_CASE("Playlist keeps the pad of the look it plays when a saved preset sets only another role") {
    Show s;
    s.save("wiring", "Drivers");
    s.load(kTwoLooks);
    s.advance(2000);
    REQUIRE(s.padActive("gradient"));
    uint32_t id = 0;
    REQUIRE(s.control->listRowNamed("wiring", id));
    REQUIRE(s.control->applyListRow(id));
    CHECK(s.padActive("gradient"));
    CHECK(s.padActive("wiring"));
}

// The playlist names its presets, so a renamed preset moves every item that played it, and the next step applies it by the new name.
TEST_CASE("Playlist follows a renamed preset in every item that names it") {
    Show s;
    s.load("[{\"preset\":\"noise\",\"duration\":2},{\"preset\":\"gradient\",\"duration\":3},{\"preset\":\"noise\",\"duration\":2}]");
    for (uint8_t i = 0; i < s.scheduler.moduleCount(); i++) Show::clearAll(s.scheduler.module(i));
    REQUIRE(s.renamePreset("noise", "calm"));
    CHECK(s.playlist->dirty());
    const std::string file = s.ownFile();
    CHECK(file.find("noise") == std::string::npos);
    CHECK(file.find("\"calm\"") != std::string::npos);
    s.advance(2000);   // gradient
    REQUIRE(std::strcmp(s.effectType(), "GradientEffect") == 0);
    s.advance(3000);   // the third item, which played noise
    CHECK(std::strcmp(s.effectType(), "NoiseEffect") == 0);
    CHECK(s.playlist->playingItem() == 2);
}


// Bench (2026-12-22): a rename reached the playlist playing and left a playlist saved as a preset naming the old name, which then skipped it as missing.
TEST_CASE("A renamed preset is renamed in every playlist saved as a preset, a longer name that starts the same left as it is") {
    Show s;
    s.save("noise2");   // a name the old one is the start of
    s.load(R"([{"preset":"noise","duration":2},{"preset":"noise2","duration":2},{"preset":"noise","duration":2}])");
    s.save("saved", "Playlist");
    s.load(R"([{"preset":"gradient","duration":2}])");
    REQUIRE(s.renamePreset("noise", "calm"));
    const std::string doc = presetText("saved");
    CHECK(doc.find(R"("preset":"noise")") == std::string::npos);
    CHECK(doc.find(R"("preset":"noise2")") != std::string::npos);
    size_t renamed = 0;
    for (size_t at = doc.find(R"("preset":"calm")"); at != std::string::npos; at = doc.find(R"("preset":"calm")", at + 1)) renamed++;
    CHECK(renamed == 2);
}

/// A saved playlist's file as the device holds it, rewritten with `text` in place of what was saved.
static void rewritePreset(const char* name, const std::string& text) {
    REQUIRE(mm::platform::fsWriteAtomic((std::string(mm::ControlModule::kPresetDir) + "/" + name + ".json").c_str(), text.data(), text.size()));
}

// A playlist from another tool, or written by hand, spaces its JSON its own way: the rename compares each item's preset by value, so it is renamed too.
TEST_CASE("A renamed preset is renamed in a saved playlist whatever its JSON's spacing") {
    Show s;
    s.load(R"([{"preset":"gradient","duration":2}])");
    s.save("saved", "Playlist");
    rewritePreset("saved", "{ \"Playlist\" : { \"items\" : [ { \"preset\" : \"noise\", \"duration\" : 2 } ] } }");
    REQUIRE(s.renamePreset("noise", "calm"));
    const std::string doc = presetText("saved");
    CHECK(doc.find("noise") == std::string::npos);
    CHECK(doc.find(R"("preset":"calm")") != std::string::npos);
    CHECK(doc.find(R"("duration":2)") != std::string::npos);   // the item's other fields kept
}

// A playlist close to the document limit outgrows it with a longer name; read back it would be refused, so it keeps its file and the card says which playlist still names the old one.
TEST_CASE("A saved playlist a rename would carry past the document limit keeps its file, said so") {
    Show s;
    s.load(R"([{"preset":"gradient","duration":2}])");
    s.save("saved", "Playlist");
    const std::string head = R"({"Playlist":{"items":[{"preset":"noise","duration":2}],"$pad":")";
    const std::string tail = R"("}})";
    const std::string text = head + std::string(mm::kStateDocumentMax - head.size() - tail.size() - 2, 'x') + tail;
    rewritePreset("saved", text);
    REQUIRE(s.renamePreset("noise", "noise with a much longer name"));
    char* saved = mm::ControlModule::readPreset("saved");
    REQUIRE(saved != nullptr);
    CHECK(std::string(saved) == text);
    mm::platform::free(saved);
    REQUIRE(s.control->status() != nullptr);
    CHECK(std::string(s.control->status()) == "saved still names noise: renamed, it would pass the document limit");
}

TEST_CASE("Playlist playing at a reboot plays again from its first item, and one stopped stays stopped") {
    Show s;
    s.load(kTwoLooks, repeatMember(mm::PlaylistModule::kRepeatAll).c_str());
    s.advance(2000);   // on item 1
    // A boot sets each control from the file before setup.
    auto boot = [](const std::string& text) {
        const std::string own = text.substr(text.find(':') + 1, text.rfind('}') - text.find(':') - 1);
        mm::PlaylistModule rebooted;
        rebooted.defineControls();
        const auto& cs = rebooted.controls();
        for (const char* name : {"items", "repeat", "playing"})
            for (uint8_t i = 0; i < cs.count(); i++)
                if (std::strcmp(cs[i].name, name) == 0)
                    REQUIRE(mm::applyControlValue(cs[i], own.c_str(), name, mm::ApplyPolicy::Clamp) == mm::ApplyResult::Ok);
        rebooted.setup();
        return rebooted.playingItem();
    };
    CHECK(boot(s.ownFile()) == 0);
    s.press("stop");
    CHECK(boot(s.ownFile()) == -1);
}

TEST_CASE("Playlist steps, by hand and by time, leave flash as it is; play, pause and stop mark it for saving") {
    Show s;
    s.load(kTwoLooks, repeatMember(mm::PlaylistModule::kRepeatAll).c_str());
    s.playlist->clearDirty();
    s.press("next");
    s.frame();
    s.advance(3000);
    s.press("previous");
    s.frame();
    CHECK_FALSE(s.playlist->dirty());
    s.setPlaying(false);
    CHECK(s.playlist->dirty());
    s.playlist->clearDirty();
    s.setPlaying(true);
    CHECK(s.playlist->dirty());
    s.playlist->clearDirty();
    s.press("stop");
    CHECK(s.playlist->dirty());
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
    CHECK(std::strcmp(s.effectType(), "GradientEffect") == 0);   // the next one, applied at once
    s.advance(2999);
    CHECK(s.playlist->playingItem() == 0);   // its own three seconds, not the deleted item's time left
    REQUIRE(s.playlist->deleteListRow(s.itemId(0)));
    s.frame();
    CHECK_FALSE(s.playing());
    CHECK(s.playlist->playingItem() == -1);
}

TEST_CASE("Playlist keeps the item playing through an add, a move and another item's delete") {
    Show s;
    s.load("[{\"preset\":\"noise\",\"duration\":2},{\"preset\":\"gradient\",\"duration\":3},{\"preset\":\"noise\",\"duration\":4}]");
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
    CHECK(std::strcmp(s.effectType(), "GradientEffect") == 0);
}

TEST_CASE("Playlist item playing given another preset starts again with it, and a duration change keeps it") {
    Show s;
    s.load(kTwoLooks);
    REQUIRE(s.playlist->setListRowField(s.itemId(0), "duration", "{\"value\":5}"));
    s.advance(4999);
    CHECK(s.playlist->playingItem() == 0);
    REQUIRE(s.playlist->setListRowField(s.itemId(0), "preset", "{\"value\":1}"));   // the second effects preset: gradient
    s.frame();
    CHECK(std::strcmp(s.effectType(), "GradientEffect") == 0);
    REQUIRE(s.playlist->setListRowField(s.itemId(0), "duration", "{\"value\":0}"));   // until its look ends
    s.frame();
    CHECK(s.playlist->playingItem() == 0);
    CHECK_FALSE(s.playlist->setListRowField(s.itemId(0), "duration", "{\"value\":-1}"));
}

TEST_CASE("Playlist item of duration 0 plays until its look ends, and played again waits for the look's next end") {
    Show s;
    mm::ModuleFactory::registerType<EndingEffect>("EndingEffect");
    EndingEffect::endsSoFar = 0;
    s.swapEffect("EndingEffect");
    s.save("show");
    s.load("[{\"preset\":\"show\",\"duration\":0},{\"preset\":\"noise\",\"duration\":2}]",
           repeatMember(mm::PlaylistModule::kRepeatAll).c_str());
    REQUIRE(s.playlist->playingItem() == 0);
    s.advance(600000);
    CHECK(s.playlist->playingItem() == 0);   // no time ends it

    EndingEffect::endsSoFar = 1;
    s.frame();
    CHECK(s.playlist->playingItem() == 1);
    s.advance(1999);
    CHECK(s.playlist->playingItem() == 1);   // the next item plays its whole time, counted from the end
    s.advance(1);
    REQUIRE(s.playlist->playingItem() == 0);   // the next pass: the count stands at 1, an end already reached
    s.advance(1000);
    CHECK(s.playlist->playingItem() == 0);
    EndingEffect::endsSoFar = 0;   // the look changed by hand: its ends count afresh, which is no end
    s.frame();
    CHECK(s.playlist->playingItem() == 0);
    EndingEffect::endsSoFar = 1;
    s.frame();
    CHECK(s.playlist->playingItem() == 1);
}

// The look before a playlist may already have reached ends of its own: an item of 0 seconds waiting to apply plays first, and counts ends from its own look.
TEST_CASE("Playlist item of duration 0 started over a look that already ended applies before it waits for an end") {
    Show s;
    mm::ModuleFactory::registerType<EndingEffect>("EndingEffect");
    s.swapEffect("EndingEffect");
    EndingEffect::endsSoFar = 5;   // the look playing before the playlist reached its end five times
    s.load("[{\"preset\":\"noise\",\"duration\":0},{\"preset\":\"gradient\",\"duration\":2}]");
    CHECK(s.playlist->playingItem() == 0);
    CHECK(std::strcmp(s.effectType(), "NoiseEffect") == 0);
    EndingEffect::endsSoFar = 0;
}

TEST_CASE("Playlist restored paused applies no item, and plays it as play starts") {
    Show s;
    s.swapEffect("GradientEffect");
    s.load(kTwoLooks, ",\"playing\":false");
    CHECK_FALSE(s.playing());
    CHECK(std::strcmp(s.effectType(), "GradientEffect") == 0);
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
    CHECK(std::strcmp(s.effectType(), "GradientEffect") == 0);

    s.setPlaying(false);
    s.press("next");
    s.frame();
    CHECK(s.playlist->playingItem() == 0);
    CHECK(std::strcmp(s.effectType(), "GradientEffect") == 0);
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

// A skip stays named while the next item plays, so the user sees it, and the walk to the item after takes it back.
TEST_CASE("Playlist skips an item naming a missing preset, names it, and clears the name at the next step") {
    Show s;
    s.load(R"([{"preset":"missing","duration":2},{"preset":"noise","duration":2},{"preset":"gradient","duration":3}])");
    CHECK(s.playlist->playingItem() == 1);
    CHECK(std::strcmp(s.effectType(), "NoiseEffect") == 0);
    REQUIRE(s.playlist->status() != nullptr);
    CHECK(std::string(s.playlist->status()) == "missing is missing, skipped");
    s.advance(2000);
    CHECK(std::strcmp(s.effectType(), "GradientEffect") == 0);
    CHECK(s.playlist->status() == nullptr);
}

TEST_CASE("Playlist with no item that plays stops and says so") {
    Show s;
    s.load(R"([{"preset":"gone","duration":2},{"preset":"lost","duration":2}])", repeatMember(mm::PlaylistModule::kRepeatAll).c_str());
    CHECK_FALSE(s.playing());
    CHECK(s.playlist->playingItem() == -1);
    REQUIRE(s.playlist->status() != nullptr);
    CHECK(std::string(s.playlist->status()) == "no item of the playlist plays");
}

// A preset lists its items before its shuffle, as the controls are declared, and the first pass still follows the shuffle it saved.
TEST_CASE("Playlist loaded with its shuffle after its items plays its first pass in that order") {
    Show s;
    const mm::StateDocumentResult r = mm::applyStateDocument(s.scheduler,
        R"({"Playlist":{"items":[{"preset":"noise","duration":2},{"preset":"gradient","duration":2}],"shuffle":false,"repeat":"off"}})");
    REQUIRE(r.ok);
    s.frame();
    CHECK(std::strcmp(s.effectType(), "NoiseEffect") == 0);
    s.advance(2000);
    CHECK(std::strcmp(s.effectType(), "GradientEffect") == 0);
}

// The end of a pass stops the player at the frame boundary, unless a new playlist is loaded first: that one plays.
TEST_CASE("Playlist loaded after the last item ended but before the stop plays the new playlist") {
    Show s;
    s.load(kTwoLooks, repeatMember(mm::PlaylistModule::kRepeatOff).c_str());
    s.advance(2000);
    REQUIRE(std::strcmp(s.effectType(), "GradientEffect") == 0);
    s.clock(3005);
    s.playlist->tick20ms();
    s.load(R"([{"preset":"noise","duration":2}])");
    CHECK(s.playing());
    CHECK(std::strcmp(s.effectType(), "NoiseEffect") == 0);
}

TEST_CASE("Playlist takes back its no-item-plays warning once a playlist that plays is loaded") {
    Show s;
    s.load(R"([{"preset":"gone","duration":2}])");
    REQUIRE(s.playlist->status() != nullptr);
    s.load(R"([{"preset":"noise","duration":2}])");
    CHECK(s.playing());
    CHECK(s.playlist->status() == nullptr);
}

// Repeat one holds an item that played; an item skipped on the way there is passed, not repeated.
TEST_CASE("Playlist with repeat one passes a skipped first item and holds the next one that plays") {
    Show s;
    s.load(R"([{"preset":"gone","duration":2},{"preset":"noise","duration":2}])", repeatMember(mm::PlaylistModule::kRepeatOne).c_str());
    CHECK(s.playing());
    CHECK(s.playlist->playingItem() == 1);
    s.advance(2000);
    CHECK(s.playing());
    CHECK(s.playlist->playingItem() == 1);
}

// A disabled playlist gets no ticks, so on re-enable its step comes an hour late.
TEST_CASE("Playlist step more than an item late moves on one item and plays it from its start") {
    Show s;
    s.load(kTwoLooks, repeatMember(mm::PlaylistModule::kRepeatAll).c_str());
    s.advance(3600 * 1000);
    CHECK(s.playlist->playingItem() == 1);
    s.advance(2999);
    CHECK(s.playlist->playingItem() == 1);   // gradient's three seconds run from the late step
    s.advance(1);
    CHECK(s.playlist->playingItem() == 0);
}

// The step runs at a frame boundary, a little after the item's time is up: the next item keeps the schedule.
TEST_CASE("Playlist step a little late starts the next item where the last one ended, so the times add up") {
    Show s;
    s.load(kTwoLooks, repeatMember(mm::PlaylistModule::kRepeatAll).c_str());
    s.advance(2005);
    REQUIRE(s.playlist->playingItem() == 1);
    s.advance(2994);
    CHECK(s.playlist->playingItem() == 1);
    s.advance(1);
    CHECK(s.playlist->playingItem() == 0);   // at 5 s, gradient's three seconds counted from 2 s
}

TEST_CASE("Playlist skips an item naming a preset of another kind or a path outside the presets, said so") {
    Show s;
    s.save("wiring", "Drivers");
    for (const char* name : {"wiring", "../ControlModule"}) {
        const std::string items = std::string("[{\"preset\":\"") + name + "\",\"duration\":2},{\"preset\":\"gradient\",\"duration\":2}]";
        s.load(items.c_str());
        CHECK(std::strcmp(s.effectType(), "GradientEffect") == 0);
        REQUIRE(s.playlist->status() != nullptr);
        CHECK(std::string(s.playlist->status()).find("skipped") != std::string::npos);
    }
}

// A disabled module holds no runtime memory: the nested playlist the player stood in goes, and enabled again it plays from its first item, as after a reboot.
TEST_CASE("Playlist disabled inside a nested playlist frees it, and enabled again plays from its first item") {
    Show s;
    s.load(R"([{"preset":"gradient","duration":1},{"preset":"noise","duration":1}])");
    s.save("inner", "Playlist");
    s.load(R"([{"preset":"inner","duration":99},{"preset":"noise","duration":3}])", repeatMember(mm::PlaylistModule::kRepeatAll).c_str());
    s.advance(1000);
    REQUIRE(std::string(s.playlist->playingPreset()) == "noise");   // the inner playlist's second item
    const size_t nestedBytes = s.playlist->dynamicBytes();
    s.playlist->release();
    CHECK(s.playlist->dynamicBytes() < nestedBytes);
    s.playlist->prepare();
    s.frame();
    CHECK(s.playlist->playingItem() == 0);
    CHECK(std::string(s.playlist->playingPreset()) == "gradient");
}

// An item naming a playlist plays that playlist's whole pass, then the item after it: the presets in play order are noise, gradient and noise from inner, then gradient.
TEST_CASE("Playlist plays an item naming a playlist whole, in that playlist's order, then goes on") {
    Show s;
    s.load(R"([{"preset":"gradient","duration":1},{"preset":"noise","duration":1}])");
    s.save("inner", "Playlist");
    s.load(R"([{"preset":"noise","duration":2},{"preset":"inner","duration":99},{"preset":"gradient","duration":3}])", repeatMember(mm::PlaylistModule::kRepeatAll).c_str());
    CHECK(std::string(s.playlist->playingPreset()) == "noise");
    s.advance(2000);
    CHECK(s.playlist->playingItem() == 1);
    CHECK(std::string(s.playlist->playingPreset()) == "gradient");
    CHECK(std::strcmp(s.effectType(), "GradientEffect") == 0);
    s.advance(1000);
    CHECK(s.playlist->playingItem() == 1);
    CHECK(std::string(s.playlist->playingPreset()) == "noise");
    CHECK(std::strcmp(s.effectType(), "NoiseEffect") == 0);
    s.advance(1000);   // the nested pass ends after its own items, not after the item's 99 s
    CHECK(s.playlist->playingItem() == 2);
    CHECK(std::strcmp(s.effectType(), "GradientEffect") == 0);
    CHECK(s.playlist->dynamicBytes() > 0);
}

TEST_CASE("Playlist steps by hand into and out of a nested playlist: previous enters it at its last item") {
    Show s;
    s.load(R"([{"preset":"gradient","duration":5},{"preset":"noise","duration":5}])");
    s.save("inner", "Playlist");
    s.load(R"([{"preset":"inner","duration":1},{"preset":"gradient","duration":5}])");
    CHECK(std::string(s.playlist->playingPreset()) == "gradient");
    s.press("next");
    s.frame();
    CHECK(s.playlist->playingItem() == 0);
    CHECK(std::string(s.playlist->playingPreset()) == "noise");
    s.press("next");
    s.frame();
    CHECK(s.playlist->playingItem() == 1);
    s.press("previous");
    s.frame();
    CHECK(s.playlist->playingItem() == 0);
    CHECK(std::string(s.playlist->playingPreset()) == "noise");
    CHECK(std::strcmp(s.effectType(), "NoiseEffect") == 0);
}

// The reference graph is checked when the playlist is saved: naming itself, or a playlist that names it, is a cycle a pass would run forever.
TEST_CASE("Playlist refuses to save as a preset it would play, directly or through a nested playlist") {
    Show s;
    s.load(R"([{"preset":"noise","duration":2}])");
    s.save("inner", "Playlist");
    s.load(R"([{"preset":"inner","duration":2}])");
    s.save("outer", "Playlist");

    s.load(R"([{"preset":"outer","duration":2}])");   // inner naming outer would close the loop outer, inner, outer
    for (const char* name : {"outer", "inner"}) {
        REQUIRE(s.scheduler.setControl("Control", "name", (std::string("{\"value\":\"") + name + "\"}").c_str()) == mm::Scheduler::SetControlResult::Ok);
        s.control->onControlChanged("save");
        REQUIRE(s.control->status() != nullptr);
        CHECK(std::string(s.control->status()) == "the playlist would play itself");
    }
    char* inner = mm::ControlModule::readPreset("inner");
    REQUIRE(inner != nullptr);
    CHECK(std::string(inner).find("outer") == std::string::npos);   // the refused save left inner as it was
    mm::platform::free(inner);
}

/// Try to save the playlist playing as `name`, as the card's save does, and return the status it leaves.
static std::string trySave(Show& s, const char* name) {
    REQUIRE(s.scheduler.setControl("Control", "name", (std::string("{\"value\":\"") + name + "\"}").c_str()) == mm::Scheduler::SetControlResult::Ok);
    REQUIRE(s.scheduler.setControl("Control", "source", "{\"value\":\"Playlist\"}") == mm::Scheduler::SetControlResult::Ok);
    s.control->onControlChanged("save");
    return s.control->status() ? s.control->status() : "";
}

// A nested playlist the check cannot read may name the one saved, so the save is refused rather than closing a loop it could not see.
TEST_CASE("Playlist refuses a save when a playlist it plays cannot be read") {
    Show s;
    s.load(R"([{"preset":"noise","duration":2}])");
    s.save("inner", "Playlist");
    const std::string path = std::string(mm::ControlModule::kPresetDir) + "/inner.json";
    REQUIRE(mm::platform::fsWriteAtomic(path.c_str(), "{\"Playlist\":", 12));   // broken behind Control's back, which still knows it as a playlist
    s.load(R"([{"preset":"inner","duration":2}])");
    CHECK(trySave(s, "outer") == "a playlist it plays cannot be read");
    CHECK(mm::ControlModule::readPreset("outer") == nullptr);
}

/// A playlist preset `name` of `n` items, each naming `item`.
static void saveRepeating(Show& s, const char* name, const char* item, int n) {
    std::string items = "[";
    for (int i = 0; i < n; i++) items += std::string(i ? "," : "") + "{\"preset\":\"" + item + "\",\"duration\":2}";
    s.load((items + "]").c_str());
    s.save(name, "Playlist");
}

// Repeated nesting multiplies: ten items naming ten items naming a playlist of missing presets is over a hundred files read, every one skipped. A walk stops at kMaxNestedReads, and a save's check reads each playlist once, so the save goes through.
TEST_CASE("Playlist walk stops at the bound on nested playlists read, said so, and a save checks each nested playlist once") {
    Show s;
    saveRepeating(s, "c", "gone", 2);
    saveRepeating(s, "b", "c", 10);
    saveRepeating(s, "a", "b", 10);
    s.load(R"([{"preset":"a","duration":2}])");
    CHECK_FALSE(s.playing());
    REQUIRE(s.playlist->status() != nullptr);
    CHECK(std::string(s.playlist->status()) == "no item plays within 64 nested playlists");
    CHECK(trySave(s, "d").rfind("saved", 0) == 0);
}

// Nesting stops three playlists below the loaded one, so a cycle written by hand into the files still ends: the fourth level is skipped.
TEST_CASE("Playlist skips a playlist nested deeper than the bound and plays on") {
    Show s;
    s.load(R"([{"preset":"noise","duration":2}])");
    s.save("p4", "Playlist");
    s.load(R"([{"preset":"p4","duration":2},{"preset":"gradient","duration":2}])");
    s.save("p3", "Playlist");
    s.load(R"([{"preset":"p3","duration":2}])");
    s.save("p2", "Playlist");
    s.load(R"([{"preset":"p2","duration":2}])");
    s.save("p1", "Playlist");
    s.swapEffect("NoiseEffect");
    s.load(R"([{"preset":"p1","duration":2}])");
    CHECK(std::string(s.playlist->playingPreset()) == "gradient");
    CHECK(std::strcmp(s.effectType(), "GradientEffect") == 0);
    REQUIRE(s.playlist->status() != nullptr);
    CHECK(std::string(s.playlist->status()) == "p4 nests too deep, skipped");
}

/// Wait for Control's read ahead, as a loop that keeps rendering does; false when none arrives within two seconds.
static bool readAhead(const Show& s) {
    for (int i = 0; i < 200 && !s.control->readAheadState().ready(); i++) mm::platform::delayMs(10);
    return s.control->readAheadState().ready();
}

TEST_CASE("Playlist reads the next look ahead while one plays, and the step applies it from memory") {
    Show s;
    s.load(kTwoLooks, repeatMember(mm::PlaylistModule::kRepeatAll).c_str());
    REQUIRE(readAhead(s));
    // The file changed behind Control's back, which only a test does: the step's look shows where it came from.
    char* noise = mm::ControlModule::readPreset("noise");
    REQUIRE(noise != nullptr);
    REQUIRE(mm::platform::fsWriteAtomic("/.config/presets/gradient.json", noise, std::strlen(noise)));
    mm::platform::free(noise);
    s.advance(2000);
    CHECK(std::strcmp(s.effectType(), "GradientEffect") == 0);
}

// A disabled module holds no task and no buffer: Control switched off stops its read-ahead worker and frees what it read.
TEST_CASE("Control switched off stops reading ahead and frees the look it read") {
    Show s;
    s.load(kTwoLooks, repeatMember(mm::PlaylistModule::kRepeatAll).c_str());
    REQUIRE(readAhead(s));
    s.control->release();
    CHECK_FALSE(s.control->readAheadState().running());
    CHECK_FALSE(s.control->readAheadState().ready());
}

// The playlist reaches Control whatever its switch: a step after Control is switched off applies its look from the file and starts no read-ahead task again.
TEST_CASE("Control switched off reads no look ahead for the next playlist step") {
    Show s;
    s.load(kTwoLooks, repeatMember(mm::PlaylistModule::kRepeatAll).c_str());
    REQUIRE(readAhead(s));
    s.scheduler.setEnabled(s.control, false);
    s.frame();
    REQUIRE_FALSE(s.control->readAheadState().running());
    s.advance(2000);
    CHECK(std::strcmp(s.effectType(), "GradientEffect") == 0);
    CHECK_FALSE(s.control->readAheadState().running());
    CHECK_FALSE(s.control->readAheadState().ready());
}

TEST_CASE("Playlist step reads its look from the file when the preset was saved again after it was read ahead") {
    Show s;
    s.load(kTwoLooks, repeatMember(mm::PlaylistModule::kRepeatAll).c_str());
    REQUIRE(readAhead(s));
    s.save("gradient");   // Effects plays noise, so gradient now holds noise
    s.advance(2000);
    CHECK(std::strcmp(s.effectType(), "NoiseEffect") == 0);
}

TEST_CASE("Control short of memory stops reading ahead at the frame boundary, and the step reads its look from the file") {
    Show s;
    s.load(kTwoLooks, repeatMember(mm::PlaylistModule::kRepeatAll).c_str());
    REQUIRE(readAhead(s));
    s.control->onLowMemory();
    s.frame();
    CHECK_FALSE(s.control->readAheadState().running());
    s.advance(2000);
    CHECK(std::strcmp(s.effectType(), "GradientEffect") == 0);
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

    mm::MoonModule* gone = Show::add(s.layer, "GradientEffect");
    REQUIRE(s.scheduler.callAtFrameBoundary(*gone, count));
    s.layer->removeChild(gone);
    s.scheduler.preparePending();
    CHECK(runs == 1);
    gone->release();
    mm::Scheduler::deleteTree(gone);
}

// The play order is allocated with the items, so a long playlist plays whole and a short one holds a short block.
TEST_CASE("Playlist of 200 items plays every one in a pass, and its memory follows its length") {
    Show s;
    s.load(kTwoLooks);
    const size_t shortBytes = s.playlist->dynamicBytes();
    std::string items = "[";
    for (int i = 0; i < 200; i++) items += std::string(i ? "," : "") + "{\"preset\":\"" + (i % 2 ? "gradient" : "noise") + "\",\"duration\":1}";
    s.load((items + "]").c_str());
    CHECK(s.playlist->dynamicBytes() > shortBytes * 20);
    for (int i = 0; i < 200; i++) {
        REQUIRE(s.playlist->playingItem() == i);
        s.advance(1000);
    }
    CHECK(s.playlist->playingItem() == 0);   // the next pass
}

// A byte indexes an item, so 255 is the most a playlist holds; one more is refused and the playlist stays whole.
TEST_CASE("Playlist takes 255 items and refuses one more") {
    Show s;
    uint32_t id = 0;
    while (s.playlist->listRowCount() < mm::PlaylistModule::kMaxItems) REQUIRE(s.playlist->addListRow(id));
    CHECK_FALSE(s.playlist->addListRow(id));
    CHECK(s.playlist->listRowCount() == 255);
}
