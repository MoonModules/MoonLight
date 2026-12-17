/// The platform's mDNS on Windows: the services the modules announce, registered with the system's own responder through `DnsServiceRegister` (Windows 10 and later).
///
/// Each registration lives on the heap, counted: its service holds one reference and each pending completion one, since `DnsServiceRegister` and `DnsServiceDeRegister` both complete on a system thread through the request's callback, and the last one to let go frees it.
///
/// The machine keeps its own host name: a record points at `<computer>.local`, which Windows answers itself, and the device name is the instance a browser lists.

#include "host_mdns.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <windns.h>

#include <atomic>
#include <cstdio>
#include <map>
#include <mutex>
#include <string>

namespace mm::platform {

namespace {

// One registration: the request and the instance it names stay alive until its last completion.
struct Registration {
    DNS_SERVICE_REGISTER_REQUEST req{};
    PDNS_SERVICE_INSTANCE instance = nullptr;
    std::string regtype;
    std::atomic<int> refs{0};           // the service's hold and one per completion still to come
    std::atomic<bool> withdrawn{false}; // its deregister was asked, so a completion is that one's
};

struct Service {
    uint16_t port = 0;
    std::string txt;                   // one `key=value` item, empty for none
    Registration* live = nullptr;      // the registration announcing it, null while withdrawn
};

std::mutex mutex_;                     // guards the state below; the completions touch only their own registration
std::string name_;
bool begun_ = false;                   // between begin and end, when a service registers as it is announced
std::map<std::string, Service> services_;   // by `_type._proto`, kept across end so the next begin announces them again
char hostBuf_[64] = {};                // the computer's DNS host name, the label before `.local`

std::wstring widen(const std::string& s) { return std::wstring(s.begin(), s.end()); }   // the names are ASCII

// Let go of one reference; the last frees the registration.
void drop(Registration* reg) {
    if (--reg->refs > 0) return;
    if (reg->instance) DnsServiceFreeInstance(reg->instance);
    delete reg;
}

void WINAPI completed(DWORD status, PVOID context, PDNS_SERVICE_INSTANCE instance) {
    auto* reg = static_cast<Registration*>(context);
    const wchar_t* registered = instance && instance->pszInstanceName ? instance->pszInstanceName : L"?";   // the name Windows settled on, which a clash changes
    if (status != ERROR_SUCCESS) std::printf("mDNS: %s %s failed, error %lu\n", reg->regtype.c_str(), reg->withdrawn ? "withdrawal" : "registration", status);
    else if (!reg->withdrawn) std::printf("mDNS: %s registered as %ls\n", reg->regtype.c_str(), registered);
    if (instance) DnsServiceFreeInstance(instance);
    drop(reg);
}

void stop(Service& s) {
    Registration* reg = s.live;
    if (!reg) return;
    s.live = nullptr;
    ++reg->refs;   // the deregister completion's
    reg->withdrawn = true;
    if (DnsServiceDeRegister(&reg->req, nullptr) != DNS_REQUEST_PENDING) drop(reg);
    drop(reg);     // the service's
}

void start(const std::string& regtype, Service& s) {
    stop(s);
    auto* reg = new Registration;
    reg->regtype = regtype;
    const std::wstring instanceName = widen(name_ + "." + regtype + ".local"), host = widen(std::string(hostBuf_) + ".local");
    const size_t eq = s.txt.find('=');
    const std::wstring key = widen(s.txt.substr(0, eq)), value = eq == std::string::npos ? L"" : widen(s.txt.substr(eq + 1));
    PCWSTR keys[] = {key.c_str()}, values[] = {value.c_str()};
    reg->instance = DnsServiceConstructInstance(instanceName.c_str(), host.c_str(), nullptr, nullptr, s.port, 0, 0,
                                                eq == std::string::npos ? 0 : 1, keys, values);
    reg->req.Version = DNS_QUERY_REQUEST_VERSION1;
    reg->req.pServiceInstance = reg->instance;
    reg->req.pRegisterCompletionCallback = completed;
    reg->req.pQueryContext = reg;
    reg->refs = 2;   // the service's and the register completion's
    const DWORD status = reg->instance ? DnsServiceRegister(&reg->req, nullptr) : ERROR_OUTOFMEMORY;
    if (status != DNS_REQUEST_PENDING) {
        std::printf("mDNS: %s registration refused, error %lu\n", regtype.c_str(), status);
        reg->refs = 1;   // the service's alone, as no completion comes
        drop(reg);
        return;
    }
    s.live = reg;
}

bool begin(const char* deviceName) {
    std::lock_guard lock(mutex_);
    name_ = deviceName;
    begun_ = true;
    for (auto& [regtype, s] : services_) start(regtype, s);   // a rename registers each again under the new name
    return true;   // Windows answers its own host name; a refused service is logged
}

void advertise(const char* type, const char* proto, uint16_t port, const char* txt) {
    std::lock_guard lock(mutex_);
    const std::string regtype = std::string(type) + "." + proto;
    Service& s = services_[regtype];
    s.port = port;
    s.txt = txt;
    if (begun_) start(regtype, s);
}

void withdraw(const char* type, const char* proto) {
    std::lock_guard lock(mutex_);
    const auto it = services_.find(std::string(type) + "." + proto);
    if (it == services_.end()) return;
    stop(it->second);
    services_.erase(it);
}

void end() {
    std::lock_guard lock(mutex_);
    begun_ = false;
    for (auto& [regtype, s] : services_) stop(s);
}

const char* hostName() { return hostBuf_; }

}  // namespace

HostMdns systemMdns() {
    DWORD size = sizeof(hostBuf_);
    if (!GetComputerNameExA(ComputerNameDnsHostname, hostBuf_, &size)) hostBuf_[0] = '\0';
    return {begin, advertise, withdraw, end, hostName};
}

}  // namespace mm::platform
