#pragma once

/// Helpers the shared-controls tests share: a member with a lamp in the group it made, the sync with its datagrams recorded, and the messages a group sends, built and read back.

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

namespace shared_controls_rig {

/// Restores the real clock when a test ends.
struct ClockGuard { ~ClockGuard() { mm::platform::setTestNowMs(0); } };

/// An effect with what a slot drives: a brightness, a speed no slot drives, a switch, and a pin no group may set.
struct Lamp : mm::MoonModule {
    uint8_t brightness = 10;   ///< what fader1 drives
    uint8_t speed = 1;         ///< a value no slot drives
    bool on = false;           ///< a switch
    int8_t pin = 4;            ///< a pin: this board's wiring, no group's
    int32_t color = 0;         ///< a value wider than a slot's byte
    uint8_t trim = 0;    ///< an expert control: this board's tuning
    uint8_t meter = 0;   ///< a readonly control: what the board measured
    /// An effect, so an effects preset may set it.
    mm::ModuleRole role() const MM_NONBLOCKING override { return mm::ModuleRole::Effect; }
    /// The controls a group shares, beside the pin, the expert and the readonly one it leaves alone.
    void defineControls() override {
        mm::MoonModule::defineControls();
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
struct Radio : mm::MoonModule {
    uint8_t channel = 6;   ///< a network setting no group sets
    /// The channel as its one control.
    void defineControls() override {
        mm::MoonModule::defineControls();
        controls_.addControl("channel", channel);
    }
};

/// The Effects card as a group meets it: the tempo every effect follows, its own and no preset's.
struct Card : mm::MoonModule {
    uint8_t tempo = 60;   ///< the card's own control
    /// The tempo as its one control.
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
struct RecordingSync : mm::DeviceGroupSync {
    using mm::DeviceGroupSync::DeviceGroupSync;
    std::vector<std::vector<uint8_t>> sent;   ///< every datagram the sync asked to send, in order
    /// The datagrams sent to `address`.
    std::vector<std::vector<uint8_t>> to(const char* address) const {
        std::vector<std::vector<uint8_t>> out;
        for (const auto& p : sent) if (mm::osc::Reader(p.data(), p.size(), address).ok()) out.push_back(p);
        return out;
    }
protected:
    /// Keep the datagram in `sent`.
    void transmit(const uint8_t* data, size_t len) override { sent.emplace_back(data, data + len); }
};

/// A values message for group `id`: one parameter, its value and stamp, and the sender's digest, which a test leaves unequal.
inline std::vector<uint8_t> valuesMessage(const char* id, const char* param, int32_t value, uint64_t hlc, uint32_t writer = 7) {
    std::vector<uint8_t> p(256);
    mm::osc::Writer w(p.data(), p.size(), mm::SharedControls::kValuesAddress, ",sisihi");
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
inline std::vector<uint8_t> lookAdvert(const char* id, const char* name, uint64_t hlc, uint32_t size, uint32_t digest, uint32_t have) {
    std::vector<uint8_t> p(256);
    mm::osc::Writer w(p.data(), p.size(), mm::SharedControls::kLookAddress, ",sshiiiiii");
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
inline std::vector<uint8_t> lookChunk(const char* id, const char* name, uint64_t hlc, const std::string& doc, uint32_t index, uint32_t digest = 0, Way way = {}) {
    std::vector<uint8_t> p(2048);
    mm::osc::Writer w(p.data(), p.size(), mm::SharedControls::kChunkAddress, ",sshiiiiihib");
    w.str(id);
    w.str(name);
    w.i64(hlc);
    w.i32(7);
    w.i32(static_cast<uint32_t>(doc.size()));
    w.i32(digest ? digest : mm::fnv1a(doc.data(), doc.size()));
    w.i32(way.fadeMs);
    w.i32(way.how);
    w.i64(0);
    w.i32(index);
    const size_t offset = size_t{index} * mm::SharedControls::kChunkBytes;
    w.blob(reinterpret_cast<const uint8_t*>(doc.data()) + offset, std::min<size_t>(mm::SharedControls::kChunkBytes, doc.size() - offset));
    p.resize(w.size());
    return p;
}

/// A request for the chunks in `missing` of the look stamped `hlc`, group `id`.
inline std::vector<uint8_t> lookNeed(const char* id, uint64_t hlc, uint32_t missing) {
    std::vector<uint8_t> p(128);
    mm::osc::Writer w(p.data(), p.size(), mm::SharedControls::kNeedAddress, ",shii");
    w.str(id);
    w.i64(hlc);
    w.i32(7);
    w.i32(missing);
    p.resize(w.size());
    return p;
}

/// A preset document setting the lamp's speed to 33, padded with spaces to `size` bytes: JSON whitespace, so it applies at any size.
inline std::string speedDoc(size_t size = 0) {
    std::string doc = R"({"Lamp":{"speed":33}})";
    if (doc.size() < size) doc.insert(1, size - doc.size(), ' ');
    return doc;
}

/// A device in the group "Stage" it made, a Lamp, and the Control module with fader1 driving the lamp's brightness.
struct Member {
    ClockGuard clock;                                     ///< the real clock back when the test ends
    mm::Scheduler scheduler;                              ///< the device's tree
    mm::Devices* devices = new mm::Devices;               ///< the container the group sits in
    mm::DeviceGroup* group = new mm::DeviceGroup;         ///< the group "Stage"
    mm::ControlModule* control = new mm::ControlModule;   ///< the card whose fader1 drives the lamp's brightness
    Lamp* lamp = new Lamp;                                ///< the effect a group's values land on
    Radio* radio = new Radio;                             ///< the system module a group leaves alone
    char saved[256] = "";                                 ///< what the sync asks the device to save
    /// Build the tree at clock 1000, make the group and bind fader1.
    Member() {
        mm::platform::setTestNowMs(1000);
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
        REQUIRE(scheduler.setControl("Control", "fader1Target", "{\"value\":\"Lamp.brightness\"}") == mm::Scheduler::SetControlResult::Ok);
    }
    /// Release the tree's modules.
    ~Member() { scheduler.release(); }
    /// The group's id, as its datagrams carry it.
    const char* id() const { return group->groupId(); }
};

/// A values message's one parameter, value and stamp.
struct Read {
    std::string id;      ///< the group's id
    std::string param;   ///< the parameter's name
    int32_t value = 0;   ///< its value
    mm::Stamp stamp{};       ///< its stamp
};
/// Read values message `p` back.
inline Read readValues(const std::vector<uint8_t>& p) {
    mm::osc::Reader r(p.data(), p.size(), mm::SharedControls::kValuesAddress);
    Read out;
    out.id = r.str();
    r.i32();
    out.param = r.str();
    out.value = static_cast<int32_t>(r.i32());
    out.stamp = mm::Stamp{r.i64(), r.i32()};
    return out;
}

/// Tell `sync` a look was applied here, as the Control card tells its surfaces: document `doc`, coming in by `way`, live when a playlist stepped to it.
inline void applied(mm::DeviceGroupSync& sync, const char* name, const std::string& doc, const mm::LookTransition& way = {}, bool live = false) {
    const mm::AppliedLook look{doc.c_str(), way, live};
    sync.presetApplied(name, &look);
}

/// A member and its group's sync for a look case, the markers loaded; chunks heard by index.
struct LookCase {
    Member m;                         ///< the member
    RecordingSync sync{*m.devices};   ///< its group's sync, recorded
    /// Load the sync's markers.
    LookCase() { sync.tick(*m.devices, m.saved, sizeof(m.saved)); }
    /// Close the sync.
    ~LookCase() { sync.close(); }
    /// Hear chunks `indices` of `doc`, look `name` stamped `hlc`.
    void hear(const char* name, uint64_t hlc, const std::string& doc, std::initializer_list<uint32_t> indices) {
        for (uint32_t i : indices) { const auto c = lookChunk(m.id(), name, hlc, doc, i); sync.handle(*m.devices, c.data(), c.size()); }
    }
};

/// Read and apply what a member has: the 20 ms read, then the frame boundary, where a look whose time has come applies.
inline void settleLook(RecordingSync& sync, Member& m) {
    for (int i = 0; i < 3; i++) {
        sync.receive(*m.devices);
        sync.applyLooks();   // as Discovery's seat hands the boundary's call to its sync
        m.scheduler.preparePending();
    }
}

}  // namespace shared_controls_rig
