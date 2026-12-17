/// The platform's mDNS on macOS: the services the modules announce, registered with mDNSResponder (Bonjour) through dns_sd.
///
/// One serial dispatch queue carries every DNSService call and callback, as dns_sd asks of a registration set on a queue.
///
/// The machine keeps its own host name: a record points at `<machine>.local`, the device name is the instance a browser lists, and Bonjour renames a taken one, `MM-Desktop (2)`.

#include "host_mdns.h"

#include <arpa/inet.h>   // htons: dns_sd takes the port in network order
#include <SystemConfiguration/SystemConfiguration.h>   // SCDynamicStoreCopyLocalHostName: the name Bonjour answers to
#include <dispatch/dispatch.h>
#include <dns_sd.h>

#include <cstdio>
#include <map>
#include <string>

namespace mm::platform {

namespace {

struct Service {
    uint16_t port = 0;
    std::string txt;           // one `key=value` item, empty for none
    DNSServiceRef ref = nullptr;   // the live registration, null while withdrawn
};

dispatch_queue_t queue_ = nullptr;
std::string name_;
bool begun_ = false;                          // between begin and end, when a service registers as it is announced
std::map<std::string, Service> services_;     // by `_type._proto`, kept across end so the next begin announces them again

// Run `f` on the queue and wait for it.
template <typename F> void onQueue(F& f) {
    dispatch_sync_f(queue_, &f, [](void* p) { (*static_cast<F*>(p))(); });
}

void registered(DNSServiceRef, DNSServiceFlags, DNSServiceErrorType err, const char* name, const char* regtype, const char*, void*) {
    if (err == kDNSServiceErr_NoError) std::printf("mDNS: %s registered as %s\n", regtype, name);
    else std::printf("mDNS: %s not registered, error %d\n", regtype, static_cast<int>(err));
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
    const DNSServiceErrorType err = DNSServiceRegister(&s.ref, 0, kDNSServiceInterfaceIndexAny, name_.c_str(), regtype.c_str(),
                                                       nullptr, nullptr, htons(s.port), TXTRecordGetLength(&txt),
                                                       TXTRecordGetBytesPtr(&txt), registered, nullptr);
    TXTRecordDeallocate(&txt);
    if (err != kDNSServiceErr_NoError) {
        std::printf("mDNS: %s not registered, error %d\n", regtype.c_str(), static_cast<int>(err));
        s.ref = nullptr;
        return;
    }
    DNSServiceSetDispatchQueue(s.ref, queue_);
}

bool begin(const char* deviceName) {
    auto f = [&] {
        name_ = deviceName;
        begun_ = true;
        for (auto& [regtype, s] : services_) start(regtype, s);   // a rename registers each again under the new name
    };
    onQueue(f);
    return true;
}

void advertise(const char* type, const char* proto, uint16_t port, const char* txt) {
    auto f = [&] {
        const std::string regtype = std::string(type) + "." + proto;
        Service& s = services_[regtype];
        s.port = port;
        s.txt = txt;
        if (begun_) start(regtype, s);
    };
    onQueue(f);
}

void withdraw(const char* type, const char* proto) {
    auto f = [&] {
        const auto it = services_.find(std::string(type) + "." + proto);
        if (it == services_.end()) return;
        stop(it->second);
        services_.erase(it);
    };
    onQueue(f);
}

void end() {
    auto f = [&] {
        begun_ = false;
        for (auto& [regtype, s] : services_) stop(s);
    };
    onQueue(f);
}

// The machine's Bonjour name, `My-MacBook-Air` where the DHCP name may read `Mac.lan`, read once at startup.
std::string localHostName_;

const char* hostName() { return localHostName_.c_str(); }

}  // namespace

HostMdns systemMdns() {
    if (!queue_) queue_ = dispatch_queue_create("org.moonmodules.moonlight.mdns", DISPATCH_QUEUE_SERIAL);
    if (CFStringRef name = SCDynamicStoreCopyLocalHostName(nullptr)) {
        char buf[64] = {};
        if (CFStringGetCString(name, buf, sizeof(buf), kCFStringEncodingUTF8)) localHostName_ = buf;
        CFRelease(name);
    }
    return {begin, advertise, withdraw, end, hostName};
}

}  // namespace mm::platform
