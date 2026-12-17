#pragma once

/// The services a computer's responder announces and whether it announces them: the bookkeeping the macOS and Windows responders share. Each says how one service starts and stops, and calls these on its own queue or under its own lock.

#include <atomic>
#include <cstdint>
#include <map>
#include <string>

namespace mm::platform {

/// The services by `_type._proto`, kept across end so the next begin announces them again; a `Service` carries `port` and `txt`.
template <class Service> struct MdnsRegistry {
    std::string name;                          ///< the device name, each service's instance
    bool begun = false;                        ///< between begin and end, when a service registers as it is announced
    std::map<std::string, Service> services;   ///< by `_type._proto`
    std::atomic<const char*> refused{""};      ///< what the responder refused since the last begin, which NetworkModule retries; set from any thread

    /// A service the responder refused, at once or in its completion; the log names which.
    void refuse() { refused = "a service was refused"; }

    /// Announce every service under `deviceName`, again on a rename.
    template <class Start> void begin(const char* deviceName, Start start) {
        name = deviceName;
        begun = true;
        refused = "";
        for (auto& [regtype, s] : services) start(regtype, s);
    }

    /// Hold a service with its one TXT item, and announce it while begun.
    template <class Start> void advertise(const char* type, const char* proto, uint16_t port, const char* txt, Start start) {
        const std::string regtype = std::string(type) + "." + proto;
        Service& s = services[regtype];
        s.port = port;
        s.txt = txt;
        if (begun) start(regtype, s);
    }

    /// Withdraw one service and forget it.
    template <class Stop> void withdraw(const char* type, const char* proto, Stop stop) {
        const auto it = services.find(std::string(type) + "." + proto);
        if (it == services.end()) return;
        stop(it->second);
        services.erase(it);
    }

    /// Withdraw every service, kept for the next begin.
    template <class Stop> void end(Stop stop) {
        begun = false;
        for (auto& [regtype, s] : services) stop(s);
    }
};

}  // namespace mm::platform
