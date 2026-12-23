// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "light/drivers/Hub75PiOutput.h"   // the panel geometry, the fit and the lane canvas
#include "platform/Hub75Pio.h"

#include <cstdint>
#include <cstdio>

namespace mm {

/// The HUB75 driver's output on a Raspberry Pi 5's header, through the RP1's PIO: it hands the corrected frame to the PIO seam, behind which a state machine clocks the panels; the engine dims by lit time (@xref{brightness-and-the-curve|brightness and the curve}).
///
/// Its pins are the active 3-channel board's (hub75_pio_pins.h). The defaults are a 256x192 wall: 128x64 panels, 2 to a lane, 3 lanes in parallel, stacked to 256x192 at 1/32 scan and 6-bit, clocked at 10 MHz.
///
/// The scan derives from half the panel's rows (@xref{scan-rate|scan rate}), every rate the card quotes is a computed wire rate (@xref{the-refresh|the refresh}), and 8-bit color is opt-in.
///
/// @attribution pico-examples, pimoroni-pico
///
/// @technical
///
/// ## The refresh
///
/// The frame is `bitDepth * scanRows * (laneWidth + holdWords)` pixel clocks. Every rate this card quotes is that computed wire rate: 203.5 Hz on the wall at 10 MHz, where `shown` measured 169 fps on kernel 6.18 and 198 on 6.12, as the DMA feed falls behind the wire by a margin that differs by kernel. The rates at other clocks are in docs/reference/hardware/hub75-bench.md.
///
/// The card offers 2 to 8 planes, starting at 6; the cost and encoding of the 8-bit setting are in docs/reference/hardware/hub75-panels.md.
///
/// A pixel clock above the benched 20 MHz warns, failed submits show as a warning while they rise, a submit that has not returned shows as a stall, and a close the kernel left unfinished says why.
///
/// ## Scan rate
///
/// The `scan` select defaults to `auto` (`rows / 2`), with explicit `1/4`, `1/8`, `1/16` and `1/32` overrides for folded-scan panels.
///
/// ## Brightness and the curve
///
/// The engine dims by lit time, so the correction keeps full values and bakes the curve itself; the seam's brightness is the global level alone.
class Hub75PioOutput final : public Hub75PiOutput {
public:
    /// The lane canvas is `owner`'s memory, counted in its readout and freed on its release.
    explicit Hub75PioOutput(MoonModule& owner) : Hub75PiOutput(owner, "PIO") {}

    /// Depth, clock edge, frames shown each second and full-brightness encoded duty.
    void addSeamControls(ControlList& controls) override {
        controls.addControl("bitDepth", owner_->bitDepth, depthRange().min, depthRange().max);
        controls.addSelect("clockEdge", owner_->clockEdgeSel, Hub75Settings::kEdgeOptions, Hub75Settings::kEdgeCount);
        controls.addReadOnly("shown", shownStr_, sizeof(shownStr_));
        controls.addReadOnly("duty", dutyStr_, sizeof(dutyStr_));
    }

    /// Every PIO option reopens the panels; the read-only rate does not.
    bool affectsPrepare(const char* name) const override {
        static const char* const kReopen[] = {
            "lanes", "scan", "bitDepth", "clockEdge", "pixelClock",
        };
        return isOneOf(name, kReopen);
    }

    /// The options as the platform takes them.
    platform::Hub75PioOptions options() const {
        platform::Hub75PioOptions o;
        fillOptions(o);
        o.scanRate = scanRate();
        o.pixelClockHz = static_cast<uint32_t>(owner_->pixelClockKhz) * 1000;
        return o;
    }

protected:
    /// Validate that the derived panel's rows divide into `scanRate()` row pairs (1/4, 1/8, 1/16, 1/32).
    const char* optionsRefusal(const DerivedWall& wall, char* out, size_t cap) const override {
        return validateScan(wall, scanRate(), out, cap) ? nullptr : out;
    }

    bool openSeam(uint16_t& width, uint16_t& height) override {
        const auto o = options();
        if (!platform::hub75PioOpen(o)) return false;
        refreshBlanking();
        width = platform::hub75PioWidth();
        height = platform::hub75PioHeight();
        return true;
    }
    const char* seamError() const override { return platform::hub75PioLastError(); }
    const char* seamWarning() const override { return platform::hub75PioWarning(); }
    const char* seamCloseError() const override { return platform::hub75PioCloseError(); }
    void closeSeam() override {
        platform::hub75PioClose();
        dutyStr_[0] = '\0';
    }
    uint16_t framesShown() const MM_NONBLOCKING override { return platform::hub75PioFps(); }
    uint32_t submitErrors() const MM_NONBLOCKING override { return platform::hub75PioSubmitErrors(); }
    bool seamStalled() const MM_NONBLOCKING override { return platform::hub75PioStalled(); }
    /// The encoded lane and its duty follow the blanking pair the card holds.
    void refreshBlanking() override {
        lane_ = options().geometry();
        std::snprintf(dutyStr_, sizeof(dutyStr_), "%u%%", static_cast<unsigned>(lane_.dutyPercent()));
    }
    /// The engine dims by lit time, so the seam's brightness is the global level alone; the blanking pair rides along and applies on the next frame.
    void applyBrightness(uint8_t brightness) MM_NONBLOCKING override { platform::hub75PioCorrection(brightness, owner_->blankBefore, owner_->blankAfter); }
    void push(const uint8_t* rgb) MM_NONBLOCKING override { platform::hub75PioPush(rgb); }

private:
    /// Effective scan rate: explicit override when chosen, else rows / 2 (@xref{scan-rate|scan rate}).
    uint8_t scanRate() const { return owner_->resolvedScan(panelRows()); }
    /// The scan rate the panel runs at.
    uint8_t scan() const override { return scanRate(); }
    Hub75Geometry lane_{};
    char dutyStr_[5] = "";   ///< The share of row time lit at full brightness, as encoded before any DMA stalls.
    void appendTimingWarning(detail::Text& t) const override { appendGrayWarning(t, lane_); }
    /// The PIO holds its last word when its FIFO runs dry, so OE stays on through a DMA stall and the encoded duty cannot bound the current: budget a full row at 255 and scale by the actual pulse ratios.
    uint64_t budgetPeriod() const override { return budgetPulse(255); }
    uint64_t budgetPulse(uint8_t level) const override {
        return lights() ? lane_.litClocks(level) : Hub75Output::budgetPulse(level);
    }
};

} // namespace mm
