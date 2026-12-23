#pragma once

#include "core/util/math16.h"
#include "light/effects/LightEffectBase.h"
#include "light/effects/RubiksCube.h"

#include <cstring>

namespace mm {

/// A Rubik's Cube on the lights: it scrambles, then solves itself by the beginner's method one turn at a time, the six faces in their standard colors.
/// @card RubiksCubeEffect.gif
///
/// The cube's outer layer of lights carries the stickers and the inside stays dark, so a see-through LED cube reads as a cube. Every sticker is the same number of lights, and the planes left over stay dark. `cubeSize` of 2 through 8 gives real cubes where 1 is a single block; order 3 solves itself, and the others turn at random.
///
/// @attribution Brandon502
///
/// @technical
///
/// ## A light looks up its sticker as a cube map does
///
/// A sticker is `floor(L / n)` lights wide, `L` the shortest side longer than one light and `n` the order, and the cube of `n` stickers is centered on each axis that holds it; an axis shorter than the cube shows its near side.
///
/// A light on the cube's outer layer takes the face its direction from the center points to most, the major axis as the OpenGL cube map selection picks it, and on that face the sticker its place falls in. Where two faces meet, the front and back win over the sides, and the sides over the top and bottom. A sticker 4 lights or wider keeps its outer light dark, the black plastic between stickers.
///
/// ## A turn rotates its slice back
///
/// While a turn is under way the cube holds the pose before it, and a light in the turning slice is rotated back by the angle so far, eased in and out, then looks up its sticker: the inverse mapping a textbook rotation draws with, so the slice sweeps through its turn.
///
/// The light keeps the face it shows at rest and follows it through the turn. A face across the turn axis stays that face, and a side face becomes the other side axis once that one is the longer, so a light on an edge, where the tie rule picks a face, shows at the turn's end the face it shows at rest.
class RubiksCubeEffect : public LightEffectBase<RubiksCubeEffect> {
public:
    /// Catalog tags: MoonLight origin.
    const char* tags() const override { return "💫"; }
    /// Each device draws its own whole cube: its scramble and turns are its own until the fleet clock drives them.
    Footprint footprint() const MM_NONBLOCKING override { return Footprint::Mirrored; }

    /// How fast the cube turns.
    uint8_t turnsPerSecond = 2;
    /// The cube order, its side in cells.
    uint8_t cubeSize       = 3;
    /// Turn at random rather than solve; every order but 3 does.
    bool    randomTurning  = false;
    /// Color the faces from the palette, not the classic colors.
    bool    usePalette     = false;

    /// Publish the turn rate, the cube's order and the two coloring choices.
    void defineControls() override {
        controls_.addControl("turnsPerSecond", turnsPerSecond, 0, 20);
        controls_.addControl("cubeSize", cubeSize, 1, 8);
        controls_.addControl("randomTurning", randomTurning);
        controls_.addControl("usePalette", usePalette);
    }

    /// Re-scramble when the cube's order or its turning changes, since neither rebuilds any state.
    void onControlChanged(const char* name) override {
        if (std::strcmp(name, "cubeSize") == 0 || std::strcmp(name, "randomTurning") == 0)
            doInit_ = true;
    }

    /// What every light reads this frame: the cube, its colors, and where it sits in the picture.
    struct Frame {
        const rubiks::Cube* cube;   ///< the stickers, read where the cube sits
        RGB color[6];
        int16_t origin[3];   ///< the cube's near corner in the picture, per axis
        uint8_t s;           ///< lights per sticker
        uint8_t side;        ///< the cube's side in lights, s * n
        rubiks::Turn turn;   ///< the turn under way, its slice drawn rotated
        int16_t cos, sin;    ///< the turn's angle so far, 1.15 fixed point; sin 0 and cos 32767 at rest
        bool gaps;           ///< a sticker wide enough for a dark border, the black plastic
        bool turning;        ///< a turn is under way
    };

    /// Scramble when asked, turn one slice per interval, and place the cube in the picture.
    Frame frame() MM_NONBLOCKING {
        advance();
        Frame f{&cube_, {}, {}, 1, 1, turn_, 32767, 0, false, turning_};
        faceColors(f.color);
        const Coord3D w = whole();
        const lengthType size[3] = {w.x, w.y, w.z};
        int shortest = 0;
        for (lengthType v : size)
            if (v > 1 && (shortest == 0 || v < shortest)) shortest = v;
        const uint8_t n = cube_.n;
        const int widest = 255 / n;   // the side fits a byte
        f.s = static_cast<uint8_t>(shortest / n > 1 ? (shortest / n < widest ? shortest / n : widest) : 1);
        f.side = static_cast<uint8_t>(f.s * n);
        f.gaps = f.s >= kGapFrom;
        if (turning_) {
            const angle16 a = turnAngle();
            f.cos = cos16(a);
            f.sin = sin16(a);
        }
        for (int a = 0; a < 3; a++)
            f.origin[a] = static_cast<int16_t>(size[a] >= f.side ? (size[a] - f.side) / 2 : 0);
        return f;
    }

    /// One light's color: dark off the cube's outer layer, else its sticker: @xref{a-light-looks-up-its-sticker-as-a-cube-map-does}.
    static RGB light(Coord3D p, const Frame& f) MM_NONBLOCKING {
        const int q[3] = {p.x - f.origin[0], p.y - f.origin[1], p.z - f.origin[2]};
        const int last = f.side - 1;
        if (!onOuterLayer(q, last)) return RGB{0, 0, 0};
        int d[3];
        const uint8_t axis = sourceAxis(q, last, f, d);
        const uint8_t face = rubiks::faceOf(axis, d[axis] > 0 ? 1 : 0);
        const rubiks::FaceAxes& fa = rubiks::kFaces[face];
        const int qr = clampTo((d[fa.row] + last) / 2, last), qc = clampTo((d[fa.col] + last) / 2, last);
        if (f.gaps && (border(qr, f.s) || border(qc, f.s))) return RGB{0, 0, 0};
        const uint8_t n = f.cube->n;
        uint8_t r = static_cast<uint8_t>(qr / f.s), c = static_cast<uint8_t>(qc / f.s);
        if (fa.rowFlip) r = static_cast<uint8_t>(n - 1 - r);
        if (fa.colFlip) c = static_cast<uint8_t>(n - 1 - c);
        return f.color[f.cube->sticker[face][r][c]];
    }

private:
    /// The sticker width from which its outer light is dark, the black plastic.
    static constexpr uint8_t kGapFrom = 4;
    /// The axes in the order a tie between faces goes: front and back, then the sides, then top and bottom.
    static constexpr uint8_t kTieOrder[3] = {2, 0, 1};
    /// The classic colors: red, orange, blue, green, yellow, white.
    static constexpr RGB kClassic[6] = {{255, 0, 0}, {255, 140, 0}, {0, 0, 255}, {0, 128, 0}, {255, 255, 0}, {255, 255, 255}};

    /// Whether a place in the cube's box sits on its outer layer.
    static bool onOuterLayer(const int q[3], int last) MM_NONBLOCKING {
        bool outer = false;
        for (int a = 0; a < 3; a++) {
            if (q[a] < 0 || q[a] > last) return false;
            outer |= q[a] == 0 || q[a] == last;
        }
        return outer;
    }

    /// The major axis of the direction from the center, in doubled units so the center is whole; z, then x, then y on a tie.
    static uint8_t majorAxis(const int d[3]) MM_NONBLOCKING {
        uint8_t axis = 2;
        int major = -1;
        for (uint8_t a : kTieOrder) {
            const int m = d[a] < 0 ? -d[a] : d[a];
            if (m > major) { major = m; axis = a; }
        }
        return axis;
    }

    /// The place in doubled units from the center and the axis of the face it shows; in the turning slice both rotated back: @xref{a-turn-rotates-its-slice-back}.
    static uint8_t sourceAxis(const int q[3], int last, const Frame& f, int d[3]) MM_NONBLOCKING {
        for (int a = 0; a < 3; a++) d[a] = 2 * q[a] - last;
        const uint8_t axis = majorAxis(d);
        const int layer = q[f.turn.axis] / f.s;
        if (!f.turning || layer < f.turn.lo || layer > f.turn.hi) return axis;
        unturn(d, f);
        return axis == f.turn.axis ? axis : follow(d, axis, f);
    }

    /// A side face's axis through the turn: the other side axis once that one is longer, or on a tie past 45 degrees.
    static uint8_t follow(const int d[3], uint8_t axis, const Frame& f) MM_NONBLOCKING {
        const uint8_t other = static_cast<uint8_t>(3 - f.turn.axis - axis);
        const int kept = absI(d[axis]), moved = absI(d[other]);
        return moved > kept || (moved == kept && absI(f.sin) > absI(f.cos)) ? other : axis;
    }
    static int absI(int v) MM_NONBLOCKING { return v < 0 ? -v : v; }

    /// Rotate a place back by the turn's angle so far, the inverse mapping: the light shows the sticker that is on its way there.
    static void unturn(int d[3], const Frame& f) MM_NONBLOCKING {
        const uint8_t a = (f.turn.axis + 1) % 3, b = (f.turn.axis + 2) % 3;
        const int32_t da = d[a], db = d[b];
        // Rounded to the nearest, so a full quarter lands on a place exactly.
        d[a] = static_cast<int>((da * f.cos + db * f.sin + 16384) >> 15);
        d[b] = static_cast<int>((db * f.cos - da * f.sin + 16384) >> 15);
    }

    static int clampTo(int v, int last) MM_NONBLOCKING { return v < 0 ? 0 : (v > last ? last : v); }
    /// Whether a place along a face sits on its sticker's outer light.
    static bool border(int v, int s) MM_NONBLOCKING { const int o = v % s; return o == 0 || o == s - 1; }

    /// The angle of the turn under way: its quarters, signed, eased in and out over the turn's time.
    angle16 turnAngle() const {
        const uint32_t ms = turnMs(), into = elapsed() - step_;
        const frac16 t = easeInOutQuad(static_cast<frac16>(ms && into < ms ? into * 65535u / ms : 65535u));
        const int32_t quarters = turn_.q == 3 ? -1 : turn_.q;
        return static_cast<angle16>(quarters * 16384 * static_cast<int32_t>(t) / 65536);
    }
    /// A turn takes three quarters of its interval, the rest a pause that shows where it landed.
    uint32_t turnMs() const { return turnsPerSecond ? 750u / turnsPerSecond : 0; }

    /// The six face colors: the classic Rubik's set, or six evenly spaced palette samples.
    void faceColors(RGB out[6]) const {
        const Palette& active = *Palettes::active();
        for (int i = 0; i < 6; i++)
            out[i] = usePalette ? colorFromPalette(active, static_cast<uint8_t>(i * 255 / 5)) : kClassic[i];
    }

    /// A scramble is due when asked for, or when the clock jumped back past the next turn.
    bool scrambleDue(uint32_t now) const {
        // A wrap-safe signed difference: the unsigned form underflows and re-inits every frame.
        const int32_t ahead = static_cast<int32_t>(step_ - now);
        return (doInit_ && now > step_) || ahead > 3100;
    }

    /// Scramble when asked, then turn one slice per interval: at random, or the solver's next turn.
    void advance() {
        const uint32_t now = elapsed();
        if (scrambleDue(now)) {
            step_ = now + 1000;
            doInit_ = false;
            turning_ = false;
            init();
        }
        if (turning_ && now - step_ >= turnMs()) {
            cube_.turn(turn_);
            turning_ = false;
        }

        // Turn pacing: nothing to do until 1000/turnsPerSecond ms have passed since the last turn began.
        if (turning_ || !turnsPerSecond || now - step_ < 1000u / turnsPerSecond || now < step_) return;
        if (!nextTurn(turn_)) {
            step_ = now + 3000;   // solved: hold for 3 s, then re-scramble
            doInit_ = true;
            return;
        }
        turning_ = true;
        step_ = now;
    }

    /// The next turn: a random one, or the next of the solver's plan, planning the next piece when the plan runs out. False once the cube is solved.
    bool nextTurn(rubiks::Turn& t) {
        if (randomTurning || cube_.n != 3) { t = randomTurn(); return true; }
        if (solver_.nextTurn(t)) return true;
        return solver_.next(cube_) && solver_.nextTurn(t);
    }

    /// A face turn, one layer up to the order less two deep, never about the axis of the turn before.
    rubiks::Turn randomTurn() {
        uint8_t face;
        do { face = rng_.below(6); } while (face / 2 == prevFace_ / 2);
        prevFace_ = face;
        const uint8_t width = cubeSize > 2 ? static_cast<uint8_t>(1 + rng_.below(static_cast<uint8_t>(cubeSize - 2))) : 1;
        return rubiks::faceTurn(face, width, rng_.below(2), cube_.n);
    }

    /// A solved cube turned at random, its centers kept where they are so the solve starts from the down face.
    void init() {
        cube_.init(cubeSize);
        const int turns = cubeSize * 10 + rng_.below(20);
        for (int i = 0; i < turns; i++) cube_.turn(randomTurn());
        solver_.next(cube_);   // the first piece's plan, from the scramble
    }

    rubiks::Cube cube_;                     ///< 385 bytes of stickers, small enough to keep inline
    rubiks::Solver solver_;                 ///< the beginner's method, one piece a plan; 1.3 KB inline, since the effect plans whenever it runs order 3
    uint8_t  prevFace_ = 0;                 ///< so a random turn never turns the axis of the one before
    uint32_t step_ = 0;                     ///< when the next turn is due
    bool     doInit_ = true;                ///< request a fresh scramble
    rubiks::Turn turn_{};                   ///< the turn under way, or the last one
    bool     turning_ = false;              ///< a turn is under way, its slice drawn rotated
    Random8  rng_{0x52554249u};             ///< fixed-seed, so the goldens reproduce
};

} // namespace mm
