#pragma once

#include "light/drivers/DriverBase.h"

#include "light/util/ArtNetPacket.h"   // shared ArtNet wire formats (build + parse)
#include "light/util/DdpPacket.h"      // shared DDP wire format
#include "light/util/E131Packet.h"     // shared E1.31/sACN wire format
#include "core/util/Addressing.h"      // sendAddressed: unicast, multicast or broadcast, one rule for every sender
#include "core/util/ReceiverList.h"        // parseReceiverList: the receiver-list parser (core primitive)
#include "core/util/NameResolver.h"    // a named receiver's address, looked up off the render thread
#include "core/util/format.h"          // formatTo: the unresolved-names status
#include "light/drivers/PinList.h"  // assignCounts: the same window-split idiom as ledsPerPin
#include "platform/platform_clock.h"   // micros, millis
#include "platform/platform_tasks.h"   // notifyTask, WorkerTask, waitNotify
#include "platform/platform_system.h"   // getMacAddress
#include "platform/platform_net.h"   // UdpSocket

#include <atomic>


namespace mm {

/// Streams the buffer over UDP as Art-Net, E1.31 or DDP to Falcon and Advatek controllers, xLights and LedFx, its packets paced.
/// @card NetworkSendDriver.png
///
/// One driver feeds many receivers, each a run of the window.
///
/// `curve` starts at linear, as receivers apply their own.
///
/// @attribution Art-Net, E1.31, DDP, troyhacks
///
/// @guide
///
/// ## Mixed fixtures
///
/// Mixed fixtures take a driver per fixture type, each with its own `start`, `count` and `fixture`, the richest motion fixture first.
///
/// | driver | window | fixtures |
/// |---|---|---|
/// | A | `start 0`, `count 2` | the two big pan/tilt/zoom heads |
/// | B | `start 2`, `count 4` | four smaller pan/tilt heads |
/// | C | `start 6`, `count 10` | ten RGBW pars |
///
/// @technical
///
/// **Wire formats.** Byte layouts live beside the receiver, so the two sides cannot drift. DDP's larger chunk is the fast path, since per-packet cost dominates wire time.
///
/// **Unicast.** A receiver parses every broadcast packet before dropping the universes it lacks, which starved an ESP32 near fifteen universes. A failed unicast send drops only that packet, so one dark tube stalls nothing.
///
/// ## Paced packets, sent from a task
///
/// A burst loses packets at an access point and at a wire-speed receiver, so `packet_gap` spaces them. The tick hands the frame to a task and skips frames meanwhile; a gap of 0 or a board without tasks sends the burst from the tick.
///
/// **Mixed fixtures.** `lightsPerReceiver` splits a window between receivers that share one fixture profile, so differing fixtures need a driver each. Motion slots come from the first driver with a motion profile, so the richest fixture leads.
///
/// **Motion.** Every light carries the motion bytes, so a mixed rig's buffer is as wide as its widest fixture. An effect's `setPan` reaches every light in its layer, so use separate Layers when heads should move independently.
class NetworkSendDriver : public DriverBase {
public:
    /// Default to the RGB profile, the linear curve and no current budget: network fixtures are RGB by convention, and a receiver applies its own curve and powers its own lights.
    NetworkSendDriver() {
        setDefaultFixtureName("RGB");
        setDefaultCurve(Correction::Curve::Linear);
        maxCurrent_ = 0;
    }

    /// The protocol names, index-aligned with the constants the send switch uses.
    static constexpr const char* kProtocolOptions[] = {"ArtNet", "E1.31", "DDP"};
    /// The protocols `protocol` picks from, in its option order; E1.31 is the one with a multicast group per universe.
    enum Protocol : uint8_t { kProtoArtNet, kProtoE131, kProtoDdp, kProtocolCount };

    /// The modes each protocol allows, by protocol index: Art-Net's legacy broadcast, E1.31's native multicast, DDP unicast only, its row padded to the table's width.
    static constexpr Addressing kModes[kProtocolCount][2] = {
        {Addressing::Unicast, Addressing::Broadcast},
        {Addressing::Unicast, Addressing::Multicast},
        {Addressing::Unicast, Addressing::Unicast},
    };
    /// How many modes each protocol offers.
    static constexpr uint8_t kModeCount[kProtocolCount] = {2, 2, 1};
    /// The mode names each protocol's `addressing` select shows.
    static constexpr const char* kModeNames[kProtocolCount][2] = {
        {"unicast", "broadcast"}, {"unicast", "multicast"}, {"unicast", "unicast"},
    };

    /// The sACN multicast group for a universe: the universe is in the address, which lets a snooping switch filter in hardware.
    static void e131MulticastAddr(uint16_t universe, uint8_t out[4]) {
        out[0] = 239; out[1] = 255;
        out[2] = static_cast<uint8_t>(universe >> 8);
        out[3] = static_cast<uint8_t>(universe & 0xFF);
    }


    /// Receiver addresses, names or a device group's name, in fan-out order; blank idles.
    /// @guide A row of controllers writes short: `192.168.1.10,11,12`, a range `192.168.1.10-23`, or bare numbers `10,11,12` and `10-23` on this device's own network, each replacing only the last number. A name resolves by mDNS for `.local`, else by DNS, keeping its last address while silent. A group's name is its members, a slice each.
    char receivers[64] = {};
    /// Lights per receiver; blank splits evenly, one number to all, a list each.
    char lightsPerReceiver[64] = {};
    /// How packets travel: unicast, Art-Net broadcast or E1.31 multicast.
    /// @guide Art-Net 4 requires unicast; broadcast loads every receiver. E1.31 `multicast` needs [IGMP snooping](https://moonmodules.org/MoonLight/explanation/architecture/moonlight.html#multicast-and-igmp-snooping).
    uint8_t addressing = 0;
    /// The wire protocol: Art-Net, E1.31 or DDP; the port follows.
    uint8_t protocol = 0;
    /// The UDP port DDP sends to: the `ddp_port` of the receiver it feeds.
    uint16_t ddpPort = DDP_PORT;
    /// The first universe, sent as is, except E1.31 sends a 0 as 1; DDP ignores it.
    uint16_t universeStart = 0;
    /// Channels each Art-Net or E1.31 universe carries, exactly; DDP ignores it.
    /// @guide A light stays in one universe when its channels divide this: **510** does for RGB, RGBWW and 6 channels, **512** fills every universe. RGBW takes 508, a 13-channel head 507.
    uint16_t channelsPerUniverse = static_cast<uint16_t>(MAX_CHANNELS_PER_UNIVERSE);
    /// Frame-rate limit, so a fast render tick does not flood the LAN.
    /// @guide It sets the load, fps times a frame's packets a second: lowering it eases a receiver.
    uint8_t fps = 50;
    /// Microseconds from the start of one packet to the next; 0 sends a burst.
    /// @guide The pause lets a receiver keep up, @xref{paced-packets-sent-from-a-task|sent from a task}. A frame fills at most 80% of its period, so a high fps or a large grid shrinks the gap.
    uint16_t packetGap = 500;


    /// Bind the protocol, the DDP port, the destinations, the universe offset and the rate cap.
    void defineDriverControls() override {
        controls_.addSelect("protocol", protocol, kProtocolOptions, kProtocolCount);
        const uint8_t p = protocol < kProtocolCount ? protocol : 0;
        controls_.addControl("ddp_port", ddpPort, 1024, 65535);
        controls_.setHidden(controls_.count() - 1, p != kProtoDdp);
        // Every write rebuilds the controls, so a protocol without the chosen mode falls back to unicast here.
        if (addressing >= kModeCount[p]) addressing = 0;
        controls_.addSelect("addressing", addressing, kModeNames[p], kModeCount[p]);
        controls_.setHidden(controls_.count() - 1, kModeCount[p] < 2);
        const bool unicast = mode() == Addressing::Unicast;
        controls_.addText("receivers", receivers, sizeof(receivers));
        controls_.setReceiversField(controls_.count() - 1);
        controls_.setHidden(controls_.count() - 1, !unicast);
        controls_.addText("lightsPerReceiver", lightsPerReceiver, sizeof(lightsPerReceiver));
        controls_.setHidden(controls_.count() - 1, !unicast);
        controls_.addControl("universe_start", universeStart);
        controls_.addControl("channels_per_universe", channelsPerUniverse, 1, 512);
        controls_.addControl("fps", fps, 1, 120);
        controls_.addControl("packet_gap", packetGap, 0, 5000);
    }

    /// Which controls route through the prepare sweep, so the corrected buffer is re-sized.
    bool affectsPrepare(const char* name) const override {
        // Both are PARSED in prepare, so a change must re-run the sweep to re-derive the table.
        return std::strcmp(name, "receivers") == 0 || std::strcmp(name, "lightsPerReceiver") == 0
               || std::strcmp(name, "protocol") == 0 || std::strcmp(name, "addressing") == 0
               || std::strcmp(name, "packet_gap") == 0   // starts or stops the send task
               || isLightsControl(name) || isCorrectionControl(name);
    }

    /// The mode the packets travel by, read through the protocol's own list.
    Addressing mode() const {
        const uint8_t p = protocol < kProtocolCount ? protocol : 0;
        return kModes[p][addressing < kModeCount[p] ? addressing : 0];
    }

    /// Frames it sent last second, which a peer's map shows beside its lights.
    std::optional<uint32_t> framesPerSecond() const override { return framesLastSecond_; }
    /// Frames that were due while the send task still held the last one.
    std::optional<uint32_t> framesDropped() const override { return framesSkipped_.load(std::memory_order_relaxed); }

    /// What went out last second, frames a second to each receiver, to the group, or to the broadcast address, as the addressing sends it.
    void reportNetworkUse(NetworkUse& use) const override {
        if (!framesLastSecond_) return;
        const char* name = kProtocolOptions[protocol < kProtocolCount ? protocol : 0];
        uint8_t grp[4];
        e131MulticastAddr(e131FirstUniverse(universeStart), grp);   // the first universe's group stands for the window's
        // The rule the send follows, so the map shows where the frames go.
        sendAddressed(mode(), Traffic::FrameRate, dest_, nDest_, grp,
                      [&](const uint8_t ip[4]) { use.flow(name, true, ip, framesLastSecond_, "/s"); });
    }

    /// Refresh the named receivers' addresses from the resolver, which answers at once, and the status: a warning, or what went out this second.
    void tick1s() MM_NONBLOCKING override {
        DriverBase::tick1s();
        const uint32_t frames = framesSent_.load(std::memory_order_relaxed);
        const uint32_t packets = packetsSent_.load(std::memory_order_relaxed);
        framesLastSecond_ = frames - framesAtSecond_;
        packetsLastSecond_ = packets - packetsAtSecond_;
        framesAtSecond_ = frames;
        packetsAtSecond_ = packets;
        const uint32_t skipped = framesSkipped_.load(std::memory_order_relaxed);
        headroom_ = sendTask_.impl ? std::optional<uint8_t>(sendHeadroom(skipped - skippedAtSecond_)) : std::nullopt;   // the burst from the tick has no budget to measure against
        skippedAtSecond_ = skipped;
        refreshReceivers();
    }
    /// The pacing budget the configured gap leaves unused, in percent: 0 once the gap is squeezed to fit, or a frame was skipped this second.
    std::optional<uint8_t> headroom() const override { return headroom_; }


    /// Derive the stable component id from the MAC, which needs no UUID machinery.
    void setup() override {
        std::memcpy(cid_, "MoonLight\0", 10);
        platform::getMacAddress(cid_ + 10);
    }

    /// A task still running would read a destroyed object, so the destructor stops it too.
    ~NetworkSendDriver() override { stopSendTask(); }

    /// How many times the send task was started, so a test can tell a running stream from a restarted one.
    uint32_t taskStartsForTest() const { return taskStarts_; }
    /// The packets the last frame sent, for a test.
    uint32_t packetsPerFrameForTest() const { return packetsPerFrame_.load(std::memory_order_relaxed); }
    /// Mark the last frame as still being sent, so a test reaches the tick's skip at a time it chooses.
    void holdFrameForTest() { frameState_.exchange(kFrameSending, std::memory_order_acq_rel); }

    /// Stop the send task and close the socket on release, then chain to the base, which clears the status.
    void release() override {
        stopSendTask();
        socket_.close();
        nDest_ = 0;   // re-derived by prepare() on the next enable
        corrected_.free();   // the staging frame goes with the driver, and prepare() takes it again
        publishHeapBytes();
        DriverBase::release();
    }

    /// Take the shared source buffer and re-size the corrected buffer for it, off the hot path.
    void setSourceBuffer(Buffer* buf) override {
        sourceBuffer_ = buf;
        resizeCorrected();
    }

    /// Open the socket, resolve the destinations and their window slices, and size the buffer; all parsing happens here, so tick is a bare walk of two small arrays.
    void prepare() override {
        socket_.open();          // idempotent: no-op if already open
        resizeCorrected();       // which waits out a running task only when it reallocates

        // Published only once EVERYTHING validates: wrong output is worse than none at all.
        Receiver dest[kMaxReceivers] = {};
        uint8_t n = 1;   // one stream of universes, to the group or to everyone, owning the whole window
        if (mode() == Addressing::Unicast && !resolveDestinations(dest, n)) return;

        // The identical rule, and helper, an LED driver uses to split its window across pins.
        nrOfLightsType winStart = 0, winLen = 0;
        if (sourceBuffer_) windowSlice(sourceBuffer_->count(), winStart, winLen);
        nrOfLightsType counts[kMaxReceivers] = {};
        const char* warn = nullptr;
        const char* err = assignCounts(mode() == Addressing::Unicast ? lightsPerReceiver : "", n, winLen, counts, 0, &warn);
        if (err) { stopSendTask(); nDest_ = 0; setStatus(err, Severity::Error); return; }
        nrOfLightsType sent = 0;   // the receivers' lights, the first of the window, which a short lightsPerReceiver makes fewer than the window
        for (uint8_t k = 0; k < n; k++) sent += counts[k];
        applyCurrentLimit(sent);

        publishDestinations(dest, counts, n);
        prepareWarn_ = warn;
        refreshReceivers();
        if (packetGap > 0) startSendTask();   // a no-op while it runs
        else stopSendTask();
    }

    /// Parse and resolve the receiver list into `dest`; false when there is none to send to, the driver stopped and the status saying why.
    bool resolveDestinations(Receiver* dest, uint8_t& n) {
        resolvedCount_ = 0;
        const char* err = parseReceiverList(receivers, dest, kMaxReceivers, n);
        if (!err) {
            startResolverForNames(receivers, dest, n);
            receiversLeft_ = resolveReceivers(receivers, dest, n);
            resolvedCount_ = n;
            if (n > 0) return true;
        }
        stopSendTask();
        nDest_ = 0;
        // A Warning, not an Error: an unset receiver is unfinished, not faulty.
        if (err) setStatus(err, Severity::Error);
        else setStatus("set a receiver", Severity::Warning);
        return false;
    }

    /// Publish validated destinations as one unit. The send task reads them, so it stops only when they differ, and a rebuild elsewhere leaves a running stream alone.
    void publishDestinations(const Receiver* dest, const nrOfLightsType* counts, uint8_t n) {
        // By the text and mode they came from, since the resolver fills in a name's address later.
        if (n == nDest_ && mode() == preparedMode_ && std::strcmp(receivers, preparedReceivers_) == 0
            && std::memcmp(destCounts_, counts, sizeof(nrOfLightsType) * n) == 0) return;
        stopSendTask();
        std::memcpy(dest_, dest, sizeof(Receiver) * n);
        std::memcpy(destCounts_, counts, sizeof(nrOfLightsType) * n);
        nDest_ = n;
        preparedMode_ = mode();
        std::snprintf(preparedReceivers_, sizeof(preparedReceivers_), "%s", receivers);
    }

    /// Re-size the corrected buffer when the fixture profile changes the output channel count.
    void onCorrectionChanged() override {
        resizeCorrected();
    }

    /// Correct the window into the staging buffer, then chunk it into packets and send.
    void tick() MM_NONBLOCKING override {
        // The render's frame period, smoothed over about eight frames, which the pacing spreads a frame across.
        const uint32_t nowUs = platform::micros();
        if (lastTickUs_) {
            const uint32_t sample = nowUs - lastTickUs_ < 1000000u ? nowUs - lastTickUs_ : 1000000u;   // a stall counts as one second at most
            const uint32_t period = framePeriodUs_.load(std::memory_order_relaxed);
            framePeriodUs_.store((period * 7 + sample) / 8, std::memory_order_relaxed);
        }
        lastTickUs_ = nowUs;
        if (!sourceBuffer_ || !sourceBuffer_->data()) return;

        // No destination means idle: it never falls back to broadcasting the whole LAN.
        if (nDest_ == 0) return;
        // FPS limiting
        if (fps == 0) return;
        uint32_t now = platform::millis();
        uint32_t interval = 1000 / fps;
        if (now - lastSendTime_ < interval) return;
        // A frame due while the task still sends the last waits, since the task owns the corrected buffer, and goes out once it is idle; a whole interval with no send is a frame missed, counted once.
        if (sendTask_.impl && frameState_.load(std::memory_order_acquire) != kFrameIdle) {
            if (now - lastSendTime_ >= 2 * interval && now - lastSkipTime_ >= interval) { framesSkipped_.fetch_add(1, std::memory_order_relaxed); lastSkipTime_ = now - (now - lastSendTime_) % interval; }
            return;
        }
        lastSendTime_ = now;

        // A pure reader: an unwired or mismatched correction falls back to passthrough.
        const uint8_t* data;
        size_t totalBytes;
        // This sink's window slice only, so no frame is packed for lights it does not own.
        nrOfLightsType winStart, nLights;
        windowSlice(sourceBuffer_->count(), winStart, nLights);
        // Defensive even so: a stale buffer must miss the apply rather than corrupt memory.
        const uint8_t outCh = correction_.outChannels;
        if (outCh != 0 && corrected_.data()
            && corrected_.count() >= nLights
            && corrected_.channelsPerLight() >= outCh) {
            const uint8_t* src = sourceBuffer_->data();
            const uint8_t srcCh = sourceBuffer_->channelsPerLight();
            uint8_t* dst = corrected_.data();
            if (frameLayoutChanged()) corrected_.clear();   // once per profile change: a channel with no role sends 0
            const nrOfLightsType lit = std::min(nLights, litLights());   // the current budget's lights; the rest are sent black
            for (nrOfLightsType i = 0; i < lit; i++) {
                // The source stride lets a wide light hand its motion channels through.
                correction_.apply(src + (winStart + i) * srcCh, dst + i * outCh, srcCh);
            }
            if (lit < nLights) std::memset(dst + static_cast<size_t>(lit) * outCh, 0, static_cast<size_t>(nLights - lit) * outCh);
            data = dst;
            totalBytes = static_cast<size_t>(nLights) * outCh;
        } else {
            if (currentLimit() < 1.0f) return;   // raw bytes would pass the current budget: the frame waits for the corrected buffer
            // The same window as the corrected path, so a sliced sink sends only its lights.
            const uint8_t srcCh = sourceBuffer_->channelsPerLight();
            data = sourceBuffer_->data() + static_cast<size_t>(winStart) * srcCh;
            totalBytes = static_cast<size_t>(nLights) * srcCh;
        }

        const uint8_t bytesPerLight = (data == corrected_.data() && correction_.outChannels)
                                          ? correction_.outChannels
                                          : sourceBuffer_->channelsPerLight();
        // Paced from the task when it runs and the frame sits in the corrected buffer, which the task owns until it is done.
        if (sendTask_.impl && data == corrected_.data()) {
            frame_ = {data, totalBytes, bytesPerLight, effectiveGap(totalBytes)};   // the gap from this thread's settings, so the task reads none of them
            frameBytes_.store(static_cast<uint32_t>(totalBytes), std::memory_order_relaxed);   // read by tick1s on another thread
            frameState_.exchange(kFrameReady, std::memory_order_acq_rel);
            platform::notifyTask(sendTask_);
            return;
        }
        sendFrame<false>(data, totalBytes, bytesPerLight, 0);
    }

    /// Test-only accessor for the corrected buffer, pinning the no-allocation contract.
    const Buffer& correctedBuffer() const { return corrected_; }

    /// The share of the pacing budget a frame at the configured gap leaves unused, 0 when frames were skipped: the send task's slack, which its spread-out send time cannot tell.
    uint8_t sendHeadroom(uint32_t skipped) const {
        const uint32_t packets = packetsFor(frameBytes_.load(std::memory_order_relaxed));
        const uint32_t budget = paceBudgetUs();
        const uint64_t need = static_cast<uint64_t>(packets > 1 ? packets - 1 : 0) * packetGap;
        if (skipped || budget == 0 || need >= budget) return 0;
        return static_cast<uint8_t>((budget - need) * 100 / budget);
    }
    /// The slot spacing: the gap, shortened so a frame's slots fit in 80% of its period, leaving room for the next.
    uint32_t effectiveGap(size_t totalBytes) const {
        const uint32_t packets = packetsFor(totalBytes);
        const uint32_t budget = paceBudgetUs();
        const uint32_t fit = packets > 1 ? budget / (packets - 1) : budget;
        return packetGap < fit ? packetGap : fit;
    }
    /// The packets a frame of `totalBytes` takes, an upper bound: one partial packet per destination on top of the whole ones.
    uint32_t packetsFor(size_t totalBytes) const {
        const size_t chunk = packetPayload();
        return static_cast<uint32_t>((totalBytes + chunk - 1) / chunk) + nDest_;
    }
    /// The time a frame's slots may spread over: 80% of its period, leaving room for the next.
    uint32_t paceBudgetUs() const { return pacingPeriodUs(fps, framePeriodUs_.load(std::memory_order_relaxed)) / 5 * 4; }

    /// The bytes one packet carries: a DDP packet's most, or a universe's channels, clamped to what a universe holds.
    size_t packetPayload() const {
        if (protocol == kProtoDdp) return DDP_MAX_PAYLOAD;
        return channelsPerUniverse >= 1 && channelsPerUniverse <= 512 ? channelsPerUniverse : MAX_CHANNELS_PER_UNIVERSE;
    }

    /// The period a frame is paced across: the render's own when it is slower than `fps` allows, else the `fps` one.
    static uint32_t pacingPeriodUs(uint8_t fps, uint32_t framePeriodUs) {
        const uint32_t capped = fps ? 1000000u / fps : 0;
        return framePeriodUs > capped ? framePeriodUs : capped;
    }

    /// Microseconds to wait before packet `i` of a frame begun at `startUs`, slots `spacingUs` apart: what remains until its slot, 0 when a slow send already used it up. Wraps with micros().
    static uint32_t slotWait(uint32_t startUs, uint32_t i, uint32_t spacingUs, uint32_t nowUs) {
        const int32_t left = static_cast<int32_t>(startUs + i * spacingUs - nowUs);
        return left > 0 ? static_cast<uint32_t>(left) : 0;
    }

    /// The universe sequence after `seq`: E1.31 runs 0 to 255, Art-Net 1 to 255 since its 0 means none.
    static uint8_t nextSequence(uint8_t seq, uint8_t protocol) {
        if (seq < 255) return static_cast<uint8_t>(seq + 1);
        return protocol == kProtoE131 ? 0 : 1;
    }

    /// Whether a task paces the packets, rather than the tick sending a burst: the test seam for the fallback.
    bool sendsInTask() const { return sendTask_.impl != nullptr; }

    /// How many receivers the parse derived, for a test pinning the fan-out arithmetic.
    uint8_t destinationCount() const { return nDest_; }
    /// The address of destination `i`, 0.0.0.0 for a name not resolved yet.
    const uint8_t* destinationAt(uint8_t i) const { return dest_[i].ip; }
    /// How many lights of the window destination `i` owns.
    nrOfLightsType lightsAt(uint8_t i) const { return destCounts_[i]; }

private:
    /// The send socket, reused for every destination and closed on release.
    platform::UdpSocket socket_;
    /// The shared frame this driver reads its window from; borrowed, not owned.
    Buffer* sourceBuffer_ = nullptr;
    /// Owned: source bytes after brightness/order/white. Sized off the hot path (resizeCorrected).
    Buffer corrected_;
    /// The staging frame beside the base's scratch, so the memory readout counts it.
    HeapBytes driverHeapBytes() const override { return DriverBase::driverHeapBytes() + corrected_.heap(); }
    /// Art-Net/E1.31 per-frame sequence counter, so each universe counts up once a frame, as nextSequence steps it.
    uint8_t sequence_ = 1;
    /// DDP's per-packet sequence counter for each destination, 1 to 15, 0 before its first packet: each receiver sees its own run unbroken.
    uint8_t ddpSequence_[kMaxReceivers] = {};
    /// millis() of the last frame sent: the `fps` rate limiter's reference point.
    uint32_t lastSendTime_ = 0;
    /// micros() of the last tick, and the smoothed time between ticks, the render's frame period.
    uint32_t lastTickUs_ = 0;
    std::atomic<uint32_t> framePeriodUs_{0};   ///< written by the tick, read by the send task
    /// E1.31 component id, built once in setup() from the MAC so it is stable per device.
    uint8_t cid_[E131_CID_LENGTH] = {};
    /// Destination receivers, derived in prepare(), outside tick(); a name's address is refreshed each second.
    Receiver dest_[kMaxReceivers] = {};
    /// Each destination's slice of the window, index-aligned with `dest_`.
    nrOfLightsType destCounts_[kMaxReceivers] = {};
    /// How many entries of `dest_` / `destCounts_` are live.
    uint8_t nDest_ = 0;
    /// How many receivers prepare's resolution found, which a membership edit changes.
    uint8_t resolvedCount_ = 0;
    /// Receivers past kMaxReceivers, left out, which the status names.
    uint8_t receiversLeft_ = 0;
    /// The status line the buffer holds: an unresolved-names warning, or what went out this second.
    char statusBuf_[64] = {};
    /// Frames and packets sent since start, by the tick or the task, which tick1s turns into rates.
    std::atomic<uint32_t> framesSent_{0}, packetsSent_{0};
    /// The last frame's packet count and slot spacing, for the status.
    std::atomic<uint32_t> packetsPerFrame_{0}, packetSpacing_{0};
    uint32_t framesAtSecond_ = 0, packetsAtSecond_ = 0;       ///< the counts at the last tick1s
    uint32_t framesLastSecond_ = 0, packetsLastSecond_ = 0;   ///< sent in the second before it
    std::atomic<uint32_t> framesSkipped_{0};   ///< frames the tick skipped while the task sent the last, which tick1s and the report read from their own tasks
    uint32_t lastSkipTime_ = 0;   ///< the interval boundary of the last missed frame counted, on the grid of the last send, so one missed interval counts once
    std::atomic<uint32_t> frameBytes_{0};   ///< the bytes of the frame last handed to the task, for the headroom tick1s reads
    uint32_t skippedAtSecond_ = 0;   ///< framesSkipped_ at the last tick1s
    std::optional<uint8_t> headroom_;   ///< the last second's send headroom, none before the first second
    /// The light-count warning prepare found, restored once the names resolve.
    const char* prepareWarn_ = nullptr;

    static constexpr uint8_t kFrameIdle = 0;      ///< the tick may correct the next frame
    static constexpr uint8_t kFrameReady = 1;     ///< a corrected frame waits for the task
    static constexpr uint8_t kFrameSending = 2;   ///< the task is sending it
    static constexpr uint8_t kSendRetries = 3;          ///< tries after a failed send, while the transmit queue drains
    static constexpr uint32_t kRetryBackoffUs = 500;    ///< the wait before each of them
    /// The task that paces a frame's packets, running while `packetGap` is above 0.
    platform::WorkerTask sendTask_;
    /// Who owns the corrected buffer: the tick while idle, the task while ready or sending; every write is a read-modify-write, since a module lives in PSRAM, as TryLock explains.
    std::atomic<uint8_t> frameState_{kFrameIdle};
    /// Set to end the send task, read before each paced packet.
    std::atomic<bool> sendStop_{false};
    /// One packet being built, 1450 B covering all three protocols, a member so the send task's stack stays small; the tick and the task never send at once.
    uint8_t packet_[DDP_HEADER_SIZE + DDP_MAX_PAYLOAD] = {};
    /// The frame the tick hands over: where its bytes are, how many, their stride, and the slot gap its settings gave.
    struct Frame { const uint8_t* data; size_t totalBytes; uint8_t bytesPerLight; uint32_t gapUs; } frame_ = {nullptr, 0, 0, 0};

    static void sendTrampoline(void* self) { static_cast<NetworkSendDriver*>(self)->runSendLoop(); }

    /// Wait for a frame from the tick, then send it paced, until release or prepare stops the task.
    void runSendLoop() {
        while (!sendStop_.load(std::memory_order_acquire)) {
            uint8_t ready = kFrameReady;
            if (!frameState_.compare_exchange_strong(ready, kFrameSending, std::memory_order_acq_rel)) {
                platform::waitNotify(sendTask_, 100);
                continue;
            }
            sendFrame<true>(frame_.data, frame_.totalBytes, frame_.bytesPerLight, frame_.gapUs);
            frameState_.exchange(kFrameIdle, std::memory_order_acq_rel);
        }
    }

    /// Start the paced send task on core 1, beside the receive task; a board that cannot start it sends from the tick, unpaced.
    void startSendTask() {
        if (sendTask_.impl) return;
        taskStarts_++;
        sendStop_.store(false, std::memory_order_release);
        frameState_.exchange(kFrameIdle, std::memory_order_acq_rel);
        platform::spawnPinnedTask(sendTask_, "mmSend", &sendTrampoline, this, 4096, platform::TaskPriority::NetworkIo, 1);
    }

    void stopSendTask() {
        if (!sendTask_.impl) return;
        sendStop_.store(true, std::memory_order_release);
        platform::stopPinnedTask(sendTask_);
        frameState_.exchange(kFrameIdle, std::memory_order_acq_rel);
    }

    /// Chunk a frame into packets and send them, each in its slot `spacingUs` apart from the task (`kPaced`) and back to back from the tick, whose instance holds no wait.
    template <bool kPaced>
    void sendFrame(const uint8_t* data, size_t totalBytes, uint8_t bytesPerLight, uint32_t spacingUs) {
        const size_t chunk = packetPayload();
        uint8_t* packet = packet_;
        const uint16_t port = protocolPort();

        const Addressing sendMode = mode();
        uint32_t packets = 0;   // sent so far this frame: the first goes out at once, and the status reports the count
        const uint32_t frameStart = kPaced ? platform::micros() : 0;   // slot 0, which the others count from
        size_t offset = 0;   // byte cursor into `data`, walking destination by destination
        for (uint8_t d = 0; d < nDest_ && offset < totalBytes; d++) {
            // This destination's run: its light count × the wire stride, clipped to what's left.
            size_t runBytes = static_cast<size_t>(destCounts_[d]) * bytesPerLight;
            if (offset + runBytes > totalBytes) runBytes = totalBytes - offset;
            if (runBytes == 0) continue;   // a zero-count destination is configured but idle
            if (sendMode == Addressing::Unicast && !sendsTo(dest_[d], Traffic::FrameRate)) {   // skipped whole: no packet built, no slot waited
                offset += runBytes;
                continue;
            }

            uint16_t universe = protocol == kProtoE131 ? e131FirstUniverse(universeStart) : universeStart;   // restart per destination
            size_t sent = 0;
            while (sent < runBytes) {
                const size_t n = std::min(runBytes - sent, chunk);
                const uint8_t* src = data + offset + sent;
                size_t packetLen;
                switch (protocol) {
                    case kProtoE131:
                        packetLen = buildE131Packet(packet, universe, sequence_, cid_,
                                                    src, static_cast<uint16_t>(n));
                        break;
                    case kProtoDdp:
                        // Byte-addressed, and relative to this destination's own strip.
                        ddpSequence_[d] = ddpSequence_[d] % DDP_SEQUENCE_MAX + 1;
                        packetLen = buildDdpPacket(packet, static_cast<uint32_t>(sent),
                                                   /*push=*/sent + n >= runBytes,
                                                   src, static_cast<uint16_t>(n), ddpSequence_[d]);
                        break;
                    default:
                        packetLen = buildArtDmxPacket(packet, universe, sequence_,
                                                      src, static_cast<uint16_t>(n));
                        break;
                }
                // Every packet but the first waits for its slot, then a failed send is retried after a backoff when paced, else dropped: one dark tube stalls no other.
                if constexpr (kPaced) {
                    if (spacingUs && packets > 0) {
                        const uint32_t wait = slotWait(frameStart, packets, spacingUs, platform::micros());
                        if (wait) platform::sleepUs(sendTask_, wait);
                    }
                    if (sendStop_.load(std::memory_order_acquire)) return;
                }
                uint8_t grp[4];
                e131MulticastAddr(universe, grp);
                sendAddressed(sendMode, Traffic::FrameRate, &dest_[d], 1, grp, [&](const uint8_t ip[4]) {
                    bool ok = socket_.sendToAddr(ip, port, packet, packetLen);
                    if constexpr (kPaced) {
                        for (uint8_t r = 0; !ok && r < kSendRetries; r++) {
                            platform::sleepUs(sendTask_, kRetryBackoffUs);
                            ok = socket_.sendToAddr(ip, port, packet, packetLen);
                        }
                    }
                });
                packets++;
                sent += n;
                universe++;
            }
            offset += runBytes;
        }

        sequence_ = nextSequence(sequence_, protocol);
        packetsPerFrame_.store(packets, std::memory_order_relaxed);
        packetSpacing_.store(spacingUs, std::memory_order_relaxed);
        if (packets) framesSent_.fetch_add(1, std::memory_order_relaxed);   // a frame every receiver skipped is no frame sent
        packetsSent_.fetch_add(packets, std::memory_order_relaxed);
    }

    /// The UDP port the protocol sends to: Art-Net's and E1.31's registered ports, DDP's `ddp_port`.
    uint16_t protocolPort() const {
        return protocol == kProtoE131 ? E131_PORT : protocol == kProtoDdp ? ddpPort : ARTNET_PORT;
    }

    /// Resolve the receivers again, each name at its latest address and a device group's members at theirs, then report.
    void refreshReceivers() {
        const bool unicast = mode() == Addressing::Unicast;
        if (unicast && !followReceivers()) return;   // the members changed: prepare splits the window anew and reports
        if (nDest_ == 0) return;   // idle or refused: prepare's own status stands
        uint8_t waiting = 0;
        for (uint8_t d = 0; unicast && d < nDest_; d++)
            if (!dest_[d].hasAddress()) waiting++;
        if (currentLimit() < 1.0f && !corrected_.data()) {
            // The limited frame needs the corrected buffer and raw bytes would pass the budget, so frames pause until a rebuild allocates it; an error outranks every warning below.
            setStatus("out of memory for the current-limited frame: sending paused", Severity::Error);
        } else if (waiting) {
            mm::formatTo(statusBuf_, sizeof(statusBuf_), "%u receiver%s not resolved yet", waiting, waiting == 1 ? "" : "s");
            setStatus(statusBuf_, Severity::Warning);
        } else if (unicast && describeOffLink(statusBuf_, sizeof(statusBuf_), dest_, nDest_)) {
            setStatus(statusBuf_, Severity::Warning);
        } else if (receiversLeft_) {
            mm::formatTo(statusBuf_, sizeof(statusBuf_), "%u receiver%s past %u left out", receiversLeft_, receiversLeft_ == 1 ? "" : "s", kMaxReceivers);
            setStatus(statusBuf_, Severity::Warning);
        } else if (mode() == Addressing::Multicast && NetworkPath::current().multicastDropped) {
            // A light stream never falls back to broadcast, which would flood every device on the LAN.
            setStatus("multicast blocked here: use unicast", Severity::Warning);
        } else if (prepareWarn_) {
            setStatus(prepareWarn_, Severity::Warning);
        } else {
            // What reached the wire this second, so a rate the receiver sees can be told from one the driver sends.
            const uint32_t spacing = packetSpacing_.load(std::memory_order_relaxed);
            const uint32_t packets = packetsPerFrame_.load(std::memory_order_relaxed);
            // Frames and packets a second first, as Network Receive reports what arrived, so the two cards compare at a glance.
            if (sendTask_.impl && spacing)
                mm::formatTo(statusBuf_, sizeof(statusBuf_), "%u fps, %u packets/s, %u each, %u us apart",
                             static_cast<unsigned>(framesLastSecond_), static_cast<unsigned>(packetsLastSecond_),
                             static_cast<unsigned>(packets), static_cast<unsigned>(spacing));
            else
                mm::formatTo(statusBuf_, sizeof(statusBuf_), "%u fps, %u packets/s, %u each, a burst",
                             static_cast<unsigned>(framesLastSecond_), static_cast<unsigned>(packetsLastSecond_),
                             static_cast<unsigned>(packets));
            showStatusLine(statusBuf_);
        }
    }

    /// Resolve the receiver list into the running destinations; false when a membership edit changed how many there are, which asks for a prepare.
    bool followReceivers() {
        Receiver* now = following_;   // a member, so the second's resolution costs no task a 224-byte frame
        uint8_t n = nDest_;
        std::memcpy(now, dest_, sizeof(Receiver) * n);
        receiversLeft_ = resolveReceivers(receivers, now, n);
        if (n != resolvedCount_) {
            if (Scheduler* s = Scheduler::instance()) s->requestPrepare(this);
            return false;
        }
        if (n != nDest_) return true;   // refused by a later check in prepare, whose status stands
        // Not while the task sends: an address it reads mid-copy would be half old, half new.
        const bool sending = sendTask_.impl && frameState_.load(std::memory_order_acquire) != kFrameIdle;
        if (!sending) std::memcpy(dest_, now, sizeof(Receiver) * n);
        return true;
    }

    /// Size the corrected buffer, off the hot path, which is the no-allocation contract.
    void resizeCorrected() {
        if (!sourceBuffer_ || !effectivelyEnabled()) return;   // a driver that is off holds no frame
        // Sized for the window slice, using the same resolver the send loop does.
        nrOfLightsType winStart, n;
        windowSlice(sourceBuffer_->count(), winStart, n);
        const uint8_t ch = correction_.outChannels;
        if (n == 0 || ch == 0) return;
        if (corrected_.count() >= n && corrected_.channelsPerLight() >= ch) return;
        // The send task reads the buffer while it paces a frame, so a reallocation waits it out and restarts it.
        const bool wasSending = sendTask_.impl != nullptr;
        stopSendTask();
        corrected_.allocate(n, ch);
        frameReplaced();
        publishHeapBytes();
        if (wasSending) startSendTask();
    }
    uint32_t taskStarts_ = 0;   ///< send-task starts, for taskStartsForTest
    Receiver following_[kMaxReceivers] = {};   ///< followReceivers' working copy of the destinations, resolved before it replaces them
    char preparedReceivers_[sizeof(receivers)] = {};      ///< the receiver text the running destinations came from
    Addressing preparedMode_ = Addressing::Unicast;   ///< and the addressing
};

} // namespace mm
