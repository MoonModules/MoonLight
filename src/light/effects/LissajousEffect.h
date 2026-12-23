#pragma once

#include <cstring>                            // strstr: the frequency controls

#include "core/util/math16.h"                 // sin16, atan16, isqrt, BeatPhase: the curve on fleet time in fixed point
#include "light/effects/LightEffectBase.h"   // frame() once a frame, light() once a light

namespace mm {

/// A comet runs along a Lissajous curve through the picture: a swinging dot on a single light, a sweeping bar on a strip, a snake on a panel, a knot through a cube.
/// @card LissajousEffect.gif
///
/// Three oscillators, one per axis, trace the curve; the figure turns slowly as their phases drift. `length` is the share of the curve lit behind the head, from a dot up to the whole figure, its trail fading and its colors running along the palette.
///
/// @attribution Andrew Tuline
///
/// @technical
///
/// ## A row solves the curve, a light tests its row's chords
///
/// The curve is `x = sin(a·t + φx)`, `y = sin(b·t)`, `z = sin(c·t + φz)`. Each row of the picture's longest axis inverts that axis's oscillator over its cell: an arcsine gives the 2·b stretches of `t` whose point lies in the row, and each lit stretch becomes chords, none longer than a sixteenth of the faster checked oscillator's cycle, so a chord follows the curve where it turns.
///
/// A light takes its row's chords and the slab test (Kay and Kajiya) decides whether one crosses its cell on the other two axes, the youngest giving its brightness and color.
///
/// The chords depend on the row and the frame alone, so `frame()` computes them once a row and a light does no trigonometry. They are frame state, as a shader's uniforms are: each light still reads only its place and the frame, no neighbor, and an axis one light wide matches every value, so one algorithm runs on every layout.
///
/// `prepare()` sizes the table for the picture and the frequencies, so the render path works in memory taken before it. While the table does not fit the picture, as when memory refuses it or the picture changes before the next `prepare()`, each light computes its row's chords itself: slower, the same picture.
///
/// Places are in sixteenths of a light, fewer on an axis over 4,096 lights, so they fit 16 bits. The arithmetic is integer, so devices of every chip draw the same picture.
class LissajousEffect : public LightEffectBase<LissajousEffect> {
public:
    /// Catalog tags: WLED lineage, a shader, SuperSync, and a reference effect.
    const char* tags() const override { return "🐙🖌️🧩⭐"; }

    /// The x oscillator's frequency; with y and z it shapes the figure.
    uint8_t xFrequency = 3;
    /// The y oscillator's frequency.
    uint8_t yFrequency = 2;
    /// The z oscillator's frequency, the knot's depth on a cube.
    uint8_t zFrequency = 1;
    /// How much of the curve is lit behind the head, a dot up to the figure.
    uint8_t length = 128;
    /// How fast the head runs and the figure turns.
    uint8_t speed = 128;

    /// Publish the three frequencies, the lit length and the speed.
    void defineControls() override {
        controls_.addControl("xFrequency", xFrequency, 1, kMaxFrequency);
        controls_.addControl("yFrequency", yFrequency, 1, kMaxFrequency);
        controls_.addControl("zFrequency", zFrequency, 1, kMaxFrequency);
        controls_.addControl("length", length, 0, 255);
        controls_.addControl("speed", speed, 0, 255);
    }

    /// A frequency sets how many chords a row can hold, so it sizes the table again.
    bool affectsPrepare(const char* name) const override { return std::strstr(name, "Frequency") != nullptr; }

    /// Size the chord table for the picture and the frequencies, off the render path.
    void prepare() override {
        const Coord3D e = canvas().extent();
        const int32_t size[3] = {e.x, e.y, e.z};
        const uint8_t freq[3] = {xFrequency, yFrequency, zFrequency};
        Axis axis[3];
        for (int k = 0; k < 3; k++) axis[k] = axisOf(size[k], freq[k], 0);
        const uint8_t solve = longest(size);
        const int32_t rows = axis[solve].scale / axis[solve].unit + 1;
        // Each stretch is one chord, or two where the head cuts it, plus one per sixteenth cycle of the faster checked oscillator over the whole curve.
        const uint32_t cap = static_cast<uint32_t>(rows) * (2u * axis[solve].freq + 3u) + 16u * kMaxFrequency;
        const bool held = rowStart_.resize(static_cast<size_t>(rows) + 1) && chords_.resize(cap);
        rows_ = held ? rows : 0;
        capacity_ = held ? cap : 0;
    }

    /// One oscillator: where its axis's lights lie on it, its frequency and its phase.
    struct Axis {
        int32_t scale;     ///< the axis's last light in units, 0 on an axis one light wide
        int32_t inverse;   ///< 65534 / scale in 20.12, so a row's edge converts to the oscillator by a multiply
        uint16_t phase;    ///< the oscillator's phase this frame
        uint8_t freq;      ///< its frequency, 1 to kMaxFrequency
        uint8_t unit;      ///< units a light: 16, fewer on an axis over 4,096 lights, so a place fits 16 bits
    };

    /// A lit piece of the curve in one row: its ends on the two checked axes, in their units, and their ages behind the head.
    struct Chord {
        uint16_t u0, u1;   ///< the older and the newer end on the first checked axis
        uint16_t v0, v1;   ///< the same on the second
        uint16_t g0, g1;   ///< the newer end's age and the older end's
    };

    /// What every light of a frame reads.
    struct Frame {
        Axis axis[3];               ///< x, y and z
        uint8_t solve;              ///< the longest axis, whose oscillator each row inverts
        uint8_t u, v;               ///< the other two, which the slab test checks
        uint16_t head;              ///< the head's place on the curve
        uint16_t span;              ///< how far behind the head the curve is lit
        uint8_t shift;              ///< the palette's run along the curve
        const Palette* pal;         ///< the palette
        const Chord* chords;        ///< every row's chords, or null when each light computes its row's
        const uint32_t* rowStart;   ///< where each row's chords start, one past the last row ending them
    };

    /// Place the head and the phases on fleet time, pick the axis to solve, and compute each row's chords, once a frame.
    Frame frame() MM_NONBLOCKING {
        clock_.advanceTo(elapsed(), speed);
        const uint32_t lap = clock_.phase(1u << 13);   // a lap of the curve in 8 beats
        const Coord3D& w = whole();
        const int32_t size[3] = {w.x, w.y, w.z};
        const uint8_t freq[3] = {xFrequency, yFrequency, zFrequency};
        // The figure turns as x and z drift against y, the classic oscilloscope look.
        const uint16_t phase[3] = {static_cast<uint16_t>(lap >> 3), 0, static_cast<uint16_t>((lap >> 4) + 16384)};
        Frame f{};
        for (int k = 0; k < 3; k++) f.axis[k] = axisOf(size[k], freq[k], phase[k]);
        f.solve = longest(size);
        f.u = f.solve == 0 ? 1 : 0;
        f.v = f.solve == 2 ? 1 : 2;
        f.head = static_cast<uint16_t>(lap);
        f.span = static_cast<uint16_t>(length * 256u + 255u);
        f.shift = static_cast<uint8_t>(elapsed() / 100);
        f.pal = Palettes::active();
        fillChords(f);
        return f;
    }

    /// One light's color: its row's chords, the youngest that crosses its cell: @xref{a-row-solves-the-curve-a-light-tests-its-rows-chords}.
    static RGB light(Coord3D p, const Frame& f) MM_NONBLOCKING {
        const int32_t pos[3] = {p.x, p.y, p.z};
        const int32_t row = rowOf(f, pos[f.solve]);
        const int32_t u = pos[f.u] * f.axis[f.u].unit, v = pos[f.v] * f.axis[f.v].unit;
        uint32_t best = kNone;
        const auto test = [&](const Chord& c) {
            const uint32_t age = hit(f, c, u, v);
            if (age < best) best = age;
        };
        if (f.chords) {
            for (uint32_t i = f.rowStart[row]; i < f.rowStart[row + 1]; i++) test(f.chords[i]);
        } else {
            eachChord(f, row, test);
        }
        if (best == kNone) return RGB{0, 0, 0};
        const uint8_t level = static_cast<uint8_t>(255 - best * 255 / (f.span + 1u));
        const uint16_t t = static_cast<uint16_t>(f.head - best);
        return scale8(colorFromPalette(*f.pal, static_cast<uint8_t>((t >> 8) + f.shift)), level);
    }

    /// The highest frequency, which bounds a row's stretches to 2 · 8.
    static constexpr uint8_t kMaxFrequency = 8;

private:
    static constexpr uint32_t kNone = 0xFFFFFFFFu;

    /// An axis of `size` lights driven at `freq` from `phase`: 16 units a light, halved until its last light fits 16 bits.
    static Axis axisOf(int32_t size, uint8_t freq, uint16_t phase) MM_NONBLOCKING {
        const int32_t last = size > 1 ? size - 1 : 0;
        uint8_t unit = 16;
        while (unit > 2 && last * unit > 65535) unit >>= 1;
        const int32_t scale = last * unit;
        const uint8_t f = freq < 1 ? 1 : (freq > kMaxFrequency ? kMaxFrequency : freq);
        return Axis{scale, scale ? (65534 << 12) / scale : 0, phase, f, unit};
    }

    /// The longest axis, y first on a tie as a strip runs along y: its stretches are the shortest, so its rows the closest.
    static uint8_t longest(const int32_t* size) MM_NONBLOCKING {
        const uint8_t xy = size[0] > size[1] ? 0 : 1;
        return size[2] > size[xy] ? 2 : xy;
    }

    /// The row of the solved axis a light's coordinate falls in, held to the axis at both ends.
    static int32_t rowOf(const Frame& f, int32_t at) MM_NONBLOCKING {
        const Axis& s = f.axis[f.solve];
        const int32_t last = s.scale / s.unit;
        return at < 0 ? 0 : (at > last ? last : at);
    }

    /// Every row's chords into the table `prepare()` sized; the table left out while it does not fit the picture.
    void fillChords(Frame& f) MM_NONBLOCKING {
        const Axis& s = f.axis[f.solve];
        const int32_t rows = s.scale / s.unit + 1;
        if (rows != rows_) return;
        uint32_t count = 0;
        bool held = true;
        for (int32_t row = 0; row < rows && held; row++) {
            rowStart_[row] = count;
            eachChord(f, row, [&](const Chord& c) {
                if (count < capacity_) chords_[count++] = c;
                else held = false;
            });
        }
        rowStart_[rows] = count;
        if (!held) return;
        f.chords = chords_.data();
        f.rowStart = rowStart_.data();
    }

    /// The arcsine at the lower edge of `row` on the solved axis: exact at both ends of the wave, and the whole wave on an axis one light wide.
    static int32_t edge(const Axis& s, int32_t row) MM_NONBLOCKING {
        if (!s.scale) return row ? 16384 : -16384;
        const int32_t q = row * s.unit - s.unit / 2;
        if (q <= 0) return -16384;
        if (q >= s.scale) return 16384;
        return asin16(static_cast<int16_t>(((q * s.inverse) >> 12) - 32767));
    }

    /// Each lit stretch of the curve in `row`: both branches of the arcsine, each as `freq` stretches of t overlapping by one so neighbors meet, cut to the lit span.
    template <class Fn>
    static void eachChord(const Frame& f, int32_t row, Fn&& fn) MM_NONBLOCKING {
        const Axis& s = f.axis[f.solve];
        const int32_t aLo = edge(s, row), aHi = edge(s, row + 1);
        const uint32_t width = static_cast<uint32_t>(aHi - aLo + s.freq - 1) / s.freq + 1;
        for (const int32_t theta : {aLo, 32768 - aHi}) {
            const uint32_t base = static_cast<uint16_t>(theta - s.phase);
            for (uint32_t m = 0; m < s.freq; m++) {
                const uint16_t t0 = static_cast<uint16_t>((base + 65536u * m) / s.freq);
                // Ages run backwards along t: the stretch's newest end is the youngest, and it wraps past the head once at most.
                const uint32_t newest = static_cast<uint16_t>(f.head - static_cast<uint16_t>(t0 + width));
                const uint32_t end = newest + width;
                if (newest <= f.span) eachPiece(f, newest, end > f.span ? f.span : end, fn);
                if (end > 65535u) eachPiece(f, 0, end - 65536u > f.span ? f.span : end - 65536u, fn);
            }
        }
    }

    /// The stretch between ages g0 and g1 as chords of at most a sixteenth of the faster checked oscillator's cycle.
    template <class Fn>
    static void eachPiece(const Frame& f, uint32_t g0, uint32_t g1, Fn& fn) MM_NONBLOCKING {
        const Axis& u = f.axis[f.u];
        const Axis& v = f.axis[f.v];
        const uint32_t fastest = (u.scale ? u.freq : 0) > (v.scale ? v.freq : 0) ? (u.scale ? u.freq : 0) : (v.scale ? v.freq : 0);
        const uint32_t n = ((g1 - g0) * fastest + 4095u) / 4096u;
        const uint32_t pieces = n ? n : 1;
        for (uint32_t k = 0; k < pieces; k++) {
            const uint32_t a = g0 + (g1 - g0) * k / pieces, b = g0 + (g1 - g0) * (k + 1) / pieces;
            const uint16_t older = static_cast<uint16_t>(f.head - b), newer = static_cast<uint16_t>(f.head - a);
            fn(Chord{place(u, older), place(u, newer), place(v, older), place(v, newer),
                     static_cast<uint16_t>(a), static_cast<uint16_t>(b)});
        }
    }

    /// The oscillator's value at the curve's `t`, as a place on its axis in its units; 0 on an axis one light wide.
    static uint16_t place(const Axis& a, uint16_t t) MM_NONBLOCKING {
        if (!a.scale) return 0;
        const int32_t wave = sin16(static_cast<uint16_t>(a.freq * t + a.phase));
        return static_cast<uint16_t>((static_cast<uint32_t>((wave + 32767) >> 1) * static_cast<uint32_t>(a.scale)) >> 15);
    }

    /// The angle whose sine is `v`, from -16384 to 16384: the arctangent of `v` over its cosine, exact at both ends where a table of the arcsine is not.
    static int32_t asin16(int16_t v) MM_NONBLOCKING {
        const int32_t c = static_cast<int32_t>(isqrt(static_cast<uint32_t>(32767 * 32767 - int32_t(v) * v)));
        return static_cast<int16_t>(atan16(v, c));
    }

    /// Whether a chord's ends `p0` and `p1` lie on one side of the cell `half` around `at`.
    static bool boxMisses(int32_t p0, int32_t p1, int32_t at, int32_t half) MM_NONBLOCKING {
        return (p0 < at - half && p1 < at - half) || (p0 > at + half && p1 > at + half);
    }

    /// The youngest age at which chord `c` crosses the cell around (`u`, `v`), by the slab test, or kNone: a chord whose box misses the cell costs two comparisons an axis.
    static uint32_t hit(const Frame& f, const Chord& c, int32_t u, int32_t v) MM_NONBLOCKING {
        const int32_t ends[2][4] = {{c.u0, c.u1, u, f.axis[f.u].unit / 2}, {c.v0, c.v1, v, f.axis[f.v].unit / 2}};
        if (boxMisses(c.u0, c.u1, u, ends[0][3]) || boxMisses(c.v0, c.v1, v, ends[1][3])) return kNone;
        int32_t enter = 0, leave = 1024;   // the chord's parameter, 0 at the older end and 1024 at the newer
        for (const auto& e : ends) {
            const int32_t d = e[1] - e[0];
            if (d == 0) continue;   // inside on this axis, as the box test found
            int32_t lo = ((e[2] - e[3] - e[0]) * 1024) / d, hi = ((e[2] + e[3] - e[0]) * 1024) / d;
            if (lo > hi) { const int32_t x = lo; lo = hi; hi = x; }
            if (lo > enter) enter = lo;
            if (hi < leave) leave = hi;
        }
        if (enter > leave) return kNone;
        return c.g1 - ((c.g1 - c.g0) * static_cast<uint32_t>(leave)) / 1024u;
    }

    BeatPhase clock_;                          ///< fleet time times `speed`
    ScratchBuffer<Chord> chords_{*this};       ///< every row's chords, this frame
    ScratchBuffer<uint32_t> rowStart_{*this};  ///< where each row's chords start
    int32_t rows_ = 0;                         ///< the rows `prepare()` sized the table for, 0 for none
    uint32_t capacity_ = 0;                    ///< the chords the table holds
};

} // namespace mm
