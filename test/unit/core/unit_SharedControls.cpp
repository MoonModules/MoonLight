/// @module DeviceGroupSync
/// @also SharedControls, DeviceGroup, ControlModule

/// A device group carries its members' shared controls: a value an effects preset may set, changed here, goes out by name with its value and stamp, the newer stamp winning on every member; a value the group set is not sent on; a look is fetched from its maker once per stamp; only what an effects preset may set applies; a full table keeps the newest values.

#include "doctest.h"
#include "dirty_hook.h"   // DirtyHookGuard
#include "look_recorder.h"   // LookRecorder: the transition an applied look asks for
#include "core/module/Scheduler.h"
#include "core/services/OscPacket.h"
#include "core/system/ControlModule.h"
#include "core/system/DeviceGroup.h"
#include "core/system/DeviceGroupSync.h"
#include "core/system/Devices.h"
#include "core/system/DevicesModule.h"   // Discovery, which seats the sync a look's landing reaches
#include "core/util/ClockSync.h"
#include "core/util/fnv.h"
#include "platform/platform_clock.h"   // setTestNowMs, millis, uptimeUs
#include "platform/platform_heap.h"   // setTestAllocRefusedFrom
#include "platform/platform_fs.h"   // fsWriteAtomic, fsRemove

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

using namespace mm;

namespace {

struct ClockGuard { ~ClockGuard() { platform::setTestNowMs(0); } };

/// An effect with what a slot drives: a brightness, a speed no slot drives, a switch, and a pin no group may set.
struct Lamp : MoonModule {
    uint8_t brightness = 10;
    uint8_t speed = 1;
    bool on = false;
    int8_t pin = 4;
    int32_t color = 0;
    uint8_t trim = 0;    ///< an expert control: this board's tuning
    uint8_t meter = 0;   ///< a readonly control: what the board measured
    ModuleRole role() const MM_NONBLOCKING override { return ModuleRole::Effect; }
    void defineControls() override {
        MoonModule::defineControls();
        controls_.addControl("brightness", brightness);
        controls_.addControl("speed", speed);
        controls_.addControl("on", on);
        controls_.addPin("pin", pin);
        controls_.addControl("color", color, 0, 0xFFFFFF);
        controls_.addControl("trim", trim);
        controls_.setAdvanced(controls_.count() - 1);
        controls_.addControl("meter", meter);
        controls_.setReadOnly(controls_.count() - 1, true);
    }
};

/// A system module, as WiFi is: its channel is the device's own.
struct Radio : MoonModule {
    uint8_t channel = 6;
    void defineControls() override {
        MoonModule::defineControls();
        controls_.addControl("channel", channel);
    }
};

/// The Effects card as a group meets it: the tempo every effect follows, its own and no preset's.
struct Card : MoonModule {
    uint8_t tempo = 60;
    void defineControls() override { controls_.addControl("tempo", tempo); }
    /// One on `m`'s device, named Effects.
    template <typename M> static Card* on(M& m) {
        auto* card = new Card;
        card->setName("Effects");
        m.scheduler.addModule(card);
        card->rebuildControls();
        return card;
    }
};

/// The sync with its datagrams recorded instead of sent.
struct RecordingSync : DeviceGroupSync {
    using DeviceGroupSync::DeviceGroupSync;
    std::vector<std::vector<uint8_t>> sent;
    /// The datagrams sent to `address`.
    std::vector<std::vector<uint8_t>> to(const char* address) const {
        std::vector<std::vector<uint8_t>> out;
        for (const auto& p : sent) if (osc::Reader(p.data(), p.size(), address).ok()) out.push_back(p);
        return out;
    }
protected:
    void transmit(const uint8_t* data, size_t len) override { sent.emplace_back(data, data + len); }
};

/// A values message for group `id`: one parameter, its value and stamp, and the sender's digest, which a test leaves unequal.
std::vector<uint8_t> valuesMessage(const char* id, const char* param, int32_t value, uint64_t hlc, uint32_t writer = 7) {
    std::vector<uint8_t> p(256);
    osc::Writer w(p.data(), p.size(), SharedControls::kValuesAddress, ",sisihi");
    w.str(id);
    w.i32(0);
    w.str(param);
    w.i32(static_cast<uint32_t>(value));
    w.i64(hlc);
    w.i32(writer);
    p.resize(w.size());
    return p;
}

/// A look's advertisement for group `id`: its name, stamp, size, digest and the chunks the sender holds.
std::vector<uint8_t> lookAdvert(const char* id, const char* name, uint64_t hlc, uint32_t size, uint32_t digest, uint32_t have) {
    std::vector<uint8_t> p(256);
    osc::Writer w(p.data(), p.size(), SharedControls::kLookAddress, ",sshiiiiii");
    w.str(id);
    w.str(name);
    w.i64(hlc);
    w.i32(7);
    w.i32(size);
    w.i32(digest);
    w.i32(0);   // a cut
    w.i32(0);
    w.i32(have);
    p.resize(w.size());
    return p;
}

/// How a look came in, as its header carries it: the fade in milliseconds, and the style, side, live flag and angle packed.
struct Way { uint32_t fadeMs = 0, how = 0; };

/// Chunk `index` of document `doc`, look `name` for group `id`, stamped `hlc`; `digest` as given, the document's own by default, coming in by `way`, a cut by default.
std::vector<uint8_t> lookChunk(const char* id, const char* name, uint64_t hlc, const std::string& doc, uint32_t index, uint32_t digest = 0, Way way = {}) {
    std::vector<uint8_t> p(2048);
    osc::Writer w(p.data(), p.size(), SharedControls::kChunkAddress, ",sshiiiiihib");
    w.str(id);
    w.str(name);
    w.i64(hlc);
    w.i32(7);
    w.i32(static_cast<uint32_t>(doc.size()));
    w.i32(digest ? digest : fnv1a(doc.data(), doc.size()));
    w.i32(way.fadeMs);
    w.i32(way.how);
    w.i64(0);
    w.i32(index);
    const size_t offset = size_t{index} * SharedControls::kChunkBytes;
    w.blob(reinterpret_cast<const uint8_t*>(doc.data()) + offset, std::min<size_t>(SharedControls::kChunkBytes, doc.size() - offset));
    p.resize(w.size());
    return p;
}

/// A request for the chunks in `missing` of the look stamped `hlc`, group `id`.
std::vector<uint8_t> lookNeed(const char* id, uint64_t hlc, uint32_t missing) {
    std::vector<uint8_t> p(128);
    osc::Writer w(p.data(), p.size(), SharedControls::kNeedAddress, ",shii");
    w.str(id);
    w.i64(hlc);
    w.i32(7);
    w.i32(missing);
    p.resize(w.size());
    return p;
}

/// A preset document setting the lamp's speed to 33, padded with spaces to `size` bytes: JSON whitespace, so it applies at any size.
std::string speedDoc(size_t size = 0) {
    std::string doc = R"({"Lamp":{"speed":33}})";
    if (doc.size() < size) doc.insert(1, size - doc.size(), ' ');
    return doc;
}

/// A device in the group "Stage" it made, a Lamp, and the Control module with fader1 driving the lamp's brightness.
struct Member {
    ClockGuard clock;
    Scheduler scheduler;
    Devices* devices = new Devices;
    DeviceGroup* group = new DeviceGroup;
    ControlModule* control = new ControlModule;
    Lamp* lamp = new Lamp;
    Radio* radio = new Radio;
    char saved[256] = "";
    Member() {
        platform::setTestNowMs(1000);
        devices->setName("Devices");
        control->setName("Control");
        lamp->setName("Lamp");
        radio->setName("WiFi");
        scheduler.addModule(devices);
        scheduler.addModule(lamp);
        scheduler.addModule(radio);
        scheduler.addModule(control);
        scheduler.setup();
        devices->addChild(group);
        group->setName("Stage");
        group->setup();
        REQUIRE(scheduler.setControl("Control", "fader1Target", "{\"value\":\"Lamp.brightness\"}") == Scheduler::SetControlResult::Ok);
    }
    ~Member() { scheduler.release(); }
    const char* id() const { return group->groupId(); }
};

/// A values message's one parameter, value and stamp, read back.
struct Read { std::string id, param; int32_t value = 0; Stamp stamp{}; };
Read readValues(const std::vector<uint8_t>& p) {
    osc::Reader r(p.data(), p.size(), SharedControls::kValuesAddress);
    Read out;
    out.id = r.str();
    r.i32();
    out.param = r.str();
    out.value = static_cast<int32_t>(r.i32());
    out.stamp = Stamp{r.i64(), r.i32()};
    return out;
}

}  // namespace

TEST_CASE("a slot change on a member sends what it drives, by name, with its value and stamp") {
    Member m;
    {
        RecordingSync sync(*m.devices);
        sync.tick(*m.devices, m.saved, sizeof(m.saved));   // reads what the device holds
        sync.sent.clear();
        REQUIRE(m.scheduler.setControl("Control", "fader1", "{\"value\":77}") == Scheduler::SetControlResult::Ok);
        sync.receive(*m.devices);   // the 20 ms pass reads what changed
        const auto values = sync.to(SharedControls::kValuesAddress);
        REQUIRE(values.size() == 1);
        const Read r = readValues(values[0]);
        CHECK(r.id == m.id());
        CHECK(r.param == "Lamp.brightness");
        CHECK(r.value == 77);
        CHECK(r.stamp.hlc > 0);
        sync.close();
    }
}

// A group's members hold one look, so an edit on a card reaches them as an edit on a desk does: the Control card's slots are how a device is driven from outside, not what a group shares.
TEST_CASE("a control changed on its own card reaches the group though no slot drives it, and what a member held at boot is not sent") {
    Member m;
    {
        RecordingSync sync(*m.devices);
        sync.tick(*m.devices, m.saved, sizeof(m.saved));
        sync.receive(*m.devices);
        CHECK(sync.to(SharedControls::kValuesAddress).empty());   // what it held at boot stays here
        REQUIRE(m.scheduler.setControl("Lamp", "speed", "{\"value\":9}") == Scheduler::SetControlResult::Ok);
        sync.receive(*m.devices);
        const auto values = sync.to(SharedControls::kValuesAddress);
        REQUIRE(values.size() == 1);
        CHECK(readValues(values[0]).param == "Lamp.speed");
        CHECK(readValues(values[0]).value == 9);
        sync.close();
    }
}

// A slot holds one byte, and a color or a temperature is wider: the group reads the control itself, so the whole value travels.
TEST_CASE("a value wider than a slot's byte travels whole, so a color changed here is the color on every member") {
    Member m;
    {
        RecordingSync sync(*m.devices);
        sync.tick(*m.devices, m.saved, sizeof(m.saved));
        REQUIRE(m.scheduler.setControl("Lamp", "color", "{\"value\":16728096}") == Scheduler::SetControlResult::Ok);   // 0xFF4020
        sync.receive(*m.devices);
        REQUIRE(m.scheduler.setControl("Lamp", "color", "{\"value\":16716000}") == Scheduler::SetControlResult::Ok);   // 0xFF10E0: the top byte as it was
        sync.sent.clear();
        sync.receive(*m.devices);
        const auto values = sync.to(SharedControls::kValuesAddress);
        REQUIRE(values.size() == 1);
        CHECK(readValues(values[0]).param == "Lamp.color");
        CHECK(readValues(values[0]).value == 16716000);
        sync.close();
    }
}

// Several values changed in one pass, a script's or a preset's on the same effects, go as the group's values in one datagram, where WiFi drops a burst of them.
TEST_CASE("two values changed in one pass go out in one datagram") {
    Member m;
    {
        RecordingSync sync(*m.devices);
        sync.tick(*m.devices, m.saved, sizeof(m.saved));
        sync.sent.clear();
        REQUIRE(m.scheduler.setControl("Lamp", "speed", "{\"value\":9}") == Scheduler::SetControlResult::Ok);
        REQUIRE(m.scheduler.setControl("Lamp", "brightness", "{\"value\":55}") == Scheduler::SetControlResult::Ok);
        sync.receive(*m.devices);
        const auto values = sync.to(SharedControls::kValuesAddress);
        REQUIRE(values.size() == 1);
        osc::Reader r(values[0].data(), values[0].size(), SharedControls::kValuesAddress);
        r.str(); r.i32();
        int held = 0;
        while (r.more()) { r.str(); r.i32(); r.i64(); r.i32(); held++; }
        CHECK(held == 2);
        sync.close();
    }
}

TEST_CASE("a member applies a parameter by name though no slot of its own drives it") {
    Member m;
    {
        RecordingSync sync(*m.devices);
        const auto p = valuesMessage(m.id(), "Lamp.speed", 42, uint64_t{5000} << 16);
        sync.handle(*m.devices, p.data(), p.size());
        CHECK(m.lamp->speed == 42);
        sync.close();
    }
}

// The Effects card holds what every effect follows, the tempo and the density, so a group sets them as it sets the Drivers card's brightness and palette.
TEST_CASE("a member applies a value of the Effects card's own, as it does one of the Drivers card's") {
    Member m;
    Card* effects = Card::on(m);
    {
        RecordingSync sync(*m.devices);
        const auto p = valuesMessage(m.id(), "Effects.tempo", 96, uint64_t{5000} << 16);
        sync.handle(*m.devices, p.data(), p.size());
        CHECK(effects->tempo == 96);
        sync.close();
    }
}

// @covers rule:mooncore#messages-between-devices
TEST_CASE("a newer stamp wins and an older one loses, so a crossing repeat keeps the newer value and asks for a repeat") {
    Member m;
    {
        RecordingSync sync(*m.devices);
        const auto newer = valuesMessage(m.id(), "Lamp.speed", 50, uint64_t{6000} << 16);
        const auto older = valuesMessage(m.id(), "Lamp.speed", 20, uint64_t{5000} << 16);
        sync.handle(*m.devices, newer.data(), newer.size());
        for (int s = 0; s < 60; s++) m.group->tick20ms();   // the shared values' interval grows past a second
        (void)m.group->sharedDue();
        sync.handle(*m.devices, older.data(), older.size());
        CHECK(m.lamp->speed == 50);
        for (int s = 0; s < 50; s++) m.group->tick20ms();
        CHECK(m.group->sharedDue());   // this device holds newer: its interval went back to a second
        sync.close();
    }
}

// A changed value is one datagram, and WiFi drops some: the values are due again within 60 ms, inside the 100 ms the members wait to apply the change, and alone, so a member reads them with no wait for a definition.
TEST_CASE("a value changed here is due again within 60 ms, with no definition, so a member that missed its datagram takes it in time") {
    Member m;
    {
        RecordingSync sync(*m.devices);
        sync.tick(*m.devices, m.saved, sizeof(m.saved));
        for (int s = 0; s < 400; s++) m.group->tick20ms();   // the group at rest: its interval has grown to eight seconds
        for (int s = 0; s < 8; s++) m.group->tick1s();
        (void)m.group->sendDue();
        (void)m.group->sharedDue();
        m.group->tick20ms();
        CHECK_FALSE(m.group->sharedDue());   // a quiet tick at rest
        sync.sent.clear();
        REQUIRE(m.scheduler.setControl("Control", "fader1", "{\"value\":77}") == Scheduler::SetControlResult::Ok);
        sync.receive(*m.devices);
        REQUIRE(sync.to(SharedControls::kValuesAddress).size() == 1);   // the change itself, the datagram a member may miss
        bool again = false;
        for (int s = 0; s < 3; s++) { m.group->tick20ms(); again |= m.group->sharedDue(); }
        CHECK(again);                        // the values go again
        CHECK_FALSE(m.group->sendDue());     // the definition stays on its own timer
        sync.close();
    }
}

TEST_CASE("two writers' equal readings converge on the higher writer's value") {
    Member m;
    {
        RecordingSync sync(*m.devices);
        const auto low = valuesMessage(m.id(), "Lamp.speed", 30, uint64_t{5000} << 16, 3);
        const auto high = valuesMessage(m.id(), "Lamp.speed", 60, uint64_t{5000} << 16, 9);
        sync.handle(*m.devices, high.data(), high.size());
        sync.handle(*m.devices, low.data(), low.size());
        CHECK(m.lamp->speed == 60);
        sync.close();
    }
}

// @covers rule:mooncore#messages-between-devices
TEST_CASE("a member back from a restart takes the group's newer value, and a change the group made is not sent on") {
    Member m;
    {
        RecordingSync sync(*m.devices);
        sync.tick(*m.devices, m.saved, sizeof(m.saved));   // its saved brightness, 10, is seen and not sent
        sync.sent.clear();
        const auto p = valuesMessage(m.id(), "Lamp.brightness", 99, uint64_t{5000} << 16);
        sync.handle(*m.devices, p.data(), p.size());
        CHECK(m.lamp->brightness == 99);
        m.control->tick20ms();   // fader1 follows the brightness the group set
        sync.receive(*m.devices);   // the pass reads the new brightness as the group's
        CHECK(sync.to(SharedControls::kValuesAddress).empty());
        sync.close();
    }
}

namespace {
/// Tell `sync` a look was applied here, as the Control card tells its surfaces: document `doc`, coming in by `way`, live when a playlist stepped to it.
void applied(DeviceGroupSync& sync, const char* name, const std::string& doc, const LookTransition& way = {}, bool live = false) {
    const AppliedLook look{doc.c_str(), way, live};
    sync.presetApplied(name, &look);
}

/// A member and its group's sync for a look case, the markers loaded; chunks heard by index.
struct LookCase {
    Member m;
    RecordingSync sync{*m.devices};
    LookCase() { sync.tick(*m.devices, m.saved, sizeof(m.saved)); }
    ~LookCase() { sync.close(); }
    /// Hear chunks `indices` of `doc`, look `name` stamped `hlc`.
    void hear(const char* name, uint64_t hlc, const std::string& doc, std::initializer_list<uint32_t> indices) {
        for (uint32_t i : indices) { const auto c = lookChunk(m.id(), name, hlc, doc, i); sync.handle(*m.devices, c.data(), c.size()); }
    }
};

/// Read and apply what a member has: the 20 ms read, then the frame boundary, where a look whose time has come applies.
void settleLook(RecordingSync& sync, Member& m) {
    for (int i = 0; i < 3; i++) {
        sync.receive(*m.devices);
        sync.applyLooks();   // as Discovery's seat hands the boundary's call to its sync
        m.scheduler.preparePending();
    }
}
}  // namespace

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

TEST_CASE("a datagram naming a system module's control or a pin leaves it as it is") {
    Member m;
    {
        RecordingSync sync(*m.devices);
        const auto wifi = valuesMessage(m.id(), "WiFi.channel", 11, uint64_t{5000} << 16);
        const auto pin = valuesMessage(m.id(), "Lamp.pin", 13, uint64_t{5000} << 16);
        sync.handle(*m.devices, wifi.data(), wifi.size());
        sync.handle(*m.devices, pin.data(), pin.size());
        CHECK(m.radio->channel == 6);
        CHECK(m.lamp->pin == 4);
        sync.close();
    }
}

namespace {
/// A values message for group "g" carrying `count` values, Lamp.p0 onward, each stamped `hlc` plus its index.
std::vector<uint8_t> manyValues(int count, uint64_t hlc) {
    std::vector<uint8_t> p(4096);
    std::string tags = ",si";
    for (int i = 0; i < count; i++) tags += "sihi";
    osc::Writer w(p.data(), p.size(), SharedControls::kValuesAddress, tags.c_str());
    w.str("g");
    w.i32(0);
    for (int i = 0; i < count; i++) {
        char param[24];
        std::snprintf(param, sizeof(param), "Lamp.p%d", i);
        w.str(param);
        w.i32(static_cast<uint32_t>(i));
        w.i64(hlc + static_cast<uint64_t>(i));
        w.i32(7);
    }
    p.resize(w.size());
    return p;
}
/// Merge `p` into `shared` as group "g"; whether the sender's digest agrees afterwards.
bool merge(SharedControls& shared, const std::vector<uint8_t>& p) {
    osc::Reader r(p.data(), p.size(), SharedControls::kValuesAddress);
    r.str();
    return shared.mergeValues(r, SharedControls::keyOf("g"), nullptr);
}
}  // namespace

TEST_CASE("a message past the per-message bound merges only the bound") {
    Member m;
    SharedControls shared(*m.devices);
    merge(shared, manyValues(SharedControls::kPerMessage + 4, uint64_t{5000} << 16));
    CHECK(shared.valueCount() == SharedControls::kPerMessage);
}

TEST_CASE("a full group keeps its newest values, so two members holding the same newest set agree and stop asking for repeats") {
    Member m;
    SharedControls a(*m.devices), b(*m.devices);
    const uint64_t t0 = uint64_t{5000} << 16;
    // A holds the oldest full table, B the same values one newer: both end on B's newest set.
    for (int i = 0; i < SharedControls::kMaxPerGroup; i++) {
        char param[24];
        std::snprintf(param, sizeof(param), "Lamp.p%d", i);
        CHECK(a.setLocal(SharedControls::keyOf("g"), param, i, Stamp{t0 + i, 7}));
        std::snprintf(param, sizeof(param), "Lamp.p%d", i + 1);
        CHECK(b.setLocal(SharedControls::keyOf("g"), param, i + 1, Stamp{t0 + i + 1, 7}));
    }
    CHECK(a.note() == nullptr);
    uint8_t buf[1472];
    for (uint16_t from = 0; from < b.valueCount();) {   // B's repeat, message by message
        const size_t n = b.writeValues(buf, sizeof(buf), "g", from);
        osc::Reader r(buf, n, SharedControls::kValuesAddress);
        r.str();
        a.mergeValues(r, SharedControls::keyOf("g"), nullptr);
    }
    CHECK(a.digest(SharedControls::keyOf("g")) == b.digest(SharedControls::keyOf("g")));
    CHECK(a.note() == nullptr);   // a full group is the bound at work, the newest kept, with no complaint
    CHECK(a.holds("Lamp.p32", 32));   // the newest is held, so it stays out of the outgoing changes
    CHECK_FALSE(a.holds("Lamp.p0", 0));
}

TEST_CASE("each group keeps its own share of the table, so a device in two groups holds the same values as a member of one") {
    Member m;
    SharedControls both(*m.devices), one(*m.devices);
    const uint32_t g1 = SharedControls::keyOf("g1"), g2 = SharedControls::keyOf("g2");
    const uint64_t t0 = uint64_t{5000} << 16;
    for (int i = 0; i < SharedControls::kMaxPerGroup; i++) {
        char param[24];
        std::snprintf(param, sizeof(param), "Lamp.p%d", i);
        both.setLocal(g1, param, i, Stamp{t0 + i, 7});
        one.setLocal(g1, param, i, Stamp{t0 + i, 7});
    }
    for (int i = 0; i <= SharedControls::kMaxPerGroup; i++) {   // the second group fills and evicts within itself, later than every value of the first
        char param[24];
        std::snprintf(param, sizeof(param), "Lamp.q%d", i);
        both.setLocal(g2, param, i, Stamp{t0 + 1000 + i, 7});
    }
    CHECK(both.digest(g1) == one.digest(g1));
}

TEST_CASE("a group that leaves this device takes its values and look with it, so nine groups made and dropped leave room for a look") {
    Member m;
    {
        RecordingSync sync(*m.devices);
        sync.tick(*m.devices, m.saved, sizeof(m.saved));
        for (int i = 0; i < 9; i++) {
            platform::setTestNowMs(2000 + 1000 * i);   // each group its own moment
            auto* g = new DeviceGroup;
            m.devices->addChild(g);
            g->setName("Passing");
            g->setup();
            sync.tick(*m.devices, m.saved, sizeof(m.saved));
            const auto look = lookAdvert(g->groupId(), "warm", static_cast<uint64_t>(50000 + 1000 * i) << 16, 20, 1, 1);   // a look and a value of its own
            const auto value = valuesMessage(g->groupId(), "Lamp.speed", 5, static_cast<uint64_t>(50000 + 1000 * i) << 16);
            sync.handle(*m.devices, look.data(), look.size());
            sync.handle(*m.devices, value.data(), value.size());
            m.devices->removeChild(g);   // deleted here
            g->release();
            Scheduler::deleteTree(g);
            sync.tick(*m.devices, m.saved, sizeof(m.saved));
        }
        sync.sent.clear();
        applied(sync, "look", speedDoc());
        const auto looks = sync.to(SharedControls::kChunkAddress);
        REQUIRE(looks.size() == 1);   // the Stage group's look still has its place
        osc::Reader r(looks[0].data(), looks[0].size(), SharedControls::kChunkAddress);
        CHECK(std::string(r.str()) == m.id());
        CHECK(sync.sharedNote() == nullptr);
        sync.close();
    }
}

namespace {
/// Puts this process on a fleet clock `aheadUs` ahead of its own, for a case, and back to its own clock after.
struct OnFleetClock {
    explicit OnFleetClock(int64_t aheadUs = 0) { set(aheadUs); }
    void set(int64_t aheadUs) {
        ClockDiscipline d;
        d.steer(static_cast<int64_t>(platform::uptimeUs()), aheadUs);
        FleetTime::publish(d);
    }
    ~OnFleetClock() { FleetTime::reset(); }
};
}  // namespace

TEST_CASE("a change made here on the fleet clock goes out as a bundle applying 100 ms ahead; without the clock, plain") {
    Member m;
    {
        RecordingSync sync(*m.devices);
        sync.tick(*m.devices, m.saved, sizeof(m.saved));
        OnFleetClock fleet;
        sync.sent.clear();
        REQUIRE(m.scheduler.setControl("Control", "fader1", "{\"value\":77}") == Scheduler::SetControlResult::Ok);
        sync.receive(*m.devices);
        REQUIRE(sync.sent.size() == 1);
        uint64_t tag = 0;
        const uint8_t* inner = nullptr;
        size_t innerLen = 0;
        REQUIRE(osc::readBundle(sync.sent[0].data(), sync.sent[0].size(), tag, inner, innerLen));
        const int64_t lead = osc::usOfTimetag(tag) - FleetTime::nowUs();
        CHECK(lead <= DeviceGroupSync::kApplyLeadUs);   // virtual time: the uptime the fleet clock reads stands still,
        CHECK(lead >= DeviceGroupSync::kApplyLeadUs - 1);   // and a timetag's fraction rounds down by under a microsecond
        CHECK(readValues(std::vector<uint8_t>(inner, inner + innerLen)).value == 77);
        sync.close();
    }
}

TEST_CASE("a timed change waits for its moment on a member on the fleet clock; one stamped too far ahead, or reaching a member without the clock, applies on arrival") {
    Member m;
    {
        RecordingSync sync(*m.devices);
        sync.tick(*m.devices, m.saved, sizeof(m.saved));   // the markers loaded, so the 20 ms read runs
        const auto p = valuesMessage(m.id(), "Lamp.speed", 42, uint64_t{5000} << 16);
        uint8_t bundle[300];
        OnFleetClock fleet;
        const size_t n = osc::writeBundle(bundle, sizeof(bundle), osc::timetagOfUs(FleetTime::nowUs() + 500000), p.data(), p.size());   // half a second ahead
        sync.handle(*m.devices, bundle, n);
        sync.receive(*m.devices);
        CHECK(m.lamp->speed != 42);   // held
        fleet.set(2000000);           // the fleet clock moves past its moment
        sync.receive(*m.devices);
        CHECK(m.lamp->speed == 42);
        const auto far = valuesMessage(m.id(), "Lamp.speed", 44, uint64_t{5500} << 16);
        const size_t f = osc::writeBundle(bundle, sizeof(bundle), osc::timetagOfUs(FleetTime::nowUs() + 10000000), far.data(), far.size());   // past the furthest hold
        sync.handle(*m.devices, bundle, f);
        CHECK(m.lamp->speed == 44);
        FleetTime::reset();           // off the fleet clock: on arrival, whatever the timetag says
        const auto q = valuesMessage(m.id(), "Lamp.speed", 43, uint64_t{6000} << 16);
        const size_t k = osc::writeBundle(bundle, sizeof(bundle), osc::timetagOfUs(FleetTime::nowUs() + 10000000), q.data(), q.size());
        sync.handle(*m.devices, bundle, k);
        CHECK(m.lamp->speed == 43);
        sync.close();
    }
}

// The repeat inside the lead names the moment the change's first datagram named: a plain one would apply on arrival, ahead of the members still holding the first.
TEST_CASE("a change's first repeat is timed for the same moment as the change, so no member applies it early") {
    LookCase c;
    {
        OnFleetClock fleet;
        c.sync.sent.clear();
        REQUIRE(c.m.scheduler.setControl("Control", "fader1", "{\"value\":77}") == Scheduler::SetControlResult::Ok);
        c.sync.receive(*c.m.devices);
        REQUIRE(c.sync.sent.size() == 1);
        for (int s = 0; s < 3 && c.sync.sent.size() < 2; s++) {
            platform::setTestNowMs(1000 + 20u * (s + 1));   // time passes, so a repeat timed from its own moment would carry a later tag
            c.m.group->tick20ms();
            c.sync.receive(*c.m.devices);
        }
        REQUIRE(c.sync.sent.size() == 2);   // again within 60 ms
        uint64_t tag[2] = {};
        for (int i = 0; i < 2; i++) {
            const uint8_t* inner = nullptr;
            size_t innerLen = 0;
            REQUIRE(osc::readBundle(c.sync.sent[i].data(), c.sync.sent[i].size(), tag[i], inner, innerLen));
            CHECK(readValues(std::vector<uint8_t>(inner, inner + innerLen)).param == "Lamp.brightness");
        }
        CHECK(tag[1] == tag[0]);
    }
}

// A preset brings its values as a whole, so none of them is a change made by hand: a preset past the effects stays on this device, and a look goes out as its document.
TEST_CASE("a preset applied here sends none of the values it brings, and the next change by hand is shared") {
    LookCase c;
    {
        c.sync.receive(*c.m.devices);
        c.sync.sent.clear();
        c.m.lamp->speed = 44;                   // what the preset set
        c.sync.presetApplied("drivers", nullptr);   // as the Control card tells its surfaces of a preset that is no look
        c.sync.receive(*c.m.devices);
        CHECK(c.sync.sent.empty());
        REQUIRE(c.m.scheduler.setControl("Lamp", "speed", "{\"value\":9}") == Scheduler::SetControlResult::Ok);
        c.sync.receive(*c.m.devices);
        const auto values = c.sync.to(SharedControls::kValuesAddress);
        REQUIRE(values.size() == 1);
        CHECK(readValues(values[0]).value == 9);
    }
}

// The show is shared, and a board's own facts stay: an expert control tunes one board, and a readonly one is what it measured.
TEST_CASE("an expert control and a readonly one stay on their board, changed here or named by a member") {
    LookCase c;
    {
        c.sync.receive(*c.m.devices);
        c.sync.sent.clear();
        c.m.lamp->trim = 5;
        c.m.lamp->meter = 7;
        c.sync.receive(*c.m.devices);
        CHECK(c.sync.to(SharedControls::kValuesAddress).empty());
        for (const char* param : {"Lamp.trim", "Lamp.meter"}) {
            const auto v = valuesMessage(c.m.id(), param, 99, uint64_t{5000} << 16);
            c.sync.handle(*c.m.devices, v.data(), v.size());
        }
        CHECK(c.m.lamp->trim == 5);
        CHECK(c.m.lamp->meter == 7);
    }
}

// The readings are kept in tree order, so a module that left shifts the ones after it: a control met where another was is read as it stands.
TEST_CASE("a module removed between two passes sends none of the controls that moved up, and a change after it is shared") {
    LookCase c;
    {
        auto* spot = new Lamp;
        spot->setName("Spot");
        c.m.lamp->addChild(spot);
        spot->setup();
        spot->brightness = 200;
        c.sync.receive(*c.m.devices);
        c.m.lamp->removeChild(spot);
        spot->release();
        Scheduler::deleteTree(spot);
        c.sync.sent.clear();
        c.sync.receive(*c.m.devices);
        CHECK(c.sync.sent.empty());   // Lamp's values sit where Spot's were, and are no change
        REQUIRE(c.m.scheduler.setControl("Lamp", "speed", "{\"value\":9}") == Scheduler::SetControlResult::Ok);
        c.sync.receive(*c.m.devices);
        REQUIRE(c.sync.to(SharedControls::kValuesAddress).size() == 1);
    }
}

// A look carries every value of its moment. The group's older values go with it, or a change back to one of them would read as the group's own and stay on this device.
TEST_CASE("a look drops the values written before it, so a change back to one of them is shared again") {
    LookCase c;
    {
        const auto on = valuesMessage(c.m.id(), "Lamp.on", 1, uint64_t{2000} << 16);
        c.sync.handle(*c.m.devices, on.data(), on.size());
        c.sync.receive(*c.m.devices);
        REQUIRE(c.m.lamp->on);
        c.m.lamp->on = false;                    // the look turns it off, here and on every member
        applied(c.sync, "sunset", speedDoc());
        c.sync.receive(*c.m.devices);
        c.sync.sent.clear();
        REQUIRE(c.m.scheduler.setControl("Lamp", "on", "{\"value\":true}") == Scheduler::SetControlResult::Ok);
        c.sync.receive(*c.m.devices);
        const auto values = c.sync.to(SharedControls::kValuesAddress);
        REQUIRE(values.size() == 1);
        CHECK(readValues(values[0]).param == "Lamp.on");
    }
}

// A member back from a restart hears the values before the look's chunks: the look lands last and would set a newer value back, so that value goes on top again.
TEST_CASE("a value written after the group's look goes on top once the look lands, and a late copy of one written before it is left out") {
    LookCase c;
    {
        const uint64_t lookAt = uint64_t{5000} << 16;
        const auto newer = valuesMessage(c.m.id(), "Lamp.speed", 200, lookAt + 65536);
        const auto older = valuesMessage(c.m.id(), "Lamp.brightness", 99, lookAt - 65536);
        c.sync.handle(*c.m.devices, newer.data(), newer.size());
        c.sync.handle(*c.m.devices, older.data(), older.size());
        CHECK(c.m.lamp->speed == 200);
        CHECK(c.m.lamp->brightness == 99);
        const auto chunk = lookChunk(c.m.id(), "warm", lookAt, speedDoc(), 0);   // sets the speed to 33
        c.sync.handle(*c.m.devices, chunk.data(), chunk.size());
        c.sync.receive(*c.m.devices);
        c.sync.applyLooks();                               // the frame boundary, where the look lands and the newer value goes on top again
        CHECK(c.m.lamp->speed == 200);
        c.sync.sent.clear();
        c.sync.receive(*c.m.devices);
        CHECK(c.sync.to(SharedControls::kValuesAddress).empty());   // what the look and the group set is no change made here
        c.m.lamp->brightness = 10;
        c.sync.handle(*c.m.devices, older.data(), older.size());
        CHECK(c.m.lamp->brightness == 10);
    }
}

// The whole path on the module that owns it: the frame boundary tells Discovery the look is on the tree, and Discovery's sync puts the newer value back.
TEST_CASE("Discovery hears of a group's look landing at the frame boundary, so a value written after the look ends on top") {
    Member m;
    auto* discovery = new DevicesModule;
    discovery->setName("Discovery");
    m.devices->addChild(discovery);
    discovery->setup();
    discovery->prepare();   // takes Discovery's seat, as the scheduler does at boot
    discovery->tick1s();    // loads the markers and reads the groups held
    const uint64_t lookAt = uint64_t{5000} << 16;
    const auto newer = valuesMessage(m.id(), "Lamp.speed", 200, lookAt + 65536);
    discovery->groupSync().handle(*m.devices, newer.data(), newer.size());
    REQUIRE(m.lamp->speed == 200);
    const auto chunk = lookChunk(m.id(), "warm", lookAt, speedDoc(), 0);   // sets the speed to 33
    discovery->groupSync().handle(*m.devices, chunk.data(), chunk.size());
    discovery->tick20ms();           // the look is whole: the frame boundary is asked for it
    m.scheduler.preparePending();    // where Discovery's sync applies it
    CHECK(m.lamp->speed == 200);
}

// A playlist on one member steps the whole group: the step's look goes out with the transition drawn here and marked live, so every member fades the same way and none wears its flash.
TEST_CASE("a live step applied here goes out as a look carrying its transition and that it is live") {
    LookCase c;
    c.sync.sent.clear();
    applied(c.sync, "step", speedDoc(), LookTransition{Transition::Wipe, 3000, 90, true}, true);
    const auto chunks = c.sync.to(SharedControls::kChunkAddress);
    REQUIRE(chunks.size() == 1);
    osc::Reader r(chunks[0].data(), chunks[0].size(), SharedControls::kChunkAddress);
    r.str(); r.str(); r.i64(); r.i32(); r.i32(); r.i32();   // the group, the name, the stamp, the size and the digest
    CHECK(r.i32() == 3000);
    const uint32_t how = r.i32();
    CHECK((how & 0xFF) == static_cast<uint32_t>(Transition::Wipe));
    CHECK((how >> 16) == 90);
    CHECK((how & (1u << 8)) != 0);   // the side: in
    CHECK((how & (1u << 9)) != 0);   // live
}

// The receiving side of that step: the member's look player is asked for the same fade, the look applies, and since it is live nothing is marked for saving. A style no maker sends is a cut.
TEST_CASE("a member applies a group's live look by the transition it carries and leaves it unsaved") {
    static int saves = 0;
    saves = 0;
    look_test::LookRecorder rec;
    LookCase c;
    const uint32_t wipeIn90Live = static_cast<uint32_t>(Transition::Wipe) | (1u << 8) | (1u << 9) | (90u << 16);
    {
        c.m.lamp->clearDirty();
        mm::DirtyHookGuard hook([]() MM_NONBLOCKING { saves++; });
        const auto chunk = lookChunk(c.m.id(), "step", uint64_t{5000} << 16, speedDoc(), 0, 0, Way{3000, wipeIn90Live});
        c.sync.handle(*c.m.devices, chunk.data(), chunk.size());
        settleLook(c.sync, c.m);
        CHECK(c.m.lamp->speed == 33);
        REQUIRE(rec.asked.size() == 1);
        CHECK(rec.asked[0].style == Transition::Wipe);
        CHECK(rec.asked[0].fadeMs == 3000);
        CHECK(rec.asked[0].angle == 90);
        CHECK(rec.asked[0].in);
        CHECK(saves == 0);
        CHECK_FALSE(c.m.lamp->dirty());
    }
    const uint32_t random = static_cast<uint32_t>(Transition::Random);
    const auto undrawn = lookChunk(c.m.id(), "next", uint64_t{6000} << 16, speedDoc(), 0, 0, Way{3000, random});
    c.sync.handle(*c.m.devices, undrawn.data(), undrawn.size());
    settleLook(c.sync, c.m);
    CHECK(rec.asked.size() == 1);   // an undrawn style comes in by a cut, which asks for no fade
}

// A preset leaves the tempo out, so a look says no word on it: the group's tempo stays the group's through a look, on a member that held it and on one that missed it.
TEST_CASE("a look leaves the group's tempo standing, so a member that missed it takes it after the look") {
    const uint64_t lookAt = uint64_t{5000} << 16;
    const auto tempoOf = [](const char* id) { return valuesMessage(id, "Effects.tempo", 96, (uint64_t{5000} << 16) - 65536); };
    {
        LookCase held;                                   // heard the tempo, then the look
        Card* effects = Card::on(held.m);
        const auto tempo = tempoOf(held.m.id());
        held.sync.handle(*held.m.devices, tempo.data(), tempo.size());
        REQUIRE(effects->tempo == 96);
        held.hear("warm", lookAt, speedDoc(), {0});
        effects->tempo = 10;                             // whatever moved it meanwhile
        held.sync.receive(*held.m.devices);
        held.sync.applyLooks();                          // the look lands, and the group's values go on top
        CHECK(effects->tempo == 96);
    }
    {
        LookCase missed;                                 // the look first, the tempo's repeat after it
        Card* effects = Card::on(missed.m);
        missed.hear("warm", lookAt, speedDoc(), {0});
        settleLook(missed.sync, missed.m);
        REQUIRE(missed.m.lamp->speed == 33);
        const auto tempo = tempoOf(missed.m.id());
        missed.sync.handle(*missed.m.devices, tempo.data(), tempo.size());
        CHECK(effects->tempo == 96);
    }
}

// A look replaces the tree under Effects and leaves the cards as they are, so a card's control changed a moment before the look is still a change to share.
TEST_CASE("a card's control changed a moment before a look is applied here still goes out, and what the look brought stays unsent") {
    LookCase c;
    Card* effects = Card::on(c.m);
    c.sync.receive(*c.m.devices);                        // every control read as it stands
    c.sync.sent.clear();
    effects->tempo = 96;                                 // by hand, inside the 20 ms before the next read
    c.m.lamp->speed = 33;                                // what the look set
    applied(c.sync, "sunset", speedDoc());
    c.sync.receive(*c.m.devices);
    const auto values = c.sync.to(SharedControls::kValuesAddress);
    REQUIRE(values.size() == 1);
    CHECK(readValues(values[0]).param == "Effects.tempo");
    CHECK(readValues(values[0]).value == 96);
}
