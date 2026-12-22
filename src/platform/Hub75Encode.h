#pragma once

#include "platform/Hub75Bus.h"   // Hub75Layout, Hub75Geometry: the bus contract the encode builds
#include "platform/noinline.h"   // MM_NOINLINE: one scan step stays a call

#include <cstddef>   // size_t
#include <cstdint>

namespace mm {

/// HUB75 encode: the frame the driver hands a port, as bit planes of 16-bit bus words, one word per pixel clock (a slot). A pure data transform on the bus contract (platform/Hub75Bus.h); the HUB75 counterpart of light/drivers/ParallelSlots.h.
///
/// It lives in platform/ beside the bus contract it builds (Hub75Bus.h), since the platform layer sits below light/, which calls down into it (docs/explanation/architecture/mooncore.md#platform-abstraction). Its callers are Hub75BusOutput::show in light/ and the Pi 5 PIO engine's encodeLane (platform/rpi/hub75_pio_engine.cpp).
///
/// @attribution mrcodetastic, hzeller, ESPHome
///
/// @technical
///
/// ## The wire layout
///
/// One encoded frame, outermost first:
///
///   for each bit plane p (0 = least significant)
///     for each scan row r
///       hold words, then one word per column x -> one bus word: the six color bits for
///                                     (x, r) and (x, r + rows), addressed to
///                                     the row in the latch; the last column's
///                                     word also latches row r, dark
///
/// Every word on the bus is a clock, so the latch rides the last column's word: a word of its own would shift one pixel more than the panel holds. The hold words lead the row's words only where the row is narrow (Hub75Bus.h, Hold words); a wider row's group is its columns exactly.
///
/// ## The address lags the data by one row
///
/// A panel lights where output-enable, the addressed row and the latched row meet, and the latch holds the row last strobed. So row r's words name row r - 1, the latch word moves the address to r in the dark, and row 0's words name the last row.
///
/// The lit window follows the data in the latch: row 0's words light the last row of the plane before, so a windowed plane's row 0 takes that plane's window, and plane 0's take the top plane's, where the buffer wraps. A repeated plane's row 0 takes its own window, which equals the predecessor's (Hub75Bus.h, Repeated planes).
///
/// ## Brightness is time
///
/// A panel's chips only switch a column on or off, so plane p lights 2^p as long as plane 0 and brightness shortens every window: plane p lights `2^p × brightness × maxLitWords() / (255 × 2^(t-1))` words, rounded, t being the transition bit (`bitDepth` when none repeats); planes from t up light the full window, shown 2^(p-t+1) times.
///
/// Without extra blanking, hold words make the full-brightness weights exact on a stretched pass (Hub75Bus.h, Hold words).
///
/// Each plane uses the same available span, starting blankAfter clocks into the pass and ending blankBefore clocks before LAT. The window spans the whole chain, including hold words, so refresh stays fixed.
///
/// Without extra blanking, the lowest plane rounds to zero below brightness `255 × 2^(bitDepth-2) / (pass - 1)`: a quarter for a 64-word row at 6 bits and a 256-word row at 8 bits (below 64 the picture is 7-bit), half for a stretched row, where the lowest plane is one word at full brightness.

namespace detail {

/// Per-row control word masks and shift state passed into `encodePanelRow`.
struct RowWords {
    uint16_t lit;       ///< address and OE bits while lit
    uint16_t dark;      ///< address bits while dark
    uint16_t latch;     ///< address and latch bits for the last column
    size_t pass;        ///< total words in this scan pass
    size_t litStart;    ///< first eligible word after LAT
    size_t litEnd;      ///< exclusive end of the lit window
    uint8_t shift;      ///< bit shift for the current plane

    /// The same OE window spans leading hold words and pixel data.
    uint16_t outputAt(size_t i) const {
        return i >= litStart && i < litEnd ? lit : dark;
    }
};

/// Pack one panel's `cols` upper/lower pixels into little-endian 16-bit bus words starting at pass index `base`; the output past them.
inline uint8_t* encodePanelRow(const uint8_t* upRow, const uint8_t* loRow, uint16_t cols, size_t base,
                               const RowWords rw, uint8_t* out) {
    constexpr Hub75Layout lay{};
    // `rw` by value and the position as the return: no store through `out` can alias them, so the per-pixel loop keeps both in registers.
    for (uint16_t cx = 0; cx < cols; cx++) {
        const uint8_t* up = upRow + static_cast<size_t>(cx) * 3;
        const uint8_t* lo = loRow + static_cast<size_t>(cx) * 3;
        uint16_t word = 0;
        if ((up[0] >> rw.shift) & 1) word |= static_cast<uint16_t>(1u << lay.r1);
        if ((up[1] >> rw.shift) & 1) word |= static_cast<uint16_t>(1u << lay.g1);
        if ((up[2] >> rw.shift) & 1) word |= static_cast<uint16_t>(1u << lay.b1);
        if ((lo[0] >> rw.shift) & 1) word |= static_cast<uint16_t>(1u << lay.r2);
        if ((lo[1] >> rw.shift) & 1) word |= static_cast<uint16_t>(1u << lay.g2);
        if ((lo[2] >> rw.shift) & 1) word |= static_cast<uint16_t>(1u << lay.b2);
        // The last word latches; OE is active only inside the window. The index counts from the pass start, hold words first, so the window spans both.
        const size_t i = base + cx;
        word |= (i == rw.pass - 1) ? rw.latch : rw.outputAt(i);
        // Little-endian, matching how the peripheral latches a 16-bit bus word.
        *out++ = static_cast<uint8_t>(word & 0xFF);
        *out++ = static_cast<uint8_t>((word >> 8) & 0xFF);
    }
    return out;
}

/// Pack one scan step `r` across all color pairs and chained panels.
struct ScanPlan {
    uint16_t pairs;       ///< color passes per address step
    uint16_t pairSpan;    ///< vertical offset between paired upper and lower rows
    uint16_t panelCols;   ///< columns per panel on the wire
    uint16_t panels;      ///< chained panels on this lane
    uint8_t scanRate;     ///< panel scan rate
    size_t holdWords;     ///< leading hold words per pass
    size_t rowBytes;      ///< byte stride between the input rows of one panel
    size_t panelStride;   ///< byte stride between the starts of consecutive panels
};

/// Emit all shift words for scan row `r`, keeping each chained panel's row pairs contiguous on the wire; the output past them.
MM_NOINLINE inline uint8_t* encodeScanStep(const uint8_t* rgb, uint16_t r, const ScanPlan& plan, const RowWords rw, uint8_t* out) {
    // Out of line: inlined into the frame loop, its vector temporaries spill a frame over 512 bytes into the encode task's stack; a call per scan row costs nothing beside a row's pixels.
    const size_t panelWords = static_cast<size_t>(plan.pairs) * plan.panelCols;
    for (uint16_t p = 0; p < plan.panels; p++) {
        const uint8_t* panelRgb = rgb + static_cast<size_t>(p) * plan.panelStride;
        const size_t panelBase = plan.holdWords + static_cast<size_t>(p) * panelWords;
        for (uint16_t pair = 0; pair < plan.pairs; pair++) {
            // Pair `pair` of step `r` is row `r + pair * scanRate`, paired half a panel below.
            const uint16_t upRow = static_cast<uint16_t>(r + pair * plan.scanRate);
            const size_t upOff = static_cast<size_t>(upRow) * plan.rowBytes;
            const size_t loOff = static_cast<size_t>(upRow + plan.pairSpan) * plan.rowBytes;
            const size_t base = panelBase + static_cast<size_t>(pair) * plan.panelCols;
            out = encodePanelRow(panelRgb + upOff, panelRgb + loOff, plan.panelCols, base, rw, out);
        }
    }
    return out;
}

/// Emit `holdWords` dark/lit leading words addressed to the latched row; the output past them.
inline uint8_t* emitHoldWords(size_t holdWords, const RowWords& rw, uint8_t* out) {
    for (size_t i = 0; i < holdWords; i++) {
        const uint16_t word = rw.outputAt(i);
        // Little-endian, matching how the peripheral latches a 16-bit bus word.
        *out++ = static_cast<uint8_t>(word & 0xFF);
        *out++ = static_cast<uint8_t>((word >> 8) & 0xFF);
    }
    return out;
}

/// Build the row address bitmask for scan row `row` across `addrBits` address lines.
inline uint16_t hub75AddrMask(uint16_t row, uint8_t addrBits) {
    constexpr Hub75Layout lay{};
    constexpr uint8_t addr[5] = {lay.a, lay.b, lay.c, lay.d, lay.e};
    uint16_t m = 0;
    for (uint8_t bit = 0; bit < addrBits; bit++)
        if ((row >> bit) & 1) m |= static_cast<uint16_t>(1u << addr[bit]);
    return m;
}

/// Compute the shift-register scan plan for `geo`, supporting both panel-by-panel and lane-wide RGB rasters.
inline ScanPlan makeScanPlan(const Hub75Geometry& geo, size_t holdWords) {
    const uint16_t pairs = geo.rowsPerScan() / 2;
    // For one pair, a lane-wide raster already has the desired shift order.
    const uint16_t panelCols = geo.panelCols && !(geo.laneRaster && pairs == 1) ? geo.panelCols : geo.width;
    const size_t panelRowBytes = static_cast<size_t>(panelCols) * 3;
    const size_t rowBytes = geo.laneRaster ? static_cast<size_t>(geo.width) * 3 : panelRowBytes;
    const size_t panelStride = geo.laneRaster ? panelRowBytes : rowBytes * geo.height;
    return ScanPlan{
        pairs, static_cast<uint16_t>(geo.height / 2),
        panelCols, static_cast<uint16_t>(geo.width / panelCols), geo.scanRate,
        holdWords, rowBytes, panelStride,
    };
}

/// One body, compiled twice: with `kHold` false the hold words are the constant 0, a wide row's per-word loop. On an S3 the pair ticks 1.2 and 1.4% faster than one body at widths 128 and 32, 1.0% slower at 16, for 816 bytes.
template <bool kHold>
inline size_t hub75EncodeFrame(const uint8_t* rgb, uint8_t* out, const Hub75Geometry& geo) {
    // The default layout, a compile-time constant: every bit position below folds into an immediate.
    constexpr Hub75Layout lay{};
    const uint16_t rows = geo.scanRows();
    const size_t holdWords = kHold ? geo.holdWords() : 0;
    const ScanPlan plan = makeScanPlan(geo, holdWords);
    // Only the first `addrBits` are read, so a 1/4 panel uses A-B and a 1/8 panel leaves D and E unread.
    const uint8_t addrBits = hub75AddressBits(geo.scanRate);
    const size_t passWords = geo.rowWords() + holdWords;
    const size_t litStart = geo.blankAfter;
    const uint8_t t = geo.transition();

    uint8_t* o = out;
    for (uint8_t plane = 0; plane < geo.bitDepth; plane++) {
        // Depth < 8 keeps the HIGH bits: dropping those would dim every bright pixel.
        const uint8_t shift = static_cast<uint8_t>(8 - geo.bitDepth + plane);
        const uint32_t planeWindow = geo.windowWords(plane);
        for (uint16_t r = 0; r < rows; r++) {
            // The row in the LATCH while these words clock in: the previous one, and for row 0 the last row of the previous plane or frame.
            const uint16_t latched = static_cast<uint16_t>((r + rows - 1) % rows);
            // Lit words name the latched row; the latch word strobes row r and moves the address to it, in the dark.
            const uint16_t darkWord = hub75AddrMask(latched, addrBits);
            const uint16_t litWord = static_cast<uint16_t>(darkWord | (1u << lay.oe));
            const uint16_t latchWord = static_cast<uint16_t>(hub75AddrMask(r, addrBits) | (1u << lay.lat));
            // The plane whose data the latch holds while these words clock in, the previous one for row 0 of a windowed plane: its window is the one these words light. A repeated plane's row 0 lights its own, the same full window.
            const uint32_t litWords = r == 0 && plane < t ? geo.windowWords(static_cast<uint8_t>((plane + geo.bitDepth - 1) % geo.bitDepth)) : planeWindow;
            // The hold words lead the pass: no data shifts in yet (color 0), the address names the latched row, and OE follows the window like any other word.
            const size_t end = litStart + litWords;
            const RowWords rw{litWord, darkWord, latchWord, passWords, litStart, end, shift};
            if constexpr (kHold) o = emitHoldWords(holdWords, rw, o);
            o = encodeScanStep(rgb, r, plan, rw, o);
        }
    }
    // The frame ends on the last row's latch word, dark, and row 0's data words name that last row: the loop closes with every row lit once.
    return static_cast<size_t>(o - out);
}

}  // namespace detail

/// Encode one RGB frame into @xref{the-wire-layout|bit planes}, @xref{the-address-lags-the-data-by-one-row|the address a row late}, @xref{brightness-is-time|brightness as time}; bytes written, or 0 on a bad geometry: a dark frame beats half a frame.
inline size_t hub75Encode(const uint8_t* rgb, uint8_t* out, const Hub75Geometry& geo) {
    if (!rgb || !out) return 0;
    if (!geo.valid()) return 0;
    return geo.holdWords() ? detail::hub75EncodeFrame<true>(rgb, out, geo)
                           : detail::hub75EncodeFrame<false>(rgb, out, geo);
}

}  // namespace mm
