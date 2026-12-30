/// @module DeviceGroupSync
/// @also SharedControls

/// A device group carries its look as a document in chunks: one applied here goes out to every group held, a member applies it once whole and once per stamp, asks for a chunk it missed, answers a request for the chunks it holds, and refuses a document that fails its digest or reaches past the effects.

#include "doctest.h"
#include "shared_controls_rig.h"   // Member, RecordingSync, LookCase and the messages a group sends

using namespace mm;
using namespace shared_controls_rig;

TEST_CASE("a look applied here goes out as its document in chunks, to every group held") {
    Member m;
    {
        RecordingSync sync(*m.devices);
        sync.tick(*m.devices, m.saved, sizeof(m.saved));
        sync.sent.clear();
        applied(sync, "sunset", speedDoc());
        const auto chunks = sync.to(SharedControls::kChunkAddress);
        REQUIRE(chunks.size() == 1);   // a small preset is one chunk
        osc::Reader r(chunks[0].data(), chunks[0].size(), SharedControls::kChunkAddress);
        CHECK(std::string(r.str()) == m.id());
        CHECK(std::string(r.str()) == "sunset");
        r.i64(); r.i32();
        CHECK(r.i32() == speedDoc().size());
        sync.close();
    }
}

// A member saves the look it takes, as the maker saves the preset it applied, so a group whose members all lose power comes back on it.
TEST_CASE("a member takes a pushed look from its chunk, applies it once whole and once per stamp, and saves it as one applied here is") {
    static int notes = 0;
    notes = 0;
    Member m;
    mm::DirtyHookGuard hook([]() MM_NONBLOCKING { notes++; });
    {
        RecordingSync sync(*m.devices);
        sync.tick(*m.devices, m.saved, sizeof(m.saved));
        m.lamp->clearDirty();
        const auto c = lookChunk(m.id(), "warm sunset", uint64_t{5000} << 16, speedDoc(), 0);
        sync.handle(*m.devices, c.data(), c.size());
        settleLook(sync, m);
        CHECK(m.lamp->speed == 33);
        CHECK(m.lamp->dirty());   // marked to save
        CHECK(notes > 0);         // and the debounced save asked for
        m.lamp->speed = 1;
        sync.handle(*m.devices, c.data(), c.size());   // the same chunk repeated
        settleLook(sync, m);
        CHECK(m.lamp->speed == 1);
        sync.close();
    }
}

TEST_CASE("a large look whose middle chunk is lost is asked for, and applied once it arrives") {
    LookCase t;
    const std::string doc = speedDoc(2500);   // three chunks
    const uint64_t hlc = uint64_t{5000} << 16;
    t.hear("big", hlc, doc, {0, 2});
    t.sync.sent.clear();
    platform::setTestNowMs(platform::millis() + SharedControls::kSpreadMs);
    settleLook(t.sync, t.m);
    CHECK(t.m.lamp->speed == 1);   // not whole: not applied
    const auto needs = t.sync.to(SharedControls::kNeedAddress);
    REQUIRE(needs.size() == 1);
    osc::Reader r(needs[0].data(), needs[0].size(), SharedControls::kNeedAddress);
    r.str(); r.i64(); r.i32();
    CHECK(r.i32() == 0x2u);   // chunk 1 only
    t.hear("big", hlc, doc, {1});
    settleLook(t.sync, t.m);
    CHECK(t.m.lamp->speed == 33);
}

TEST_CASE("a member holding a look answers a request for its chunks at its offset, and stays quiet about one another sent first") {
    Member m;
    const std::string doc = speedDoc(1500);   // two chunks
    const uint64_t hlc = uint64_t{5000} << 16;
    {
        RecordingSync sync(*m.devices);
        sync.tick(*m.devices, m.saved, sizeof(m.saved));
        for (uint32_t i : {0u, 1u}) { const auto c = lookChunk(m.id(), "duo", hlc, doc, i); sync.handle(*m.devices, c.data(), c.size()); }
        settleLook(sync, m);
        sync.sent.clear();
        const auto need = lookNeed(m.id(), hlc, 0x3u);
        sync.handle(*m.devices, need.data(), need.size());
        const auto c0 = lookChunk(m.id(), "duo", hlc, doc, 0);   // another member answers chunk 0 first
        sync.handle(*m.devices, c0.data(), c0.size());
        platform::setTestNowMs(platform::millis() + SharedControls::kSpreadMs);
        settleLook(sync, m);
        const auto chunks = sync.to(SharedControls::kChunkAddress);
        REQUIRE(chunks.size() == 1);
        osc::Reader r(chunks[0].data(), chunks[0].size(), SharedControls::kChunkAddress);
        r.str(); r.str(); r.i64(); r.i32(); r.i32(); r.i32(); r.i32(); r.i32(); r.i64();   // past the header, its way in included, and the time
        CHECK(r.i32() == 1u);   // only the chunk nobody sent
        sync.close();
    }
}

namespace {
// The note a member writes for a look sent whole in one chunk, "" when it writes none.
std::string noteForLook(Member& m, const char* name, const std::string& doc, uint32_t digest = 0) {
    RecordingSync sync(*m.devices);
    sync.tick(*m.devices, m.saved, sizeof(m.saved));
    const auto c = lookChunk(m.id(), name, uint64_t{5000} << 16, doc, 0, digest);
    sync.handle(*m.devices, c.data(), c.size());
    settleLook(sync, m);
    const std::string note = sync.sharedNote() ? sync.sharedNote() : "";
    sync.close();
    return note;
}
}  // namespace

TEST_CASE("a look whose document does not match its digest is refused, said so, and asked for again") {
    Member m;
    CHECK(noteForLook(m, "bad", speedDoc(), 0x12345678u) == "look bad damaged");
    CHECK(m.lamp->speed == 1);
}

TEST_CASE("a look reaching past the effects is refused whole, said so, so membership sets no network setting on a member") {
    Member m;
    CHECK(noteForLook(m, "sneaky", R"({"Lamp":{"speed":33},"WiFi":{"channel":11}})") == "look sneaky sets more than effects");
    CHECK(m.radio->channel == 6);
    CHECK(m.lamp->speed == 1);   // the whole look stays out, the effect's part included
}

// A member on an older build sends a look with the pad its file names; a root key starting with $ is the document's own and ignored, so the look applies as it does on the device that holds it.
TEST_CASE("a look carrying a root $slot applies and leaves no note") {
    Member m;
    CHECK(noteForLook(m, "padded", R"({"$slot":3,"Lamp":{"speed":33}})").empty());
    CHECK(m.lamp->speed == 33);
}

// The Reviewer's case: a large look on a board without room for it, its next chunk writing through a null document.
TEST_CASE("a look memory refuses leaves its slot empty, so its chunks are dropped safely and the next copy tries afresh") {
    LookCase t;
    const std::string doc = speedDoc(2500);   // three chunks
    const uint64_t hlc = uint64_t{5000} << 16;
    platform::setTestAllocRefusedFrom(2000);   // the document's 2501 bytes refused, every smaller allocation allowed
    t.hear("big", hlc, doc, {0, 1});           // the second of the same stamp: no document to write into
    platform::setTestAllocRefusedFrom(0);
    REQUIRE(t.sync.sharedNote() != nullptr);
    CHECK(std::string(t.sync.sharedNote()) == "look big too large");
    t.hear("big", hlc, doc, {0, 1, 2});
    settleLook(t.sync, t.m);
    CHECK(t.m.lamp->speed == 33);   // with room again, the same look is taken whole
}

TEST_CASE("an advertisement of a newer look makes a member ask for all of it") {
    Member m;
    const std::string doc = speedDoc(1500);
    {
        RecordingSync sync(*m.devices);
        sync.tick(*m.devices, m.saved, sizeof(m.saved));
        const auto a = lookAdvert(m.id(), "duo", uint64_t{5000} << 16, static_cast<uint32_t>(doc.size()), fnv1a(doc.data(), doc.size()), 0x3u);
        sync.handle(*m.devices, a.data(), a.size());
        sync.sent.clear();
        platform::setTestNowMs(platform::millis() + SharedControls::kSpreadMs);
        settleLook(sync, m);
        const auto needs = sync.to(SharedControls::kNeedAddress);
        REQUIRE(needs.size() == 1);
        osc::Reader r(needs[0].data(), needs[0].size(), SharedControls::kNeedAddress);
        r.str(); r.i64(); r.i32();
        CHECK(r.i32() == 0x3u);
        sync.close();
    }
}
