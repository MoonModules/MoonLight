#pragma once

#include "platform/nonblocking.h"   // MM_NONBLOCKING: active() is read on the render path

#include <cstddef>
#include <cstdint>

namespace mm {

/// The active-instance election, as a member a module declares and claims.
///
/// Several instances of a type may exist, two microphones say, and one per slot is the one a consumer reaches. The four moves live here: claim, vacate if mine, vacate on destruction, and a survivor reclaiming an emptied seat.
///
/// @technical
///
/// ## The claim is idempotent, so a reclaim is just another claim
///
/// The first live instance wins a slot and a later claimant does not displace it. A module claims in its build hook, and again in its tick, where it does nothing while the seat is held; once the holder vacates, that tick reclaims it.
///
/// ## Vacating on destruction is the dangling-pointer guard
///
/// The destructor vacates when this instance holds a seat, so a destroyed module never leaves the accessor pointing at freed memory. That is the bug this primitive makes unrepresentable.
///
/// A member destructs before its module's base, so the destructor reads only this object's own seat and reference, never the half-destroyed owner. It is safe in any order of construction, claim, vacate and destruction.
///
/// Copying and moving are deleted, the seat being tied to one instance by reference: relocating it would dangle, exactly as for the sibling scratch buffer.

template <class T, size_t Slots = 1>
class ActiveInstance {
public:
    /// Sentinel slot index representing an unseated instance.
    static constexpr uint8_t kUnseated = 0xFF;

    /// Declared as a member of the instance it seats.
    explicit ActiveInstance(T& self) : self_(self) {}
    /// Vacates when this instance holds a seat, which is @xref{vacating-on-destruction-is-the-dangling-pointer-guard|the dangling-pointer guard}.
    ~ActiveInstance() { vacate(); }

    /// Non-copyable: the seat is tied to one instance by reference.
    ActiveInstance(const ActiveInstance&) = delete;
    ActiveInstance& operator=(const ActiveInstance&) = delete;
    /// Non-movable, for the same reason: relocating it would dangle.
    ActiveInstance(ActiveInstance&&) = delete;
    ActiveInstance& operator=(ActiveInstance&&) = delete;

    /// Take `slot` when it is empty, vacating any other slot this instance holds first: @xref{the-claim-is-idempotent-so-a-reclaim-is-just-another-claim|why calling it again is safe}.
    void claim(uint8_t slot = 0) MM_NONBLOCKING {
        if (slot >= Slots) { vacate(); return; }
        if (slot_ != slot && slot_ < Slots) vacate();
        if (!seats_[slot]) {
            seats_[slot] = &self_;
            slot_ = slot;
        }
    }
    /// Give up the seat, but only if this instance holds it (leaves another instance's seat untouched).
    void vacate() MM_NONBLOCKING {
        if (slot_ < Slots && seats_[slot_] == &self_) seats_[slot_] = nullptr;
        slot_ = kUnseated;
    }
    /// True when this instance holds a seat.
    bool seated() const MM_NONBLOCKING { return slot_ < Slots && seats_[slot_] == &self_; }
    /// The slot held by this instance, or `kUnseated`.
    uint8_t slot() const MM_NONBLOCKING { return seated() ? slot_ : kUnseated; }

    /// The live winner for `slot`, or nullptr when empty. Consumers null-check.
    static T* active(uint8_t slot = 0) MM_NONBLOCKING { return slot < Slots ? seats_[slot] : nullptr; }

private:
    T& self_;
    uint8_t slot_ = kUnseated;
    static inline T* seats_[Slots] = {};   // Slots seats per T
};

} // namespace mm
