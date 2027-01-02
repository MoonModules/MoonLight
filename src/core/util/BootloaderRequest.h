#pragma once

#include <cstdint>

namespace mm {

/// A flashing tool's request for the bootloader, read from the DTR and RTS lines of a serial port the chip serves itself.
///
/// A USB-serial bridge wires RTS to the chip's reset and DTR to its boot pin, so esptool's reset sequence restarts a board into its bootloader with no code involved. A chip whose USB port is its own (the S2 over USB-OTG) has only the line states to go by, and acts on the sequence.
///
/// The sequence is esptool's reset: RTS alone, DTR alone, both released. Its classic form sets one line at a time, so both lines show between the first two; the form it tries first on macOS and Linux sets them together. Any other order starts over, so a terminal opening or closing the port leaves the chip running.
class BootloaderRequest {
public:
    /// Take a line-state report; true when it completes the sequence.
    bool step(bool dtr, bool rts) {
        const uint8_t lines = static_cast<uint8_t>((dtr ? kDtr : 0) | (rts ? kRts : 0));
        if (lines == lines_) return false;   // a host repeats a state when it sets one line at a time
        lines_ = lines;
        if (lines == (kDtr | kRts) && stage_ == 1) return false;   // the classic form, on its way from RTS to DTR
        stage_ = lines == kSequence[stage_] ? stage_ + 1 : 0;
        if (stage_ < sizeof(kSequence)) return false;
        stage_ = 0;
        return true;
    }

private:
    static constexpr uint8_t kDtr = 1, kRts = 2;
    static constexpr uint8_t kSequence[] = {kRts, kDtr, 0};
    uint8_t lines_ = 0;   // the state last reported, both lines low before the first report
    uint8_t stage_ = 0;   // how many states of the sequence have arrived in order
};

}  // namespace mm
