#pragma once

/// The services a board's modules announce, kept in a fixed table so every mdnsInit announces them again: the HTTP server's two, a MIDI session, room to spare. The ESP32 and the Teensy share it; a computer's responder keeps its own.

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>

namespace mm::platform {

/// One announced service.
struct MdnsService {
    char type[16];    ///< such as `_http`
    char proto[8];    ///< `_tcp` or `_udp`
    uint16_t port;    ///< 0 for a free slot
    char txt[24];     ///< its one TXT item `key=value`, empty for none
};

/// The table: a slot per service, free while its port is 0.
template <size_t N> struct MdnsServices {
    MdnsService slots[N] = {};

    /// The slot holding this service, else null.
    MdnsService* find(const char* type, const char* proto) {
        for (auto& e : slots)
            if (e.port && std::strcmp(e.type, type) == 0 && std::strcmp(e.proto, proto) == 0) return &e;
        return nullptr;
    }

    /// Store the service in its own slot or a free one and return it; null when the table is full, and the service stays unannounced.
    MdnsService* put(const char* type, const char* proto, uint16_t port, const char* txt) {
        MdnsService* slot = find(type, proto);
        for (auto& e : slots) if (!slot && !e.port) slot = &e;
        if (!slot) return nullptr;
        std::snprintf(slot->type, sizeof(slot->type), "%s", type);
        std::snprintf(slot->proto, sizeof(slot->proto), "%s", proto);
        std::snprintf(slot->txt, sizeof(slot->txt), "%s", txt ? txt : "");
        slot->port = port;
        return slot;
    }
};

}  // namespace mm::platform
