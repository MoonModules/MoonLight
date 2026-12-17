#pragma once

/// A responder the host lends the host platform's mDNS calls: an app shell that has one sets it, as the Android app does with NsdManager through main_android.cpp. Unset, the calls only remember what a test reads back.

#include <cstdint>

namespace mm::platform {

/// The responder's calls, each null where the host lends none.
struct HostMdns {
    bool (*begin)(const char* deviceName) = nullptr;                          ///< announce every service under this name, again on a rename; false when the name cannot answer or a service is refused, with `error` saying why
    void (*advertise)(const char* type, const char* proto, uint16_t port, const char* txt) = nullptr;   ///< announce a service, such as `_apple-midi._udp`, with its one TXT item `key=value`, empty for none
    void (*withdraw)(const char* type, const char* proto) = nullptr;          ///< withdraw one service
    void (*end)() = nullptr;                                                  ///< withdraw everything
    const char* (*hostName)() = nullptr;                                      ///< the host name the responder answers to, the label before `.local`
    const char* (*error)() = nullptr;                                         ///< why the responder is silent, such as `avahi-daemon not running`, or what it refused; empty while it announces everything
};

/// Lend the platform a responder, before the firmware starts.
void setHostMdns(const HostMdns& responder);

/// The system's responder on a computer, from the one `platform_host_mdns_<system>.cpp` the build compiles: dns_sd on macOS, `DnsServiceRegister` on Windows, avahi-daemon on Linux.
HostMdns systemMdns();

}  // namespace mm::platform
