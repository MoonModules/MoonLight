#pragma once

#include "core/module/MoonModule.h"
#include "core/util/TryLock.h"   // the cross-thread sender latch (wsLock_)
#include "core/util/ScratchBuffer.h"   // leafHashes_: the growable diff-on-the-wire value-hash cache
#include "core/util/BinaryBroadcaster.h"
#include "core/util/JsonSink.h"   // walkPatch_ holds the second's gathered patch between ticks
#include "core/util/EsphomeOta.h"   // a relay slot speaks ESPHome's update protocol to the device it hands an image
#include "platform/platform_heap.h"   // freeSendHeap
#include "platform/platform_fs.h"   // FsWriteStream, FsReadStream
#include "platform/platform_net.h"   // TcpServer, TcpConnection
#include "platform/platform_ota.h"   // OtaTarget, OtaWrite

#include <array>
#include <cstdint>

namespace mm {

struct StateDocumentResult;

class Scheduler;

namespace ui { struct EmbeddedFile; }   // one served UI file, from the generated ui_embedded.h

/// The embedded HTTP server and WebSocket: it serves the web UI and the REST API behind it.
/// @card HttpServerModule.png
///
/// The routes are in @xref{the-rest-api|The REST API}, and the layering in @xref{what-it-is-allowed-to-include|What it is allowed to include}.
///
/// @attribution Moustachauve
///
/// @technical
///
/// ## What it is allowed to include
///
/// This is core infrastructure and includes no light header; the WLED shim reads the device and its palettes through `LightOutput` and drives the palette through `Scheduler::setControl`.
///
/// ## The REST API
///
/// **A page from outside this network is refused.** A request whose `Origin` names a host beyond it gets 403 before any route, WebSocket and preflight included (`http::isTrustedOrigin`, OWASP's origin check), so a site from the internet cannot use a visitor's browser against the device.
///
/// This network is a private, shared (RFC 6598) or loopback address, `localhost`, a `.local`, `.home.arpa` or `.internal` name, or one label; a page the device served passes under the name it was opened by.
///
/// A DNS-rebinding page's read carries no `Origin`, so its `Host` decides: an IP literal, a local name or the device's own name under any domain, as its router names it, is served, and every other name refused (`http::fromBeyondNetwork`).
///
/// A request with no `Origin`, from a script, another device or Home Assistant, is served as before; MoonBase applies the same rule.
///
/// `GET /` serves `index.html` and the UI assets. Every other route, with its parameters and answers, is the OpenAPI description [the REST API](https://moonmodules.org/MoonLight/reference/api.html) renders, which a test checks against this server's routes.
///
/// ## The two WebSocket channels
///
/// `GET /ws` with `Upgrade: websocket` does the RFC 6455 handshake. `/ws` carries the JSON state and its patches, and `/wsp` the lossy binary preview, each with its own client cap.
///
/// A binary frame drains in memory-adaptive chunks per client per 20 ms tick. A large frame so crosses several ticks without a loop waiting on a socket, and still arrives as one message.
///
/// One preview frame is in flight and a new offer meanwhile is dropped. On `/ws` a client's frames queue behind the one leaving while memory holds them (backlogFits, growBacklog), past which the client is closed and reconnects to a fresh document. Besides that bound, a client is closed on a real error, a FIN or the stall guard, so a slow one stays.
///
/// The preview's guard is 2 s rather than 10. Its clients share one frame, so a client that stopped reading, such as a phone app the system suspended with its socket open, would hold every other viewer's next frame for 10 s.
///
/// ## What a preview client may send back
///
/// Inbound `/wsp` payloads go unmasked and opaque to the producer's sink: a standing frame request and a one-shot table request.
///
/// On `/ws` a client writes a control as `{"module","control","value"}`, as the input bridges do up to 30 times a second; every other mutation goes through REST.
///
/// ## State push: a diff on the wire
///
/// Snapshot then patch, the shape Redux and Firestore sync use and RFC 6902 formalises. Re-serializing the mostly static tree every second on the render thread stuttered the LEDs at 1 Hz.
///
/// A client gets a full state when it subscribes, then each second a patch of the values that changed. Each leaf's serialized value is hashed with FNV-1a and compared with the cached hash. A list's leaf is its rows and, beside them in the entry, their `detail`, so a detail that changes alone is sent too.
///
/// The second's walk moves about 1 ms per 20 ms tick and sends its patch when it ends, so no frame pays for every value. It visits the leaves in the baseline's order, so the cached hash it compares with is the entry after the last match, found without a search.
///
/// Value-compare rather than a dirty flag, so a value the device changes itself, telemetry, a status or a driver, is caught like a `setControl` write with no per-write bookkeeping.
///
/// ## State by subscription
///
/// Publish/subscribe per client: `{"subscribe":[…]}` names the modules a client views, by name or type, each with its descendants, and `"*"` names the whole tree. An `"only":[…]` beside it names modules alone, as a status bar reads System's own controls and not every module under it.
///
/// The full state carries those modules whole and every other module as an outline: its header and children, without controls. A page so gets its root and its status bar's modules.
///
/// A connect alone sends nothing, so a page that subscribes on open gets one document, and the WLED app, which never subscribes, gets only its own frame.
///
/// A subscribe resyncs that client alone. The others first get the patch due, then the baseline is retaken, so none misses a change; a schema change resyncs everyone.
///
/// `{"resync":n}` asks for the view again, as the page does after an add, delete or move. The answer ends with `"resync":n`, so a document already under way is not taken for it.
///
/// ## Ping and Close
///
/// A Ping gets a Pong with its payload, and a Close a Close with its status code before the connection ends (RFC 6455 §5.5). A browser sends neither; a client library pings to keep alive.
///
/// The answer queues behind the frame leaving, so it goes out between frames and never inside a fragment, where RFC 6455 §5.4 forbids it.
///
/// ## The full state streams
///
/// Each client's document streams from its own cursor, a depth-first position resumable at a module's header, each control and each child, a fragment of about 2 KB at a time.
///
/// The first fragment opens a text message, the rest continue it and the last carries FIN: the fragmentation RFC 6455 §5.4 gives a message of unknown size.
///
/// A board so needs one fragment, or its largest control, in one block. The whole tree is more than a 1 MB board's heap can hand out at once.
///
/// The cursor resolves its path again at every step, so a tree changed between fragments still ends in valid JSON, and the schema change queues the resync that follows.
///
/// The same cursor answers `/api/state` a fragment at a time, and writes one module's JSON at once. Patches and the WLED frame wait while any document streams.
///
/// ## A value someone watches move
///
/// A module whose values move in front of someone, a desk's motorized faders, calls `notifyValuesChanged()`. Its changes go out on the next 20 ms tick, at most every 40 ms. A configured control write marks its module the same way, so every other page shows it on the next tick; a driven one rides the second's walk.
///
/// Only that module is walked and its hashes update as it goes, so the second's patch does not send the values again. What the second's walk has gathered goes out first, so an older value it holds never lands after the newer one.
///
/// ## How a leaf is named
///
/// A leaf path is the module name and the control name, or an `@`-prefixed field for per-card header telemetry. Module names are unique tree-wide, so a path is stable.
///
/// ## When a patch cannot describe the change
///
/// One baseline covers what any client subscribes to. A patch is collected once over it, one slice per module, and each client gets the slices its subscription covers.
///
/// A full resync resends the state and retakes the baseline, on a subscribe and after any structural change, since a value patch cannot describe a reshaped tree.
///
/// A schema change forces one through a static hook, since a patch carries no hidden flags or option sets. Any `rebuildControls` triggers it: a control set, a list edit, a network callback.
///
/// A pending resync runs on the 20 ms tick and preempts an in-flight preview frame, so a new client gets its state, and its preview, within tens of milliseconds.
///
/// ## The type list is fixed per binary
///
/// Every type registers at boot, so `/api/types` answers the same for the life of a binary. Its ETag comes from the build's identity and the type names. A browser holding the list is answered 304 and builds no module (RFC 9110 section 13.1.2).
///
/// A full answer builds each type once to read its defaults, one type per refill of a send slot, so no frame pays for them all.
///
/// ## One resumable send
///
/// Every answer but a short reply (`sendResponse`) leaves through one kind of slot: a connection, a head and a body, and a source that refills the body once it is out. The source is a span in flash, a heap block, a preview frame, a file or the state a chunk at a time, or the frames queued for a control client.
///
/// One loop drains them all on the 20 ms transport poll, never on the render tick, so a socket write is never charged to the LEDs. The preview's rate is bounded by that cadence: it is a view, the LEDs are not.
///
/// Each slot moves as much as its socket takes now. A refill, the costly part, waits for the next tick once the tick's 3 ms are spent, and the turn rotates so no slot is favored.
///
/// Below the internal-RAM headroom one send queues at a time through the lease, and a send that stands still for 10 s is closed, a preview client's after 2 s. No client, however slow, holds the render loop.
///
/// ## The WLED-compatibility shim
///
/// WLED-shaped messages make a MoonLight device appear in the WLED apps and Home Assistant's WLED integration, and be controlled from them. Discovery is over mDNS.
///
/// `/json`, `/json/info` and `/json/si` carry one `info` object: name, MAC, address, LED, WiFi and filesystem objects, and the brand and product fields. The app keys on the brand: we interoperate rather than impersonate.
///
/// Live state goes over `/ws` as a state-and-info frame: Drivers brightness, and the active palette's color from `LightOutput::paletteRgb()`, or black without a light output.
///
/// The app's slider and toggle send a frame on the same socket, applied to Drivers brightness through the apply core that REST and Improv share.
///
/// Each client of the WLED API is reported as traffic into this device, requests a minute over the last whole minute, so the map draws a line from it. Its User-Agent's product token names it: `HomeAssistant/` is Home Assistant. A client quiet for five minutes is dropped.
///
/// ## Reading an uplink frame, and taking the lease
///
/// The uplink parser handles RFC 6455 framing alone. It returns a payload length, or -1 without a complete frame, and the bytes consumed, so a coalesced read walks frame by frame.
///
/// It is pure and static, so the byte handling is unit-tested without a socket.
///
/// The sender lease guards the preview's send state against this module's core-0 drain while an offloaded `PreviewDriver` streams from core 1. It try-locks: a busy transport skips a frame.
///
/// ## The per-module state route
///
/// One module's JSON, children included, is served on its own route, byte-identical to its entry in the full state; `/document` serves it as a preset's state document. A name may be percent-encoded.
///
/// ## Two firmware install paths
///
/// A firmware URL is answered at once and installed on its own task, so the browser polls for progress rather than holding a request open.
///
/// On a MoonBase device the URL is staged in NVS and the device reboots into MoonBase, which installs it; otherwise the platform fetches straight to the OTA slot.
///
/// Installing a MoonBase into the factory slot mirrors that, and is the only cable-free fix for a broken recovery image. It vets the image before erasing and does not reboot.
///
/// ## Crossing the domain boundary
///
/// The light-domain `PreviewDriver` streams each frame through this module's `BinaryBroadcaster` interface. `main.cpp`, the one file that knows both, wires them together.
///
/// ## The apply core: the REST API, callable in process
///
/// The add, set and clear-children operations are factored out of the connection, so the HTTP handlers and the Improv serial path share one apply logic and differ only in framing.
///
/// A file write ends in the same re-derive request a control write does, here rather than in a client that remembers a follow-up nudge, which `curl` and MoonDeck would not.
///
/// The re-derive asks the whole tree, and each module decides whether what it holds changed: a scripted module compares a content hash rather than re-reading its source.
///
/// ## Two guards that are static on purpose
///
/// The path decoder is the one guard every filesystem route shares: it refuses a missing or empty path, a `..` traversal and an overlong value. Both guards are static, unit-tested without a socket.
///
/// The header lookup is case-insensitive, as RFC 9112 says field names are. A case-sensitive search reads node's lowercase `content-length` as zero and writes empty files.
///
/// ## What the preview lock guards, and what it does not
///
/// The lock covers the preview channel's send state and sockets, which have producers on both cores once the multicore split engages: core 1 arms frames, core 0 drains and reaps.
///
/// Without it a partial write on one core interleaves inside the other's frame, a close lands under a concurrent write, or one side reads torn send state.
///
/// The control channel is outside it, every writer there running on core 0. The lock try-locks: the loser skips a slot, costing a preview frame and never stalling a render.
///
/// ## The served port is not the port control
///
/// `servedPort` reports the port the listener bound, or zero, and is what a module prints in its URL; the `port` control says what was asked for. The listener follows the control each second, reopening on a change and trying a port the system refused again, printing the failure and the recovery once each (found by Funkelfetisch).
///
/// The bound port is what the server announces over mDNS: `_http._tcp` with `mm=1` and `_wled._tcp` with `mac=`, on the port it serves and so 8080 on a computer, moved with the listener and withdrawn when it closes. The platform registers them under the device's name.
///
/// MoonLightning and the Devices map connect on the announced port; the WLED apps and Home Assistant connect on 80 whatever it says, so they reach a computer only while it serves on 80.
///
/// The schema hook installs without the listener, so a unit test proves it fires a resync without binding a port that may be busy.
///
/// ## How the two channel caps are sized
///
/// The control channel takes eight clients: a few viewers plus a refresh's overlap. The new socket opens before the old one's FIN arrives, and holds a slot until the old one is reaped.
///
/// At four, quick refreshes fill every slot with dead connections and the new upgrade is refused. A slot is only a descriptor and an idle send.
///
/// ## Why the preview cap is lower
///
/// The preview takes four. Both channels share lwIP's sixteen sockets with HTTP, mDNS, Art-Net, MQTT and OTA, so a preview per control client would starve the rest.
///
/// One browser is usual and two must work. A refused preview costs that client its preview alone, and a REST caller such as Home Assistant opens none.
///
/// ## Why the preview has its own connections
///
/// Separate TCP connections keep a 10 KB preview frame from delaying a state push, the standard remedy for head-of-line blocking. The state push has its own sends for the same reason.
///
/// ## Why the sink helpers are members
///
/// The `JsonSink` helpers are members because each reads this module's state. The sink, the SHA-1 of RFC 3174 and the base64 encoder live in headers of their own.
///
/// The WLED shim's fields come from what the WLED-Android app and python-wled require, which Home Assistant uses, rather than a guessed full emulation.
class HttpServerModule : public MoonModule, public BinaryBroadcaster {
public:
    /// The port the server listens on.
    /// @guide 8080 on the host and 80 on a device. A change applies at once, and a port the system refuses is tried again each second: @xref{the-served-port-is-not-the-port-control|how}.
    uint16_t port = 8080;

    /// The scheduler every control write is applied through.
    void setScheduler(Scheduler* s) { scheduler_ = s; }

    /// Stream one binary frame to every client, the producer pushing payload bytes and this prepending the header. @xref{the-two-websocket-channels}
    bool sendBufferedFrame(const uint8_t* header, size_t headerLen,
                           const uint8_t* body, size_t bodyLen) override;
    /// True when no preview frame is draining.
    bool bufferedSendIdle() const MM_NONBLOCKING override { return !previewFrame_.active; }
    /// True when a drain pass has run since the frame was armed and left bytes of it.
    bool bufferedSendBackpressured() const MM_NONBLOCKING override { return previewFrame_.active && previewFrame_.backpressured; }
    /// Drop the in-flight frame, closing any client left mid-message, whose stream would desync.
    void cancelBufferedSend() override;
    /// A preview client whose send stands still this long is closed, the slow-consumer rule: the clients share one frame, so a stopped one holds the next frame from all of them. Shorter than a viewer's reconnect, longer than a slow reader's gaps.
    static constexpr uint32_t kPreviewStallMs = 2000;


    /// How many preview clients are connected.
    int subscriberCount() const override {
        int n = 0;
        for (const auto& pc : previewClients_) if (pc.valid()) n++;
        return n;
    }

    /// Register the producer that receives this channel's inbound client messages (opaque bytes).
    void setClientMessageSink(ClientMessageSink* sink) override { clientSink_ = sink; }

    /// Parse and unmask one client frame from a `/wsp` read, returning its payload length or -1. @xref{reading-an-uplink-frame-and-taking-the-lease}
    static int parsePreviewUplink(const uint8_t* buf, int n, uint8_t out[8], int* consumed);
    /// The longest text frame a client writes, a MIDI batch included. @xref{what-a-preview-client-may-send-back}
    static constexpr size_t kWsTextMax = 400;
    /// The longest control frame payload, a Ping's or a Close's (RFC 6455 §5.5).
    static constexpr size_t kWsControlMax = 125;
    /// Unmask a client frame's payload: `maskAt` points at the four-byte key, the payload following it (RFC 6455 §5.3).
    static void unmask(const uint8_t* maskAt, size_t len, uint8_t* out) {
        for (size_t i = 0; i < len; i++) out[i] = maskAt[4 + i] ^ maskAt[i & 3];
    }
    /// Hand each complete masked text frame in `buf` to `onText`, and each Ping or Close to `onControl` unmasked, returning the bytes consumed. A frame cut off at the end is left unconsumed.
    template <class OnText, class OnControl>
    static size_t walkWsFrames(const uint8_t* buf, size_t total, OnText&& onText, OnControl&& onControl) {
        size_t off = 0;
        while (off + 6 <= total) {
            const uint8_t* fr = buf + off;
            const uint8_t opcode = fr[0] & 0x0f;
            const bool masked = fr[1] & 0x80;
            size_t len = fr[1] & 0x7f;
            size_t hdr = 2;
            if (len == 126) {
                if (off + 4 > total) break;
                len = (size_t(fr[2]) << 8) | fr[3];
                hdr = 4;
            } else if (len == 127) {
                return total;                             // a frame over 64 KB is not ours: drop the read
            }
            if (!masked) return total;                    // a client frame must be masked (RFC 6455): drop the read
            const size_t frameLen = hdr + 4 + len;        // header, mask key, payload
            if (off + frameLen > total) break;            // the rest arrives in a later read
            if (opcode == 0x1 && len < kWsTextMax) {
                char body[kWsTextMax];
                unmask(fr + hdr, len, reinterpret_cast<uint8_t*>(body));
                body[len] = 0;
                onText(body);
            } else if ((opcode == 0x8 || opcode == 0x9) && len <= kWsControlMax && (fr[0] & 0x80)) {
                // A control frame is at most 125 bytes and never fragmented (RFC 6455 §5.5); one that breaks either is malformed and skipped.
                uint8_t payload[kWsControlMax];
                unmask(fr + hdr, len, payload);
                onControl(opcode, payload, len);
            }
            off += frameLen;
        }
        return off;
    }


    /// Take the sender lease, guarding the send state against this module's own drain and push. @xref{what-the-preview-lock-guards-and-what-it-does-not}
    bool tryAcquireSend() override { return wsLock_.tryAcquire(); }
    /// Give the sender lease back.
    void releaseSend() override { wsLock_.release(); }

    /// False: disabling the server through the UI would leave no way to re-enable it.
    bool respectsEnabled() const MM_NONBLOCKING override { return false; }

    /// False: this is the server that renders the state, so it does not list itself as a card.
    bool appearsInUi() const override { return false; }

    /// The port control, and the rest of this module's own surface.
    void defineControls() override;
    /// Open the listener and install the schema hook.
    void setup() override;
    /// Close every connection and unwire the hook.
    void release() override;
    /// Drain the preview and state sends, read inbound WebSocket frames, and serve a pending resync.
    void tick20ms() MM_NONBLOCKING override;
    /// Keep the listener on `port`, then push the state document to every WebSocket client.
    void tick1s() MM_NONBLOCKING override;

    /// What an apply-core operation did, which a transport maps onto its own error reporting.
    enum class OpResult : uint8_t {
        Ok,
        NameInUse,       ///< add of a name some module already holds
        ModuleNotFound,  ///< module / parent name not in the tree
        ControlNotFound, ///< module exists but has no such control (a distinct 404)
        UnknownType,     ///< factory doesn't know the type
        BadRequest,      ///< missing field, top-level add, parent rejected child
        OutOfRange,      ///< numeric value outside bounds
        Malformed,       ///< value didn't parse (such as an IPv4)
        ReadOnly,        ///< tried to write a display-only control, or remove a module the user cannot
        Refused,         ///< the state engine refused the document, its reason in the result the caller passed
    };
    /// Create a module named `id`, refused when that name is in use, or without an id named after its type with a free suffix; `outName` receives the name. @xref{the-apply-core-the-rest-api-callable-in-process}
    OpResult applyAddModule(const char* typeName, const char* id, const char* parentId, char* outName = nullptr, size_t outNameLen = 0, StateDocumentResult* refusal = nullptr, const char* base = nullptr);
    /// Write one control, the single path every transport's control write ends in.
    OpResult applySetControl(const char* moduleName, const char* controlName, const char* valueJson);
    /// Remove a module and everything under it; a top-level or non-editable one is refused.
    OpResult applyDeleteModule(const char* moduleName, StateDocumentResult* refusal = nullptr);
    /// Swap a module for a fresh one of `typeName` in its place, named `wantName`, else its custom name, else the new type's default, made free.
    OpResult applyReplaceModule(const char* moduleName, const char* typeName, const char* wantName, StateDocumentResult* refusal = nullptr);
    /// Rename a module in place, its controls and children kept, refused when the name is taken or the module keeps its name; `outName` receives the name.
    OpResult applyRenameModule(const char* moduleName, const char* newName, char* outName = nullptr, size_t outNameLen = 0, StateDocumentResult* refusal = nullptr);

    /// A file changed, so ask the tree to re-derive whatever was built from it.
    void applyFileChanged(const char* path);

    /// Decode a `path=` query value into `out`, rooted at the mount, false when it is unsafe. @xref{two-guards-that-are-static-on-purpose}
    static bool parseFilePath(const char* query, char* out, size_t cap);

    /// What a replaced module is called: the requested name, else a custom one, else its own default.
    static const char* replacementName(const char* requested, const char* current,
                                       const char* oldDefault);

    /// Apply a WLED state body onto the Drivers controls, the entry every WLED path drives.
    void applyWledState(const char* body);

    /// Test seams for the wire diff, so a unit test proves it without a socket.
    uint16_t buildStatePatchForTest(JsonSink& sink) { return buildStatePatch(sink); }
    /// Test-only: the summary members /api/system leads with after the firmware.
    void writeDeviceSummaryForTest(JsonSink& sink) { writeDeviceSummary(sink); }
    /// Re-baseline the leaf hashes, for a test.
    void baselineLeafHashesForTest() { baselineLeafHashes(true); }
    /// Ask for a full resync, for a test.
    void requestFullResyncForTest() { requestFullResync(); }
    /// Whether a full resync is pending, for a test.
    bool fullResyncPendingForTest() const { return fullResyncPending_; }
    /// Clear the pending resync, for a test.
    void clearFullResyncForTest() { fullResyncPending_ = false; }
    /// Whether one client alone waits for a full state, for a test.
    bool clientResyncPendingForTest(int client) const { return resyncClient_[client]; }
    /// The port the live server is bound to, or 0 when none is up.
    static uint16_t servedPort() { return instance_ ? instance_->boundPort_ : 0; }
    /// The web page and API, on the port the listener bound, and each client of the WLED API, Home Assistant named by its User-Agent.
    void reportNetworkUse(NetworkUse& use) const override;
    /// Count one WLED API request from `peer`, whose `userAgent` may name it, as a request does; for a test.
    void noteApiClientForTest(const uint8_t peer[4], const char* userAgent) { noteApiClient(peer, userAgent); }
    /// Close the minute that turns each client's count into its rate and drops one unheard for five; tick1s does it each minute.
    void closeApiMinute() MM_NONBLOCKING;

    /// Build the early patch of the modules that asked for one, for a test.
    uint16_t buildSoonPatchForTest(JsonSink& sink) { return buildSoonPatch(sink); }
    /// Start the second's walk, for a test.
    void startValueWalkForTest() { startValueWalk(); }
    /// Move the second's walk on by `leaves` leaves, returning whether it has visited every viewed value, for a test.
    bool stepValueWalkForTest(int leaves);
    /// What the second's walk has gathered so far, for a test.
    uint16_t walkPatchForTest(JsonSink& sink) { return writeClientPatch(sink, walkPatch_, nullptr); }

    /// Install the schema-changed and values-changed hooks without opening the listener, which a unit test needs.
    void installHooksForTest() {
        instance_ = this;
        MoonModule::setSchemaChangedHook(&HttpServerModule::onSchemaChanged);
        MoonModule::setValuesChangedHook(&HttpServerModule::onValuesChanged);
    }

    /// Two browsers loading a page at once, six connections each, the most a browser opens to one host.
    static constexpr int kSendSlots = 12;

private:
    platform::TcpServer server_;
    Scheduler* scheduler_ = nullptr;

    /// Eight: a few viewers plus the overlap while a refresh's old socket is still being reaped. @xref{how-the-two-channel-caps-are-sized}
    static constexpr int kMaxWsClients = 8;
    platform::TcpConnection wsClients_[kMaxWsClients];

    /// Four, deliberately fewer: the two arrays share one lwIP socket budget with every other service. @xref{why-the-preview-cap-is-lower}
    static constexpr int kMaxPreviewClients = 4;
    platform::TcpConnection previewClients_[kMaxPreviewClients];
    /// Connections open with no request yet, as many as answers, since a page load's connections can all arrive before their requests.
    static constexpr int kParkedSlots = kSendSlots;
    static constexpr uint32_t kParkMs = 3000;       // how long one waits for its request before it is closed
    platform::TcpConnection parked_[kParkedSlots];
    uint32_t parkedAt_[kParkedSlots] = {};

    /// Every upload, a firmware image among them, and every request whose body comes after its headers is read here across ticks, a bounded slice at a time. Neither a large file nor a slow or lossy client holds the render loop.
    struct FileTransfer {
        enum class Kind : uint8_t { Upload, Firmware, Request, Relay };
        bool active = false;
        Kind kind = Kind::Upload;
        bool refused = false;              // firmware or relay: the writer or the device refused the image, so the rest of the body is read and dropped before the answer
        platform::OtaTarget target = platform::OtaTarget::App;
        platform::TcpConnection conn;
        platform::FsWriteStream wstream;   // valid for an upload
        platform::OtaWrite ota;            // valid for a firmware image
        size_t remaining = 0;              // body bytes still expected
        char* buf = nullptr;               // from the claim to the finish, so an idle server holds none: kTransferBufBytes, or a request's whole text
        size_t bufLen = 0;                 // request: the bytes of it in buf
        uint32_t windowStartMs = 0;        // the stall window under way: a rate guard, not a size or time cap on the transfer itself
        size_t windowBytes = 0;            // body bytes moved in it
        bool waiting = false;              // an upload's whole body is in and waits for a reader of its file
        uint32_t waitSinceMs = 0;          // since then
        platform::TcpConnection peer;      // relay: the ESPHome device the body goes on to
        esphomeota::Client esp;            // relay: its update protocol
        bool peerUp = false;               // relay: connected
        size_t bufAt = 0;                  // relay: how much of buf's bufLen bytes went on
        uint32_t lastMoveMs = 0;           // relay: the last byte moved either way, which the stall guard reads
    };
    static constexpr int kTransferSlots = 2;
    static constexpr size_t kTransferBufBytes = 4096;
    /// An upload's path, kept after its chunk in the slot's own buffer.
    static constexpr size_t kUploadPathBytes = 160;
    /// What a body must move in every stall window. A client on a weak link moves this in ten seconds, and one trickling a byte every few seconds holds its slot as briefly as one that stopped.
    static constexpr size_t kMinBodyBytesPerWindow = 1024;
    /// Count `n` body bytes into the slot's window.
    static void moved(FileTransfer& t, size_t n) { t.windowBytes += n; }
    /// Whether the window that ended moved less than kMinBodyBytesPerWindow, or less than the body had left; starts the next one.
    static bool tooSlow(FileTransfer& t, uint32_t now);
    /// Where an upload's path lives, after its chunk.
    static char* uploadPath(FileTransfer& t) { return t.buf + kTransferBufBytes; }
    static constexpr uint32_t kTransferStallMs = 10000;   // the window a send's progress and a body's rate are judged over
    static constexpr uint32_t kTransferTickBudgetMs = 3;  // several chunks while storage/peer keep up, not one
    std::array<FileTransfer, kTransferSlots> transfers_{};
    /// A free slot with its buffer, `buf` when the caller brings one or a chunk with room for an upload's path, or null once it has answered. That answer is 503 when both slots are busy, 507 when the buffer does not fit.
    FileTransfer* claimTransfer(platform::TcpConnection& conn, char* buf = nullptr);
    /// Start a claimed transfer with `remaining` bytes still to come, taking over the connection and opening its stall window.
    static void startTransfer(FileTransfer& t, platform::TcpConnection& conn, size_t remaining);
    /// Advance every active slot by one bounded chunk; called once per tick, drainSends' sibling for what comes in.
    void driveTransfers();
    /// One upload slot's bounded chunk: socket to storage or to the firmware writer, then the rate guard. Returns whether real bytes moved.
    bool driveUpload(FileTransfer& t, uint32_t now);
    /// A relay slot's step: the ESPHome device's answers in, the handshake out, then the browser's body on to the device, a buffer at a time.
    bool driveRelay(FileTransfer& t, uint32_t now);
    /// End a relay the device refused or closed with the device's reason and error byte as a 502, once the browser's body is in.
    bool endRelayFailed(FileTransfer& t, uint32_t now);
    /// A refused relay's step: the rest of the browser's body read and dropped, then the answer endRelayFailed kept.
    bool drainRelay(FileTransfer& t, uint32_t now);
    /// Whether the relay's connection to the ESPHome device is up; false while it is pending, and false once a refusal or a timeout ended the relay.
    bool relayConnected(FileTransfer& t, uint32_t now);
    /// The device's answers in and the handshake bytes due out; false once the device closed its connection.
    bool relayHandshake(FileTransfer& t, bool& progressed);
    /// The next piece of the browser's body on to the device; false once the browser left, the relay ended.
    bool relayImage(FileTransfer& t, bool& progressed);
    /// How a relay step ends: the device's verdict, its refusal or closing, a stall, or on to the next tick.
    bool relayVerdict(FileTransfer& t, uint32_t now, bool peerOpen, bool progressed);
    /// End a relay with `status` and `body` to the browser.
    bool endRelay(FileTransfer& t, int status, const char* body);
    /// Hand the uploaded image on to the ESPHome device at `host` (`POST /api/relay/esphome?host=&md5=`): its update protocol, the body passed through as it comes.
    void handleRelay(platform::TcpConnection& conn, const char* query, const char* initialBody, size_t initialLen, size_t contentLen);
    /// Whether a send holds `path` open: LittleFS refuses to replace an open file, so an upload of it commits once this is false.
    bool sendingFile(const char* path) const;
    /// Whether an upload of `path` waits to commit, during which a new read of it answers 503 so readers cannot starve the write.
    bool uploadWaiting(const char* path);
    /// One request slot's bounded chunk: socket to its buffer, routed once whole, then the rate guard. Returns whether real bytes moved.
    bool driveRequest(FileTransfer& t, uint32_t now);
    /// Hand a request whose body is still on its way to a slot, with the `got` bytes of its `whole` that arrived.
    void deferRequest(platform::TcpConnection& conn, const char* req, size_t got, size_t whole);
    /// Route one request of `len` bytes, its body whole or, for an upload, its first part.
    void routeRequest(platform::TcpConnection& conn, char* req, size_t len);
    /// The routed request's method and path, members since one request routes at a time.
    char routeMethod_[8] = {};
    char routePath_[128] = {};
    /// Close the connection when asked, free the buffer and the slot; the caller closed the stream.
    void finishTransfer(FileTransfer& t, bool closeConn);
    /// Abandon an upload's file or firmware image, its sender gone or too slow.
    void abandonUpload(FileTransfer& t);
    /// Close every active slot's stream and socket; release()'s own cleanup, since going out of scope frees neither.
    void releaseTransfers();

    /// One answer leaving one connection, resumed a chunk per tick: a head, then a body, refilled from its source until the source runs out. @xref{one-resumable-send}
    struct Send {
        /// What refills the body once it is out.
        enum class Source : uint8_t {
            None,   ///< nothing more: a span in flash or a preview frame, or the queued frames alone
            File,   ///< the next chunk of a file, read into the block
            Tree,   ///< the next fragment of the state, from the cursor in the block
            Types,  ///< the next registered type with its defaults, which builds that one type to read them
        };
        Source source = Source::None;
        bool busy = false;                 ///< bytes are due, so the slot is taken
        bool closing = false;              ///< a Close is queued: the connection ends once it is out
        platform::TcpConnection conn;      ///< an answer's own connection, closed once it is out; a WebSocket client's stays in its array
        const uint8_t* head = nullptr;     ///< a frame header ahead of the body, not owned
        size_t headLeft = 0;
        const uint8_t* body = nullptr;     ///< the bytes leaving now
        size_t bodyLeft = 0;
        char* owned = nullptr;             ///< the heap block the body lies in, a fragment or queued frames, freed once it is out
        void* block = nullptr;             ///< the source's own heap block: a file's stream and chunk, or a tree's cursor and fragment header
        char* queued = nullptr;            ///< whole frames due once the body is out, a control client's only
        size_t queuedLen = 0;
        size_t queuedCap = 0;              ///< the block's size, doubled as frames queue
        uint32_t lastActivityMs = 0;       ///< a stall guard, not a size or time cap on the answer itself
    };
    std::array<Send, kSendSlots> sends_{};
    int sendTurn_ = 0;   ///< where the next tick's drain starts
    /// The frames waiting behind one in flight that a control client may hold, a bound on RAM: a few seconds of a busy page's patches, whose lists go whole at 4 to 10 KB each.
    static constexpr size_t kFrameBacklogMax = 32768;
    /// Whether a backlog of `bytes` fits: within kFrameBacklogMax and a block above the heap reserve.
    static bool backlogFits(size_t bytes);
    /// Grow client send `s`'s backlog block to hold `bytes`, doubling it where memory allows; false when memory refuses, or when the block leaves the send heap under kSendFloor.
    static bool growBacklog(Send& s, size_t bytes);
    /// Answer with `header`, then `data`, a heap block of `len` bytes the send frees once it is out; freed here when no slot takes it.
    void answerBlock(platform::TcpConnection& conn, const char* header, char* data, size_t len);
    /// Answer 200 with the JSON a buffer-mode sink built, through a send slot; 500 when it overflowed.
    void answerJson(platform::TcpConnection& conn, JsonSink& sink);
    /// A free answer slot holding `conn`, or null once a 503 has said every slot is busy.
    Send* claimSend(platform::TcpConnection& conn);
    /// Every send in flight, one loop: what each socket takes now within one time budget, the lease below the headroom, and the stall guard.
    void drainSends();
    /// One send as far as `budget` bytes, the socket and the tick's time allow; `who` is the send as the lease knows it, `stallMs` how long it may stand still before its client is closed.
    void drainSend(Send& s, platform::TcpConnection& conn, const void* who, size_t budget, uint32_t tickStart, uint32_t stallMs);
    /// What a refill found: more bytes, the source's end, or a failure that ends the connection.
    enum class Refill : uint8_t { More, End, Failed };
    /// Free what went out and load the next bytes: queued frames first, at a frame boundary, then the source's next piece.
    Refill refill(Send& s);
    /// End a send: free its blocks and give up its lease turn, leaving its connection to the caller.
    void endSendSlot(Send& s);
    /// Queue one whole frame for control client `client`, closing it when its backlog would not fit (backlogFits).
    void queueFrame(int client, uint8_t opcode, const char* payload, size_t len);

    ClientMessageSink* clientSink_ = nullptr;   // the producer's inbound-message sink (PreviewDriver) @xref{crossing-the-domain-boundary}

    /// The preview frame in flight: a copied header and the caller's stable body, each preview client's send a span over both. @xref{why-the-preview-has-its-own-connections}
    struct PreviewFrame {
        uint8_t hdr[10 + BinaryBroadcaster::kMaxHeaderLen] = {};   // the WebSocket header's ten-byte length form, then the app header, copied since the caller's may be a stack local
        size_t hdrLen = 0;
        const uint8_t* body = nullptr;        // the frame body, borrowed: the producer keeps it alive and cancels before a resize frees it
        size_t bodyLen = 0;
        bool active = false;
        bool backpressured = false;           // a drain pass has run since the frame was armed and left bytes of it
    };
    PreviewFrame previewFrame_;
    Send previewSends_[kMaxPreviewClients];   ///< each preview client's share of the frame; a slow client lags
    /// Whether `who` may queue now: always above the headroom, and below it the one send holding the lease, so none starves and the queue stays one socket's buffer.
    bool maySend(const void* who);
    /// Give the lease up when `who` holds it, as its send ends.
    void endSend(const void* who) {
        if (lowRamSender_ == who) lowRamSender_ = nullptr;
        if (lowRamWaiter_ == who) lowRamWaiter_ = nullptr;
    }
    /// Record that `who` moved bytes, which keeps a lease it holds.
    void sent(const void* who, uint32_t now) { if (lowRamSender_ == who) lowRamProgressMs_ = now; }
    char leafValue_[128] = {};             ///< one value of the once-a-second walk, on the module rather than the stack, whose frame stays under 512 bytes
    const void* lowRamSender_ = nullptr;   ///< the one send that queues while the send heap is short
    uint32_t lowRamProgressMs_ = 0;        ///< when it last moved bytes: one stalled this long passes the lease on
    const void* lowRamWaiter_ = nullptr;   ///< the first send refused while the lease was held, which takes it next
    uint32_t lowRamWaitMs_ = 0;            ///< when it asked: one that stops asking this long loses its place
public:
    /// The send heap (`platform::freeSendHeap`) a send leaves free: a page load or a preview over a slow link queued 52 KB of unacknowledged segments on a classic ESP32 whose segments sit in internal RAM.
    static constexpr size_t kSendHeadroom = 50 * 1024;
    /// The send heap no send may queue into: what WiFi needs to keep receiving acknowledgements and requests; where that heap is internal RAM, a classic ESP32 under a page load and a preview fell to 2.6 KB free and dropped off the network.
    static constexpr size_t kSendFloor = 40 * 1024;
    /// How many bytes a write may queue now: free send heap above kSendFloor, unlimited where it is unreported (0).
    static size_t sendRoom() {
        const size_t f = platform::freeSendHeap();
        if (f == 0) return SIZE_MAX;
        return f > kSendFloor ? f - kSendFloor : 0;
    }
    /// Whether the free send heap is above the headroom, or unreported (0). Below it every send takes its turn through `maySend`.
    static bool sendHasHeadroom() {
        const size_t f = platform::freeSendHeap();
        return f == 0 || f > kSendHeadroom;
    }
    /// What one control client views: modules named at any depth by name or type, each bringing its descendants unless named alone. @xref{state-by-subscription}
    struct Subscription {
        static constexpr uint8_t kMaxModules = 8;   ///< a page names its root and six types it reads beside it
        bool received = false;             ///< the client has subscribed, which is what its first document answers
        bool all = false;                  ///< `"*"`: the whole tree
        uint8_t count = 0;                 ///< how many names are held
        uint8_t alone = 0;                 ///< bit i: names[i] came from `only`, covering that module alone
        uint32_t names[kMaxModules] = {};  ///< each name's FNV-1a, a module name or a type name of any length
        /// Whether `mod` or one of its ancestors is named with its descendants, or `mod` itself is named alone, by its name or its type.
        bool covers(const MoonModule* mod) const;
        /// The bits of the names that match `m`'s name or type, 0 for none.
        uint8_t matches_(const MoonModule* m) const;
        /// Read `{"subscribe":[…], "only":[…]}`, false when the body holds no `subscribe` array.
        bool parse(const char* body);
        /// Whether two subscriptions name the same modules.
        bool operator==(const Subscription& o) const;
    };

    /// A depth-first position in the module tree, which one serialization resumes from. @xref{the-full-state-streams}
    struct TreeCursor {
        static constexpr uint8_t kMaxDepth = 8;   ///< deeper than any tree MoonLight builds (root, module, child, grandchild); a deeper child would end its parent's object childless
        const Subscription* sub = nullptr;   ///< null: every module in full
        MoonModule* single = nullptr;        ///< one module alone, without the `{"modules":[…]}` wrapper
        uint8_t idx[kMaxDepth] = {};         ///< the child index at each level of the path
        uint8_t depth = 0;                   ///< levels on the path, 0 before the document begins
        uint8_t phase = 0;                   ///< the deepest module's part in progress: header, controls or children
        uint8_t ctrl = 0;                    ///< the next control, in the controls part
        ControlCursor at;                    ///< inside a control written a piece at a time
        const char* ctrlName = nullptr;      ///< that control's name while it is open, so one gone between fragments is closed rather than continued
        bool pieces = false;                 ///< a fragment-sized document, whose large controls go out a piece at a time
        bool wroteRoot = false;              ///< a root went out, so the next one takes a comma
        bool done = false;                   ///< the document has ended
        static constexpr uint8_t kHeader = 0, kControls = 1, kChildren = 2;   ///< the values of `phase`
        uint32_t answers = 0;                ///< the `resync` request the streamed state answers, echoed at its end; 0 for none
    };
    /// Append from `c` until the sink holds `target` bytes or the document ends, true once it has ended; 0 means no target.
    bool writeTreeFragment(JsonSink& sink, TreeCursor& c, size_t target);
    /// One step where the cursor's path names no module: close what is open and move on, true once the document has ended.
    bool stepPast(JsonSink& sink, TreeCursor& c);
    /// One step of the module at the cursor: its header, a control or a piece of one, or its children.
    void stepInto(JsonSink& sink, TreeCursor& c, MoonModule* mod);
    /// One piece of a control written a piece at a time: its head, a row or an option, then its tail.
    static void writeControlPieceOf(JsonSink& sink, TreeCursor& c, const ControlDescriptor& d);
    /// End the open control as it stands, valid JSON, and move past it.
    static void closeOpenControl(JsonSink& sink, TreeCursor& c);

    /// Set a client slot's subscription, as its `{"subscribe":…}` frame does, for a test.
    void subscribeForTest(int client, const char* body) { applySubscription(client, body); }
    /// Mark a client's stream open without draining it, for a test of what waits while a document is under way.
    void holdStreamForTest(int client) { startTree(controlSends_[client], &subs_[client], true, 0); }
    /// Ask for the send lease as a send would, for a test of who may queue while internal RAM is short.
    bool maySendForTest(const void* who) { return maySend(who); }
    /// End a send's turn, for the same test.
    void endSendForTest(const void* who) { endSend(who); }
    /// Collect the next patch once and write each of the first `count` client slots its share, for a test with no socket.
    void buildClientPatchesForTest(JsonSink* outs, int count);

private:
    /// The largest fragment a stream writes at a time, which keeps one fragment's writing short on the render task.
    static constexpr size_t kFragmentCeilBytes = 8192;
    /// A fragment as large as the drain chunk, so a roomy board sends few frames and a tight one small blocks, up to kFragmentCeilBytes.
    size_t fragmentBytes() const;
    /// A state answer's source: the cursor, and the header of the fragment in flight. @xref{the-full-state-streams}
    struct TreeSource {
        Subscription sub;          // copied at the start, so a subscribe arriving mid-document cannot switch the view halfway
        TreeCursor cursor;
        uint8_t hdr[10] = {};
        bool ws = false;           // each fragment a WebSocket frame, rather than the body of an HTTP answer
        bool first = true;         // the next frame opens the message
        bool last = false;         // the fragment in flight ends it
    };
    /// The type list's source: the next type to write.
    struct TypesSource {
        uint8_t next = 0;
        bool wrote = false;        // a type went out, so the next one takes a comma
        bool last = false;         // the closing bracket went out
    };
    /// A download's source: the open file and the chunk leaving now.
    struct FileSource {
        platform::FsReadStream stream;
        size_t left = 0;           // bytes of the file still to read
        char path[kUploadPathBytes] = {};   // the file, which an upload of the same path waits for
        char buf[kTransferBufBytes];
    };
    /// Start the state as `s`'s source, `ws` framing each fragment as a WebSocket frame; false when its block does not fit.
    bool startTree(Send& s, const Subscription* sub, bool ws, uint32_t answers);
    /// Each control client's send: its document, then the frames queued for it.
    Send controlSends_[kMaxWsClients];
    Subscription subs_[kMaxWsClients];
    bool resyncClient_[kMaxWsClients] = {};   // this client alone needs a full state: it subscribed, changed what it views, or asked again
    uint32_t resyncId_[kMaxWsClients] = {};   // the id of the request a client's next document answers
    bool fragmentRefused_ = false;   // a fragment found no memory; logged once per run of refusals
    /// Answer a Ping with a Pong, or a Close with a Close and the end of the connection. @xref{ping-and-close}
    void onControlFrame(int client, uint8_t opcode, const uint8_t* payload, size_t len);
    /// Guards the preview channel alone, whose producers sit on two cores under the split.
    mutable TryLock wsLock_;
    /// The preview frame is out once no client's send holds any of it.
    void finishPreviewFrame();
    /// A fragment found no memory: logged once per run of refusals, and the reader closed, which reconnects and is sent its document again.
    void refuseFragment();
    /// Give each client due a document its stream, from the baseline taken this pass.
    void startStreams();
    /// Whether any client is mid-document, which holds every other frame on the control channel.
    bool anyStreamActive() const;
    /// Whether some client alone waits for a full state.
    bool anyClientResync() const MM_NONBLOCKING;
    /// Store a client's subscription, resyncing when it changed.
    void applySubscription(int client, const char* body);
    /// The module at a cursor's path, or null when the deepest index has run past its siblings.
    MoonModule* moduleAt(const TreeCursor& c) const;
    /// Derived from free contiguous memory, so a tight board takes small bites and a roomy one drains fast.
    size_t drainChunkBytes() const;

    /// A client of the WLED API, such as Home Assistant: who, the requests this minute and the last whole minute, and when it was last heard.
    struct ApiClient { uint8_t ip[4]; const char* name; uint32_t lastMs; uint16_t count; uint16_t perMinute; };
    /// Grown as a client first asks, so a device nobody polls holds none.
    ScratchBuffer<ApiClient> apiClients_{*this};
    uint8_t apiClientCount_ = 0;
    uint32_t apiMinuteAt_ = 0;   // when the current minute began
    /// Count a request to the WLED API from `peer`, named by its User-Agent where one is known.
    void noteApiClient(const uint8_t peer[4], const char* userAgent);

    /// The wire diff's cache: one path hash and one value hash per leaf, eight bytes each. @xref{how-a-leaf-is-named}
    struct LeafHash { uint32_t path = 0; uint32_t value = 0; };
    /// Growable rather than fixed: sized to the exact leaf count each baseline, so no leaf is dropped.
    ScratchBuffer<LeafHash> leafHashes_{*this};
    uint16_t leafHashCount_ = 0;
    bool fullResyncPending_ = true;    // send a full state next push (set on connect / structural change)
    /// Emit only the leaves whose value hash moved, returning how many there were. @xref{state-push-a-diff-on-the-wire}
    uint16_t buildStatePatch(JsonSink& sink);
    /// One module's changed leaves, a slice of the patch entries that each client takes when its subscription covers the module.
    struct PatchSlice { const MoonModule* mod; uint32_t begin; uint32_t end; uint16_t count; };
    /// Sized at each baseline to the modules it covers, one slice each.
    ScratchBuffer<PatchSlice> patchSlices_{*this};
    /// The changed leaves a walk gathers, in one call or, for the second's walk, over several ticks.
    struct PatchBuild {
        JsonSink entries;       ///< comma-led entries, one slice per module in patchSlices_
        uint16_t slices = 0;
        uint16_t changed = 0;
        uint16_t next = 0;      ///< the cache entry the next leaf is expected at, the one after the last match
    };
    /// Add the changed leaves over what `walk` visits to `b`.
    template <class Walk> void collectPatch(PatchBuild& b, Walk&& walk);
    /// Wrap the slices `sub` covers as one patch frame, null covering all, returning how many entries it holds.
    uint16_t writeClientPatch(JsonSink& out, const PatchBuild& b, const Subscription* sub);
    /// Send each control client the share of `b` its subscription covers, then empty it; a client about to get a full state is skipped when `skipResyncing`.
    void sendPatch(PatchBuild& b, bool skipResyncing = false);
    /// Collect over `walk` and send it at once.
    template <class Walk> void sendPatches(Walk&& walk, bool skipResyncing = false);

    /// The second's walk over every viewed value, a slice per transport tick so no frame pays for all of them. The place is an index path: the module's position in the state's order and the leaf within it. It is resolved again each tick as the state stream's is, so a tree changed meanwhile never leaves a dangling pointer.
    struct ValueWalk { bool active = false; uint16_t module = 0; uint16_t leaf = 0; };
    ValueWalk walk_;
    PatchBuild walkPatch_;
    /// A list leaf written a row at a time: the next row and what is written so far, so the walk stops between rows and a long list spreads over several ticks.
    struct ListCursor { uint16_t row = 0; uint32_t path = 0; JsonSink part; };   // `path` names the leaf the rows belong to
    ListCursor walkList_;
    /// Every client viewing `mod` takes its whole state again, as when one of its values could not be held.
    void flagResyncCovering(const MoonModule* mod);
    /// Write `c`'s rows from the cursor on, stopping between rows once `stop` says so; true once the list is whole and handed to `fn`.
    template <class Fn, class Stop> bool writeListLeaf(MoonModule* mod, const ControlDescriptor& c, const char* path, Fn& fn, Stop& stop, ListCursor& cur);
    /// A slice's share of the render task: a classic ESP32's 2.6 ms frame grows by at most this, where the whole walk in one frame took 16 to 45 ms.
    static constexpr uint32_t kWalkSliceUs = 1000;
    /// Move the second's walk on by one slice, sending its patch once it has visited every value.
    void advanceValueWalk();
    void startValueWalk();
    /// Drop the walk and what it gathered.
    void endValueWalk();
    /// Walk on until `stop()` says so, at least one leaf, returning whether every viewed value has been visited.
    template <class Stop> bool stepValueWalk(Stop&& stop);
    /// Whether some client's subscription covers `mod`, so its leaves are worth hashing.
    bool anyClientCovers(const MoonModule* mod) const;

    /// Modules whose changed values go out ahead of the periodic patch, by name since one may be deleted before the tick.
    static constexpr uint8_t kSoonModules = 4;
    /// At most 25 early patches a second: smooth for a motor, and half the frames of one per tick. @xref{a-value-someone-watches-move}
    static constexpr uint32_t kSoonMs = 40;
    char soon_[kSoonModules][16] = {};   // a module name's own size
    uint8_t soonCount_ = 0;
    uint32_t soonSentMs_ = 0;
    /// Patch the modules that asked over the whole tree, and forget them, for a test.
    uint16_t buildSoonPatch(JsonSink& sink);
    /// Visit the leaves of the modules that asked, and forget them.
    template <class Fn> void forEachSoonLeaf(Fn&& fn, bool everything = false);
    /// Send the early patch, held while a full state drains and paced by kSoonMs.
    void pushSoonPatch();
    /// Routes a module's request to the live instance.
    static void onValuesChanged(MoonModule* mod);
    /// Re-hash every subscribed leaf without emitting, so the next patch reports only changes since now; `everything` covers the whole tree, for a test.
    void baselineLeafHashes(bool everything = false);
    /// Visit every UI leaf some client subscribes to, in the state's own order, templated so the lambda inlines; `everything` visits the whole tree, for a test.
    template <class Fn> void forEachStateLeaf(Fn&& fn, bool everything = false);
    /// Visit the modules the state shows in its own order, as fn(module, position), until `fn` returns false.
    template <class Fn> void forEachStateModule(Fn&& fn);
    /// A subtree in pre-order, numbering each module from `k`, returning false once `fn` does.
    template <class Fn> bool visitTree(MoonModule* mod, uint16_t& k, Fn& fn);
    /// The four header leaves every module carries ahead of its controls.
    static constexpr uint16_t kHeaderLeaves = 4;
    /// One module's own leaves from leaf `next` on, `fn` taking the module first so the patch knows whose slice each belongs to. Returns false when `stop()` ends it early, with `next` naming the leaf to resume at.
    template <class Fn, class Stop> bool visitOwnLeaves(MoonModule* mod, Fn&& fn, uint16_t& next, Stop&& stop, ListCursor* list = nullptr);
    /// A leaf's cached hashes, tried at `next` first and searched only when the tree moved since the baseline; `next` moves past the match.
    LeafHash* findLeaf(uint32_t pathHash, uint16_t& next);
    /// The next push must be a full state and a fresh baseline. @xref{when-a-patch-cannot-describe-the-change}
    void requestFullResync() { fullResyncPending_ = true; }

    /// Routes any module's schema change to the live instance's resync request.
    static void onSchemaChanged();
    static inline HttpServerModule* instance_ = nullptr;
    /// A frame cut in half by a read waits for its rest, each client's on its own. It sits on the heap only while it waits, so two clients cut in the same tick each keep theirs.
    uint8_t* carry_[kMaxWsClients] = {};
    uint16_t carryLen_[kMaxWsClients] = {};
    /// The longest rest a client may leave: one frame of the longest text a client writes, with its header and mask key.
    static constexpr size_t kCarryMax = kWsTextMax + 16;
    /// Free what a client's cut frame left.
    void dropCarry(int client);
    uint16_t boundPort_ = 0;   // the port open() bound; 0 when no server is live
    uint16_t failedPort_ = 0;      // the refused port last reported, so its recovery is too; 0 while listening
    /// Listen on `port`: reopen when it changed, and try a refused one again, once a second from tick1s.
    void ensureListener();
    /// Announce what the server serves on the bound port.
    void announceServices() const;
    /// Close the bound port and withdraw what was announced on it.
    void closeListener();

    // HTTP handling

    /// Serve one connection; false when its request has yet to arrive, the connection left open to be parked.
    bool handleConnection(platform::TcpConnection& conn);
    void park(platform::TcpConnection& conn);
    void serveParked();
    void serveConnections();
    /// Answer a short reply, under 4 KB, written whole: it fits a fresh connection's empty send buffer, and a reboot route needs it out before the restart. A longer one goes through answerJson or answerBlock.
    void sendResponse(platform::TcpConnection& conn, int status, const char* contentType, const char* body);
    /// Answer `{"error":"why"}` with `status`, `why` a reason of at most 63 characters.
    void sendError(platform::TcpConnection& conn, int status, const char* why);
    /// Answer a refused document as `PATCH /api/state` does: the engine's error and where it is, with status 400.
    void sendRefusal(platform::TcpConnection& conn, const StateDocumentResult& r);
    /// The child module a delete or replace may act on: found, not top-level, and one the user can remove.
    OpResult editableChild(const char* moduleName, MoonModule*& mod);
    void sendPreflightResponse(platform::TcpConnection& conn);
    /// Serve one UI file: from disk on a host checkout, else its embedded copy with its tag, or a 304 when the request already holds it.
    void serveFile(platform::TcpConnection& conn, const ui::EmbeddedFile& file, const char* ifNoneMatch = nullptr);
    /// Serve `name` from the platform's UI folder, a host running from a checkout; false when there is no such file, always on a device.
    bool serveUiFromDisk(platform::TcpConnection& conn, const char* name);

    /// A file body is not a control value, so the File Manager has its own vetted endpoints, `/api/file` and `/api/dir`. @xref{the-rest-api}
    void serveFileContents(platform::TcpConnection& conn, const char* query);
    /// The one streamed-file sender both file routes share: fs path, MIME, extra header lines.
    void streamFsFile(platform::TcpConnection& conn, const char* path, const char* mime,
                      const char* extraHeaders);
    /// One HLS artifact (playlist / segment) from /.hls/, video MIME + no-cache; flat names only.
    void serveHlsFile(platform::TcpConnection& conn, const char* name);
    /// Checks an upload against its storage's limits, then streams it through a transfer slot, so an upload of any size never needs one buffer.
    void handleWriteFile(platform::TcpConnection& conn, const char* query,
                         const char* initialBody, size_t initialLen, size_t contentLen);
    /// Claims a transfer slot for a checked upload, writes the bytes already buffered and hands the rest to driveTransfers.
    void startUpload(platform::TcpConnection& conn, const char* path,
                     const char* initialBody, size_t initialLen, size_t contentLen);
    /// One directory's children, single-level, which is what the lazy tree loads a node from.
    void serveDirListing(platform::TcpConnection& conn, const char* query);
    void handleMakeDir(platform::TcpConnection& conn, const char* query);      // POST /api/dir?path=
    void handleRemoveEntry(platform::TcpConnection& conn, const char* query);  // DELETE /api/dir?path=

    // JSON state @xref{why-the-sink-helpers-are-members}

    void serveState(platform::TcpConnection& conn);
    void buildStateJson(JsonSink& sink);
    void writeModuleJson(JsonSink& sink, MoonModule* mod);
    /// A module's fields before its controls, which an outline carries alone.
    void writeModuleHeader(JsonSink& sink, MoonModule* mod);
    static void writeControl(JsonSink& sink, const ControlDescriptor& c);
    /// The flags after a control's value and extras, and its closing brace.
    static void writeControlTail(JsonSink& sink, const ControlDescriptor& c);
    /// For a receivers text, the boards the device list knows among its entries, as `"known":{entry: counterpart}`.
    static void writeKnownReceivers(JsonSink& sink, const char* text);
    /// The entries alone, between the braces writeKnownReceivers writes.
    static void writeKnownReceiverEntries(JsonSink& sink, const char* text);
    /// Emit a module's status and severity where set, shared so the two endpoints stay in sync.
    static void writeStatus(JsonSink& sink, MoonModule* mod);

    // Control setter

    void handleSetControl(platform::TcpConnection& conn, const char* body);
    /// Apply the state document a request carries whole: `PATCH /api/state`.
    void handleApplyState(platform::TcpConnection& conn, const char* body, bool live);
    /// Apply a whole state document and answer what it did.
    void answerStateDocument(platform::TcpConnection& conn, const char* doc, bool live);

    /// Delegates to the scheduler's own canonical tree walk, guarding a null scheduler first.
    MoonModule* findModuleByName(const char* name);

    // System metrics

    void serveSystem(platform::TcpConnection& conn);
    /// The WLED shim's routes: one lists the device, the others carry and accept its state. @xref{the-wled-compatibility-shim}
    void serveWledInfo(platform::TcpConnection& conn);
    void serveWledState(platform::TcpConnection& conn);
    void serveWledStateInfo(platform::TcpConnection& conn);
    void serveWledDeviceJson(platform::TcpConnection& conn);   ///< /json, the surface Home Assistant's WLED integration reads
    void serveWledPresets(platform::TcpConnection& conn);      ///< /presets.json, the looks Home Assistant lists
    void handleWledState(platform::TcpConnection& conn, const char* body);
    /// Read every client's uplink: preview requests on `/wsp`, and on `/ws` control writes, subscriptions, resync requests, Ping, Close and the WLED app's frame.
    void pollUplinks();
    void pollPreviewClient(int client);
    void pollControlClient(int client);
    /// What a text frame from a control client asks for.
    void onTextFrame(int client, const char* body);
    void writeWledInfoBody(JsonSink& sink);
    void writeWledName(JsonSink& sink, const char* name);   // 💫-prefixed WLED name (HA marker)
    void writeWledStateBody(JsonSink& sink);
    /// The combined {state, info} object /json/si answers and the WebSocket pushes.
    void writeWledStateInfo(JsonSink& sink);
    /// The device's name, MAC and, when `ip` is given, live address, resolved once for every WLED handler to share. @xref{the-wled-compatibility-shim}
    void resolveWledIdentity(const char*& name, uint8_t mac[6], uint8_t* ip,
                             const char* nameFallback = "MoonLight");
    /// The summary's identity, board, signal, light outputs and effects, members of /api/system's object, each followed by a comma.
    void writeDeviceSummary(JsonSink& sink);
    void writeModuleMetricsJson(JsonSink& sink, MoonModule* mod, bool& first);

    // Module CRUD

    void handleAddModule(platform::TcpConnection& conn, const char* body);
    void handleDeleteModule(platform::TcpConnection& conn, const char* path);
    void handleReplaceModule(platform::TcpConnection& conn, const char* moduleName, const char* body);
    void handleRenameModule(platform::TcpConnection& conn, const char* path, const char* body);
    /// Every registered type with its defaults, a type at a time from a send slot; a browser holding this binary's list is answered 304 and nothing is built. @xref{the-type-list-is-fixed-per-binary}
    void serveTypes(platform::TcpConnection& conn, const char* ifNoneMatch);
    /// One registered type's entry, led by a comma unless it is the first.
    void writeTypeJson(JsonSink& sink, uint8_t i, bool first);
    /// The type list's tag: this binary's identity and every type's name, so it changes exactly when the list can, and reading it builds nothing.
    static void typesEtag(char (&out)[16]);
    /// The compiled-in script catalog, so the UI can offer a script the device does not hold yet.
    void serveScriptCatalog(platform::TcpConnection& conn);

    /// One module's JSON, identical to its entry in the full state, its name possibly encoded. @xref{the-per-module-state-route}
    void serveModule(platform::TcpConnection& conn, const char* name);
    /// A type's control defaults, from a probe instance; returns whether the user may remove one, which a firmware-wired type declines.
    bool writeTypeDefaults(JsonSink& sink, const char* typeName);
    void handleMoveModule(platform::TcpConnection& conn, const char* moduleName, const char* body);
    /// The editable-list primitive, the tail naming a module, a control and optionally a row.
    void handleListAddRow(platform::TcpConnection& conn, const char* tail);
    void handleListPatchRow(platform::TcpConnection& conn, const char* tail, const char* jsonBody);
    void handleListDeleteRow(platform::TcpConnection& conn, const char* tail);
    void handleListApplyRow(platform::TcpConnection& conn, const char* tail, size_t tailLen);
    ListSource* resolveEditableList(platform::TcpConnection& conn, const char* tail,
                                    uint32_t& outId, bool& outHasId);
    MoonModule* listMutationModule_ = nullptr;  // module whose list a CRUD op resolved to (for markDirty)
    void afterListMutation();
    void handleReboot(platform::TcpConnection& conn);
    void handleBootMoonBase(platform::TcpConnection& conn);
    /// Take a firmware URL and answer at once, the install running on its own task. @xref{two-firmware-install-paths}
    void handleFirmwareUrl(platform::TcpConnection& conn, const char* body);
    /// The longest image URL a device fetches, the MoonBase handoff's limit: its NVS read takes 256 bytes with the terminator.
    static constexpr size_t kMaxImageUrl = 255;
    /// Read the image URL from `body`, the release's matching radio-chip image when `coprocessorDefault` and none is named; false after answering 400.
    bool readImageUrl(platform::TcpConnection& conn, const char* body, char (&url)[kMaxImageUrl + 1], bool coprocessorDefault);
    /// A SHA-256 written out with one character to spare and the terminator.
    static constexpr size_t kDigestText = 66;
    /// Read the image's digest from `body`, which a host checks before it installs its new program, empty when none is named; false after answering 400.
    bool readDigest(platform::TcpConnection& conn, const char* body, char (&sha256)[kDigestText]);
    /// Stage `url` for MoonBase and reboot into it, which installs it and boots the app again.
    void installThroughMoonBase(platform::TcpConnection& conn, const char* url);
    /// Install an uploaded image, the application's (`POST /api/firmware/upload`) or MoonBase's (`POST /api/firmware/moonbase-update`), through a transfer slot.
    void handleFirmwareUpload(platform::TcpConnection& conn, platform::OtaTarget target, const char* initialBody,
                              size_t initialLen, size_t contentLen);
    /// The answer once the image is in: the reason on a failure, a 200 then the reboot for the application, a 200 and the card's new version for MoonBase.
    void answerFirmware(platform::TcpConnection& conn, bool ok, platform::OtaTarget target);
    /// The same install, fetched by the device itself from a URL.
    void handleImageUrl(platform::TcpConnection& conn, const char* body, platform::OtaTarget target);   // POST /api/firmware/moonbase-update-url and coprocessor-update-url

    // WebSocket

    /// Complete the handshake, `previewChannel` putting the connection on the lossy channel.
    void handleWebSocketUpgrade(platform::TcpConnection& conn, const char* req,
                                bool previewChannel = false);
    void pushStateToWebSockets();
    void pushWledStateToWebSockets();   // WLED-app {state,info} frame on /ws (see impl)
};

} // namespace mm
