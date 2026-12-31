#pragma once

#include "core/util/format.h"   // formatTo: nonblocking formatting into a fixed buffer
#include "core/util/NameResolver.h"   // formatPeer: the sender by its board's name
#include "core/system/ControlModule.h"   // ControlModule::deviceName(): this device's name for an ArtPoll reply
#include "light/effects/ChannelDataSink.h"   // staging, the held frame and its placement
#include "light/effects/EffectBase.h"

#include "light/util/ArtNetPacket.h"   // shared ArtNet wire formats (build + parse)
#include "light/util/DdpPacket.h"      // shared DDP wire format
#include "light/util/E131Packet.h"     // shared E1.31/sACN wire format
#include "light/util/StreamProtocols.h"   // the protocols it listens for, and their names
#include "platform/platform_clock.h"   // millis
#include "platform/platform_tasks.h"   // WorkerTask, sleepUs, spawnPinnedTask
#include "platform/platform_system.h"   // getMacAddress
#include "platform/platform_net.h"   // UdpSocket, localIPv4, deviceIp

#include <atomic>
#include <cstring>

namespace mm {

/// Receives lights over UDP into the layer, from Resolume, Madrix, xLights and LedFx.
/// @card NetworkReceiveEffect.gif
///
/// It listens for Art-Net, E1.31 and DDP at once by default, so whatever a sender speaks works and the status names it; `protocol` narrows it to one, so several receivers share a device. The received lights land in the layer buffer, so they compose with modifiers and blending.
///
/// @attribution Art-Net, E1.31, DDP, troyhacks
///
/// @technical
///
/// Sender mapping is one copy alone on its layer, else two mappings, as the status shows.
///
/// It binds the ports of the protocols it listens for: Art-Net 6454, E1.31 5568 and DDP on its `ddp_port`. A port binds once per device, so a second receiver listens for DDP alone on its own port and the streams mix in the layers.
///
/// An ArtPoll gets an ArtPollReply so controllers list the device. It joins the E1.31 multicast group of each universe the layer covers, up to what the network stack holds, and the status names the universes only unicast reaches.
class NetworkReceiveEffect : public EffectBase {
public:
    /// Catalog tags: network input, a MoonModules origin.
    const char* tags() const override { return "🖼️🌙"; }
    /// The sender decides the geometry, so this writes whatever the layer has.
    Dim dimensions() const override { return Dim::D3; }

    /// The first universe to map; E1.31 reads 0 as 1.
    uint16_t universeStart = 0;
    /// Bytes each universe maps to, 510 or 512.
    uint16_t channelsPerUniverse = static_cast<uint16_t>(MAX_CHANNELS_PER_UNIVERSE);
    /// Who maps a frame onto the wiring, in the `mapped_by` options' order: row by row with this board applying its wiring, or in the order the lights are wired.
    enum MappedBy : uint8_t { kMappedByReceiver, kMappedBySender, kMappedByCount };
    /// The `mapped_by` option names.
    static constexpr const char* kMappers[kMappedByCount] = {"receiver", "sender"};
    /// Whether the sender or the receiver maps the frame onto the wiring.
    /// @guide **receiver**: frames arrive row by row and this board applies its wiring. **sender**: a @ref NetworkSendDriver sends wiring order, keeping byte order, brightness 255 and the linear curve.
    uint8_t mappedBy = kMappedByReceiver;
    /// The `protocol` choice that listens for every protocol.
    static constexpr uint8_t kAll = 0;
    /// The `protocol` choice that listens for `p` alone: its place in the list, behind `all`.
    static constexpr uint8_t only(StreamProtocol p) { return static_cast<uint8_t>(1 + p); }
    /// The `protocol` option names: all, then each protocol under its own name.
    static constexpr const char* kProtocolOptions[1 + kProtocolCount] = {"all", kProtocolNames[kProtoArtNet], kProtocolNames[kProtoE131], kProtocolNames[kProtoDdp]};
    /// All protocols, or one, leaving the rest to another receiver.
    /// @guide **all** takes any sender; a second receiver in a device picks **DDP** on its own `ddp_port`.
    uint8_t protocol = kAll;
    /// The UDP port DDP listens on; each receiver in a mix takes its own.
    uint16_t ddpPort = DDP_PORT;

    /// Publish the universe start, the per-universe stride, who maps, the protocol and the DDP port.
    void defineControls() override {
        controls_.addControl("universe_start", universeStart);
        controls_.addControl("channels_per_universe", channelsPerUniverse, 1, 512);
        controls_.addSelect("mapped_by", mappedBy, kMappers, kMappedByCount);
        controls_.addSelect("protocol", protocol, kProtocolOptions, 1 + kProtocolCount);
        controls_.addControl("ddp_port", ddpPort, 1024, 65535);
        controls_.setHidden(controls_.count() - 1, !listensFor(kProtoDdp));
    }

    /// Whether it listens for `p`: the chosen protocol, or every one under `all`.
    bool listensFor(StreamProtocol p) const { return protocol == kAll || protocol == only(p); }

    /// Turn what arrived since the last call into per-second rates for the status, so loss shows against what the sender sent.
    void tick1s() MM_NONBLOCKING override {
        const uint32_t now = platform::millis();
        const uint32_t span = now - rateSinceMs_;
        rateSinceMs_ = now;
        const uint32_t packets = packets_.exchange(0, std::memory_order_relaxed);
        const uint32_t frames = frames_.exchange(0, std::memory_order_relaxed);
        const uint32_t lost = lost_.exchange(0, std::memory_order_relaxed);
        if (span > 0) {
            packetsPerS_ = perSecond(packets, span);
            framesPerS_ = perSecond(frames, span);
            lostPerS_ = perSecond(lost, span);
        }
        lastProto_ = nullptr;   // the status is built again on the next tick, with these rates and a board heard since by name
        const uint8_t joined = e131Socket_.multicastJoined();   // a join refused at prepare can succeed on a later pass
        if (joined != mcastJoined_) {
            mcastJoined_ = joined;
            if (!senderProto_.load(std::memory_order_acquire)) noteMulticast();   // a receiving status carries the note itself
        }
        EffectBase::tick1s();
    }

    /// Frames received in the last second, which the status shows.
    uint32_t framesPerS() const { return framesPerS_; }
    /// Packets received in the last second.
    uint32_t packetsPerS() const { return packetsPerS_; }
    /// Packets missing from the last second's sequences or offsets.
    uint32_t lostPerS() const { return lostPerS_; }

    /// Who maps sizes staging, by logical cells or by physical lights, so only it rebuilds; the universes set the multicast groups too.
    bool affectsPrepare(const char* name) const override {
        return std::strcmp(name, "mapped_by") == 0 || std::strcmp(name, "channels_per_universe") == 0   // the latter sizes the per-universe sequences
            || std::strcmp(name, "universe_start") == 0
            || std::strcmp(name, "protocol") == 0 || std::strcmp(name, "ddp_port") == 0;   // both rebind the sockets
    }

    /// A task still running would read a destroyed object, so the destructor stops it too.
    ~NetworkReceiveEffect() override {
        stopReceiveTask();
        // Closed here, while groups_ still lives: a socket leaves its groups by reading them, and members go in reverse order.
        artnetSocket_.close();
        e131Socket_.close();
        ddpSocket_.close();
    }

    /// Stop the receive task, close the sockets, then chain so the staging buffer is freed too.
    void release() override {
        stopReceiveTask();
        // Chaining is required, or the registered staging buffer leaks on disable.
        artnetSocket_.close();
        e131Socket_.close();
        ddpSocket_.close();
        MoonModule::release();
    }

    /// Bind the socket of each protocol it listens for, and size the staging buffer to the layer.
    void prepare() override {
        stopReceiveTask();   // the task writes into staging, which is resized below
        // Closed first: a rebuild prepares again without a release, and a socket bound once refuses a second bind.
        artnetSocket_.close();
        e131Socket_.close();
        ddpSocket_.close();
        const bool e131Bound = bindSockets();
        sink_.prepare(mappedBy == kMappedBySender);
        pkt_.resize(kDatagramBytes);
        // One last sequence per universe the staging holds, each starting unknown.
        lastSeq_.resize(universesCovered());
        for (size_t u = 0; u < lastSeq_.count(); u++) lastSeq_[u] = 0;
        if (e131Bound) joinUniverseGroups();
        else mcastJoined_ = mcastWanted_ = 0;   // no E1.31 socket, so no multicast note
        ddpEnd_ = ddpFrameBytes_ = ddpPacketBytes_ = 0;
        ddpSynced_ = false;
        ddpPushes_ = false;
        lastUniverse_ = 0;
        frameMax_ = 0;
        frameShown_ = true;
        packets_.exchange(0, std::memory_order_relaxed);   // the rates restart with the stream, not from boot
        frames_.exchange(0, std::memory_order_relaxed);
        lost_.exchange(0, std::memory_order_relaxed);
        rateSinceMs_ = platform::millis();
        startReceiveTask();
    }

    /// Drain the sockets where no task does, then let the sink place a changed frame, the status naming the path it took.
    void tick() MM_NONBLOCKING override {
        if (!receiveTask_.impl) drainSockets<false>(kAllSockets);   // a board without tasks, the Teensy, drains here as packets wait
        publishSender(sink_.tick());
    }

    /// A sender-mapped frame is in wiring order.
    bool deliversWiringOrder() const MM_NONBLOCKING override { return sink_.wiringOrder(); }

    /// The sink hands its held frame to the output.
    void copyWiringFrame(uint8_t* out, size_t bytes, bool force) override { sink_.copyWiringFrame(out, bytes, force); }

    /// Place one universe's payload, clamped to its stride and ignoring universes outside the buffer; `kWait` as for applyBytes. A frame ends at its highest universe, or at its first when the last went missing.
    template <bool kWait = true>
    void applyDmx(uint16_t universe, const uint8_t* data, uint16_t len) {
        if (universe < universeStart || channelsPerUniverse == 0) return;
        if (len > channelsPerUniverse) len = channelsPerUniverse;
        bool frameDone = false;
        if (universe == universeStart) {
            frameDone = !frameShown_;   // the last frame's highest universe went missing: show what came
            frameShown_ = false;
            if (frameMax_) lastUniverse_ = frameMax_;   // the frame that ended sets where the next ends, so a stream that shrinks is learned at once
            frameMax_ = universe;
        }
        if (universe > frameMax_) frameMax_ = universe;
        if (universe >= lastUniverse_) { frameDone = true; frameShown_ = true; }
        applyBytes<kWait>(static_cast<size_t>(universe - universeStart) * channelsPerUniverse, data, len, frameDone);
    }

    /// Write a payload into the sink at its byte offset; the task waits out one render copy, the tick drains only where no task runs.
    template <bool kWait = true>
    void applyBytes(size_t offset, const uint8_t* data, uint16_t len, bool frameDone = true) { sink_.write<kWait>(offset, data, len, frameDone); }

    /// Whether a receive task drains the sockets, rather than the render tick: the test seam for the fallback.
    bool receivesInTask() const { return receiveTask_.impl != nullptr; }

    /// Test seam: the staging bytes, so a test can pin the buffer's lifecycle.
    const uint8_t* stagingData() const { return sink_.data(); }
    /// Test seam: one staged byte, synchronized with the receive task's writes.
    uint8_t stagedAt(size_t i) { return sink_.byteAt(i); }
    /// Test seam: how many staging bytes are allocated.
    size_t stagingBytes() const { return sink_.bytes(); }
    /// Test seam: the E1.31 multicast groups handed to the socket, and how many.
    const platform::UdpSocket::MulticastGroup* groupsForTest() const { return groups_.data(); }
    uint8_t groupCountForTest() const { return static_cast<uint8_t>(groups_.count()); }
    /// Test seam: the E1.31 socket's joins since it opened.
    uint32_t e131JoinCountForTest() const { return e131Socket_.joinCountForTest(); }
    /// How many of its universes' groups the E1.31 socket holds now.
    uint8_t e131JoinedForTest() const { return e131Socket_.multicastJoined(); }

    /// The note for universes from `first` on, `wanted` of them, when multicast joined only the first `joined`: the warning before any packet, or a short suffix for the receiving status; empty when it joined them all.
    static void formatMulticastNote(char* out, size_t len, uint16_t first, uint32_t wanted, uint8_t joined, bool suffix) {
        const unsigned last = first + joined - 1u;
        if (joined >= wanted) out[0] = 0;
        else if (joined == 0) mm::formatTo(out, len, "%s", suffix ? ", unicast only" : "E1.31 multicast unavailable: unicast only");
        else if (suffix) mm::formatTo(out, len, ", multicast to universe %u", last);
        else mm::formatTo(out, len, "E1.31 multicast reaches universes %u to %u, the rest only by unicast", static_cast<unsigned>(first), last);
    }

    /// Note the last sender, per packet from the receive path; a test calls it to stand in for one.
    void recordSender(const char* proto, const uint8_t ip[4]) {
        senderIp_.store(static_cast<uint32_t>(ip[0]) << 24 | static_cast<uint32_t>(ip[1]) << 16 |
                        static_cast<uint32_t>(ip[2]) << 8 | ip[3], std::memory_order_relaxed);
        senderProto_.store(proto, std::memory_order_release);
    }

private:
    static constexpr int kMaxPacketsPerDrain = 128;   ///< packets one drain takes per socket, so a flood cannot hold the caller
    static constexpr int kAllSockets = 0b111;   ///< Art-Net, E1.31 and DDP, in waitReadable's bit order
    static constexpr uint32_t kCoalesceUs = 1000;   ///< the wait after a drain, so one wake drains several packets, as Linux's NAPI coalesces interrupts
    static constexpr uint32_t kWaitMs = 20;   ///< how long the task waits for a packet before it checks for a stop
    static constexpr const char* kBindFailMsg = "UDP bind failed, port in use?";
    static constexpr int kE131Socket = 0b010;   ///< E1.31's bit in waitReadable's order
    static constexpr uint8_t kMaxE131Groups = 64;   ///< groups one receiver asks for, which bounds the joins a prepare makes; the stack's table usually holds fewer
    char recvStatus_[128] = "";         ///< "<n> fps, <n> packets/s, <n> lost/s, <protocol> from <board> (<ip>), <path>", a member since setStatus holds the pointer
    const char* lastProto_ = nullptr;   ///< the last protocol literal the status was built from
    uint8_t lastPath_ = 0;              ///< the last path the status was built from
    /// The status note for each of the sink's paths: none for receiver mapping, which maps once as every layer does.
    static constexpr const char* kPathNotes[3] = {"", ", one copy", ", mapped twice"};
    uint8_t     lastIp_[4] = {};        ///< the last sender IP the status was built from

    platform::UdpSocket artnetSocket_;   ///< ArtNet, port 6454
    platform::UdpSocket e131Socket_;     ///< E1.31, port 5568
    platform::UdpSocket ddpSocket_;      ///< DDP, port ddpPort
    static constexpr size_t kDatagramBytes = 1500;   ///< one datagram of any protocol, DDP reaching 1450
    ScratchBuffer<uint8_t> pkt_{*this};  ///< the datagram being read, taken in prepare
    ChannelDataSink sink_{*this};        ///< where the frames land, held and placed
    std::atomic<uint32_t> packets_{0};   ///< packets since the last tick1s, counted by the receive path
    std::atomic<uint32_t> frames_{0};    ///< frames since the last tick1s, counted by the receive path
    std::atomic<uint32_t> lost_{0};      ///< packets missing from the sequence since the last tick1s
    uint32_t rateSinceMs_ = 0;           ///< when the counts last restarted, which the rates divide by
    uint32_t packetsPerS_ = 0, framesPerS_ = 0, lostPerS_ = 0;   ///< the last second's rates
    /// Each universe's last sequence, the protocol's tag in the high byte so a switch between Art-Net and E1.31 starts over; 0 is none yet.
    ScratchBuffer<uint16_t> lastSeq_{*this};
    ScratchBuffer<platform::UdpSocket::MulticastGroup> groups_{*this};   ///< the E1.31 socket's groups, which it reads while it keeps them
    uint8_t mcastJoined_ = 0;            ///< how many of them it joined, a prefix since a full table refuses the rest
    uint16_t mcastFirst_ = 0;            ///< the first universe the layer covers that E1.31 allows
    uint16_t mcastWanted_ = 0;           ///< how many universes from there the layer covers, which the note compares the joins against
    uint32_t ddpEnd_ = 0;                ///< where the last DDP packet ended
    uint32_t ddpFrameBytes_ = 0;         ///< the furthest end a DDP frame reached, its size
    uint16_t ddpPacketBytes_ = 0;        ///< the largest DDP payload seen, what a missing stretch is counted in
    bool ddpSynced_ = false;             ///< a frame's start or end has been seen, so offsets are counted from a frame's start
    bool ddpPushes_ = false;             ///< the DDP sender marks its frames' last packets, so a frame shows at its push
    uint16_t lastUniverse_ = 0;          ///< the highest universe the last frame reached, where an Art-Net or E1.31 frame ends
    uint16_t frameMax_ = 0;              ///< the highest universe the current frame has reached
    bool frameShown_ = true;             ///< the current Art-Net or E1.31 frame reached its highest universe
    static constexpr uint16_t kTagArtNet = 0x100, kTagE131 = 0x200;
    platform::WorkerTask receiveTask_;        ///< drains the sockets as packets arrive, on core 1
    std::atomic<bool> receiveStop_{false};
    std::atomic<const char*> senderProto_{nullptr};   ///< the last sender's protocol, which the render tick publishes
    std::atomic<uint32_t> senderIp_{0};               ///< and its address, as the four octets in order

    static void receiveTrampoline(void* self) { static_cast<NetworkReceiveEffect*>(self)->runReceiveLoop(); }

    /// Wait for packets and drain them, until release or prepare stops the task.
    void runReceiveLoop() {
        platform::UdpSocket* sockets[3] = {&artnetSocket_, &e131Socket_, &ddpSocket_};
        while (!receiveStop_.load(std::memory_order_acquire)) {
            const int ready = platform::UdpSocket::waitReadable(sockets, 3, kWaitMs);
            if (ready >= 0) {
                drainSockets<true>(ready | kE131Socket);   // E1.31 reads on every wake, so its socket keeps its groups while the other protocols stream
                if (ready > 0) platform::sleepUs(receiveTask_, kCoalesceUs);   // the next packets gather meanwhile, so one wake drains several
            }
        }
    }

    /// Start the receive task, since lwIP holds a frame's burst in a small mailbox that a task on core 1 drains as it arrives. A board without tasks drains in the tick.
    void startReceiveTask() {
        receiveStop_.store(false, std::memory_order_release);
        platform::spawnPinnedTask(receiveTask_, "mmReceive", &receiveTrampoline, this, 4096, platform::TaskPriority::NetworkIo, 1);
    }

    void stopReceiveTask() {
        if (!receiveTask_.impl) return;
        receiveStop_.store(true, std::memory_order_release);
        platform::stopPinnedTask(receiveTask_);
    }

    /// Drain the `ready` sockets into staging, bit i for the i-th of Art-Net, E1.31 and DDP, bounded per socket so a flood cannot hold the caller; `kWait` when the receive task drains.
    template <bool kWait>
    void drainSockets(int ready) {
        if (!pkt_) return;
        if (ready & 1) drain(artnetSocket_, [&](const uint8_t* p, size_t n, const uint8_t* ip) { onArtNet<kWait>(p, n, ip); });
        if (ready & 2) drain(e131Socket_, [&](const uint8_t* p, size_t n, const uint8_t* ip) { onE131<kWait>(p, n, ip); });
        if (ready & 4) drain(ddpSocket_, [&](const uint8_t* p, size_t n, const uint8_t* ip) { onDdp<kWait>(p, n, ip); });
    }

    /// Read one socket until it is empty or the bound is reached, handing each datagram to `on`.
    template <typename On>
    void drain(platform::UdpSocket& socket, On on) {
        uint8_t srcIp[4];
        for (int i = 0; i < kMaxPacketsPerDrain; i++) {
            const int n = socket.recvFrom(pkt_.data(), kDatagramBytes, srcIp);
            if (n <= 0) break;
            on(pkt_.data(), static_cast<size_t>(n), srcIp);
        }
    }

    /// One Art-Net datagram: a universe to place, or a poll to answer.
    template <bool kWait>
    void onArtNet(const uint8_t* pkt, size_t n, const uint8_t* srcIp) {
        uint16_t universe = 0, dataLen = 0;
        const uint8_t* data = nullptr;
        uint8_t seq = 0;
        if (parseArtDmxPacket(pkt, n, universe, data, dataLen, &seq)) {
            countPacket(universe == universeStart);   // before the write, so a frame seen in the layer is already counted
            if (seq) countGap(universe, kTagArtNet, seq, 1);   // Art-Net's 0 is a sender without a sequence
            applyDmx<kWait>(universe, data, dataLen);
            recordSender(kProtocolNames[kProtoArtNet], srcIp);
        } else if (isArtPoll(pkt, n)) {
            replyToPoll(srcIp);   // make the device show up in controller node lists
        }
    }

    /// One E1.31 datagram: a universe to place.
    template <bool kWait>
    void onE131(const uint8_t* pkt, size_t n, const uint8_t* srcIp) {
        uint16_t universe = 0, dataLen = 0;
        const uint8_t* data = nullptr;
        uint8_t seq = 0;
        if (!parseE131Packet(pkt, n, universe, data, dataLen, &seq)) return;
        const uint16_t first = e131FirstUniverse(universeStart);
        if (universe < first) return;
        universe = static_cast<uint16_t>(universe - first + universeStart);   // onto the slots Art-Net numbers from universeStart
        countPacket(universe == universeStart);
        countGap(universe, kTagE131, seq, 0);
        applyDmx<kWait>(universe, data, dataLen);
        recordSender(kProtocolNames[kProtoE131], srcIp);
    }

    /// One DDP datagram: bytes to place at their offset, a frame shown at its push once the sender pushes.
    template <bool kWait>
    void onDdp(const uint8_t* pkt, size_t n, const uint8_t* srcIp) {
        uint32_t byteOffset = 0;
        uint16_t dataLen = 0;
        const uint8_t* data = nullptr;
        bool push = false;
        if (!parseDdpPacket(pkt, n, byteOffset, data, dataLen, &push)) return;
        countPacket(push);
        countDdpGap(byteOffset, dataLen, push);
        if (push) ddpPushes_ = true;
        applyBytes<kWait>(byteOffset, data, dataLen, push || !ddpPushes_);   // a sender without pushes shows every packet
        recordSender(kProtocolNames[kProtoDdp], srcIp);
    }

    /// Bind the socket of each protocol it listens for, reporting a port in use; true when E1.31 is bound, so its groups can be joined. A socket left closed reads nothing: the wait skips it and its drain finds no datagram.
    bool bindSockets() {
        const bool artnetOk = bindIf(kProtoArtNet, artnetSocket_, ARTNET_PORT);
        const bool e131Ok = bindIf(kProtoE131, e131Socket_, E131_PORT);
        const bool ddpOk = bindIf(kProtoDdp, ddpSocket_, ddpPort);
        if (artnetOk && e131Ok && ddpOk) {
            if (status() == kBindFailMsg) clearStatus();
        } else {
            setStatus(kBindFailMsg, Severity::Error);
        }
        return listensFor(kProtoE131) && e131Ok;
    }

    /// Open and bind `sock` on `port` when it listens for `p`; a protocol it ignores counts as bound.
    bool bindIf(StreamProtocol p, platform::UdpSocket& sock, uint16_t port) { return !listensFor(p) || (sock.open() && sock.bind(port)); }

    /// Join the E1.31 group of each universe the layer covers, 239.255.(N >> 8).(N & 0xFF) as E1.31 §9.3.1 addresses it, so a multicasting sender reaches it; the status names what only unicast reaches.
    void joinUniverseGroups() {
        const size_t universes = universesCovered();
        const uint32_t first = e131FirstUniverse(universeStart);
        uint32_t end = first + universes;   // one past the last universe the layer covers
        if (end > E131_LAST_UNIVERSE + 1u) end = E131_LAST_UNIVERSE + 1u;
        const uint32_t wanted = end > first ? end - first : 0;   // none when the start lies past E1.31's last
        groups_.resize(wanted < kMaxE131Groups ? wanted : kMaxE131Groups);   // a failed allocation counts 0, so nothing is joined
        for (size_t i = 0; i < groups_.count(); i++) {
            const uint32_t u = first + i;
            groups_[i] = {{239, 255, static_cast<uint8_t>(u >> 8), static_cast<uint8_t>(u & 0xFF)}};
        }
        mcastJoined_ = e131Socket_.setMulticastGroups(groups_.data(), static_cast<uint8_t>(groups_.count()));
        mcastFirst_ = static_cast<uint16_t>(first);
        mcastWanted_ = static_cast<uint16_t>(wanted);
        noteMulticast();
    }

    /// How many universes the staging holds at the per-universe stride, the last one partial.
    size_t universesCovered() const { return channelsPerUniverse ? (sink_.bytes() + channelsPerUniverse - 1) / channelsPerUniverse : 0; }

    /// Show what multicast cannot reach, in the receiving status's buffer, which packets arriving format over; a bind error wins.
    void noteMulticast() {
        if (status() != nullptr && status() != recvStatus_) return;
        lastProto_ = nullptr;
        formatMulticastNote(recvStatus_, sizeof(recvStatus_), mcastFirst_, mcastWanted_, mcastJoined_, false);
        if (recvStatus_[0]) setStatus(recvStatus_, Severity::Warning);
        else clearStatus();
    }

    /// Count one packet, and a frame when it starts or ends one, with read-modify-writes on both sides since a module lives in PSRAM, as TryLock explains.
    void countPacket(bool frame) {
        packets_.fetch_add(1, std::memory_order_relaxed);
        if (frame) frames_.fetch_add(1, std::memory_order_relaxed);
    }
    /// Count the packets missing before `seq` in this universe's sequence, which runs from `first` to 255.
    void countGap(uint16_t universe, uint16_t tag, uint8_t seq, uint8_t first) {
        if (universe < universeStart || static_cast<size_t>(universe - universeStart) >= lastSeq_.count()) return;
        uint16_t& last = lastSeq_[universe - universeStart];
        if ((last & 0xFF00) == tag) {
            const uint32_t step = ahead(static_cast<uint8_t>(last), seq, first, 255);
            if (step == 0) return;   // a repeat or a late packet: nothing lost, and the sequence stays where it was
            countLost(step - 1);
        }
        last = static_cast<uint16_t>(tag | seq);
    }
    /// Count the DDP packets missing before this one by byte offset, since DDP's 4-bit sequence wraps after 15: a jump past the last end, or a frame restarting short of its usual end.
    void countDdpGap(uint32_t offset, uint16_t len, bool push) {
        if (len > ddpPacketBytes_) ddpPacketBytes_ = len;
        if (offset == 0 && !ddpSynced_) { ddpSynced_ = true; ddpEnd_ = 0; }   // a frame's start counts from here, a push lost or not
        if (ddpSynced_) {
            const uint32_t missing = offset >= ddpEnd_ ? offset - ddpEnd_   // a stretch skipped inside the frame
                : (ddpFrameBytes_ > ddpEnd_ ? ddpFrameBytes_ - ddpEnd_ : 0) + offset;   // the last frame's tail, and this one's head
            countLost((missing + ddpPacketBytes_ - 1) / ddpPacketBytes_);
        }
        ddpEnd_ = offset + len;
        if (ddpEnd_ > ddpFrameBytes_) ddpFrameBytes_ = ddpEnd_;
        if (push) ddpSynced_ = true;   // a frame starting again at 0 reads as the next, so a sender pushing every packet loses none
    }
    /// Add the packets a gap missed, touching the shared counter only when there are some.
    void countLost(uint32_t n) { if (n) lost_.fetch_add(n, std::memory_order_relaxed); }
    /// How far `seq` lies ahead of `prev` on a counter that runs from `first` to `last` and wraps; 0 for a repeat or a packet at most kLateWindow - 1 behind, which E1.31-2018 §6.7.2 reads as out of order rather than a wrap.
    static uint32_t ahead(uint8_t prev, uint8_t seq, uint8_t first, uint8_t last) {
        const uint32_t cycle = last - first + 1u;
        const uint32_t step = (seq + cycle - prev) % cycle;
        return step > cycle - kLateWindow ? 0 : step;
    }
    static constexpr uint32_t kLateWindow = 20;   ///< E1.31's window: a packet less than 20 behind the last is late, not a wrap
    /// A count over `spanMs` as a per-second rate.
    static uint32_t perSecond(uint32_t count, uint32_t spanMs) { return static_cast<uint32_t>(uint64_t{count} * 1000 / spanMs); }

    /// Show the last sender in the status, from the render side, which owns the status.
    void publishSender(ChannelDataSink::Path path) {
        const char* proto = senderProto_.load(std::memory_order_acquire);
        if (!proto) return;
        const uint32_t v = senderIp_.load(std::memory_order_relaxed);
        const uint8_t ip[4] = {static_cast<uint8_t>(v >> 24), static_cast<uint8_t>(v >> 16),
                               static_cast<uint8_t>(v >> 8), static_cast<uint8_t>(v)};
        noteReceiving(proto, ip, path);
    }

    /// Update the receiving diagnostic, short-circuiting the common case since this is the hot path.
    void noteReceiving(const char* proto, const uint8_t ip[4], uint8_t path) {
        const char* s = status();
        if (s != nullptr && s != recvStatus_) return;   // a bind error (or foreign status) wins; packets arriving replace the multicast warning
        // Already showing this source and path, so skip both the format and the setStatus.
        if (s == recvStatus_ && proto == lastProto_ && path == lastPath_ && std::memcmp(ip, lastIp_, 4) == 0) return;
        lastProto_ = proto;
        lastPath_ = path;
        std::memcpy(lastIp_, ip, 4);
        char peer[NameResolver::kPeerChars];
        NameResolver::formatPeer(peer, sizeof(peer), ip);
        const int n = mm::formatTo(recvStatus_, sizeof(recvStatus_), "%u fps, %u packets/s, %u lost/s, %s from %s%s",
                                   static_cast<unsigned>(framesPerS_), static_cast<unsigned>(packetsPerS_), static_cast<unsigned>(lostPerS_),
                                   proto, peer, kPathNotes[path]);
        if (std::strcmp(proto, kProtocolNames[kProtoE131]) == 0 && n > 0 && static_cast<size_t>(n) < sizeof(recvStatus_))   // what multicast cannot reach, for an E1.31 sender
            formatMulticastNote(recvStatus_ + n, sizeof(recvStatus_) - n, mcastFirst_, mcastWanted_, mcastJoined_, true);
        setStatus(recvStatus_, Severity::Status);
    }

public:
    /// The ports it listens on, and the frames a second from the sender it receives.
    void reportNetworkUse(NetworkUse& use) const override {
        if (listensFor(kProtoArtNet)) use.service(kProtocolNames[kProtoArtNet], ARTNET_PORT);
        if (listensFor(kProtoE131)) use.service(kProtocolNames[kProtoE131], E131_PORT);
        if (listensFor(kProtoDdp)) use.service(kProtocolNames[kProtoDdp], ddpPort);
        const char* proto = senderProto_.load(std::memory_order_acquire);
        if (!proto || !framesPerS_) return;
        const uint32_t v = senderIp_.load(std::memory_order_relaxed);
        const uint8_t ip[4] = {static_cast<uint8_t>(v >> 24), static_cast<uint8_t>(v >> 16), static_cast<uint8_t>(v >> 8), static_cast<uint8_t>(v)};
        use.flow(proto, false, ip, framesPerS_, "/s");
    }

    /// The name an ArtPoll reply gives this node: the device's own, so a controller polling several boards tells them apart; "MoonLight" before a tree holds one.
    static const char* nodeName() {
        const char* name = ControlModule::deviceName();
        return (name && name[0]) ? name : "MoonLight";
    }

private:
    /// Answer an ArtPoll with our address and name, so controllers list the device.
    void replyToPoll(const uint8_t pollerIp[4]) {
        uint8_t myIp[4];
        platform::localIPv4(myIp);
        // The host has no netif, so parse deviceIp()'s string as the last resort.
        if (!myIp[0] && !myIp[1] && !myIp[2] && !myIp[3]) {
            if (!parseDottedQuad(platform::deviceIp(), myIp)) return;  // no usable IP, so stay silent
        }
        uint8_t mac[6];
        platform::getMacAddress(mac);
        const char* name = nodeName();
        char longName[64];
        mm::formatTo(longName, sizeof(longName), "MoonLight %s", name);
        uint8_t reply[ARTNET_POLL_REPLY_SIZE];
        buildArtPollReply(reply, myIp, mac, name, longName, universeStart);
        artnetSocket_.sendToAddr(pollerIp, ARTNET_PORT, reply, sizeof(reply));
    }
};

} // namespace mm
