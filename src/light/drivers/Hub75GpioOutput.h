// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "light/drivers/Hub75PiOutput.h"   // the panel geometry, the fit and the lane canvas both Pi outputs share
#include "platform/Hub75Gpio.h"

#include <algorithm>
#include <cstdint>
#include <cstdio>

namespace mm {

/// The HUB75 driver's output on a Raspberry Pi 3/4's header, through the CPU bit-bang + PWM OE pulser engine: it hands the corrected frame to the GPIO seam, behind which a realtime thread clocks the panels (why not DMA: platform/rpi/hub75_gpio_backend.h); the engine scales the codes by the brightness (@xref{brightness-and-the-curve|brightness and the curve}).
///
/// Its pins are the active 3-channel board's (hub75_board_pins.h). The defaults are a 256x192 wall: 128x64 panels, 2 to a lane, 3 lanes in parallel, stacked to 256x192 at 1/32 scan and 6-bit, lit at a 130 ns LSB (@xref{the-refresh|the refresh}); the card offers 2 to 8 planes (@xref{8-bit-color|8-bit color}).
///
/// **The scan** defaults to auto from the layout's panel rows (@xref{scan}).
///
/// **Multiplexing.** An outdoor panel whose rows are wired through an internal multiplexer takes `multiplexing` Stripe, which reshapes the frame before the encoder: a 32x64 panel is driven as 16 rows x 128 columns at 1/8 scan (@xref{multiplexing}).
///
/// @attribution rpi-rgb-led-matrix
///
/// @technical
///
/// ## Scan
///
/// In Auto mode the scan follows the rows, rows/2: a 64-row panel is 1/32, a 32-row one 1/16. Under Stripe the scan is the driven panel's, rows/4: a 32-row Stripe panel is 1/8.
///
/// The scan control offers auto and 1/4, 1/8, 1/16 and 1/32. In Normal mode an explicit rate must divide the panel into whole row pairs. Stripe requires four panel rows per address step.
///
/// ## Multiplexing
///
/// Stripe has stretch factor 2: a 32x64 panel is driven as 16 rows x 128 columns, rows 0..7 and 16..23 folding to columns 64..127, at 1/8 scan (hub75_gpio_multiplex.h).
///
/// The mapping is hzeller's Stripe algorithm, reimplemented from the algorithm with attribution (see that header's license caveat), and BENCH-V5 verified it on the Pi 4 sign: the test pattern renders right, red rows top to bottom, green columns left to right, held row 0 at top.
///
/// The mapping is one entry of the multiplex table there, normal first and Stripe second; a further mapping is a further entry, and the `multiplexing` options mirror the table's order.
///
/// ## The refresh
///
/// The frame is `bitDepth * scanRows * laneWidth` columns at the bench-calibrated column time (hub75GpioPredictedColumnTimeNs) plus the dark intervals, and a long LSB makes the top planes OE-bound instead; the rates, predicted and measured, are in docs/reference/hardware/hub75-bench.md.
///
/// The arrangement rate uses one column step per pixel at the engine's model through the seam (`hub75GpioColumnTimeNs`), auto quoting the slowdown the engine resolves for this host, and 0.5 us of dark interval per row for the address and latch.
///
/// ## 8-bit color
///
/// The card offers 2 to 8 planes, starting at 6; at 8 the pulser, not the encoder's OE bits, lights every plane at its true binary weight, so a narrow row's hold words cost only the stride (docs/reference/hardware/hub75-panels.md).
///
/// ## Brightness and the curve
///
/// The correction's table bakes the curve at full values and the engine scales the codes by the brightness, so every plane keeps its full lit time; `carryBits` carries that many bits of the fraction each pixel loses to its next refresh, 0 off (hub75_gpio_dither.h).
///
/// ## Slowdown
///
/// The card asks for -1 (auto) or 0..4. The engine resolves auto by model at start(), and the rate prediction resolves it the same way through the seam, so both quote one slowdown.
///
/// The card stores the select's INDEX: `kSlowdown2` is slowdown 2, and its stored value is 3. The slowdownTrue readout publishes the resolved value, so a bench note quotes the slowdown the engine runs (BENCH-V6).
class Hub75GpioOutput final : public Hub75PiOutput {
public:
    /// The lane canvas is `owner`'s memory, counted in its readout and freed on its release.
    explicit Hub75GpioOutput(MoonModule& owner) : Hub75PiOutput(owner, "GPIO") {}

    /// The slowdown select's options, in order: auto takes the engine's own choice for the model (Pi 4: 2, Pi 3: 1), and 0 to 4 slow the column writes for a panel that wants more setup time.
    enum : uint8_t { kSlowdownAuto, kSlowdown0, kSlowdown1, kSlowdown2, kSlowdown3, kSlowdown4, kSlowdownCount };
    /// The labels `slowdownSel` indexes.
    static constexpr const char* kSlowdownOptions[kSlowdownCount] = {"auto", "0", "1", "2", "3", "4"};

    uint8_t  multiplexingSel = platform::kHub75MultiplexNormal;   ///< An outdoor panel's scan wiring
    uint16_t pwmLsbNs = platform::Hub75GpioOptions{}.pwmLsbNs;    ///< The shortest lit time in nanoseconds
    uint8_t  carryBits = platform::kHub75GpioCarryBitsDefault;    ///< Bits of each pixel's lost shade carried to its next refresh, 0 off
    uint8_t  slowdownSel = kSlowdownAuto;                         ///< Slows the GPIO for a fast Pi; auto is the model's own

    /// The seam's options and the frames shown each second, below the panel's rows, columns and panels per lane.
    void addSeamControls(ControlList& controls) override {
        controls.addSelect("multiplexing", multiplexingSel, platform::kHub75GpioMultiplexNames, platform::kHub75MultiplexCount);   // normal is direct, Stripe drives the panel stretched (half the rows, double the columns), as `--led-multiplexing` does
        controls.addControl("bitDepth", owner_->bitDepth, depthRange().min, depthRange().max);
        controls.addSelect("clockEdge", owner_->clockEdgeSel, Hub75Settings::kEdgeOptions, Hub75Settings::kEdgeCount);
        controls.addControl("carryBits", carryBits, 0, platform::kHub75GpioCarryBitsMax);   // the pattern repeats within 2^bits encodes (hub75_gpio_dither.h)
        controls.addControl("pwmLsb", pwmLsbNs, platform::kHub75GpioPwmLsbMinNs, platform::kHub75GpioPwmLsbMaxNs);   // shorter is faster and thinner at the low end, longer steadies a dim panel; the PWM clock quantizes it (hub75_gpio_pwm.h)
        controls.setUnit(controls.count() - 1, "ns");
        controls.addSelect("slowdown", slowdownSel, kSlowdownOptions, kSlowdownCount);   // stores the INDEX, not the slowdown (slowdownRequested, the slowdownTrue readout)
        // The slowdown the engine runs, resolved through the seam (auto takes the model's own), since the card stores the select's INDEX.
        controls.addReadOnly("slowdownTrue", slowdownTrueStr_, sizeof(slowdownTrueStr_));
        controls.addReadOnly("shown", shownStr_, sizeof(shownStr_));
    }

    /// Every GPIO option but `carryBits` reopens the panels, and the read-only rate does not.
    bool affectsPrepare(const char* name) const override {
        static const char* const kReopen[] = {
            "lanes", "scan", "multiplexing", "bitDepth", "clockEdge", "pwmLsb", "slowdown",
        };
        return isOneOf(name, kReopen);
    }

    /// The options as the platform takes them.
    platform::Hub75GpioOptions options() const {
        platform::Hub75GpioOptions o;
        fillOptions(o);
        o.scanRate = scanRate();
        o.multiplexing = multiplexingSel;
        o.pwmLsbNs = pwmLsbNs;
        o.slowdown = slowdownRequested();
        return o;
    }

    /// Open the panels, then show the slowdown the engine runs.
    const char* open(uint16_t width, uint16_t height) override {
        const char* why = Hub75PiOutput::open(width, height);
        if (!why) std::snprintf(slowdownTrueStr_, sizeof(slowdownTrueStr_), "%u", static_cast<unsigned>(resolvedSlowdown()));
        return why;
    }

    /// Stop the refresh and darken the panels, with no slowdown to show.
    void close() override {
        Hub75PiOutput::close();
        slowdownTrueStr_[0] = '\0';
    }

protected:
    /// Validate scan compatibility with the derived panel's rows (and Stripe's rows/4 rule when active).
    const char* optionsRefusal(const DerivedWall& wall, char* out, size_t cap) const override {
        const uint8_t scan = scanRate();
        if (multiplexingSel == platform::kHub75MultiplexStripe) {
            if (isSupportedScan(scan) && wall.rows == static_cast<uint16_t>(scan) * 4u) return nullptr;
            std::snprintf(out, cap,
                          wall.hasMarkers ? "Stripe drives rows/4 address steps: %ux%u cannot run at 1/%u scan"
                                          : "Stripe drives rows/4 address steps: %ux%u cannot run at 1/%u scan: call nextPanel() between chained panels",
                          static_cast<unsigned>(wall.cols), static_cast<unsigned>(wall.rows), static_cast<unsigned>(scan));
            return out;
        }
        return validateScan(wall, scan, out, cap) ? nullptr : out;
    }

    bool openSeam(uint16_t& width, uint16_t& height) override {
        const auto o = options();
        if (!platform::hub75GpioOpen(o)) return false;
        pwmDuty_ = platform::hub75GpioDuty(o);
        width = platform::hub75GpioWidth();
        height = platform::hub75GpioHeight();
        return true;
    }
    const char* seamError() const override { return platform::hub75GpioLastError(); }
    const char* seamWarning() const override { return platform::hub75GpioWarning(); }
    const char* seamCloseError() const override { return platform::hub75GpioCloseError(); }
    void closeSeam() override { platform::hub75GpioClose(); }
    uint16_t framesShown() const MM_NONBLOCKING override { return platform::hub75GpioFps(); }
    uint32_t submitErrors() const MM_NONBLOCKING override { return platform::hub75GpioSubmitErrors(); }
    bool seamStalled() const MM_NONBLOCKING override { return platform::hub75GpioStalled(); }
    /// The engine scales its codes by the brightness, and carries `carryBits` of each pixel's lost shade to its next refresh.
    void applyBrightness(uint8_t brightness) MM_NONBLOCKING override {
        platform::hub75GpioCorrection(brightness, carryBits, owner_->blankBefore, owner_->blankAfter);
    }
    /// The pulser's timing follows a pair that leaves lit columns; one that leaves none keeps the pair running, and the warning says so.
    void refreshBlanking() override {
        const auto o = options();
        if (platform::hub75GpioBlankingFits(o)) pwmDuty_ = platform::hub75GpioDuty(o);
    }
    void appendTimingWarning(detail::Text& t) const override {
        if (!platform::hub75GpioBlankingFits(options())) t.add("%sNo lit clocks left. Reduce blanking: the panels keep the last pair that fit.", t.n ? "; " : "");
    }
    void push(const uint8_t* rgb) MM_NONBLOCKING override { platform::hub75GpioPush(rgb); }

private:
    /// The slowdown the card asks for: -1 for auto, else 0..4, from the select's index: @xref{slowdown}.
    int8_t slowdownRequested() const {
        return slowdownSel == kSlowdownAuto || slowdownSel >= kSlowdownCount ? -1 : static_cast<int8_t>(slowdownSel - kSlowdown0);
    }

    /// The slowdown the engine runs on this host: the request, or the model's own for auto.
    uint8_t resolvedSlowdown() const {
        return static_cast<uint8_t>(platform::hub75GpioResolvedSlowdown(slowdownRequested()));
    }

    /// The scan rate the panel runs at.
    uint8_t scan() const override { return scanRate(); }
    platform::Hub75GpioDuty pwmDuty_{};
    uint64_t budgetPeriod() const override {
        return lights() ? pwmDuty_.period : Hub75Output::budgetPeriod();
    }
    uint64_t budgetPulse(uint8_t level) const override {
        if (!lights()) return Hub75Output::budgetPulse(level);
        // Budget the brightest code a carried fraction can produce, even if carryBits changes during playback.
        const unsigned step = 1u << (8 - owner_->bitDepth);
        const unsigned top = (1u << owner_->bitDepth) - 1;
        return pwmDuty_.step * std::min(top, (level + step - 1) / step);
    }
    /// Effective scan rate: explicit override when chosen, else rows/2 direct or rows/4 under Stripe (@xref{scan}).
    uint8_t scanRate() const {
        const uint16_t rows = panelRows();
        const uint8_t autoScan = platform::hub75GpioScanRate(multiplexingSel, static_cast<uint8_t>(rows));
        return owner_->resolvedScan(rows, autoScan);
    }

    char slowdownTrueStr_[4] = "";   ///< The resolved slowdown as one digit, empty while closed
};

// The Pi settings the driver holds start from the PIO seam's defaults (Hub75Settings::kPiDefaults), and the GPIO seam's must match them.
static_assert(platform::Hub75GpioOptions{}.rows == Hub75Settings::kPiDefaults.rows && platform::Hub75GpioOptions{}.cols == Hub75Settings::kPiDefaults.cols &&
                  platform::Hub75GpioOptions{}.panelsPerLane == Hub75Settings::kPiDefaults.panelsPerLane,
              "the two Pi seams default to one wall");

} // namespace mm
