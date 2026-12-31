/// @module PlaylistModule
/// @also ControlModule, ModuleFactory

/// A tag item of a playlist: it plays every effect carrying its tag, each at its defaults, so a show of the reference effects, or of every effect, is one item.

#include "doctest.h"

#include "unit/core/playlist_show.h"   // Show: the device a playlist plays on

#include <vector>

using namespace playlist_test;   // the fixture, named in every test

namespace {

/// The effect types the user may add that carry `tag`, every one for "*", in registry order: what a tag item plays.
std::vector<std::string> taggedTypes(const char* tag) {
    std::vector<std::string> types;
    for (uint8_t i = 0; i < mm::ModuleFactory::typeCount(); i++) {
        if (mm::ModuleFactory::typeRole(i) != mm::ModuleRole::Effect || !mm::ModuleFactory::typeUserEditable(i)) continue;
        if (std::strcmp(tag, "*") == 0 || std::strstr(mm::ModuleFactory::typeTags(i), tag)) types.emplace_back(mm::ModuleFactory::typeName(i));
    }
    return types;
}

/// The effect types `s` plays over `steps` steps of `ms` each, the one playing now first.
std::vector<std::string> played(Show& s, size_t steps, uint32_t ms) {
    std::vector<std::string> types{s.effectType()};
    for (size_t i = 1; i < steps; i++) {
        s.advance(ms);
        types.emplace_back(s.effectType());
    }
    return types;
}

/// A text control of the playlist as it reads now.
std::string text(const Show& s, const char* name) {
    const auto& cs = s.playlist->controls();
    for (uint8_t i = 0; i < cs.count(); i++)
        if (std::strcmp(cs[i].name, name) == 0) return static_cast<const char*>(cs[i].ptr);
    return "(no such control)";
}

/// What a list call of the playlist writes.
template <typename Write>
std::string written(Write&& write) {
    mm::JsonSink sink;
    write(sink);
    return std::string(sink.data(), sink.size());
}

}  // namespace

// A show of the reference effects from one item: each plays alone on its layer at its defaults for the item's seconds, then the playlist goes on to its next item.
TEST_CASE("a tag item plays each effect carrying its tag, in registry order, then the item after it") {
    Show s;
    const std::vector<std::string> reference = taggedTypes("⭐");
    REQUIRE(reference.size() >= 4);   // Solid, Gradient, Twinkle, Lissajous and what joined them
    s.load(R"([{"tag":"⭐","duration":10,"transition":"cut"},{"preset":"noise","duration":10,"transition":"cut"}])");
    CHECK(played(s, reference.size(), 10000) == reference);
    CHECK(s.playlist->playingItem() == 0);
    CHECK(text(s, "nowPlaying").find(" in ⭐") != std::string::npos);
    CHECK(s.playlist->dynamicBytes() > 0);
    s.advance(10000);
    CHECK(s.playlist->playingItem() == 1);
    CHECK(std::string(s.effectType()) == "NoiseEffect");
    s.advance(10000);   // the next pass enters the tag again
    CHECK(s.playlist->playingItem() == 0);
    CHECK(std::string(s.effectType()) == reference[0]);
}

// Every effect in turn as a playlist item: each one the user may add, once a pass.
TEST_CASE("a tag item of all effects plays every effect once a pass") {
    Show s;
    const std::vector<std::string> all = taggedTypes("*");
    REQUIRE(all.size() > 64);                              // more than a playlist once held
    REQUIRE(all.size() <= mm::PlaylistModule::kMaxItems);  // every effect fits a pass
    s.load(R"([{"tag":"*","duration":1,"transition":"cut"}])");
    CHECK(played(s, all.size(), 1000) == all);
    CHECK(text(s, "nowPlaying").find(" in all effects") != std::string::npos);
}

// A tag that no effect of this build carries, as a playlist from another build may name: the item is skipped and named, and the playlist plays on.
TEST_CASE("a tag item whose tag names no effect is skipped, said so") {
    Show s;
    s.load(R"([{"tag":"🦄","duration":10},{"preset":"noise","duration":10,"transition":"cut"}])");
    CHECK(s.playlist->playingItem() == 1);
    CHECK(std::string(s.effectType()) == "NoiseEffect");
    REQUIRE(s.playlist->status() != nullptr);
    CHECK(std::string(s.playlist->status()) == "🦄 names no effect, skipped");
}

// On the card an item's tag is a choice: none, all effects, then each tag an effect carries, once. A tag item shows no preset, and saves as its tag.
TEST_CASE("an item's tag is picked from the tags the effects carry, replaces its preset on the card and is what the item saves") {
    Show s;
    s.load(kTwoLooks);
    const std::string sets = written([&](mm::JsonSink& sink) { s.playlist->writeListOptionSets(sink); });
    const size_t tags = sets.find(R"("tags":["none","all effects",)");
    REQUIRE(tags != std::string::npos);
    const size_t star = sets.find("\"⭐\"", tags);
    REQUIRE(star != std::string::npos);
    CHECK(sets.find("\"⭐\"", star + 1) == std::string::npos);   // offered once

    // Its place among the choices: the entries before it.
    int choice = 0;
    for (size_t at = sets.find('[', tags); at < star; at++) choice += sets[at] == ',';
    const uint32_t id = s.itemId(0);
    CHECK(written([&](mm::JsonSink& sink) { s.playlist->writeListRowDetail(sink, 0); }).find(R"("name":"preset")") != std::string::npos);
    REQUIRE(s.playlist->refuseSaveAs("noise") != nullptr);   // it plays noise, so it is refused that name
    REQUIRE(s.playlist->setListRowField(id, "tag", (std::string("{\"value\":") + std::to_string(choice) + "}").c_str()));
    const std::string detail = written([&](mm::JsonSink& sink) { s.playlist->writeListRowDetail(sink, 0); });
    CHECK(detail.find(std::string(R"("name":"tag","type":"select","optionsRef":"tags","value":)") + std::to_string(choice)) != std::string::npos);
    CHECK(detail.find(R"("name":"preset")") == std::string::npos);
    CHECK(written([&](mm::JsonSink& sink) { s.playlist->writeListRowSaved(sink, 0); }).find(R"({"tag":"⭐",)") == 0);

    // The item playing, given a tag, starts again as its pass.
    s.frame();
    CHECK(std::string(s.effectType()) == taggedTypes("⭐")[0]);
    CHECK(s.playlist->refuseSaveAs("noise") == nullptr);   // the preset it held is out of play, so that name is free
    // A choice past the last is refused and leaves the tag as it was.
    CHECK_FALSE(s.playlist->setListRowField(id, "tag", "{\"value\":999}"));
    CHECK(written([&](mm::JsonSink& sink) { s.playlist->writeListRowSaved(sink, 0); }).find(R"({"tag":"⭐",)") == 0);
    // None again: the item plays its preset.
    REQUIRE(s.playlist->setListRowField(id, "tag", "{\"value\":0}"));
    s.frame();
    CHECK(std::string(s.effectType()) == "NoiseEffect");
}

// Tuning a show while it runs: the tag item's seconds change under the effect playing, which stays.
TEST_CASE("a tag item edited while its pass plays keeps the effect playing and takes the new duration") {
    Show s;
    const std::vector<std::string> reference = taggedTypes("⭐");
    s.load(R"([{"tag":"⭐","duration":10,"transition":"cut"}])");
    s.advance(10000);
    REQUIRE(std::string(s.effectType()) == reference[1]);
    REQUIRE(s.playlist->setListRowField(s.itemId(0), "duration", "{\"value\":3}"));
    s.frame();
    CHECK(std::string(s.effectType()) == reference[1]);
    s.advance(3000);
    CHECK(std::string(s.effectType()) == reference[2]);
}

// The registry's tags are emoji strings, some with a variation selector after the code point: a tag is the emoji with its selector, so the card offers whole emoji.
TEST_CASE("a type's tags split into emoji, a variation selector staying with its emoji") {
    char tag[mm::ModuleFactory::kTagLen];
    size_t at = 0;
    std::vector<std::string> tags;
    while (mm::ModuleFactory::nextTag("⚡️🌫️🖌️🧩⭐", at, tag)) tags.emplace_back(tag);
    CHECK(tags == std::vector<std::string>{"⚡️", "🌫️", "🖌️", "🧩", "⭐"});
    at = 0;
    CHECK_FALSE(mm::ModuleFactory::nextTag("", at, tag));
    CHECK_FALSE(mm::ModuleFactory::nextTag(nullptr, at, tag));
}

// A tag's pass names the effect playing where an item names its preset, so a preset renamed away from that name leaves the pass as it is.
TEST_CASE("a preset renamed while a tag's pass plays an effect of the same name leaves the pass naming its effect") {
    Show s;
    const std::vector<std::string> reference = taggedTypes("⭐");
    s.load(R"([{"tag":"⭐","duration":10,"transition":"cut"}])");
    const std::string playing = s.playlist->playingPreset();   // the effect's own name, as its card takes it
    REQUIRE(playing == mm::ModuleFactory::defaultNameOf(reference[0].c_str()));
    s.save(playing.c_str());                                   // a preset of that name
    REQUIRE(s.renamePreset(playing.c_str(), "Other"));
    CHECK(std::string(s.playlist->playingPreset()) == playing);
}
