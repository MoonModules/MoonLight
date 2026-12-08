#pragma once

#include <cstdint>
#include <cstddef>  // size_t
#include "platform/nonblocking.h"

namespace mm {

/// A sink a producer sends bytes to, without depending on the HTTP server that carries them (@xref{who-implements-it-and-who-holds-it}).
///
/// @technical
///
/// ## Who implements it and who holds it
///
/// `HttpServerModule` implements the interface, and producers such as `PreviewDriver` hold a pointer to it rather than to the concrete server.
///
/// A light-domain producer therefore depends on nothing but something it can send bytes to, and what the bytes mean is the caller's business.
///
/// ## Why a send is resumable
///
/// One WebSocket message is the `header`, copied because it is small and may be a stack local, then `body`, which the caller keeps stable until the send ends.
///
/// The transport drains it a bounded chunk per tick and returns on a socket that would block, so a large frame stays off the caller's hot path.
///
/// The browser still sees one message: resumable means delivered over wall-clock time, not split into several messages.
///
/// ## The three calls that pace a link
///
/// | Call | What it does |
/// |------|--------------|
/// | `sendBufferedFrame` | begins a send. While one is in flight a new call is dropped, keeping the in-flight frame and rejecting the new one, which the caller reads as a busy link |
/// | `bufferedSendIdle` | true when no send is in flight, so a caller gating the next frame on it self-limits to what the link sustains |
/// | `bufferedSendBackpressured` | true when the transport has had a turn at the in-flight send and still holds bytes of it: the turn left bytes, the congestion a producer adapts to; a send only waiting for that turn is not |
/// | `cancelBufferedSend` | abandons the in-flight send at once, which the caller does before it frees or reallocates `body` on a geometry rebuild |
///
/// ## What a cancel costs a client
///
/// A client caught mid-message by a cancel is closed, the only honest exit once bytes are out. It reconnects, and the generation bump primes it fresh.
///
/// ## Inbound messages are opaque
///
/// The transport unmasks a client's frame, framing being its job, and hands the payload to the registered sink; only the producer knows what it means.
///
/// `onClientGone` fires when a client's slot closes or turns over, so a producer drops the standing state it held for that slot, such as the preview's stride request.
///
/// Both fire on the transport's thread, core 0 under the split, so a producer ticking elsewhere stores single-byte fields its reader tolerates racing on.
///
/// ## Why the send lease exists
///
/// Under the multicore split the offloaded `PreviewDriver` ticks on core 1 while the transport drains on core 0, so two cores share one resumable send slot.
///
/// A producer brackets a whole message in the lease, since arming a frame must not race the drain reading the slot. The control channel stays on core 0, outside it.
///
/// The acquire never blocks, since the caller may be on the render or encode thread. A false result skips the message, which costs one frame at most.
///
/// A single-threaded transport may return true unconditionally: with one producer thread there is no race to prevent.
struct BinaryBroadcaster {
    /// The longest `header` a frame may carry, so a transport sizes its copy for it and a producer checks its own at compile time.
    static constexpr size_t kMaxHeaderLen = 16;
    /// Begin one @xref{why-a-send-is-resumable|resumable} frame, `header` copied and `body` kept stable by the caller, as @xref{the-three-calls-that-pace-a-link|the three calls} pace it.
    virtual bool sendBufferedFrame(const uint8_t* header, size_t headerLen,
                                   const uint8_t* body, size_t bodyLen) = 0;
    /// True when no send is in flight, the gate a producer paces itself on.
    virtual bool bufferedSendIdle() const MM_NONBLOCKING = 0;
    /// True when a drain pass has run since the send began and left bytes of it, the backpressure @xref{the-three-calls-that-pace-a-link|a producer adapts to}.
    virtual bool bufferedSendBackpressured() const MM_NONBLOCKING = 0;
    /// Abandon the in-flight send now, before the `body` buffer goes away, at @xref{what-a-cancel-costs-a-client|a cost to a client mid-message}.
    virtual void cancelBufferedSend() = 0;

    /// How many subscribers are listening, for a status line or a log rather than a branch.
    virtual int subscriberCount() const { return 0; }

    /// Where a transport delivers inbound client bytes and slot closures, @xref{inbound-messages-are-opaque|opaque to it}.
    struct ClientMessageSink {
        /// One client's payload bytes, whose meaning only the producer knows.
        virtual void onClientMessage(int slot, const uint8_t* payload, int len) = 0;
        /// A slot closed or turned over, so any standing state for it is dropped.
        virtual void onClientGone(int slot) = 0;
    protected:
        ~ClientMessageSink() = default;
    };
    /// Register the sink that receives inbound messages, or clear it with null.
    virtual void setClientMessageSink(ClientMessageSink* sink) { (void)sink; }

    /// Take the sender if it is free this instant, never blocking: @xref{why-the-send-lease-exists}.
    virtual bool tryAcquireSend() = 0;
    /// Give the sender back, once the whole message is armed.
    virtual void releaseSend() = 0;

protected:
    ~BinaryBroadcaster() = default;  // not owned through this interface
};

/// An RAII bracket for the acquire and release pair, the same shape as mm::LockGuard.
class SendLease {
public:
    /// Take the lease, which is held only when the transport was free.
    explicit SendLease(BinaryBroadcaster* bc)
        : bc_(bc), held_(bc && bc->tryAcquireSend()) {}
    /// Releases the lease when it was held, so a whole message is one scope.
    ~SendLease() { if (held_) bc_->releaseSend(); }
    /// True when the lease is held, so `if (SendLease s{bc}; s)` guards one whole message.
    explicit operator bool() const { return held_; }
    /// Not copyable: two leases would release one acquisition twice.
    SendLease(const SendLease&) = delete;
    SendLease& operator=(const SendLease&) = delete;
private:
    BinaryBroadcaster* bc_;
    bool held_;
};

} // namespace mm
