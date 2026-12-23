#pragma once

#include <cstddef>   // size_t
#include <cstdint>

namespace mm {

/// The HUB75 bus contract between the light driver and a port: which bit of the bus word carries each panel line, and the geometry that sizes one frame.
///
/// @technical
///
/// ## The bus word
///
/// Address, latch and OE share the color bits' word, since the panel wants them at once; `Hub75Layout` names each line's bit. OE is active low and a peripheral idles its lines low, so the OE bit means lit and the platform inverts the pin.
///
/// ## Hold words
///
/// The examples below use the default blanking settings. With both intervals at zero, only the latch word stays dark at full window.
///
/// A windowed plane p lights `2^p × (pass - 1) / 2^(t-1)` words of its row's pass, rounded, where t is the transition bit (@xref{repeated-planes|Technical → Repeated planes}; `bitDepth` for the plain drive). A narrow row's lowest plane, `(row - 1) / 2^(t-1)` words, rounds to zero.
///
/// The encoder leads each (plane, row) group with hold words to prevent that: clocks with color 0, addressed to the latched row and lit inside the window like any word, which the row's own words shift out before the latch.
///
/// A row of `2^(t-2)` words or fewer stretches to a pass of `2^(t-1) + 1` words, where the lowest plane lights exactly one word and every windowed plane doubles exactly. A wider row takes none and keeps the rounding: at 6 bits a 17-word row lights 1, 1, 2, 4, 8, 16 words and a 64-word row 2, 4, 8, 16, 32, 63. At t = 1 no plane is windowed and no hold words are needed.
///
/// The stretch is a function of the row width and t, so the frame size holds still when the brightness changes. It costs refresh on a narrow row, since every plane's pass grows: at 6 bits a row of 16 words clocks 33, and at 8 bits a row of 64 clocks 129.
///
/// ## Repeated planes
///
/// Binary code modulation: planes below the transition bit t keep the windowed weights of 2^p relative to 2^(t-1), and every plane p from t up is stored once with a full window and shown `2^(p-t+1)` times in a row, so a bright wall gets a high duty from one stored copy per plane. `transitionBit` 0 means t = `bitDepth`: no plane repeats and the frame is the plain windowed drive.
///
/// The window of a group lights the data latched before it, so a repeated plane's row 0 follows plane p - 1's last row on its first pass and its own last row on the later ones. Both windows are full, since plane t - 1's window is already the full one (2^(t-1) / 2^(t-1)), so one stored row 0 serves every pass and no lead-in group is needed. `hub75ForEachRun` gives the wire order.

/// Maximum number of dark clocks on either side of the latch.
inline constexpr uint8_t kHub75BlankMax = 16;

/// Which bus bit each HUB75 line occupies in @xref{the-bus-word|the 16-bit bus word} per slot; the platform layer maps bit to GPIO. The encoder reads these as compile-time constants, and a port's pin order follows them.
struct Hub75Layout {
    /// Color bits for the upper half-panel.
    uint8_t r1 = 0, g1 = 1, b1 = 2;
    /// Color bits for the lower half-panel.
    uint8_t r2 = 3, g2 = 4, b2 = 5;
    /// Row address bits; a 1/8 panel uses only a, b and c.
    uint8_t a = 8, b = 9, c = 10, d = 11, e = 12;
    /// Latch: moves the shift register to the output drivers.
    uint8_t lat = 13;
    /// Output enable, SET where the panel is lit: the platform inverts the pin for the panel's active-low OE.
    uint8_t oe = 14;
};

/// The deepest `bitDepth` the encoder takes. A backend may take fewer, see `hub75MaxBitDepth` in platform_leds.h.
constexpr uint8_t kHub75EncodeMaxBitDepth = 8;

/// The deepest `bitDepth` Parlio takes, which cannot repeat planes: the lit-window weights cost top brightness, and plane 0 of a 64-column row lights 2 words at 6 bits, half that at 7. LCD_CAM repeats planes and takes `kHub75EncodeMaxBitDepth`.
constexpr uint8_t kHub75ParlioMaxBitDepth = 6;

/// The shift clock of the ESP32 bus backends, the one home of the refresh math: an exact divide of the peripheral's bus resolution, since the component silently rounds an inexact rate into a wrong waveform.
constexpr uint32_t kHub75PclkHz = 20'000'000;

/// Bytes one DMA descriptor node holds at most: 4095 is the engine's limit, kept a multiple of the bus word and of the channel's alignment.
constexpr size_t kHub75NodeMaxBytes = 4092;

/// The coarsest buffer alignment the chain is priced with, the P4's cache line: a platform chunks at its channel's own alignment, which is never coarser, so the price never undercounts.
constexpr size_t kHub75NodeAlign = 64;

/// Hold words for a row of `rowWords` shift words with transition bit `t` (the windowed planes, `bitDepth` for the plain drive), the one home of the formula (@xref{hold-words|Technical → Hold words}): 0 for an empty row, t = 1, and a wide row.
inline size_t hub75HoldWords(size_t rowWords, uint8_t t) {
    if (rowWords == 0 || t < 2 || t > kHub75EncodeMaxBitDepth) return 0;
    // The lowest plane's window rounds to zero up to 2^(t-2) row words; above that the rounding stands.
    if (rowWords > (static_cast<size_t>(1) << (t - 2))) return 0;
    const size_t pass = (static_cast<size_t>(1) << (t - 1)) + 1;
    return pass - rowWords;
}

/// HUB75 row-address lines used for a supported scan denominator.
constexpr uint8_t hub75AddressBits(uint8_t scanRate) {
    return scanRate > 16 ? 5 : scanRate > 8 ? 4 : scanRate > 4 ? 3 : 2;
}

/// The geometry one encode needs. `scanRate` is the panel's own and is NOT derivable from the height. Two panels of identical dimensions can scan differently, which is why it is a control rather than a calculation.
struct Hub75Geometry {
    /// Bytes on the wire per pixel clock: one 16-bit bus word, sixteen rather than eight since the control lines live at bits 8-14.
    static constexpr size_t kBytesPerSlot = 2;
    /// The largest frame, RGB or encoded, a geometry may need: what a 32-bit size_t holds.
    static constexpr uint64_t kMaxFrameBytes = 0xFFFFFFFFu;

    /// Panel width in pixels.
    uint16_t width = 64;
    /// Panel height in pixels.
    uint16_t height = 64;
    /// The panel's own scan rate, meaning 1/N, up to 32 for the encoder's five address lines; the ESP32 port takes 4, 8, 16 or 32.
    uint8_t  scanRate = 16;
    /// Bit planes per frame, 2 to `kHub75EncodeMaxBitDepth`. Every plane costs a full scan pass.
    uint8_t  bitDepth = 4;
    /// The transition bit t, 1 to `bitDepth`: planes below it are windowed, planes from it up are stored once and shown 2^(p-t+1) times (@xref{repeated-planes|Technical → Repeated planes}); 0 means `bitDepth`.
    uint8_t  transitionBit = 0;
    /// How long each plane is lit, 0 to 255 of its full window: the global brightness, as time.
    uint8_t  brightness = 255;
    /// Columns per physical panel on the wire, or zero for one lane-wide panel.
    uint16_t panelCols = 0;
    /// Whether RGB uses lane-wide rows. Otherwise it contains one complete raster per panel.
    bool laneRaster = false;

    /// Extra dark pixel clocks before the latch word.
    uint8_t blankBefore = 0;
    /// Extra dark pixel clocks after the latch word.
    uint8_t blankAfter = 0;

    /// The effective transition bit: `transitionBit`, or `bitDepth` when it is 0.
    uint8_t transition() const { return transitionBit ? transitionBit : bitDepth; }

    /// Address steps one plane walks: the panel's scanRate, so a 1/16 panel steps 16 addresses whatever its height.
    uint16_t scanRows() const { return scanRate; }

    /// Rows driven per address step: four on a 64-row 1/16 panel, since encoding only the first pair leaves three quarters dark.
    uint16_t rowsPerScan() const { return scanRate ? height / scanRate : 0; }

    /// Whether `panelCols` divides `width` cleanly (or is 0 for a single lane-wide raster).
    bool panelColsValid() const { return panelCols == 0 || (panelCols <= width && width % panelCols == 0); }

    /// Whether the RGB and encoded frames both fit a 32-bit size_t.
    bool fitsFrameLimit() const {
        const uint64_t rgbBytes = static_cast<uint64_t>(width) * height * 3;
        const uint64_t encodedBytes = static_cast<uint64_t>(bitDepth) * scanRows() * (static_cast<uint64_t>(rowWords()) + holdWords()) * kBytesPerSlot;
        return rgbBytes <= kMaxFrameBytes && encodedBytes <= kMaxFrameBytes;
    }

    /// Whether the scan divides the height into whole row pairs: the encoder has five address lines, so 32 steps at most, above that rows alias.
    bool scanValid() const { return scanRate != 0 && scanRate <= 32 && height % scanRate == 0 && rowsPerScan() % 2 == 0; }

    /// Is this geometry encodable? Each step drives an upper and a lower row together, so an odd count leaves one unpaired.
    bool valid() const {
        if (blankBefore > kHub75BlankMax || blankAfter > kHub75BlankMax) return false;
        if (width == 0 || height == 0 || !panelColsValid()) return false;
        // The encoder's ceiling: above it the plane shift in hub75Encode goes negative and the cast wraps. A port limits the depth it takes below that, the ESP32 port at `kHub75ParlioMaxBitDepth`.
        if (bitDepth < 2 || bitDepth > kHub75EncodeMaxBitDepth) return false;
        if (!scanValid() || transitionBit > bitDepth) return false;
        return fitsFrameLimit();
    }

    /// Shift words one (plane, row) group clocks into the panel: the width times the color passes per address step.
    size_t rowWords() const {
        return static_cast<size_t>(width) * (rowsPerScan() / 2);
    }

    /// Hold words the encoder leads each group with, so a narrow row's lowest plane lights a whole word (Hub75Encode.h): a function of the row width and the depth, 0 for an empty row, see @xref{hold-words|Technical → Hold words}.
    size_t holdWords() const { return hub75HoldWords(rowWords(), transition()); }

    /// Words one (plane, row) group holds on the wire: the shift words plus the hold words. A wide row needs no hold words, so the pass is the row.
    size_t passWords() const { return rowWords() + holdWords(); }

    /// Leave the latch and both blanking intervals dark, even on a short or stretched pass.
    size_t maxLitWords() const {
        const size_t pass = passWords();
        const size_t dark = 1u + blankBefore + blankAfter;
        return pass > dark ? pass - dark : 0;
    }

    /// Words lit in plane `plane`'s window: planes below t weigh 2^p against 2^(t-1), planes from t up the full window. The numerator is 64-bit: 32 bits overflow above ~131,000 row words at 8 bits.
    uint32_t windowWords(uint8_t plane) const {
        const uint8_t t = transition();
        const uint32_t span = 255u << (t - 1);
        const uint64_t weight = static_cast<uint64_t>(1) << (plane < t ? plane : t - 1);
        // Scale all weights together. Clipping only the longest pulses can make gray 32 dimmer than 31.
        return static_cast<uint32_t>((maxLitWords() * weight * brightness + span / 2) / span);
    }

    /// Times one scan row is clocked per frame on the wire: the t windowed planes once, and plane p from t up `2^(p-t+1)` times, which sums to `t + 2^(bitDepth-t+1) - 2`.
    size_t passesPerRow() const { return static_cast<size_t>(transition()) + (static_cast<size_t>(2) << (bitDepth - transition())) - 2; }

    /// Clocks one address period puts on the wire, repeated planes included: the period the lit clocks share.
    uint64_t addressClocks() const { return static_cast<uint64_t>(passesPerRow()) * passWords(); }

    /// Bytes one displayed frame puts on the wire, repeats included: the refresh math's frame, against `frameBytes()` that the encoder stores.
    size_t wireBytes() const { return passesPerRow() * scanRows() * passWords() * kBytesPerSlot; }

    /// Refresh in Hz this geometry reaches at shift clock `pclkHz`: one bus word per clock, so the clock over the words one displayed frame clocks, repeats included; 0 for an empty frame.
    uint32_t refreshHz(uint32_t pclkHz) const {
        const uint64_t words = addressClocks() * scanRows();
        return words ? static_cast<uint32_t>(pclkHz / words) : 0;
    }

    /// Lit clocks for full white on one address, counting the repeated planes on the wire.
    uint64_t litClocks(uint8_t level) const {
        Hub75Geometry g = *this;
        g.brightness = level;
        const uint8_t t = transition();
        uint64_t lit = 0;
        for (uint8_t p = 0; p < bitDepth; p++) lit += static_cast<uint64_t>(g.windowWords(p)) * (p < t ? 1u : 1u << (p - t + 1));
        return lit;
    }

    /// Full-brightness duty in percent, rounded: the lit clocks over the address period.
    uint8_t dutyPercent() const {
        const uint64_t clocks = addressClocks();
        return clocks ? static_cast<uint8_t>((litClocks(255) * 100 + clocks / 2) / clocks) : 0;
    }

    /// Slots one encoded frame occupies, each plane stored once since storing plane p 2^p times costs 258,048 bytes at 6 bits on a 64x64 panel against 24,576; each group is `passWords()` wide, hold words included.
    size_t frameSlots() const {
        return static_cast<size_t>(bitDepth) * scanRows() * passWords();
    }

    /// Bytes one encoded frame occupies: the one home for the size, which the platform asks for rather than recomputing.
    size_t frameBytes() const { return frameSlots() * kBytesPerSlot; }
};

/// The wire order of one displayed frame as byte runs into the encoded frame: `run(byteOffset, byteLength)` per call. Planes 0 to t - 1 are one run, then plane p from t up one run per repetition, `2^(p-t+1)` times; t = `bitDepth` is one run.
template <typename F>
void hub75ForEachRun(const Hub75Geometry& g, F&& run) {
    const size_t planeBytes = static_cast<size_t>(g.scanRows()) * g.passWords() * Hub75Geometry::kBytesPerSlot;
    const uint8_t t = g.transition();
    run(static_cast<size_t>(0), planeBytes * t);
    for (uint8_t p = t; p < g.bitDepth; p++)
        for (size_t k = 0, reps = static_cast<size_t>(1) << (p - t + 1); k < reps; k++) run(p * planeBytes, planeBytes);
}

/// The range of the minimum refresh in Hz. Its top is the dial's rest position: the fastest drive.
constexpr uint16_t kHub75MinRefreshMin = 60, kHub75MinRefreshMax = 2000;

/// The lowest t whose refresh at `pclkHz` meets `minRefreshHz`, the brightest drive fast enough; the fastest t when none is and at the top; plain at `pclkHz` 0.
inline uint8_t hub75TransitionFor(Hub75Geometry g, uint32_t pclkHz, uint16_t minRefreshHz) {
    if (pclkHz == 0) return g.bitDepth;
    uint8_t fastest = g.bitDepth;
    uint32_t fastestHz = 0;
    for (uint8_t t = g.bitDepth; t >= 1; t--) {   // from plain down, so a tie keeps the higher t
        g.transitionBit = t;
        const uint32_t hz = g.refreshHz(pclkHz);
        if (hz > fastestHz) { fastest = t; fastestHz = hz; }
    }
    if (minRefreshHz >= kHub75MinRefreshMax) return fastest;
    for (uint8_t t = 1; t < g.bitDepth; t++) {
        g.transitionBit = t;
        if (g.refreshHz(pclkHz) >= minRefreshHz) return t;
    }
    return fastest;
}

/// How a frame splits over a circular DMA chain: every chunk is one descriptor node, `chunk` bytes each and the last one the remainder.
struct Hub75Chunks {
    size_t chunk = 0;   ///< bytes per node, `nodeMax` rounded down to `align`
    size_t count = 0;   ///< nodes the frame needs, the last one possibly shorter
};

/// The chunking of `bytes` into nodes of at most `nodeMax` bytes whose size is a multiple of `align` (a power of two, at least the 2-byte bus word), so no chunk ends inside a word; zero chunk and count when `nodeMax` cannot hold one aligned unit.
inline Hub75Chunks hub75Chunks(size_t bytes, size_t nodeMax, size_t align) {
    if (align < 2) align = 2;
    Hub75Chunks c;
    c.chunk = nodeMax / align * align;
    if (c.chunk == 0) return c;
    c.count = (bytes + c.chunk - 1) / c.chunk;
    return c;
}

/// Descriptor nodes one lap of the displayed frame needs: every run of `hub75ForEachRun` cut into nodes at `align`.
inline size_t hub75ChainNodes(const Hub75Geometry& g, size_t align) {
    size_t nodes = 0;
    hub75ForEachRun(g, [&](size_t, size_t bytes) { nodes += hub75Chunks(bytes, kHub75NodeMaxBytes, align).count; });
    return nodes;
}

/// The shortest time between two end-of-chain interrupts, in µs, which keeps a small panel's fast lap to a few thousand interrupts a second.
constexpr uint32_t kHub75MinEofUs = 500;

/// Laps of the frame one chain holds at `pclkHz`, so its one end-of-chain interrupt comes at most every `kHub75MinEofUs`: 1 for a frame whose own lap takes that long, and at `pclkHz` 0.
inline uint32_t hub75LapsPerEof(const Hub75Geometry& g, uint32_t pclkHz) {
    const uint64_t lapsPerSecond = g.refreshHz(pclkHz);
    const uint64_t laps = (lapsPerSecond * kHub75MinEofUs + 999'999) / 1'000'000;
    return laps > 1 ? static_cast<uint32_t>(laps) : 1;
}

/// Every node of a chain of `laps` laps: `node(offset, length, final)`, each lap's last node reading on to `mountBytes` and `final` the one linking back to the head.
template <typename F>
void hub75ForEachNode(const Hub75Geometry& g, size_t align, size_t mountBytes, uint32_t laps, F&& node) {
    const size_t perLap = hub75ChainNodes(g, align);
    for (uint32_t lap = 0; lap < laps; lap++) {
        size_t n = 0;
        hub75ForEachRun(g, [&](size_t offset, size_t bytes) {
            const Hub75Chunks cut = hub75Chunks(bytes, kHub75NodeMaxBytes, align);
            for (size_t k = 0; k < cut.count; k++, n++) {
                const size_t start = offset + k * cut.chunk;
                const bool lapEnd = n == perLap - 1;
                const size_t left = bytes - k * cut.chunk;
                node(start, lapEnd ? mountBytes - start : (left < cut.chunk ? left : cut.chunk), lapEnd && lap == laps - 1);
            }
        });
    }
}

/// The depth and transition bit a drive runs at.
struct Hub75Drive {
    uint8_t bitDepth = 0;       ///< bit planes, 0 when nothing fits
    uint8_t transitionBit = 0;  ///< the transition bit t, 1 to `bitDepth`
};

/// The deepest drive whose frame and chain descriptors (`nodeBytes` each) fit `budget`, 0 depth when none does: each depth raises t from its refresh pick until the nodes fit; `pclkHz` 0 and `nodeBytes` 0 price a plain backend.
inline Hub75Drive hub75DriveFitting(Hub75Geometry g, size_t budget, size_t nodeBytes, uint32_t pclkHz, uint16_t minRefreshHz) {
    for (; g.bitDepth >= 2; g.bitDepth--)
        for (g.transitionBit = hub75TransitionFor(g, pclkHz, minRefreshHz); g.transitionBit <= g.bitDepth; g.transitionBit++)
            if (g.frameBytes() + hub75ChainNodes(g, kHub75NodeAlign) * hub75LapsPerEof(g, pclkHz) * nodeBytes <= budget) return {g.bitDepth, g.transitionBit};
    return {};
}

}  // namespace mm
