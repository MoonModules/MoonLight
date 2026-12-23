#pragma once

/// The HUB75 driver's two seams: the settings an output reads from its driver, and the output that takes the corrected frame to the panel.

#include <cstdarg>
#include <cstring>
#include <optional>   // headroom: a measured share, or none
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include "core/module/Control.h"          // ControlList: an output appends its own controls into the driver's list
#include "core/module/MoonModule.h"       // MoonModule::FixedPin: the lines an output reports to the pin map
#include "light/drivers/Hub75Canvas.h"    // kPanelsPerLaneMax: the most panels a lane takes
#include "light/drivers/LedPeripheral.h"  // LedHwBlock: the sibling claim guard's vocabulary
#include "light/layers/Layer.h"           // Layer: the layout's lights and panel record
#include "light/layouts/Layouts.h"        // Layouts: recorded per-panel geometry from prepare()
#include "platform/nonblocking.h"         // MM_NONBLOCKING
#include "platform/Hub75Bus.h"            // kHub75MinRefreshMax: the minRefresh default
#include "platform/Hub75Pio.h"            // Hub75PioOptions: Pi clock defaults and kHub75Lanes
#include "platform/platform_leds.h"       // Hub75Backend

namespace mm {

/// A status buffer this size holds a refusal and every running warning whole.
constexpr size_t kHub75MessageMax = 512;

namespace detail {

/// Text appended into a caller's buffer. It counts what it needed past the end, as snprintf does, so a cut shows in the count.
struct Text {
    char* out;      ///< the caller's buffer
    size_t cap;     ///< its size
    size_t n = 0;   ///< the length written so far, or needed once past the end

    /// Append `fmt` with its arguments, as printf formats them.
    void add(const char* fmt, ...) {
        va_list ap;
        va_start(ap, fmt);
        const bool room = out && n < cap;
        const int w = std::vsnprintf(room ? out + n : nullptr, room ? cap - n : 0, fmt, ap);
        va_end(ap);
        if (w > 0) n += static_cast<size_t>(w);
    }
};

/// `one` for a count of 1, `many` otherwise.
inline const char* plural(uint32_t n, const char* one, const char* many) { return n == 1 ? one : many; }

} // namespace detail

/// The color depths an output drives, in bit planes.
struct DepthRange {
    uint8_t min;   ///< the fewest planes
    uint8_t max;   ///< the most planes
};

/// The settings an output reads from its driver, the backend the `peripheral` select names, and the layer the driver draws from.
///
/// The layout owns the panel dimensions and chain length; the driver holds only electronics settings (`lanes`, `scan`, depth, clock, and ESP32 pins).
class Hub75Settings {
public:
    /// The board's wiring: picking one fills the fourteen pins, Custom keeps yours.
    /// @guide A published map hides the pin rows, which stay bound. A pin on flash or PSRAM is refused. Boards and the R1/G1/B1 naming trap: [HUB75 panels](https://moonmodules.org/MoonLight/reference/hardware/hub75-panels.html#which-board).
    uint8_t boardSel = 0;

    int8_t r1 = -1;   ///< Red, upper half-panel.
    int8_t g1 = -1;   ///< Green, upper half-panel.
    int8_t b1 = -1;   ///< Blue, upper half-panel.
    int8_t r2 = -1;   ///< Red, lower half-panel.
    int8_t g2 = -1;   ///< Green, lower half-panel.
    int8_t b2 = -1;   ///< Blue, lower half-panel.
    int8_t addrA = -1;   ///< Row address bit 0.
    int8_t addrB = -1;   ///< Row address bit 1.
    int8_t addrC = -1;   ///< Row address bit 2.
    int8_t addrD = -1;   ///< Row address bit 3.
    int8_t addrE = -1;   ///< Row address bit 4, on 1/32 panels.
    int8_t clk = -1;   ///< The shift clock.
    int8_t lat = -1;   ///< Latch: moves the shift register to the output drivers.
    int8_t oe = -1;    ///< Output enable, active LOW.

    /// The clock edges `clockEdgeSel` picks from, in kEdgeOptions order.
    enum : uint8_t { kEdgeRising, kEdgeFalling, kEdgeCount };
    /// The labels `clockEdgeSel` indexes.
    static constexpr const char* kEdgeOptions[kEdgeCount] = {"rising", "falling"};
    /// The edge the chips sample on; every pixel one column over means the other.
    uint8_t clockEdgeSel = kEdgeRising;

    /// Dark clocks before the latch. Raise for ghosts below bright rows.
    /// @guide Applies live on every output. Leave two clocks free for the latch and light: a shorter window lowers peak brightness and can merge adjacent gray levels.
    uint8_t blankBefore = 0;
    /// Dark clocks after the latch. Try 2 for shifted rows or ghosts above.
    uint8_t blankAfter = 0;

    /// Whether `name` is one of the two blanking controls, which apply live.
    static bool isBlankingControl(const char* name) {
        return std::strcmp(name, "blankBefore") == 0 || std::strcmp(name, "blankAfter") == 0;
    }

    /// The scan options `scanSel` picks from: `auto` is half the panel's rows, with explicit overrides for folded-scan panels.
    enum : uint8_t { kScanAuto = 0, kScan4, kScan8, kScan16, kScan32, kScanCount };
    /// The labels `scanSel` indexes.
    static constexpr const char* kScanOptions[kScanCount] = {"auto", "1/4", "1/8", "1/16", "1/32"};
    /// The scan rate each label means: 0 for auto, else 4, 8, 16 or 32.
    static constexpr uint8_t kScanRates[kScanCount] = {0, 4, 8, 16, 32};
    /// The panel's row address multiplexing: auto uses half the rows.
    /// @guide Pick an explicit rate only for folded-scan panels whose address lines are fewer than half their rows.
    uint8_t scanSel = kScanAuto;

    /// Bit planes per frame: color levels against refresh and memory.
    /// @guide Each plane costs refresh and memory. LCD_CAM and Parlio show duty in the status line. Pi 5 PIO shows it beside `shown`.
    uint8_t bitDepth = 6;

    /// The lowest refresh the panel may drop to, in Hz.
    /// @guide Lower repeats the upper planes, brighter with smoother fades; the default, and a setting no drive reaches, take the fastest drive.
    uint16_t minRefresh = kHub75MinRefreshMax;

    /// Parallel HUB75 ribbons driven at once.
    uint8_t lanes = 1;

    /// The seam's own defaults for Pi timing controls.
    static constexpr platform::Hub75PioOptions kPiDefaults{};
    /// The Pi's pixel clock in kHz; 10,000 is 10 MHz.
    uint16_t pixelClockKhz = static_cast<uint16_t>(kPiDefaults.pixelClockHz / 1000);

    /// Effective scan rate for a panel of `rows`: explicit override when chosen, else `autoOverride` when non-zero, else `rows / 2`.
    uint8_t resolvedScan(uint16_t rows, uint8_t autoOverride = 0) const {
        if (scanSel > kScanAuto && scanSel < kScanCount) return kScanRates[scanSel];
        if (autoOverride != 0) return autoOverride;
        return rows > 1 ? static_cast<uint8_t>(rows / 2) : 1;
    }

    /// The backend the `peripheral` select names. Virtual because Hub75BusOutput reads it through this base, in open() and hwBlock() off the frame path, and the driver alone holds the select; drivenLayer() keeps the vtable anyway.
    virtual platform::Hub75Backend selectedBackend() const = 0;
    /// The layer the driver draws from, null while it has none.
    virtual Layer* drivenLayer() const = 0;

protected:
    ~Hub75Settings() = default;   // protected: a driver is deleted through MoonModule's virtual destructor, so this base's stays trivial
};

/// The last step of a HUB75 frame, behind a runtime strategy interface: the driver holds one output.
///
/// The driver owns the lifecycle and the correction into one RGB frame in light order. The output owns what happens to that frame: its controls, geometry, hardware claim, and the call that puts it on the panel.
///
/// The driver reads lights() once, in prepare(), and show() runs once a frame, so the interface costs one dispatch a frame; the output's own calls into its seam come on top.
class Hub75Output {
public:
    /// Virtual, so a concrete output passes `-Wnon-virtual-dtor`, as LedPeripheral's does.
    virtual ~Hub75Output() = default;

    /// Bind the output to its driver, which it reads its settings through.
    void attach(Hub75Settings* owner) { owner_ = owner; }

    /// Append the controls shown above the driver's `peripheral` select.
    virtual void addWiringControls(ControlList& controls) = 0;
    /// Append the controls this output shows below the `peripheral` select.
    virtual void addControls(ControlList& controls) = 0;
    /// Apply a change to control `name`, answering whether the card must be rebuilt.
    virtual bool onControlChanged(const char* name) = 0;
    /// Whether a change to control `name` needs the output reopened.
    virtual bool affectsPrepare(const char* name) const = 0;
    /// The planes the driver's one `bitDepth` takes on this output; the driver clamps the depth into it when the output changes.
    virtual DepthRange depthRange() const = 0;

    /// The bytes a frame for a layout of `width` by `height` takes in the platform's buffer at the driver's depth capped at `maxDepth`, a backend's own limit, which decides the backends offered; 0 for an unusable layout.
    virtual size_t frameBytes(uint16_t width, uint16_t height, uint8_t maxDepth) const = 0;
    /// Bring the panel up for a layout of `width` by `height`; null when it runs, else the reason it refused, which the driver shows as an error.
    virtual const char* open(uint16_t width, uint16_t height) = 0;
    /// The status line while the panel runs.
    virtual const char* describe() const MM_NONBLOCKING = 0;
    /// What degrades the running panel or the layout's fit to it, in full, shown as a warning in place of describe(); null while the output is healthy.
    virtual const char* warning() const MM_NONBLOCKING = 0;
    /// The lights in the layout's box while it runs: the length of the RGB frame show() takes, a size_t since a light type of 16 bits wraps at 65,536. It stays fixed from open() to close(), which the driver relies on to read it once.
    virtual size_t lights() const MM_NONBLOCKING = 0;
    /// The scan rate of the drive it opened: one row in this many lit at a time, 1 where the output does not say, as if every row were lit.
    virtual uint8_t scan() const { return 1; }

    /// Units per address period. GPIO uses the reduced PWM timing ratio. The other outputs count whole clocks.
    virtual uint64_t budgetPeriod() const { return 255; }
    /// White pulse length in the same units as budgetPeriod().
    virtual uint64_t budgetPulse(uint8_t level) const { return level; }

    /// Last affordable level, or the top of the first lit plateau when even one step costs too much.
    uint8_t timeCeiling(uint64_t affordable) const {
        const uint8_t level = lastLevelAt(affordable);
        if (level == 255 || budgetPulse(level) > 0) return level;
        return lastLevelAt(budgetPulse(static_cast<uint8_t>(level + 1)));
    }

    /// The end of a plateau keeps GPIO visible when the user disables temporal dithering.
    uint8_t lastLevelAt(uint64_t affordable) const {
        int low = 0, high = 255;
        while (low < high) {
            const int mid = (low + high + 1) / 2;
            if (budgetPulse(static_cast<uint8_t>(mid)) <= affordable) low = mid;
            else high = mid - 1;
        }
        return static_cast<uint8_t>(low);
    }
    /// Put one corrected three-channel frame of lights() lights on the panel, in the profile's order, lit at `brightness`.
    virtual void show(const uint8_t* rgb, uint8_t brightness) MM_NONBLOCKING = 0;
    /// Refresh the output's measured readouts, once a second while it runs.
    virtual void tick1s() MM_NONBLOCKING = 0;
    /// The slack its refresh has over a flicker, in percent, where it measures its refresh; none elsewhere.
    virtual std::optional<uint8_t> headroom() const { return std::nullopt; }
    /// The bytes its DMA reads while it runs, where the output streams by DMA; 0 elsewhere.
    virtual size_t dmaBytes() const { return 0; }
    /// Stop the panel and release its hardware; safe to call on a stopped panel.
    virtual void close() = 0;

    /// The hardware block this output drives, which the sibling claim guard refuses to double up.
    virtual LedHwBlock hwBlock() const = 0;
    /// Lines the output holds whose pin controls are hidden, for the pin map.
    virtual uint8_t fixedPins(MoonModule::FixedPin* out, uint8_t max) const = 0;

protected:
    /// The physical panel chain derived from the Layouts container's recorded panels.
    struct DerivedWall {
        static constexpr uint32_t kNoPanel = 0xFFFFFFFFu;   ///< every panel runs in plain rows
        uint16_t rows = 0;            ///< one panel's rows
        uint16_t cols = 0;            ///< one panel's columns (rowLen)
        uint8_t  lanes = 1;           ///< parallel ribbons
        uint8_t  panelsPerLane = 1;   ///< chained panels per ribbon
        uint32_t panels = 0;          ///< total panels across all lanes
        uint32_t offPanel = kNoPanel;   ///< first 0-based panel not running in plain rows, or kNoPanel
        bool     hasMarkers = false;  ///< whether the layout emitted nextPanel() markers
    };

    /// Whether `name` is in `list`, for the controls that reopen the panels.
    template <size_t N>
    static bool isOneOf(const char* name, const char* const (&list)[N]) {
        for (const char* n : list) {
            if (std::strcmp(name, n) == 0) return true;
        }
        return false;
    }

    /// The layer the driver draws from.
    Layer* layer() const { return owner_->drivenLayer(); }

    /// Check one panel `p` (at 0-based index `k`) is rectangular and matches `p0`; records the first non-plain panel in `offPanel`.
    static bool checkPanel(const LayoutPanel& p, const LayoutPanel& p0, size_t k, uint32_t& offPanel, char* message, size_t cap) {
        if (p.rows == 0 || p.rowLen == 0) {
            if (p.declaredCols)
                std::snprintf(message, cap, "The layout's panel %u declares %ux%u but places %u slots.", static_cast<unsigned>(k + 1),
                              static_cast<unsigned>(p.declaredCols), static_cast<unsigned>(p.declaredRows), static_cast<unsigned>(p.count));
            else
                std::snprintf(message, cap, "The layout's panel %u is not rectangular (%u lights).",
                              static_cast<unsigned>(k + 1), static_cast<unsigned>(p.count));
            return false;
        }
        if (p.rows != p0.rows || p.rowLen != p0.rowLen || p.count != p0.count) {
            std::snprintf(message, cap,
                          "Panel %u is %ux%u, but panel 1 is %ux%u: every panel on a lane must have the same size.",
                          static_cast<unsigned>(k + 1), static_cast<unsigned>(p.rowLen), static_cast<unsigned>(p.rows),
                          static_cast<unsigned>(p0.rowLen), static_cast<unsigned>(p0.rows));
            return false;
        }
        if (!p.plainRows && offPanel == DerivedWall::kNoPanel) offPanel = static_cast<uint32_t>(k);
        return true;
    }

    /// Check every panel in `layouts` is rectangular and matches panel 0's size; records the first non-plain panel in `offPanel`.
    static bool validatePanels(const Layouts& layouts, uint32_t& offPanel, char* message, size_t cap) {
        const LayoutPanel& p0 = layouts.panel(0);
        if ((p0.rows == 0 || p0.rowLen == 0) && !layouts.hasPanelMarkers()) {
            std::snprintf(message, cap,
                          "The layout does not form rectangular panels: lay each panel out in plain rows with snake off, or call nextPanel() between chained panels.");
            return false;
        }
        for (size_t k = 0, n = layouts.panelCount(); k < n; k++) {
            if (!checkPanel(layouts.panel(k), p0, k, offPanel, message, cap)) return false;
        }
        return true;
    }

    /// Validate lane count and per-lane panel limits for `layouts`' panels across `effLanes` ribbons.
    static bool checkLaneLimits(const Layouts& layouts, uint8_t effLanes, uint8_t maxLanes,
                                const char* board, char* message, size_t cap) {
        const size_t n = layouts.panelCount();
        const LayoutPanel& p0 = layouts.panel(0);
        const bool marked = layouts.hasPanelMarkers();
        if (effLanes == 0 || effLanes > maxLanes) {
            std::snprintf(message, cap, "lanes must be 1..%u on %s.", static_cast<unsigned>(maxLanes), board);
            return false;
        }
        if (n % effLanes != 0) {
            std::snprintf(message, cap, marked ? "%u %s cannot be divided across %u lanes."
                                               : "%u %s cannot be divided across %u lanes: call nextPanel() between chained panels.",
                          static_cast<unsigned>(n), detail::plural(static_cast<uint32_t>(n), "panel", "panels"),
                          static_cast<unsigned>(effLanes));
            return false;
        }
        const uint32_t perLane = static_cast<uint32_t>(n / effLanes);
        if (perLane > kPanelsPerLaneMax) {
            std::snprintf(message, cap, "%u panels per lane exceeds the maximum of %u.",
                          static_cast<unsigned>(perLane), static_cast<unsigned>(kPanelsPerLaneMax));
            return false;
        }
        if (p0.rows > 255 || static_cast<uint32_t>(p0.rowLen) * perLane > 0xFFFFu) {
            std::snprintf(message, cap, marked ? "Panel size %ux%u (%u per lane) exceeds HUB75 limits."
                                               : "%ux%u exceeds HUB75 panel limits: call nextPanel() between chained panels.",
                          static_cast<unsigned>(p0.rowLen), static_cast<unsigned>(p0.rows), static_cast<unsigned>(perLane));
            return false;
        }
        return true;
    }

    /// Verify the layout recorded a complete, non-empty panel chain before validating panel geometry.
    static bool checkLayoutsReady(const Layouts* layouts, char* message, size_t cap) {
        if (layouts && !layouts->panelRecordComplete()) {
            std::snprintf(message, cap, "not enough memory to record the layout's panels");
            return false;
        }
        if (layouts && !layouts->panelPositionsValid()) {
            std::snprintf(message, cap, "layout placement is out of range");
            return false;
        }
        if (!layouts || layouts->panelCount() == 0) {
            std::snprintf(message, cap, "The layout has no lights.");
            return false;
        }
        return true;
    }

    /// Derive the panel dimensions, chain length, and walk status from the driven layout's panel record; formats `message` and returns false on refusal.
    bool resolveWall(DerivedWall& out, uint8_t requestedLanes, uint8_t maxLanes, const char* board,
                     char* message, size_t cap) const {
        out = {};
        if (message && cap) message[0] = '\0';
        const Layouts* layouts = layer() ? layer()->layouts() : nullptr;
        if (!checkLayoutsReady(layouts, message, cap)) return false;
        if (!validatePanels(*layouts, out.offPanel, message, cap)) return false;
        const uint8_t effLanes = maxLanes == 1 ? 1 : requestedLanes;
        if (!checkLaneLimits(*layouts, effLanes, maxLanes, board, message, cap)) return false;
        const LayoutPanel& p0 = layouts->panel(0);
        const size_t n = layouts->panelCount();
        out.rows = p0.rows;
        out.cols = p0.rowLen;
        out.lanes = effLanes;
        out.panelsPerLane = static_cast<uint8_t>(n / effLanes);
        out.panels = static_cast<uint32_t>(n);
        out.hasMarkers = layouts->hasPanelMarkers();
        return true;
    }

    /// Each interval has a fixed range. Only the prepared layout determines whether the pair fits.
    void addBlankingControls(ControlList& controls) {
        controls.addControl("blankBefore", owner_->blankBefore, 0, kHub75BlankMax);
        controls.addControl("blankAfter", owner_->blankAfter, 0, kHub75BlankMax);
    }

    /// Warn when blanking leaves no lit clock in a pass, which encodes dark, or too few for every gray level.
    static void appendGrayWarning(detail::Text& t, Hub75Geometry g) {
        g.brightness = 255;
        if (!g.blankBefore && !g.blankAfter) return;
        if (g.maxLitWords() == 0)
            t.add("%sNo lit clocks left in a %u-clock row. Reduce blanking.", t.n ? "; " : "", static_cast<unsigned>(g.passWords()));
        else if (g.windowWords(0) == 0)
            t.add("%sblanking merges gray levels at full brightness. Reduce blanking or bit depth.", t.n ? "; " : "");
    }

    /// Append a plain-rows warning onto `t` when `wall.offPanel` is set, hinting `nextPanel()` when unmarked.
    static void appendWalkWarning(detail::Text& t, const DerivedWall& wall) {
        if (wall.offPanel == DerivedWall::kNoPanel) return;
        const char* hint = wall.hasMarkers
            ? "lay the panels out in cabling order, each in plain rows with snake off"
            : "lay each panel out in plain rows with snake off, or call nextPanel() between chained panels";
        t.add("%sthe layout's panel %u does not run in plain rows of %u: %s",
              t.n ? "; " : "", static_cast<unsigned>(wall.offPanel + 1), static_cast<unsigned>(wall.cols), hint);
    }

    /// Whether `scanRate` is one of the supported HUB75 scan rates (1/4, 1/8, 1/16, 1/32).
    static bool isSupportedScan(uint8_t scanRate) {
        return scanRate == 4 || scanRate == 8 || scanRate == 16 || scanRate == 32;
    }

    /// Validate that `wall.rows` divides into `scanRate` row pairs; formats `out` with a `nextPanel()` hint when unmarked.
    static bool validateScan(const DerivedWall& wall, uint8_t scanRate, char* out, size_t cap) {
        if (isSupportedScan(scanRate) && wall.rows % scanRate == 0 && ((wall.rows / scanRate) % 2) == 0) return true;
        formatScanError(out, cap, wall, scanRate);
        return false;
    }

    /// Format a scan-rate mismatch error, adding the `nextPanel()` hint when the layout emitted no panel markers.
    static void formatScanError(char* out, size_t cap, const DerivedWall& wall, uint8_t scanRate) {
        if (!wall.hasMarkers) {
            std::snprintf(out, cap, "%ux%u cannot be driven at 1/%u scan: call nextPanel() between chained panels",
                          static_cast<unsigned>(wall.cols) * wall.panelsPerLane,
                          static_cast<unsigned>(wall.rows), static_cast<unsigned>(scanRate));
        } else {
            std::snprintf(out, cap, "%ux%u does not divide into 1/%u scan row pairs",
                          static_cast<unsigned>(wall.cols) * wall.panelsPerLane,
                          static_cast<unsigned>(wall.rows), static_cast<unsigned>(scanRate));
        }
    }

    Hub75Settings* owner_ = nullptr;   ///< the driver, bound by its constructor
};

} // namespace mm
