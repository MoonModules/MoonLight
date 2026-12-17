/// The platform's mDNS on Linux: the services the modules announce, registered with avahi-daemon through Avahi's client library.
///
/// The library is opened at runtime, its few calls declared here from Avahi's headers, so the program needs Avahi only to announce: where Avahi is missing it runs unannounced, and the Network card says so.
///
/// Avahi's threaded poll runs the client on a thread of its own; the module threads take its lock, and its callbacks run with the lock held. One entry group holds every service, renamed as Avahi suggests on a collision, and a daemon restart reconnects, as avahi-publish does.

#include "host_mdns.h"

#include <dlfcn.h>

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <map>
#include <string>

namespace mm::platform {

namespace {

// Avahi's C API, as avahi-common and avahi-client declare it: opaque handles, and enums passed as int.
struct AvahiPoll;
struct AvahiThreadedPoll;
struct AvahiClient;
struct AvahiEntryGroup;
constexpr int kIfUnspec = -1, kProtoUnspec = -1;   // every interface, IPv4 and IPv6
constexpr int kClientNoFail = 2;                   // wait for a daemon that is absent or restarting
constexpr int kClientRegistering = 1, kClientRunning = 2, kClientCollision = 3, kClientFailure = 100, kClientConnecting = 101;
constexpr int kGroupCollision = 3, kGroupFailure = 4;
constexpr int kErrCollision = -8, kErrDisconnected = -23;
using ClientCallback = void (*)(AvahiClient*, int, void*);
using GroupCallback = void (*)(AvahiEntryGroup*, int, void*);

struct Avahi {
    AvahiThreadedPoll* (*threadedPollNew)();
    const AvahiPoll* (*threadedPollGet)(AvahiThreadedPoll*);
    int (*threadedPollStart)(AvahiThreadedPoll*);
    void (*threadedPollLock)(AvahiThreadedPoll*);
    void (*threadedPollUnlock)(AvahiThreadedPoll*);
    char* (*alternativeServiceName)(const char*);
    void (*free)(void*);
    const char* (*strerror)(int);
    AvahiClient* (*clientNew)(const AvahiPoll*, int, ClientCallback, void*, int*);
    void (*clientFree)(AvahiClient*);
    int (*clientErrno)(AvahiClient*);
    const char* (*clientGetHostName)(AvahiClient*);
    AvahiEntryGroup* (*groupNew)(AvahiClient*, GroupCallback, void*);
    int (*groupAddService)(AvahiEntryGroup*, int, int, int, const char*, const char*, const char*, const char*, uint16_t, ...);
    int (*groupCommit)(AvahiEntryGroup*);
    int (*groupReset)(AvahiEntryGroup*);
    int (*groupIsEmpty)(AvahiEntryGroup*);
} av;

// Look `symbol` up into `fn`, counting it in `missing` when the library lacks it.
template <typename F> void bind(void* lib, const char* symbol, F& fn, int& missing) {
    fn = reinterpret_cast<F>(dlsym(lib, symbol));
    missing += fn == nullptr;
}

bool load() {
    void* common = dlopen("libavahi-common.so.3", RTLD_NOW | RTLD_GLOBAL);
    void* client = dlopen("libavahi-client.so.3", RTLD_NOW);
    if (!common || !client) return false;
    int missing = 0;
    bind(common, "avahi_threaded_poll_new", av.threadedPollNew, missing);
    bind(common, "avahi_threaded_poll_get", av.threadedPollGet, missing);
    bind(common, "avahi_threaded_poll_start", av.threadedPollStart, missing);
    bind(common, "avahi_threaded_poll_lock", av.threadedPollLock, missing);
    bind(common, "avahi_threaded_poll_unlock", av.threadedPollUnlock, missing);
    bind(common, "avahi_alternative_service_name", av.alternativeServiceName, missing);
    bind(common, "avahi_free", av.free, missing);
    bind(common, "avahi_strerror", av.strerror, missing);
    bind(client, "avahi_client_new", av.clientNew, missing);
    bind(client, "avahi_client_free", av.clientFree, missing);
    bind(client, "avahi_client_errno", av.clientErrno, missing);
    bind(client, "avahi_client_get_host_name", av.clientGetHostName, missing);
    bind(client, "avahi_entry_group_new", av.groupNew, missing);
    bind(client, "avahi_entry_group_add_service", av.groupAddService, missing);
    bind(client, "avahi_entry_group_commit", av.groupCommit, missing);
    bind(client, "avahi_entry_group_reset", av.groupReset, missing);
    bind(client, "avahi_entry_group_is_empty", av.groupIsEmpty, missing);
    return missing == 0;
}

struct Service {
    uint16_t port = 0;
    std::string txt;   // one `key=value` item, empty for none
};

AvahiThreadedPoll* poll_ = nullptr;
AvahiClient* client_ = nullptr;
AvahiEntryGroup* group_ = nullptr;
bool running_ = false;                         // the daemon has its host name established
bool begun_ = false;                           // between begin and end
std::string name_;                             // the instance name, the device name or Avahi's alternative to it
std::string asked_;                            // the device name last asked for, so a retry keeps the alternative a clash gave
std::string host_;                             // the host name the daemon answers to
char hostBuf_[64] = {};
std::map<std::string, Service> services_;      // by `_type._proto`
std::atomic<const char*> error_{""};           // why the responder is silent, a literal the Network card shows
std::atomic<const char*> refused_{""};         // what the daemon refused since the last publish, which NetworkModule retries

// The calls from the module threads take the poll's lock; the callbacks already hold it.
struct Locked {
    Locked() { av.threadedPollLock(poll_); }
    ~Locked() { av.threadedPollUnlock(poll_); }
};

void rename() {
    char* alt = av.alternativeServiceName(name_.c_str());
    std::printf("mDNS: %s is taken, announcing as %s\n", name_.c_str(), alt);
    name_ = alt;
    av.free(alt);
}

void groupChanged(AvahiEntryGroup*, int state, void*);

// Add every service to the group; false when the name collides with another host's.
bool addServices() {
    for (const auto& [regtype, s] : services_) {
        int err = av.groupAddService(group_, kIfUnspec, kProtoUnspec, 0, name_.c_str(), regtype.c_str(), nullptr, nullptr, s.port,
                                     s.txt.empty() ? nullptr : s.txt.c_str(), nullptr);
        if (err == kErrCollision) return false;
        if (err < 0) {
            std::printf("mDNS: %s not added, %s\n", regtype.c_str(), av.strerror(err));
            refused_ = "Avahi refused a service";
        }
    }
    return true;
}

// Put every service in the group afresh and commit it; with the lock held.
void publish() {
    if (!client_ || !running_ || !begun_) return;
    refused_ = "";
    if (group_) av.groupReset(group_);
    else group_ = av.groupNew(client_, groupChanged, nullptr);
    if (!group_) {
        std::printf("mDNS: no entry group, %s\n", av.strerror(av.clientErrno(client_)));
        refused_ = "Avahi gave no entry group";
        return;
    }
    if (!addServices()) { rename(); publish(); return; }
    if (!av.groupIsEmpty(group_) && av.groupCommit(group_) < 0) refused_ = "Avahi refused the services";
}

void groupChanged(AvahiEntryGroup*, int state, void*) {
    if (state == kGroupCollision) { rename(); publish(); }
    else if (state == kGroupFailure) {
        std::printf("mDNS: the services failed, %s\n", av.strerror(av.clientErrno(client_)));
        refused_ = "Avahi refused the services";
    }
}

void clientChanged(AvahiClient* c, int state, void*);

// A client for the daemon on the poll's thread; its callback reports the daemon's state from then on.
void connect() {
    int err = 0;
    client_ = av.clientNew(av.threadedPollGet(poll_), kClientNoFail, clientChanged, nullptr, &err);
    if (!client_) error_ = err ? av.strerror(err) : "Avahi refused the client";   // Avahi's own words, such as no D-Bus to reach the daemon through
}

void clientChanged(AvahiClient* c, int state, void*) {
    client_ = c;   // the first call comes from inside avahi_client_new, before it returns the handle
    switch (state) {
    case kClientRunning:
        running_ = true;
        if (const char* h = av.clientGetHostName(c)) host_ = h;
        error_ = "";
        publish();
        break;
    case kClientRegistering:
    case kClientCollision:
        running_ = false;   // the daemon withdrew everything while its host name settles; RUNNING publishes again
        if (group_) av.groupReset(group_);
        break;
    case kClientConnecting:
        running_ = false;
        error_ = "avahi-daemon not running";
        break;
    case kClientFailure: {
        running_ = false;
        const bool restarted = av.clientErrno(c) == kErrDisconnected;
        av.clientFree(c);
        client_ = nullptr;
        group_ = nullptr;   // freed with its client
        if (restarted) connect();   // the daemon restarted: a new client waits for it
        else error_ = "Avahi client failed";   // the next begin connects again
        break;
    }
    default:
        break;
    }
}

// Why the responder is silent, else what the daemon refused; empty while it announces everything.
const char* error() {
    const char* silent = error_.load();
    return *silent ? silent : refused_.load();
}

bool begin(const char* deviceName) {
    if (!poll_) return false;
    Locked lock;
    if (asked_ != deviceName) name_ = asked_ = deviceName;   // a rename announces under the new name
    begun_ = true;
    if (!client_) connect();   // D-Bus was out of reach, at startup or since: NetworkModule's retry reaches it again
    publish();
    return *error() == '\0';
}

void advertise(const char* type, const char* proto, uint16_t port, const char* txt) {
    if (!poll_) return;
    Locked lock;
    services_[std::string(type) + "." + proto] = {port, txt};
    publish();
}

void withdraw(const char* type, const char* proto) {
    if (!poll_) return;
    Locked lock;
    services_.erase(std::string(type) + "." + proto);
    publish();
}

void end() {
    if (!poll_) return;
    Locked lock;
    begun_ = false;
    if (group_) av.groupReset(group_);
}

const char* hostName() {
    if (!poll_) return "";
    Locked lock;
    std::snprintf(hostBuf_, sizeof(hostBuf_), "%s", host_.c_str());
    return hostBuf_;
}

// Open the library and start the client on its poll thread, once.
void start() {
    if (!load()) { error_ = "libavahi-client3 not installed"; return; }
    poll_ = av.threadedPollNew();
    if (!poll_) { error_ = "Avahi gave no poll thread"; return; }
    connect();
    av.threadedPollStart(poll_);
}

}  // namespace

HostMdns systemMdns() {
    if (!poll_) start();
    return {begin, advertise, withdraw, end, hostName, error};
}

}  // namespace mm::platform
