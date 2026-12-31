/// @module PlaylistModule
/// @also ControlModule, Effects

/// How a playlist item's look comes in: the transition it asks the light domain for, with its fade, angle and side, kept in its file, and the fields its editor shows for each style.

#include "doctest.h"
#include "unit/core/look_recorder.h"   // LookRecorder: the transition each step asks for
#include "unit/core/playlist_show.h"   // Show: the device a playlist plays on

using playlist_test::Show;

// The fade asks whether a look replaces the layers with the applier's own predicate, so a `$patch` the applier reads as an overlay, which keeps the layers, comes in by a cut.
TEST_CASE("Playlist item whose look only starts with replace in its $patch comes in by the cut an overlay takes") {
    look_test::LookRecorder rec;
    Show s;
    char* body = mm::ControlModule::readPreset("gradient");
    REQUIRE(body != nullptr);
    std::string text(body);
    mm::platform::free(body);
    const size_t at = text.find(R"("$patch":"replace")");
    REQUIRE(at != std::string::npos);
    text.replace(at, std::strlen(R"("$patch":"replace")"), R"("$patch":"replaceX")");
    const std::string path = std::string(mm::ControlModule::kPresetDir) + "/gradient.json";
    REQUIRE(mm::platform::fsWriteAtomic(path.c_str(), text.data(), text.size()));
    s.control->onFileChanged(path.c_str());
    s.load(R"([{"preset":"noise","duration":2,"transition":"cut"},{"preset":"gradient","duration":2,"transition":"crossfade"}])");
    REQUIRE(rec.asked.empty());
    s.advance(2000);
    CHECK(std::strcmp(s.effectType(), "GradientEffect") == 0);
    CHECK(rec.asked.empty());   // read as an overlay, as the applier reads it: no fade
}

// A row saved before transitions existed holds none, and it came in by a cut; an item the editor adds draws its style at random.
TEST_CASE("Playlist reads a row saved without a transition as a cut, and a new item draws at random") {
    Show s;
    s.load(R"([{"preset":"noise","duration":2},{"preset":"gradient","duration":2,"transition":"wipe"}])");
    uint32_t id = 0;
    REQUIRE(s.playlist->addListRow(id));
    const std::string file = s.ownFile();
    CHECK(file.find(R"("preset":"noise","duration":2,"transition":"cut")") != std::string::npos);
    CHECK(file.find(R"("transition":"wipe")") != std::string::npos);
    CHECK(file.find(R"("transition":"random")") != std::string::npos);
}

TEST_CASE("Playlist item comes in by its transition: one drawn at random, a crossfade over its seconds, a cut asks for no fade") {
    look_test::LookRecorder rec;
    Show s;
    s.load(R"([{"preset":"noise","duration":2,"transition":"cut"},{"preset":"gradient","duration":2,"transition":"random","fade":3},{"preset":"noise","duration":2,"transition":"crossfade","fade":1}])");
    CHECK(rec.asked.empty());
    s.advance(2000);   // gradient: a random style, over its 3 seconds
    REQUIRE(rec.asked.size() == 1);
    CHECK(rec.asked[0].fadeMs == 3000);
    s.advance(2000);
    REQUIRE(rec.asked.size() == 2);
    CHECK(rec.asked[1].fadeMs == 1000);
    CHECK(std::strcmp(s.effectType(), "NoiseEffect") == 0);   // the look player declined, so a cut
    const std::string file = s.ownFile();
    CHECK(file.find(R"("transition":"cut","fade":2)") != std::string::npos);
    CHECK(file.find(R"("transition":"random","fade":3)") != std::string::npos);
    CHECK(file.find(R"("transition":"crossfade","fade":1)") != std::string::npos);
}

TEST_CASE("Playlist item asks for its style, angle and direction, and keeps them in its file") {
    look_test::LookRecorder rec;
    Show s;
    s.load(R"([{"preset":"noise","duration":2,"transition":"cut"},{"preset":"gradient","duration":2,"transition":"wipe","fade":3,"angle":90,"in":true}])");
    s.advance(2000);
    REQUIRE(rec.asked.size() == 1);
    CHECK(rec.asked[0].style == mm::Transition::Wipe);
    CHECK(rec.asked[0].fadeMs == 3000);
    CHECK(rec.asked[0].angle == 90);
    CHECK(rec.asked[0].in);
    CHECK(s.ownFile().find(R"("transition":"wipe","fade":3,"angle":90,"in":true)") != std::string::npos);
}

TEST_CASE("Playlist item shows only the fields its transition uses: no fade for a cut, an angle for a wipe or a barn door, a side for those and an iris") {
    Show s;
    s.load(R"([{"preset":"noise","transition":"cut"},{"preset":"gradient","transition":"wipe"},{"preset":"noise","transition":"iris"},{"preset":"gradient","transition":"random"}])");
    auto fields = [&](mm::ListRow row) {
        mm::JsonSink sink;
        s.playlist->writeListRowDetail(sink, row);
        return std::string(sink.data(), sink.size());
    };
    auto has = [](const std::string& d, const char* name) { return d.find(std::string("\"name\":\"") + name + "\"") != std::string::npos; };
    const std::string cut = fields(0), wipe = fields(1), iris = fields(2), random = fields(3);
    CHECK(cut.find(R"("reshapes":true)") != std::string::npos);   // the transition redraws the row
    CHECK_FALSE(has(cut, "fade"));
    CHECK_FALSE(has(cut, "angle"));
    CHECK(has(wipe, "fade"));
    CHECK(has(wipe, "angle"));
    CHECK(has(wipe, "in"));
    CHECK_FALSE(has(iris, "angle"));
    CHECK(has(iris, "in"));
    CHECK(has(random, "fade"));
    CHECK_FALSE(has(random, "angle"));   // drawn at each apply
    CHECK_FALSE(has(random, "in"));
}

