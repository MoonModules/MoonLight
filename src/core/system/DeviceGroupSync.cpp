/// The device groups on the network: definitions and shared controls sent when Trickle says, merged on arrival, a group created or dropped as its members change, and deletions kept.
#include "core/system/DeviceGroupSync.h"

#include "core/util/ClockSync.h"   // FleetTime: when a timed change applies

#include "core/module/Scheduler.h"
#include "core/module/StateDocument.h"   // applyStateDocument: a group created, renamed or dropped as the API does it
#include "core/system/Devices.h"           // the fleet's clock, which stamps a deletion and a shared change
#include "core/services/OscPacket.h"
#include "core/system/ControlModule.h"     // the surface a look applied there is heard through
#include "core/system/DeviceGroup.h"
#include "core/system/DevicesModule.h"   // Discovery's seat, which a look landing at a frame boundary reaches this sync through
#include "core/util/JsonSink.h"
#include "core/util/Mdns.h"   // parseMac: a member's place names it by MAC
#include "core/util/fnv.h"
#include "core/util/format.h"
#include "platform/platform_clock.h"   // millis
#include "platform/platform_heap.h"   // alloc, free
#include "platform/platform_system.h"   // getMacAddress

#include <cinttypes>
#include <cstdio>
#include <cstring>

namespace mm {

namespace {
/// Call `fn(group)` for each group held under `devices`.
template <class Fn>
void forEachGroup(MoonModule& devices, Fn&& fn) {
    for (uint8_t c = 0; c < devices.childCount(); c++)
        if (MoonModule* m = devices.child(c); m->role() == ModuleRole::DeviceGroup) fn(*static_cast<DeviceGroup*>(m));
}

/// The frame boundary's call for the looks whose time has come. Through Discovery's seat rather than a pointer to the sync, since the boundary may come after the sync is gone.
void applyLooksAtBoundary(MoonModule&) {
    if (DevicesModule* discovery = DevicesModule::active()) discovery->groupSync().applyLooks();
}
}  // namespace

void DeviceGroupSync::tick(MoonModule& devices, char* saved, size_t savedCap) {
    devices_ = &devices;
    if (!loaded_) loaded_ = loadTombs(saved);
    if (!loaded_) return;   // memory refused the saved markers: a merge waits until they hold, tried again next second
    ensureOpen();
    readAll(devices);
    attach();
    shareChanges();   // the first pass reads what this device holds, so a member back from a restart takes the group's values
    if (open_) {
        sendDue(devices);
        for (uint8_t i = 0; i < tombCount_; i++) if (tombs_[i].sendsLeft) { sendDeletion(tombs_[i]); tombs_[i].sendsLeft--; }
    }
    sendPlace(devices);
    deriveWall(devices);
    if (tombsChanged_) {
        saveTombs(saved, savedCap);
        tombsChanged_ = false;
        owner_.markDirty();   // the markers are Discovery's saved text, written here rather than through the API
    }
}

void DeviceGroupSync::readAll(MoonModule& devices) {
    noticeDeleted(devices);   // before what arrived, so a copy of a group deleted here since the last second meets its marker
    if (pendingLen_) handle(devices, pending_.data(), pendingLen_);   // the definition or deletion the 20 ms read set aside
    pendingLen_ = 0;
    for (int n = 0; open_ && n < 16; n++) {   // a bounded drain, as Discovery's
        const int len = sock_.recvFrom(buf_.data(), buf_.count());
        if (len <= 0) break;
        handle(devices, buf_.data(), static_cast<size_t>(len));
    }
    holdGroups(devices);   // after what arrived, so a group created by it is held, and noticed when deleted here
}

void DeviceGroupSync::receive(MoonModule& devices) {
    if (!loaded_) return;   // the markers first, so a copy of a deleted group meets its marker
    devices_ = &devices;
    // Shared values, look chunks and places apply now; a definition or deletion, which may create or remove a module, waits for the once-a-second tick, and the read stops until it has.
    applyDue(devices);
    for (int n = 0; open_ && !pendingLen_ && n < 16; n++) {
        const int len = sock_.recvFrom(buf_.data(), buf_.count());
        if (len <= 0) break;
        if (takeNow(devices, buf_.data(), static_cast<size_t>(len))) continue;
        std::memcpy(pending_.data(), buf_.data(), static_cast<size_t>(len));
        pendingLen_ = static_cast<size_t>(len);
    }
    // A look whose time has come applies at the frame boundary, where its transition may move layers and the tree may be rebuilt.
    if (shared_.lookDue(FleetTime::nowUs(), FleetTime::synced(), kMaxHoldUs))
        if (Scheduler* s = Scheduler::instance()) s->callAtFrameBoundary(owner_, &applyLooksAtBoundary);
    sendLookChunks(devices);
    shareChanges();   // after what arrived applied, so a value a group set is seen as the group's
    repeatShared(devices);
}

void DeviceGroupSync::repeatShared(MoonModule& devices) {
    forEachGroup(devices, [&](DeviceGroup& g) {
        if (!g.sharedDue()) return;
        // Inside the lead the one changed value goes again for the same moment, so a member that hears both still switches with the others; after it, the group's values as state to converge on.
        if (timedAtUs_ > FleetTime::nowUs()) sendOne(g.groupId());
        else sendShared(g);   // buf_ is free here: a datagram set aside was copied out of it
    });
}


bool DeviceGroupSync::ensureOpen() {
    if (open_) return true;
    if (!buf_.resize(kDatagram) || !pending_.resize(kDatagram) || !held_.resize(kHeld) || !sock_.open()) return false;
    if (!sock_.bind(kPort)) { sock_.close(); return false; }
    sock_.joinMulticast(kGroup);   // best-effort: a network that drops multicast still carries what each device sends itself
    open_ = true;
    return true;
}

void DeviceGroupSync::close() {
    if (ControlModule* c = attached_ ? ControlModule::active() : nullptr) c->removeSurface(this);
    attached_ = false;
    shared_.clear();
    if (open_) sock_.close();
    open_ = false;
    buf_.resize(0);
    out_.resize(0);
    pending_.resize(0);
    pendingLen_ = 0;
    held_.resize(0);
    heldCount_ = 0;
    stateCount_ = 0;
    timedAtUs_ = 0;
    seenCount_ = 0;      // release frees the held ids and the markers with the buffers,
    tombCount_ = 0;
    placeCount_ = 0;
    sentPlace_ = {};
    loaded_ = false;     // and the next tick reloads the markers from the saved text
}

void DeviceGroupSync::handle(MoonModule& devices, const uint8_t* pkt, size_t len) {
    // One message, one handler: an answer sent from the definition's handler reuses the receive buffer.
    if (!handleDefinition(devices, pkt, len) && !receiveShared(devices, pkt, len) && !handlePlace(devices, pkt, len))
        handleDeletion(devices, pkt, len);
}

// ---- A wall of several devices: each placed member's rectangle, and the bounding box they make --------------

bool DeviceGroupSync::isMember(MoonModule& devices, const uint8_t mac[6]) {
    for (uint8_t c = 0; c < devices.childCount(); c++) {
        MoonModule* m = devices.child(c);
        if (m->role() == ModuleRole::DeviceGroup && static_cast<DeviceGroup*>(m)->hasMember(mac)) return true;
    }
    return false;
}

bool DeviceGroupSync::takeNow(MoonModule& devices, const uint8_t* pkt, size_t len) {
    return receiveShared(devices, pkt, len) || handlePlace(devices, pkt, len);
}

bool DeviceGroupSync::handlePlace(MoonModule& devices, const uint8_t* pkt, size_t len) {
    osc::Reader r(pkt, len, kPlaceAddress);
    if (!r.ok()) return false;
    const char* hex = r.str();
    WallPlace p;
    p.x = static_cast<int16_t>(r.i32());
    p.y = static_cast<int16_t>(r.i32());
    p.z = static_cast<int16_t>(r.i32());
    p.w = static_cast<uint16_t>(r.i32());
    p.h = static_cast<uint16_t>(r.i32());
    p.d = static_cast<uint16_t>(r.i32());
    uint8_t mac[6], self[6];
    platform::getMacAddress(self);
    // Only another member's place is kept, so a stranger's cannot grow the table or the wall, and this device's own echo takes no slot.
    if (r.ok() && hex && mdns::parseMac(hex, mac) && std::memcmp(mac, self, 6) != 0 && isMember(devices, mac)) storePlace(mac, p);
    return true;
}

void DeviceGroupSync::storePlace(const uint8_t mac[6], const WallPlace& p) {
    int at = -1;
    for (uint8_t i = 0; i < placeCount_; i++) if (std::memcmp(places_[i].mac, mac, 6) == 0) at = i;
    if (!p.placed()) {   // the member left the wall
        if (at >= 0) places_[at] = places_[--placeCount_];
        return;
    }
    if (at < 0) {
        if (placeCount_ >= kMaxPlaces || !places_.ensure(placeCount_ + 1u)) return;   // full: the wall holds the places it has
        at = placeCount_++;
        std::memcpy(places_[at].mac, mac, 6);
    }
    places_[at].place = p;
    places_[at].atMs = platform::millis();
}

void DeviceGroupSync::sendPlace(MoonModule& devices) {
    if (!devices.acceptsRole(ModuleRole::DeviceGroup)) return;
    const WallPlace mine = static_cast<Devices&>(devices).place();
    placeTicks_++;
    const bool changed = !(mine == sentPlace_);
    if (!changed && (!mine.placed() || placeTicks_ < kPlaceEverySec)) return;
    uint8_t mac[6];
    platform::getMacAddress(mac);
    char hex[13];
    mm::formatTo(hex, sizeof(hex), "%02x%02x%02x%02x%02x%02x", mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
    uint8_t msg[96];   // its own: the address, the type tags, the MAC and six numbers, 84 bytes padded as OSC pads them
    osc::Writer w(msg, sizeof(msg), kPlaceAddress, ",siiiiii");
    w.str(hex);
    w.i32(static_cast<uint32_t>(static_cast<int32_t>(mine.x)));
    w.i32(static_cast<uint32_t>(static_cast<int32_t>(mine.y)));
    w.i32(static_cast<uint32_t>(static_cast<int32_t>(mine.z)));
    w.i32(mine.w);
    w.i32(mine.h);
    w.i32(mine.d);
    send(msg, w.size());   // an unplaced one too, once, so the members drop this device from their walls
    sentPlace_ = mine;
    placeTicks_ = 0;
}

void DeviceGroupSync::deriveWall(MoonModule& devices) {
    if (!devices.acceptsRole(ModuleRole::DeviceGroup)) return;
    auto& d = static_cast<Devices&>(devices);
    const uint32_t now = platform::millis();
    for (uint8_t i = 0; i < placeCount_;) {   // a member unheard past the hold, or removed from every group held here, leaves the wall
        if (now - places_[i].atMs > kPlaceHoldMs || !isMember(devices, places_[i].mac)) places_[i] = places_[--placeCount_];
        else i++;
    }
    WallPlace wall = d.place();
    if (wall.placed())
        for (uint8_t i = 0; i < placeCount_; i++) wall = wall.united(places_[i].place);
    d.setWall(wall);
}

bool DeviceGroupSync::receiveShared(MoonModule& devices, const uint8_t* pkt, size_t len) {
    uint64_t tag = 0;
    const uint8_t* msg = nullptr;
    size_t msgLen = 0;
    if (!osc::readBundle(pkt, len, tag, msg, msgLen)) return handleShared(devices, pkt, len);
    const int64_t at = osc::usOfTimetag(tag);
    // Held only on the fleet clock and only while there is room: otherwise now, as before the clock existed.
    const int64_t now = FleetTime::nowUs();
    if (FleetTime::synced() && at > now && at - now <= kMaxHoldUs && heldCount_ < held_.count() && msgLen <= sizeof(Held::msg)) {
        Held& h = held_[heldCount_++];
        h.atUs = at;
        h.len = static_cast<uint16_t>(msgLen);
        std::memcpy(h.msg, msg, msgLen);
        return true;
    }
    handleShared(devices, msg, msgLen);
    return true;   // a bundle is a timed shared change, handled or not
}

void DeviceGroupSync::applyDue(MoonModule& devices) {
    if (!heldCount_) return;
    const int64_t now = FleetTime::nowUs();
    for (uint8_t i = 0; i < heldCount_;) {
        if (held_[i].atUs > now) { i++; continue; }
        Held due = held_[i];
        held_[i] = held_[--heldCount_];   // the order among changes of one moment is their stamps', which the merge reads
        handleShared(devices, due.msg, due.len);
    }
}

void DeviceGroupSync::sendOne(const char* groupId) {
    uint8_t msg[160];   // one value fits, and the bundle is built around it
    uint16_t from = 0;
    sendTimed(msg, shared_.writeValues(msg, sizeof(msg), groupId, from, timedParam_), timedAtUs_);
}

void DeviceGroupSync::sendTimed(const uint8_t* data, size_t len, int64_t atUs) {
    if (!len) return;
    if (!atUs) { send(data, len); return; }   // off the fleet clock: plain, applied on arrival
    uint8_t bundle[192];
    const size_t n = osc::writeBundle(bundle, sizeof(bundle), osc::timetagOfUs(atUs), data, len);
    if (n) send(bundle, n);
    else send(data, len);   // too long for a timed change: plain, applied on arrival
}

bool DeviceGroupSync::handleShared(MoonModule& devices, const uint8_t* pkt, size_t len) {
    for (uint8_t kind = 0; kind < SharedControls::kKinds; kind++) {
        osc::Reader r(pkt, len, SharedControls::kAddresses[kind]);
        if (!r.ok()) continue;
        const char* id = r.str();
        DeviceGroup* g = r.ok() && DeviceGroup::isId(id) ? groupById(devices, id) : nullptr;
        if (!g) return true;   // a group this device does not hold
        Hlc* clock = devices.acceptsRole(ModuleRole::DeviceGroup) ? &static_cast<Devices&>(devices).clock() : nullptr;
        // A values message carries its sender's digest, so only that one counts as agreeing; any kind this device holds newer than brings Trickle back to a second.
        const bool agrees = shared_.merge(kind, r, SharedControls::keyOf(id), clock);
        if (!agrees || kind == 0) g->hearShared(agrees);
        return true;
    }
    return false;
}

namespace {
/// Call `fn(id)` for the id of each group held under `devices`.
template <class Fn>
void forEachGroupId(const MoonModule& devices, Fn&& fn) {
    for (uint8_t i = 0; i < devices.childCount(); i++) {
        const MoonModule* m = devices.child(i);
        if (m->role() == ModuleRole::DeviceGroup) fn(static_cast<const DeviceGroup*>(m)->groupId());
    }
}
}  // namespace

void DeviceGroupSync::attach() {
    ControlModule* c = ControlModule::active();
    if (attached_ || !c) return;
    c->addSurface(this, ControlModule::Seed::None);   // for a look applied there, which goes to the group whole
    attached_ = true;
}

void DeviceGroupSync::shareChanges() {
    Scheduler* sched = Scheduler::instance();
    if (!sched || !devices_ || !grouped()) return;
    Scan scan;
    scanAll(*sched, scan);
    if (!scan.changed) return;
    // One change goes timed, so the members apply it together; several at once, a preset's or a script's, go as the group's values in as few datagrams as hold them.
    timedAtUs_ = scan.changed == 1 && FleetTime::synced() ? FleetTime::nowUs() + kApplyLeadUs : 0;
    std::memcpy(timedParam_, scan.param, sizeof(timedParam_));
    forEachGroupId(*devices_, [&](const char* id) {
        DeviceGroup* g = groupById(*devices_, id);
        if (!g) return;
        if (scan.changed == 1) sendOne(id);
        else sendShared(*g);
        g->sharedChanged();   // a datagram WiFi may drop: Trickle sends the change again before it applies
    });
}

bool DeviceGroupSync::grouped() {
    bool any = false;
    forEachGroupId(*devices_, [&](const char*) { any = true; });
    if (any) return true;
    if (stateCount_) state_.resize(0);   // a device in no group stops reading and frees its readings
    stateCount_ = 0;
    return false;
}

void DeviceGroupSync::scanAll(Scheduler& sched, Scan& scan) {
    // The cards' own controls first, so a look, which replaces the tree under Effects, leaves their readings standing.
    for (uint8_t i = 0; i < sched.moduleCount(); i++)
        if (SharedControls::card(*sched.module(i))) scanOwn(sched, *sched.module(i), scan);
    cardCount_ = scan.at;
    for (uint8_t i = 0; i < sched.moduleCount(); i++) scanModule(sched, *sched.module(i), scan);
    stateCount_ = scan.at;
}

void DeviceGroupSync::scanModule(Scheduler& sched, MoonModule& m, Scan& scan) {
    for (uint8_t i = 0; i < m.childCount(); i++) scanModule(sched, *m.child(i), scan);
    if (!SharedControls::card(m)) scanOwn(sched, m, scan);
}

void DeviceGroupSync::scanOwn(Scheduler& sched, MoonModule& m, Scan& scan) {
    // A value travels as "Module.control", so only the module that name reaches shares its own.
    if (!m.name() || !SharedControls::shares(m) || sched.firstByName(m.name()) != &m) return;
    const uint32_t moduleKey = fnv1a(m.name(), std::strlen(m.name()));
    const ControlList& cs = m.controls();
    for (uint8_t i = 0; i < cs.count(); i++)
        if (!readControl(m.name(), cs[i], moduleKey, scan)) return;   // memory refused: what is past here waits for a later pass
}

bool DeviceGroupSync::readControl(const char* module, const ControlDescriptor& c, uint32_t moduleKey, Scan& scan) {
    int32_t value = 0;
    if (!SharedControls::shares(c) || !controlValueWide(c, value)) return true;
    if (!state_.ensure(scan.at + 1u)) return false;
    Seen& seen = state_[scan.at];
    const uint32_t key = moduleKey * 16777619u ^ fnv1a(c.name, std::strlen(c.name));
    // A control met where another was, or for the first time, is read as it stands: only a change to one already seen is shared, so what a device holds at boot and what a preset brings stay unsent.
    const bool moved = scan.at < stateCount_ && seen.key == key && seen.value != value;
    const int32_t was = seen.value;
    seen = Seen{key, value};
    scan.at++;
    if (moved && !noteChange(module, c.name, value, scan)) seen.value = was;   // no group could hold it: the next pass reads the change again
    return true;
}

bool DeviceGroupSync::noteChange(const char* module, const char* control, int32_t value, Scan& scan) {
    char param[SharedControls::kParamLen];
    const int len = mm::formatTo(param, sizeof(param), "%s.%s", module, control);
    if (len < 0 || len >= static_cast<int>(sizeof(param)) || shared_.holds(param, value)) return true;   // a name too long to travel, or a value a group set: none to send
    bool held = false;
    forEachGroupId(*devices_, [&](const char* id) { held |= shared_.setLocal(SharedControls::keyOf(id), param, value, stampNow(*devices_)); });
    if (!held) return false;
    std::memcpy(scan.param, param, sizeof(param));
    scan.changed++;
    return true;
}

void DeviceGroupSync::presetApplied(const char* name, const AppliedLook* look) {
    readAfresh(look != nullptr);   // a preset brings its values, so none goes out on its own; a preset past the effects stays on this device
    if (!devices_ || !look) return;
    timedAtUs_ = 0;
    const int64_t atUs = FleetTime::synced() ? FleetTime::nowUs() + kApplyLeadUs : 0;   // the members switch together, as a shared value does
    const size_t size = std::strlen(look->doc) + 1;
    forEachGroupId(*devices_, [&](const char* id) {
        char* copy = static_cast<char*>(platform::alloc(size));   // each group holds its own
        if (copy) std::memcpy(copy, look->doc, size);
        shared_.lookLocal(SharedControls::keyOf(id), name, copy, stampNow(*devices_), atUs, look->transition, look->live);
        if (DeviceGroup* g = groupById(*devices_, id)) g->sharedChanged();   // its advertisement likewise
    });
    sendLookChunks(*devices_);   // the first chunks now, the rest on the next reads
}

void DeviceGroupSync::applyLooks() {
    if (shared_.applyDue(FleetTime::nowUs(), FleetTime::synced(), kMaxHoldUs)) readAfresh(true);   // what a look set is the group's, no change made here
}

void DeviceGroupSync::sendLookChunks(MoonModule& devices) {
    if (out_.count() < kDatagram && !out_.resize(kDatagram)) return;   // taken with the socket, or here when a look is applied first
    const uint32_t now = platform::millis();
    forEachGroupId(devices, [&](const char* id) {
        for (uint8_t n = 0; n < SharedControls::kChunksPerRead; n++) {
            const size_t len = shared_.writeDue(out_.data(), out_.count(), id, now);   // its own buffer: buf_ may hold the datagram being read
            if (!len) break;
            send(out_.data(), len);
        }
    });
}

void DeviceGroupSync::sendShared(const DeviceGroup& g) {
    // One message at least, so a member whose values differ hears the digest even from a device holding none.
    uint16_t from = 0;
    do send(buf_.data(), shared_.writeValues(buf_.data(), buf_.count(), g.groupId(), from));
    while (from < shared_.valueCount());
    send(buf_.data(), shared_.writeLook(buf_.data(), buf_.count(), g.groupId()));
}

bool DeviceGroupSync::handleDefinition(MoonModule& devices, const uint8_t* pkt, size_t len) {
    osc::Reader r(pkt, len, DeviceGroup::kAddress);
    if (!r.ok()) return false;
    const char* received = r.str();
    if (!r.ok() || !DeviceGroup::isId(received)) return true;
    char id[DeviceGroup::kIdLen + 1];   // copied, since an answer reuses the receive buffer
    mm::formatTo(id, sizeof(id), "%s", received);
    if (answerIfDeleted(id)) return true;
    DeviceGroup* g = groupById(devices, id);
    if (!g) {
        g = adopt(devices, id, r);
        if (!g) return true;
        r = osc::Reader(pkt, len, DeviceGroup::kAddress);   // the same chunk again, merged into the group now held
        r.str();
    }
    const char* wantName = nullptr;
    g->merge(r, wantName);
    settle(devices, *g, wantName);
    return true;
}

void DeviceGroupSync::settle(MoonModule& devices, DeviceGroup& g, const char* wantName) {
    uint8_t mac[6];
    platform::getMacAddress(mac);
    if (!g.hasMember(mac) && !g.madeHere()) { removeLocal(devices, g); return; }   // removed from it: this device drops it
    if (wantName && g.name()) rename(devices, g, wantName);
}

bool DeviceGroupSync::answerIfDeleted(const char* id) {
    const int i = tombIndex(id);
    if (i >= 0) sendDeletion(tombs_[i]);   // a late copy of a deleted group hears it was deleted
    return i >= 0;
}

DeviceGroup* DeviceGroupSync::adopt(MoonModule& devices, const char* id, osc::Reader& r) {
    // A copy decides whether this device belongs, read before any module is made: a group it is no member of stays with its members.
    uint8_t mac[6];
    platform::getMacAddress(mac);
    const char* name = nullptr;
    if (!DeviceGroup::chunkHasMember(r, mac, name)) return nullptr;
    create(devices, id, name && name[0] ? name : "Group");
    return groupById(devices, id);
}

void DeviceGroupSync::rename(MoonModule& devices, DeviceGroup& g, const char* to) {
    JsonSink doc;
    doc.append("{");
    doc.writeJsonString(devices.name());
    doc.append(":{");
    doc.writeJsonString(g.name());
    doc.append(":{\"$name\":");
    doc.writeJsonString(to);
    doc.append("}}}");
    apply(doc.data());
}

void DeviceGroupSync::handleDeletion(MoonModule& devices, const uint8_t* pkt, size_t len) {
    osc::Reader r(pkt, len, kDeletedAddress);
    if (!r.ok()) return;
    const char* id = r.str();
    const Stamp s{r.i64(), r.i32()};
    if (!r.ok() || !DeviceGroup::isId(id) || !s.valid()) return;
    markDeleted(id, s, 0);
    if (DeviceGroup* g = groupById(devices, id)) removeLocal(devices, *g);   // a deletion wins over every edit, as a marker answers every copy
}

void DeviceGroupSync::noticeDeleted(MoonModule& devices) {
    for (uint16_t i = 0; i < seenCount_; i++) {
        if (groupById(devices, seen_[i].id) || deleted(seen_[i].id)) continue;
        markDeleted(seen_[i].id, stampNow(devices), 3);
    }
}

void DeviceGroupSync::holdGroups(MoonModule& devices) {
    // A group held under a marker goes: a removal memory refused is tried again each second until the group is gone.
    for (uint8_t c = devices.childCount(); c > 0; c--) {
        MoonModule* m = devices.child(c - 1);
        if (m->role() == ModuleRole::DeviceGroup && deleted(static_cast<DeviceGroup*>(m)->groupId())) removeLocal(devices, *static_cast<DeviceGroup*>(m));
    }
    uint16_t n = 0;
    for (uint8_t c = 0; c < devices.childCount(); c++) {
        const MoonModule* m = devices.child(c);
        if (m->role() != ModuleRole::DeviceGroup) continue;
        if (!seen_.ensure(n + 1u)) break;
        mm::formatTo(seen_[n].id, sizeof(seen_[n].id), "%s", static_cast<const DeviceGroup*>(m)->groupId());
        n++;
    }
    seenCount_ = n;
    // A group that left this device, deleted here or anywhere, or this device removed from it, takes its shared values and look with it.
    shared_.retain([&](uint32_t key) {
        bool held = false;
        forEachGroupId(devices, [&](const char* id) { held = held || SharedControls::keyOf(id) == key; });
        return held;
    });
}

void DeviceGroupSync::sendDue(MoonModule& devices) {
    forEachGroup(devices, [&](DeviceGroup& g) {
        if (!g.sendDue() || !open_) return;
        for (uint16_t k = 0; k < g.chunkCount(kPerChunk); k++)
            send(buf_.data(), g.writeChunk(buf_.data(), buf_.count(), k, kPerChunk));
    });
}

Stamp DeviceGroupSync::stampNow(MoonModule& devices) {
    // The fleet's clock, which observed every copy, so a deletion is newer than each edit this device heard.
    if (devices.acceptsRole(ModuleRole::DeviceGroup)) return static_cast<Devices&>(devices).clock().now(DeviceGroup::selfWriter());
    return Stamp{static_cast<uint64_t>(platform::millis()) << 16, DeviceGroup::selfWriter()};
}

bool DeviceGroupSync::deleted(const char* id) const {
    return tombIndex(id) >= 0;
}

int DeviceGroupSync::tombIndex(const char* id) const {
    for (uint8_t i = 0; i < tombCount_; i++) if (std::strcmp(tombs_[i].id, id) == 0) return i;
    return -1;
}

DeviceGroupSync::Tomb* DeviceGroupSync::tombSlot(const Stamp& stamp) {
    if (tombCount_ < kMaxTombs && tombs_.ensure(tombCount_ + 1u)) return &tombs_[tombCount_++];
    if (!tombCount_) return nullptr;   // memory refused the first marker
    Tomb* oldest = tombs_.data();   // full, or memory refused one more: the oldest marker gives way to a newer one
    for (uint8_t i = 1; i < tombCount_; i++) if (oldest->stamp.newerThan(tombs_[i].stamp)) oldest = &tombs_[i];
    return stamp.newerThan(oldest->stamp) ? oldest : nullptr;
}

void DeviceGroupSync::markDeleted(const char* id, const Stamp& stamp, uint8_t sends) {
    if (const int i = tombIndex(id); i >= 0) {
        // One marker per group, which only grows newer: an equal or older deletion, its own copy looping back among them, leaves it and its sends as they are.
        Tomb& held = tombs_[i];
        if (!stamp.newerThan(held.stamp)) return;
        held.stamp = stamp;
        if (sends > held.sendsLeft) held.sendsLeft = sends;
        tombsChanged_ = true;
        return;
    }
    Tomb* t = tombSlot(stamp);
    if (!t) return;   // older than every marker kept, or memory refused the first: the deletion stays on this device
    mm::formatTo(t->id, sizeof(t->id), "%s", id);
    t->stamp = stamp;
    t->sendsLeft = sends;
    tombsChanged_ = true;
}

void DeviceGroupSync::sendDeletion(const Tomb& t) {
    if (!open_) return;
    osc::Writer w(buf_.data(), buf_.count(), kDeletedAddress, ",shi");
    w.str(t.id);
    w.i64(t.stamp.hlc);
    w.i32(t.stamp.writer);
    send(buf_.data(), w.size());
}

void DeviceGroupSync::send(const uint8_t* data, size_t len) {
    if (len) transmit(data, len);
}

void DeviceGroupSync::transmit(const uint8_t* data, size_t len) {
    if (open_) sock_.sendToAddr(kGroup, kPort, data, len);
}

bool DeviceGroupSync::loadTombs(const char* saved) {
    // "id:hlc:writer;" per marker, in hex.
    tombCount_ = 0;
    for (const char* p = saved; p && *p && tombCount_ < kMaxTombs;) {
        const char* end = std::strchr(p, ';');
        char entry[64];
        const size_t n = end ? static_cast<size_t>(end - p) : std::strlen(p);
        mm::formatTo(entry, sizeof(entry), "%.*s", static_cast<int>(n < sizeof(entry) ? n : sizeof(entry) - 1), p);
        Tomb t{};
        if (parseTomb(entry, t)) {
            if (!tombs_.ensure(tombCount_ + 1u)) { tombCount_ = 0; return false; }
            tombs_[tombCount_++] = t;
        }
        p = end ? end + 1 : nullptr;
    }
    return true;
}

bool DeviceGroupSync::parseTomb(char* entry, Tomb& t) {
    char* c1 = std::strchr(entry, ':');
    if (!c1) return false;
    *c1 = 0;
    if (!DeviceGroup::isId(entry)) return false;
    mm::formatTo(t.id, sizeof(t.id), "%s", entry);
    return Stamp::parse(c1 + 1, t.stamp);
}

void DeviceGroupSync::saveTombs(char* saved, size_t cap) const {
    size_t at = 0;
    saved[0] = 0;
    for (uint8_t i = 0; i < tombCount_; i++) {
        const int n = std::snprintf(saved + at, cap - at, "%s:%" PRIx64 ":%" PRIx32 ";", tombs_[i].id, tombs_[i].stamp.hlc, tombs_[i].stamp.writer);
        if (n < 0 || at + static_cast<size_t>(n) >= cap) { saved[at] = 0; return; }
        at += static_cast<size_t>(n);
    }
}

DeviceGroup* DeviceGroupSync::groupById(MoonModule& devices, const char* id) {
    for (uint8_t c = 0; c < devices.childCount(); c++) {
        MoonModule* m = devices.child(c);
        if (m->role() == ModuleRole::DeviceGroup && std::strcmp(static_cast<DeviceGroup*>(m)->groupId(), id) == 0) return static_cast<DeviceGroup*>(m);
    }
    return nullptr;
}

void DeviceGroupSync::apply(const char* doc) {
    if (Scheduler* s = Scheduler::instance()) applyStateDocument(*s, doc);
}

void DeviceGroupSync::create(MoonModule& devices, const char* id, const char* name) {
    // A name no module in the tree holds, so the document makes a module rather than editing one; the shared name arrives with the merge.
    Scheduler* s = Scheduler::instance();
    char unique[MoonModule::kNameLen];
    if (!s || !s->freeName(name, unique, sizeof(unique))) return;
    JsonSink doc;
    doc.append("{");
    doc.writeJsonString(devices.name());
    doc.append(":{");
    doc.writeJsonString(unique);
    doc.append(":{\"type\":\"DeviceGroup\",\"id\":");
    doc.writeJsonString(id);
    doc.append("}}}");
    apply(doc.data());
}

void DeviceGroupSync::removeLocal(MoonModule& devices, DeviceGroup& g) {
    // Off the held list first, so the next second does not read it as a deletion by the user.
    for (uint16_t i = 0; i < seenCount_; i++)
        if (std::strcmp(seen_[i].id, g.groupId()) == 0) { seen_[i] = seen_[--seenCount_]; break; }
    JsonSink doc;
    doc.append("{");
    doc.writeJsonString(devices.name());
    doc.append(":{");
    doc.writeJsonString(g.name() ? g.name() : "");
    doc.append(":null}}");
    apply(doc.data());
}

}  // namespace mm
