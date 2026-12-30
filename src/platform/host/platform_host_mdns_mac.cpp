/// The platform's mDNS on macOS: the services the modules announce, registered with mDNSResponder (Bonjour) through dns_sd.
///
/// One serial dispatch queue carries every DNSService call and callback, as dns_sd asks of a registration set on a queue.
///
/// The machine keeps its own host name: a record points at `<machine>.local`, the device name is the instance a browser lists, and Bonjour renames a taken one, `MM-Desktop (2)`.

#include "host_mdns.h"
#include "host_mdns_registry.h"

#include <arpa/inet.h>   // htons: dns_sd takes the port in network order
#include <SystemConfiguration/SCDynamicStoreCopySpecific.h>   // SCDynamicStoreCopyLocalHostName: the name Bonjour answers to
#include <dispatch/dispatch.h>
#include <dns_sd.h>

#include <cstdio>
#include <string>

namespace mm::platform {

namespace {

struct Service {
    uint16_t port = 0;
    std::string txt;           // one `key=value` item, empty for none
    DNSServiceRef ref = nullptr;   // the live registration, null while withdrawn
};

dispatch_queue_t queue_ = nullptr;
MdnsRegistry<Service> registry_;   // touched on the queue alone

// Run `f` on the queue and wait for it.
template <typename F> void onQueue(F& f) {
    dispatch_sync_f(queue_, &f, [](void* p) { (*static_cast<F*>(p))(); });
}

void registered(DNSServiceRef, DNSServiceFlags, DNSServiceErrorType err, const char* name, const char* regtype, const char*, void*) {
    if (err == kDNSServiceErr_NoError) { std::printf("mDNS: %s registered as %s\n", regtype, name); return; }
    std::printf("mDNS: %s not registered, error %d\n", regtype, static_cast<int>(err));
    registry_.refuse();
}

void stop(Service& s) {
    if (s.ref) DNSServiceRefDeallocate(s.ref);
    s.ref = nullptr;
}

void start(const std::string& regtype, Service& s) {
    stop(s);
    TXTRecordRef txt;
    TXTRecordCreate(&txt, 0, nullptr);
    const size_t eq = s.txt.find('=');
    if (eq != std::string::npos) {
        const std::string key = s.txt.substr(0, eq), value = s.txt.substr(eq + 1);
        TXTRecordSetValue(&txt, key.c_str(), static_cast<uint8_t>(value.size()), value.data());
    }
    const DNSServiceErrorType err = DNSServiceRegister(&s.ref, 0, kDNSServiceInterfaceIndexAny, registry_.name.c_str(), regtype.c_str(),
                                                       nullptr, nullptr, htons(s.port), TXTRecordGetLength(&txt),
                                                       TXTRecordGetBytesPtr(&txt), registered, nullptr);
    TXTRecordDeallocate(&txt);
    if (err != kDNSServiceErr_NoError) {
        std::printf("mDNS: %s not registered, error %d\n", regtype.c_str(), static_cast<int>(err));
        s.ref = nullptr;
        registry_.refuse();
        return;
    }
    DNSServiceSetDispatchQueue(s.ref, queue_);
}

bool begin(const char* deviceName) {
    auto f = [&] { registry_.begin(deviceName, start); };
    onQueue(f);
    return !*registry_.refused.load();
}

void advertise(const char* type, const char* proto, uint16_t port, const char* txt) {
    auto f = [&] { registry_.advertise(type, proto, port, txt, start); };
    onQueue(f);
}

void withdraw(const char* type, const char* proto) {
    auto f = [&] { registry_.withdraw(type, proto, stop); };
    onQueue(f);
}

void end() {
    auto f = [&] { registry_.end(stop); };
    onQueue(f);
}

// The machine's Bonjour name, `My-MacBook-Air` where the DHCP name may read `Mac.lan`, read once at startup.
std::string localHostName_;

const char* hostName() { return localHostName_.c_str(); }

const char* error() { return registry_.refused.load(); }

}  // namespace

HostMdns systemMdns() {
    if (!queue_) queue_ = dispatch_queue_create("org.moonmodules.moonlight.mdns", DISPATCH_QUEUE_SERIAL);
    if (CFStringRef name = SCDynamicStoreCopyLocalHostName(nullptr)) {
        char buf[64] = {};
        if (CFStringGetCString(name, buf, sizeof(buf), kCFStringEncodingUTF8)) localHostName_ = buf;
        CFRelease(name);
    }
    return {begin, advertise, withdraw, end, hostName, error};
}

}  // namespace mm::platform
