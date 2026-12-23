#pragma once

#include "core/util/format.h"   // formatTo: nonblocking formatting into a fixed buffer
#include "light/drivers/Hub75Output.h"
#include "platform/Hub75Bus.h"      // Hub75Geometry, hub75DriveFitting, hub75TransitionFor
#include "platform/Hub75Encode.h"   // hub75Encode: the frame's wire format
#include "platform/platform_leds.h"   // Hub75Pins, hub75Init, hub75LastError
#include "platform/platform_heap.h"   // freeInternalHeap, maxInternalAllocBlock, internalFreeFloor: the frame's budget
#include "platform/platform_io.h"   // gpioRefusal, gpioCapability

#include <algorithm>   // min: the probe's depth capped at the backend's
#include <cstdio>
#include <cstring>

namespace mm {

/// The HUB75 driver's output on the ESP32's parallel bus: it packs the corrected frame into the panel's bit planes in the platform's buffer, which LCD_CAM or Parlio clocks out.
///
/// It owns the board table and the measured refresh text; the fourteen pins, the scan rate, the bit depth and the clock edge live on the driver, and the output binds them into the driver's card.
///
/// @technical
///
/// ## The frame steps its depth down to fit
///
/// The frame lives in internal RAM, the only memory the scan's DMA reads fast enough, so it takes what is left above the floor WiFi and the web UI need, the same floor the parallel driver's ring stops at. A depth whose frame leaves less runs one plane shallower at a time, and the card says so; a big panel stays lit and the board stays reachable.
class Hub75BusOutput final : public Hub75Output {
public:
    /// The board select and the fourteen pin controls, above the peripheral select.
    void addWiringControls(ControlList& controls) override {
        buildBoardOptions();
        // Once only, at the first card, so a re-render keeps an edited pin.
        if (!prefilled_) { prefilled_ = true; applyBoard(); }
        controls.addSelect("board", owner_->boardSel, boardOptions_, boardOptionCount_);

        // Hidden on a published map, and hidden stays BOUND: the values still drive the panel.
        const bool editable = pinsEditable();
        const char* const kPinNames[] = {"r1", "g1", "b1", "r2", "g2", "b2", "a", "b", "c",
                                         "d", "e", "clk", "lat", "oe"};
        Hub75Settings& settings = *owner_;
        int8_t* const kPinVars[] = {&settings.r1, &settings.g1, &settings.b1, &settings.r2, &settings.g2,
                                    &settings.b2, &settings.addrA, &settings.addrB, &settings.addrC,
                                    &settings.addrD, &settings.addrE, &settings.clk, &settings.lat, &settings.oe};
        for (size_t i = 0; i < sizeof(kPinNames) / sizeof(kPinNames[0]); i++) {
            controls.addPin(kPinNames[i], *kPinVars[i]);
            controls.setHidden(controls.count() - 1, !editable);
        }
    }

    /// The scan rate, bit depth, minimum refresh, clock edge and measured refresh, below the peripheral select.
    void addControls(ControlList& controls) override {
        controls.addSelect("scan", owner_->scanSel, Hub75Settings::kScanOptions, Hub75Settings::kScanCount);
        controls.setPersistLabel(controls.count() - 1);
        controls.addControl("bitDepth", owner_->bitDepth, depthRange().min, depthRange().max);
        // Only LCD_CAM repeats planes, so the dial exists there; hidden stays bound, so a saved value survives a Parlio boot.
        controls.addControl("minRefresh", owner_->minRefresh, kHub75MinRefreshMin, kHub75MinRefreshMax);
        controls.setUnit(controls.count() - 1, "Hz");
        controls.setHidden(controls.count() - 1, !repeatsPlanes());
        // The one knob a chip family changes. WLED exposes the same flag as its bus "reversed" box.
        controls.addSelect("clockEdge", owner_->clockEdgeSel, Hub75Settings::kEdgeOptions, Hub75Settings::kEdgeCount);

        addBlankingControls(controls);

        /// The measured refresh rate: the number to report when a panel flickers.
        controls.addReadOnly("refresh", refreshStr_, sizeof(refreshStr_));
    }

    /// Picking a board writes its map into the pin controls at once, which the card then shows; a blanking change reaches the encoder on the next frame and the status now.
    bool onControlChanged(const char* name) override {
        if (Hub75Settings::isBlankingControl(name)) applyBlanking();
        if (std::strcmp(name, "board") != 0) return false;
        applyBoard();
        return true;
    }

    /// The wire format and the scan need the bus reopened; `minRefresh` only when it picks another drive, so a dragged dial rebuilds the peripheral a few times, not per value.
    bool affectsPrepare(const char* name) const override {
        static const char* const kReopen[] = {
            "r1", "g1", "b1", "r2", "g2", "b2", "a", "b", "c", "d", "e",
            "clk", "lat", "oe", "scan", "bitDepth", "board", "clockEdge",
        };
        if (std::strcmp(name, "minRefresh") == 0) return !askedGeo_.valid() || pickedTransitions() != openedPicks_;
        return isOneOf(name, kReopen);
    }

    /// The planes the selected backend takes, which the control bounds.
    DepthRange depthRange() const override { return DepthRange{2, platform::hub75MaxBitDepth(owner_->selectedBackend())}; }

    /// The bytes the bit planes take for this layout at the selected scan and depth; 0 for an unusable layout.
    size_t frameBytes(uint16_t width, uint16_t height, uint8_t maxDepth) const override {
        DerivedWall wall;
        Hub75Geometry probe;
        // A probe needs the verdict only, so the refusal text goes nowhere (snprintf's length query).
        if (resolveWall(wall, 1, 1, "ESP32 HUB75", nullptr, 0)) {
            probe = geometry(wall);
        } else {
            probe.width = width;
            probe.height = height;
            probe.scanRate = owner_->resolvedScan(height);
            probe.bitDepth = owner_->bitDepth;
        }
        probe.bitDepth = std::min(probe.bitDepth, maxDepth);
        return isSupportedScan(probe.scanRate) && probe.valid() ? probe.frameBytes() : 0;
    }

    /// Derive the panel chain from the layout, refuse an unusable line, then init the bus and arm the continuous scan.
    const char* open(uint16_t /*width*/, uint16_t /*height*/) override {
        DerivedWall wall;
        if (!resolveWall(wall, 1, 1, "ESP32 HUB75", status_, sizeof(status_))) return status_;
        geo_ = geometry(wall);
        if (!validateScan(wall, geo_.scanRate, status_, sizeof(status_))) return status_;
        // The scan fits, so what is left is the depth or the frame's size.
        if (!geo_.valid()) {
            std::snprintf(status_, sizeof(status_), "%ux%u at %u-bit exceeds what one HUB75 frame holds",
                          static_cast<unsigned>(geo_.width), static_cast<unsigned>(geo_.height), static_cast<unsigned>(geo_.bitDepth));
            return status_;
        }
        if (const char* why = checkPins()) return why;
        // The frame and its descriptors take internal RAM down to the floor WiFi and the web UI need: @xref{the-frame-steps-its-depth-down-to-fit}. The transition bit is the lowest that meets `minRefresh`, raised to fit the chain.
        const uint8_t asked = geo_.bitDepth;
        askedGeo_ = geo_;
        const platform::Hub75Backend backend = owner_->selectedBackend();
        const Hub75Drive drive = hub75DriveFitting(geo_, frameBudget(static_cast<size_t>(geo_.width) * geo_.height * 3),
                                                   platform::hub75DescriptorBytes(backend),
                                                   repeatsPlanes() ? kHub75PclkHz : 0, owner_->minRefresh);
        const uint8_t fits = drive.bitDepth;
        if (fits == 0) {
            std::snprintf(status_, sizeof(status_), "%ux%u: internal RAM too short even at 2-bit", geo_.width, geo_.height);
            return status_;
        }
        geo_.bitDepth = fits;
        geo_.transitionBit = drive.transitionBit;
        openedPicks_ = pickedTransitions();
        if (const char* why = startBus()) return why;
        formatStatus(wall, geo_, asked);
        dmaBytes_ = geo_.frameBytes();   // the encoded frame the scan's DMA reads
        return nullptr;
    }
    /// The encoded frame the scan's DMA reads while the panel runs.
    size_t dmaBytes() const override { return dmaBytes_; }

    /// The geometry and the backend, as open() formatted them.
    const char* describe() const MM_NONBLOCKING override { return status_; }
    /// The measured refresh over the 100 Hz below which a panel's PWM flickers visibly, as a share of the refresh: 0 at or under it.
    std::optional<uint8_t> headroom() const override {
        if (lastRefresh_ == kNoRefresh || lastRefresh_ == 0) return std::nullopt;
        return static_cast<uint8_t>(lastRefresh_ <= kFlickerHz ? 0 : (lastRefresh_ - kFlickerHz) * 100u / lastRefresh_);
    }

    /// Warnings for stepped-down depth or non-plain-row layouts; null while healthy.
    const char* warning() const MM_NONBLOCKING override { return warning_[0] ? warning_ : nullptr; }

    /// The scan rate the bus opened at.
    uint8_t scan() const override { return geo_.scanRate ? geo_.scanRate : 1; }
    /// Clocks on the wire per address, including repetitions.
    uint64_t budgetPeriod() const override {
        return dmaBytes_ ? geo_.addressClocks() : Hub75Output::budgetPeriod();
    }
    /// OE clocks on the fitted drive.
    uint64_t budgetPulse(uint8_t level) const override {
        return dmaBytes_ ? cardGeometry().litClocks(level) : Hub75Output::budgetPulse(level);
    }
    /// The derived panel chain's total pixels, one light per pixel.
    size_t lights() const MM_NONBLOCKING override {
        return static_cast<size_t>(geo_.width) * geo_.height;
    }

    /// Pack the frame into the bit planes, brightness being the planes' lit time.
    void show(const uint8_t* rgb, uint8_t brightness) MM_NONBLOCKING override {
        geo_.brightness = brightness;
        geo_.blankBefore = owner_->blankBefore;   // read each frame, so a blanking change lights the next one with no reopen
        geo_.blankAfter = owner_->blankAfter;
        // One buffer: a frame drawn mid-scan can tear, which a second 256 KB frame would cost to avoid.
        hub75Encode(rgb, platform::hub75Buffer(hub_), geo_);   // a null buffer, as with no bus open, makes hub75Encode return 0
        platform::hub75Commit(hub_);
    }

    /// Publish the measured refresh rate.
    void tick1s() MM_NONBLOCKING override {
        const uint32_t hz = platform::hub75RefreshHz(hub_);
        if (hz == lastRefresh_) return;      // a changed value alone re-serializes on the 1 Hz tick
        lastRefresh_ = hz;
        mm::formatTo(refreshStr_, sizeof(refreshStr_), "%lu Hz", static_cast<unsigned long>(hz));
    }

    /// Stop the scan and release the panel's peripheral.
    void close() override { platform::hub75Deinit(hub_); dmaBytes_ = 0; lastRefresh_ = kNoRefresh; warning_[0] = '\0'; askedGeo_ = {}; }   // a stopped panel measures no refresh

    /// The block the selected backend drives, as the select names it, since claiming the wrong one frees a live block and holds a free one.
    LedHwBlock hwBlock() const override {
        return owner_->selectedBackend() == platform::Hub75Backend::Parlio ? LedHwBlock::Parlio
                                                                           : LedHwBlock::LcdCam;
    }

    /// A published board's lines for the pin map, since their hidden controls read as free there.
    uint8_t fixedPins(MoonModule::FixedPin* out, uint8_t max) const override {
        // Hidden means "not in use" everywhere else; here the lines are soldered and driven.
        if (!out || pinsEditable()) return 0;
        Line wired[kLineCount];
        uint8_t n = 0;
        for (uint8_t i = 0, count = lines(wired); i < count && n < max; i++) {
            out[n++] = MoonModule::FixedPin{static_cast<uint8_t>(wired[i].gpio), wired[i].role};
        }
        return n;
    }

private:
    /// The bytes a frame may take: internal RAM above the floor, less the driver's `correction` buffer on a board with no PSRAM to hold it, within the largest block; unbounded where the platform reports no free figure.
    static size_t frameBudget(size_t correction) {
        size_t room = platform::internalAboveFloor();
        if (room == SIZE_MAX) return SIZE_MAX;
        if (platform::totalHeap() <= platform::totalInternalHeap()) room = room > correction ? room - correction : 0;
        const size_t block = platform::maxInternalAllocBlock();
        return block != 0 && block < room ? block : room;
    }

    /// The bit-plane geometry for a derived wall at the selected scan and depth.
    Hub75Geometry geometry(const DerivedWall& wall) const {
        Hub75Geometry g;
        g.width = static_cast<uint16_t>(wall.cols * wall.panelsPerLane);
        g.height = wall.rows;
        g.panelCols = wall.panelsPerLane > 1 ? wall.cols : 0;
        g.scanRate = owner_->resolvedScan(wall.rows);
        g.bitDepth = owner_->bitDepth;
        g.blankBefore = owner_->blankBefore;
        g.blankAfter = owner_->blankAfter;
        return g;
    }

    /// Refuse any active HUB75 line mapped onto a reserved or input-only GPIO; null when all driven lines are usable.
    const char* checkPins() {
        const char* role = nullptr;
        const char* why = nullptr;
        const int8_t bad = unusableLine(role, why, hub75AddressBits(geo_.scanRate));
        if (bad < 0) return nullptr;
        std::snprintf(status_, sizeof(status_), "%s on GPIO %d %s", role, static_cast<int>(bad), why);
        return status_;
    }

    /// The running geometry with the card's blanking pair: show() alone writes geo_'s pair, on the worker, so the budget and the status read the card's.
    Hub75Geometry cardGeometry() const {
        Hub75Geometry g = geo_;
        g.blankBefore = owner_->blankBefore;
        g.blankAfter = owner_->blankAfter;
        return g;
    }

    /// Restate the status and warning that quote the card's blanking pair; show() hands the pair to the encoder, and a pair with no lit clocks encodes dark and says so.
    void applyBlanking() {
        if (!dmaBytes_) return;   // closed: open() reads the pair
        DerivedWall wall;
        if (resolveWall(wall, 1, 1, "ESP32 HUB75", nullptr, 0)) formatStatus(wall, cardGeometry(), askedGeo_.bitDepth);
    }

    /// Initialize the platform HUB75 bus with current pins and geometry and start continuous scan.
    const char* startBus() {
        const Hub75Settings& settings = *owner_;
        platform::Hub75Pins pins;
        pins.r1 = toPin(settings.r1); pins.g1 = toPin(settings.g1); pins.b1 = toPin(settings.b1);
        pins.r2 = toPin(settings.r2); pins.g2 = toPin(settings.g2); pins.b2 = toPin(settings.b2);
        pins.a = toPin(settings.addrA); pins.b = toPin(settings.addrB); pins.c = toPin(settings.addrC);
        pins.d = toPin(settings.addrD); pins.e = toPin(settings.addrE);
        pins.clk = toPin(settings.clk); pins.lat = toPin(settings.lat); pins.oe = toPin(settings.oe);
        pins.clkFalling = settings.clockEdgeSel == Hub75Settings::kEdgeFalling;

        if (!platform::hub75Init(hub_, settings.selectedBackend(), pins, geo_)) {
            const char* why = platform::hub75LastError();
            return why ? why : "HUB75 init failed";
        }
        if (!platform::hub75Start(hub_)) {
            const char* why = platform::hub75LastError();
            platform::hub75Deinit(hub_);
            return why ? why : "the panel scan would not start";
        }
        return nullptr;
    }

    /// Populate running status and warnings (stepped-down depth and non-plain-row panels). The status keeps the wall's form and adds the refresh the drive computes and the duty it lights, so `64x64, 1/32 scan, 8-bit, 1,085 Hz, 44% duty (LCD_CAM)`.
    void formatStatus(const DerivedWall& wall, const Hub75Geometry& g, uint8_t asked) {
        detail::Text s{status_, sizeof(status_)};
        if (wall.panelsPerLane > 1)
            s.add("%ux%u (%ux %ux%u)", g.width, g.height, static_cast<unsigned>(wall.panelsPerLane),
                  static_cast<unsigned>(wall.cols), static_cast<unsigned>(wall.rows));
        else
            s.add("%ux%u", g.width, g.height);
        const uint32_t hz = g.refreshHz(kHub75PclkHz);
        char hzText[16];
        if (hz >= 1000) std::snprintf(hzText, sizeof(hzText), "%u,%03u", static_cast<unsigned>(hz / 1000), static_cast<unsigned>(hz % 1000));
        else std::snprintf(hzText, sizeof(hzText), "%u", static_cast<unsigned>(hz));
        s.add(", 1/%u scan, %u-bit, %s Hz, %u%% duty (%s)", g.scanRate, g.bitDepth, hzText,
              static_cast<unsigned>(g.dutyPercent()), platform::hub75Backend(hub_));
        warning_[0] = '\0';
        detail::Text t{warning_, sizeof(warning_)};
        if (g.bitDepth < asked)
            t.add("running %u-bit: %u-bit leaves too little internal RAM for WiFi and the web UI", g.bitDepth, asked);
        appendWalkWarning(t, wall);
        appendGrayWarning(t, g);
    }

    // One board's HUB75 wiring in ribbon order; -1 leaves that line to the user.
    struct BoardPins {
        const char* label;
        int8_t r1, g1, b1, r2, g2, b2;
        int8_t a, b, c, d, e;
        int8_t clk, lat, oe;
        bool (*onThisChip)();   // null = every chip
        bool editable;   // false on a published map: those lines are soldered
    };

    /// Whether this chip is an S3, as the platform names it; likewise for P4 and S31, since inferring the chip from GPIO counts is a guess dressed as a test.
    static bool chipIsS3()  { return platform::isEsp32S3; }
    static bool chipIsP4()  { return platform::isEsp32P4; }
    static bool chipIsS31() { return platform::isEsp32S31; }

    /// The boards this output knows, and the per-chip generic sets, which are editable free pins from gpio-usage.md rather than boards.
    static constexpr BoardPins kBoards[] = {
        // MoonHub75 PCB (Lilygo T7-S3). MOONHUB75/README.md names the upper half R0/G0/B0.
        {"MoonHub75",   1,  5,  6,   7, 13,  9,  16, 48, 47, 21, 38,  18,  8,  4, chipIsS3, false},
        // Adafruit MatrixPortal S3, from the board's own CircuitPython pins.c.
        {"MatrixPortal S3", 42, 41, 40,  38, 39, 37,  45, 36, 48, 35, 21,   2, 47, 14, chipIsS3, false},
        // Waveshare SKU 34422: WLED's array ends LAT,OE,CLK, so reading ...CLK,LAT,OE swaps three.
        {"Waveshare RGB Matrix", 4,  5,  6,   7, 15, 16,  18,  8,  3, 42,  9,  41, 40,  2, chipIsS3, false},
        // Generic sets: the first fourteen of each chip's free GPIOs, in ribbon order.
        {"S3 generic",  4,  5,  6,   7,  8,  9,  10, 11, 12, 13, 14,  15, 16, 17, chipIsS3, true},
        // The P4's and the S31's free sets are board-specific, so they ship unset rather than invented: the P4-NANO's 39-42 are the TF slot's on the WIFI6-DEV-KIT, off its header.
        {"P4 generic", -1, -1, -1,  -1, -1, -1,  -1, -1, -1, -1, -1,  -1, -1, -1, chipIsP4, true},
        {"S31 generic", -1, -1, -1,  -1, -1, -1,  -1, -1, -1, -1, -1,  -1, -1, -1, chipIsS31, true},
        // Waveshare ESP32-P4-NANO: the first fourteen of its free GPIOs (gpio-usage.md), in ribbon order.
        {"Waveshare P4-NANO", 20, 21, 22,  23, 24, 25,  26, 27, 32, 33, 39,  40, 41, 42, chipIsP4, true},
        // Custom keeps whatever is in the fields: the escape hatch for a hand-wired panel.
        {"Custom",     -1, -1, -1,  -1, -1, -1,  -1, -1, -1, -1, -1,  -1, -1, -1, nullptr, true},
    };
    static constexpr uint8_t kBoardCount = sizeof(kBoards) / sizeof(kBoards[0]);

    /// Offer the boards that make sense on this chip: a P4-generic row on an S3 would be fourteen pins that chip lacks.
    void buildBoardOptions() {
        uint8_t& boardSel = owner_->boardSel;
        const char* current = (boardSel < boardOptionCount_) ? boardOptions_[boardSel] : nullptr;
        boardOptionCount_ = 0;
        for (uint8_t i = 0; i < kBoardCount; i++) {
            // A host offers every row; silicon filters to its own chip's.
            constexpr bool anyKnownChip =
                platform::isEsp32S3 || platform::isEsp32P4 || platform::isEsp32S31;
            if constexpr (anyKnownChip) {
                if (kBoards[i].onThisChip && !kBoards[i].onThisChip()) continue;
            }
            boardOptions_[boardOptionCount_] = kBoards[i].label;
            boardIndex_[boardOptionCount_] = i;
            boardOptionCount_++;
        }
        // Re-point by LABEL, so a filtered list keeps the picked board while it is offered, and falls to the first row when it is not.
        boardSel = offeredIndexOf(current);
    }

    /// The offered row carrying `label`, or the first row when none does.
    uint8_t offeredIndexOf(const char* label) const {
        if (!label) return 0;
        for (uint8_t k = 0; k < boardOptionCount_; k++)
            if (std::strcmp(boardOptions_[k], label) == 0) return k;
        return 0;
    }

    // One HUB75 line as wired: the GPIO and the ribbon name it carries.
    struct Line { int8_t gpio; const char* role; };
    static constexpr uint8_t kLineCount = 14;
    static constexpr uint8_t kFirstAddrLine = 6;   ///< a, the first of the five address lines in ribbon order
    static constexpr uint8_t kAddrLines = 5;       ///< a to e

    /// The set lines in ribbon order: the one home for which GPIOs this output holds, bounded to `addrBits` address lines.
    uint8_t lines(Line* out, uint8_t addrBits = kAddrLines) const {
        const Hub75Settings& settings = *owner_;
        const Line all[kLineCount] = {
            {settings.r1, "r1"}, {settings.g1, "g1"}, {settings.b1, "b1"},
            {settings.r2, "r2"}, {settings.g2, "g2"}, {settings.b2, "b2"},
            {settings.addrA, "a"}, {settings.addrB, "b"}, {settings.addrC, "c"}, {settings.addrD, "d"},
            {settings.addrE, "e"},
            {settings.clk, "clk"}, {settings.lat, "lat"}, {settings.oe, "oe"}};
        uint8_t n = 0;
        for (uint8_t i = 0; i < kLineCount; i++) {
            const bool unusedAddr = i >= kFirstAddrLine + addrBits && i < kFirstAddrLine + kAddrLines;
            if (unusedAddr) continue;
            if (all[i].gpio >= 0) out[n++] = all[i];
        }
        return n;
    }

    /// Are the pin controls the user's to edit, for the selected board?
    bool pinsEditable() const {
        const uint8_t boardSel = owner_->boardSel;
        if (boardSel >= boardOptionCount_) return true;   // no board resolved: show every pin
        return kBoards[boardIndex_[boardSel]].editable;
    }

    /// The first driven line on a pin the chip refuses, with its role and why, or -1 when all are usable.
    int8_t unusableLine(const char*& role, const char*& why, uint8_t addrBits) const {
        Line wired[kLineCount];
        for (uint8_t i = 0, count = lines(wired, addrBits); i < count; i++) {
            const uint8_t gpio = static_cast<uint8_t>(wired[i].gpio);
            const char* refusal = platform::gpioRefusal(gpio);
            // Every line is driven, so an input-only pad is as unusable as a reserved one.
            if (!refusal && !platform::gpioCapability(gpio).outputCapable)
                refusal = "is an input-only pin on this chip";
            if (!refusal) continue;
            role = wired[i].role;
            why = refusal;
            return wired[i].gpio;
        }
        return -1;
    }

    /// Write the chosen board's map into the pin controls; Custom leaves the pins as they are, so switching to it keeps an edit.
    void applyBoard() {
        Hub75Settings& settings = *owner_;
        if (settings.boardSel >= boardOptionCount_) return;
        const BoardPins& b = kBoards[boardIndex_[settings.boardSel]];
        if (std::strcmp(b.label, "Custom") == 0) return;
        settings.r1 = b.r1; settings.g1 = b.g1; settings.b1 = b.b1;
        settings.r2 = b.r2; settings.g2 = b.g2; settings.b2 = b.b2;
        settings.addrA = b.a; settings.addrB = b.b; settings.addrC = b.c;
        settings.addrD = b.d; settings.addrE = b.e;
        settings.clk = b.clk; settings.lat = b.lat; settings.oe = b.oe;
    }

    const char* boardOptions_[kBoardCount] = {};
    uint8_t boardIndex_[kBoardCount] = {};
    uint8_t boardOptionCount_ = 0;
    bool prefilled_ = false;   // the board map is written once, at the first card

    /// Whether the selected backend repeats planes, which gives `minRefresh` its meaning: LCD_CAM does, Parlio cannot.
    bool repeatsPlanes() const { return owner_->selectedBackend() == platform::Hub75Backend::LcdCam; }

    /// The transition bit `minRefresh` picks at each depth the fit walked, from the asked one down to the one that fit, four bits each: the fit starts from these picks, so the same picks fit to the same drive. 0 while none is open.
    uint32_t pickedTransitions() const {
        uint32_t picks = 0;
        Hub75Geometry g = askedGeo_;
        for (; askedGeo_.valid() && g.bitDepth >= 2 && g.bitDepth >= geo_.bitDepth; g.bitDepth--)
            picks = (picks << 4) | hub75TransitionFor(g, repeatsPlanes() ? kHub75PclkHz : 0, owner_->minRefresh);
        return picks;
    }

    /// Convert a Pin control's value to the platform seam's pin type; -1 for unset becomes 0xFFFF, since a P4 GPIO number can exceed int8_t's range.
    static uint16_t toPin(int8_t p) {
        return p < 0 ? 0xFFFF : static_cast<uint16_t>(p);
    }

    platform::Hub75Handle hub_{};
    Hub75Geometry geo_{};
    Hub75Geometry askedGeo_{};   ///< the wall at the asked depth, which the dial's pick reads
    uint32_t openedPicks_ = 0;   ///< the dial's picks the bus opened with
    size_t dmaBytes_ = 0;                          ///< the open frame's bytes, 0 while closed
    static constexpr uint16_t kFlickerHz = 100;   ///< the refresh under which an LED's PWM reads as flicker to the eye
    static constexpr uint32_t kNoRefresh = UINT32_MAX;
    uint32_t lastRefresh_ = kNoRefresh;  // none measured, so the first real 0 still publishes
    char status_[256] = {};
    char warning_[kHub75MessageMax] = {};        ///< stepped-down depth and/or walk warning, empty when healthy
    char refreshStr_[16] = {};
};

} // namespace mm
