#pragma once

#include "core/util/ReceiverList.h"   // Receiver: a unicast send goes to each parsed receiver
#include "core/util/format.h"         // formatTo: the skipped receivers named into a status buffer
#include "platform/nonblocking.h"     // MM_NONBLOCKING: senders read the record on the render path

#include <cstdint>

namespace mm {

/// One rule for every service that sends one packet to many receivers: unicast to a receiver list, multicast to a group, or broadcast.
///
/// Why each, and how discovery proves a network drops multicast: [Multicast and IGMP snooping](../../../explanation/architecture/moonlight.md#multicast-and-igmp-snooping).

/// How a service sends to many receivers; a service offers only the modes its protocol allows.
enum class Addressing : uint8_t {
    Unicast,              ///< a copy to each receiver in the list
    Multicast,            ///< one copy to the group
    MulticastBroadcast,   ///< the group, plus the broadcast address
    Broadcast,            ///< one copy to every device on the subnet
};

/// The modes' names as a select shows them, indexed by `Addressing`.
inline constexpr const char* kAddressingNames[] = {"unicast", "multicast", "multicast + broadcast", "broadcast"};
/// One mode's name, for a service that offers a list of its own.
constexpr const char* addressingName(Addressing mode) { return kAddressingNames[static_cast<uint8_t>(mode)]; }

/// The limited broadcast address, which every device on the subnet receives.
inline constexpr uint8_t kBroadcastAddress[4] = {255, 255, 255, 255};

/// What the network has proven about multicast, set by discovery's evidence, and how far a stream may reach, set on the Network card: one record per device.
struct NetworkPath {
    /// A peer's presence kept arriving over broadcast with no multicast copy, so the group does not reach this device.
    bool multicastDropped = false;
    /// Streams also reach receivers behind a gateway: a VPN peer, a bridged container.
    bool routedReceivers = false;
    /// The device's record, which discovery and the Network card write and every sender reads.
    static NetworkPath& current() MM_NONBLOCKING;
};

/// The record itself, a constant-initialized global, so reading it costs no function-local static's guard on the render path.
inline NetworkPath networkPath;
inline NetworkPath& NetworkPath::current() MM_NONBLOCKING { return networkPath; }

/// How often a service sends, which decides whether a network that drops multicast gets a broadcast copy.
enum class Traffic : uint8_t {
    Occasional,   ///< presence every ten seconds, feedback while a control moves: a broadcast copy costs the LAN next to nothing
    FrameRate,    ///< a steady stream, lights or audio: a broadcast copy per packet would load every device on the LAN
};

/// Whether a send in `mode` also goes to the broadcast address, by choice or because the network proved it must.
inline bool alsoBroadcast(Addressing mode, Traffic traffic) {
    return mode == Addressing::MulticastBroadcast
        || (mode == Addressing::Multicast && traffic == Traffic::Occasional && NetworkPath::current().multicastDropped);
}

/// Whether a send of `traffic` goes to `r`: it has an address, and a stream goes on-link only unless routed receivers are allowed, since a receiver behind the gateway is almost always a stale address.
inline bool sendsTo(const Receiver& r, Traffic traffic) {
    return r.hasAddress() && (r.onLink || traffic == Traffic::Occasional || NetworkPath::current().routedReceivers);
}

/// Name into `out` the receivers a stream skips as off-link, the first by address and the rest by count, for the sender's status; false when none is.
inline bool describeOffLink(char* out, size_t size, const Receiver* receivers, uint8_t receiverCount) {
    if (NetworkPath::current().routedReceivers) return false;
    const Receiver* first = nullptr;
    uint8_t more = 0;
    for (uint8_t i = 0; i < receiverCount; i++) {
        if (!receivers[i].hasAddress() || receivers[i].onLink) continue;
        if (first) more++; else first = &receivers[i];
    }
    if (!first) return false;
    const uint8_t* ip = first->ip;
    if (more) formatTo(out, size, "%u.%u.%u.%u and %u more not on this network: skipped", ip[0], ip[1], ip[2], ip[3], more);
    else formatTo(out, size, "%u.%u.%u.%u not on this network: skipped", ip[0], ip[1], ip[2], ip[3]);
    return true;
}

/// Send one packet where `mode` says through `send(ip)`, skipping a receiver with no address yet (a name not resolved, a group's member not heard) and, for a stream, one off-link.
template <class Send>
void sendAddressed(Addressing mode, Traffic traffic, const Receiver* receivers, uint8_t receiverCount, const uint8_t group[4], Send&& send) {
    switch (mode) {
        case Addressing::Unicast:
            for (uint8_t i = 0; i < receiverCount; i++)
                if (sendsTo(receivers[i], traffic)) send(receivers[i].ip);
            return;
        case Addressing::Broadcast:
            send(kBroadcastAddress);
            return;
        case Addressing::Multicast:
        case Addressing::MulticastBroadcast:
            send(group);
            if (alsoBroadcast(mode, traffic)) send(kBroadcastAddress);
            return;
    }
}

}  // namespace mm
