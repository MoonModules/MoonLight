#pragma once

#include <cstdint>

namespace mm {

/// The Trickle timer (RFC 6206), counted in its owner's ticks: one for each piece of state a group's members keep equal, so each repeats on its own.
///
/// A copy goes out at a moment in the second half of an interval unless one that agrees was heard in it. The interval doubles up to the longest while the copies agree, starts over at the floor on a difference, and at an interval of the owner's choosing on a change made here.
struct Trickle {
    /// Start an interval of `ticks`, its send moment in the second half at a place `salt` picks, so the members spread over it.
    void start(uint16_t ticks, uint32_t salt) {
        interval = ticks;
        elapsed = 0;
        heard = 0;
        const uint16_t half = static_cast<uint16_t>(ticks / 2);
        sendAt = static_cast<uint16_t>(half + 1 + (half ? salt % half : 0));
        if (sendAt > ticks) sendAt = ticks;
    }

    /// One tick on: true at the send moment when no copy that agrees was heard in this interval. At the interval's end the next one starts, twice as long, up to `longest`.
    bool tick(uint16_t longest, uint32_t salt) {
        const bool due = ++elapsed == sendAt && heard == 0;
        if (elapsed >= interval) start(interval < longest / 2 ? static_cast<uint16_t>(interval * 2) : longest, salt);
        return due;
    }

    /// A copy that agrees was heard: it counts toward this interval's silence.
    void hearConsistent() { if (heard < 255) heard++; }

    /// A copy that differs was heard: an interval above `floor` starts over at it (RFC 6206 4.2 step 6).
    void hearInconsistent(uint16_t floor, uint32_t salt) { if (interval > floor) start(floor, salt); }

    uint16_t interval = 1;   ///< in ticks
    uint16_t sendAt = 1;     ///< the send moment, in ticks into the interval
    uint16_t elapsed = 0;    ///< ticks into the interval
    uint8_t  heard = 0;      ///< copies that agree, heard in this interval
};

}  // namespace mm
