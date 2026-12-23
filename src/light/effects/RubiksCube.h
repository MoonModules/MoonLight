#pragma once

#include <cstdint>
#include <cstring>
#include <initializer_list>

#include "platform/noinline.h"   // MM_NOINLINE: a sequence's permutation turns its cube on a frame of its own

/// The Rubik's cube model and the beginner's-method solver the Rubik's cube effect plays.
///
/// @technical
///
/// ## One turn function for every slice and order
///
/// A sticker's place is an integer position, 2i - (n - 1) across its face and n out along its normal, so a quarter turn about an axis is the textbook (a, b) to (-b, a) on the two other axes, and one function turns any slice of any order. Singmaster notation names the turns: U D L R F B turn a face and x y z the whole cube, a ' turns back and a 2 turns twice.
///
/// ## The beginner's method as a search
///
/// The solver solves one piece a call, layer by layer from the down face: a daisy of down-colored edges around the up center, the cross, the down corners, the middle edges, the up cross, the up edges and the up corners placed.
///
/// Each stage is a goal on the stickers and the method's few sequences, and an iterative-deepening search over those sequences and turns of U finds the shortest way to one more piece, the way Thistlethwaite's algorithm solves in stages. The last stage, turning the up corners in place, is the method's own rule: R' D' R D twice until the corner shows up, then U to the next.

namespace mm {

namespace rubiks {

/// One turn: the layers lo to hi along an axis (0 x, 1 y, 2 z), turned by q right-handed quarter turns. Layer 0 is the left, up and front side: y runs down and z away from the viewer.
struct Turn { uint8_t axis, lo, hi, q; };

/// Each face's normal axis and side, and the axes its rows and columns run along, flipped where the projection reads them backward. Order: front, back, left, right, up, down.
struct FaceAxes { uint8_t normal, side, row, col; bool rowFlip, colFlip; };
inline constexpr FaceAxes kFaces[6] = {
    {2, 0, 1, 0, false, false}, {2, 1, 1, 0, false, true},  {0, 0, 1, 2, false, true},
    {0, 1, 1, 2, false, false}, {1, 0, 2, 0, true, false},  {1, 1, 2, 0, false, false}};

/// The face whose normal is this axis on this side.
inline uint8_t faceOf(uint8_t axis, uint8_t side) {
    uint8_t f = 0;
    while (kFaces[f].normal != axis || kFaces[f].side != side) f++;
    return f;
}

/// The turn a face makes, clockwise as seen from that face (Singmaster), `width` layers deep.
inline Turn faceTurn(uint8_t face, uint8_t width, bool clockwise, uint8_t order) {
    const FaceAxes& f = kFaces[face];
    const uint8_t cw = f.side ? 3 : 1;
    const uint8_t lo = f.side ? static_cast<uint8_t>(order - width) : 0;
    return {f.normal, lo, static_cast<uint8_t>(lo + width - 1), clockwise ? cw : static_cast<uint8_t>(4 - cw)};
}

/// The turn letters in the order readTurn indexes them: the faces by axis and side, then the whole-cube turns.
inline constexpr char kTurnNames[] = "LRUDFBxyz";

/// Read the next turn of a Singmaster sequence into `t`, skipping spaces; false at the end or at a letter it cannot read, where `s` then points.
inline bool readTurn(const char*& s, uint8_t n, Turn& t) {
    while (*s == ' ') s++;
    const char* hit = *s ? std::strchr(kTurnNames, *s) : nullptr;
    if (!hit) return false;
    const uint8_t i = static_cast<uint8_t>(hit - kTurnNames);
    t = i < 6 ? faceTurn(faceOf(i / 2, i % 2), 1, true, n)
              : Turn{static_cast<uint8_t>(i - 6), 0, static_cast<uint8_t>(n - 1), static_cast<uint8_t>(i == 6 ? 3 : 1)};
    s++;
    if (*s == '\'') { t.q = static_cast<uint8_t>(4 - t.q); s++; }
    else if (*s == '2') { t.q = 2; s++; }
    return true;
}

/// A cube of order 1 to 8 as its stickers, turned one slice at a time: @xref{one-turn-function-for-every-slice-and-order}.
struct Cube {
    /// The largest order, which sizes the sticker grid.
    static constexpr uint8_t kMaxOrder = 8;
    /// The order: stickers along a face's edge.
    uint8_t n = 3;
    uint8_t sticker[6][kMaxOrder][kMaxOrder] = {};  ///< face, row, column: the face whose color it carries

    /// A solved cube of this order.
    void init(uint8_t order) {
        n = order;
        for (uint8_t f = 0; f < 6; f++) std::memset(sticker[f], f, sizeof sticker[f]);
    }

    /// Every face one color.
    bool solved() const {
        const uint16_t cells = static_cast<uint16_t>(6 * n * n);
        for (uint16_t i = 0; i < cells; i++)
            if (at(i) != sticker[i / (n * n)][0][0]) return false;
        return true;
    }

    /// Turn the slice: each sticker in it moves to its rotated place.
    void turn(Turn t) {
        uint8_t was[6][kMaxOrder][kMaxOrder];
        std::memcpy(was, sticker, sizeof was);
        const uint16_t cells = static_cast<uint16_t>(6 * n * n);
        for (uint16_t i = 0; i < cells; i++) {
            const uint8_t f = static_cast<uint8_t>(i / (n * n)), r = static_cast<uint8_t>(i / n % n), c = static_cast<uint8_t>(i % n);
            int8_t p[3];
            position(f, r, c, p);
            const uint8_t layer = index(p[t.axis]);
            if (layer < t.lo || layer > t.hi) continue;
            for (uint8_t k = 0; k < t.q; k++) quarter(p, t.axis);
            uint8_t g, rr, cc;
            facet(p, g, rr, cc);
            sticker[g][rr][cc] = was[f][r][c];
        }
    }

    /// Apply a sequence in Singmaster notation, such as "R U R' U'": U D L R F B turn a face, x y z the whole cube, a ' turns back and a 2 turns twice. Stops at the first letter it cannot read and says so.
    bool apply(const char* seq) {
        Turn t;
        while (readTurn(seq, n, t)) turn(t);
        return *seq == 0;
    }

    /// A sticker's place: 2i - (n - 1) across its face, n out along the face's normal.
    void position(uint8_t f, uint8_t r, uint8_t c, int8_t p[3]) const {
        const FaceAxes& a = kFaces[f];
        p[a.normal] = static_cast<int8_t>(a.side ? n : -n);
        p[a.row] = coord(r, a.rowFlip);
        p[a.col] = coord(c, a.colFlip);
    }

private:
    /// The sticker at a flat index over the faces' n x n grids.
    uint8_t at(uint16_t i) const { return sticker[i / (n * n)][i / n % n][i % n]; }
    /// A position's layer along an axis, the face itself counting as the outer layer.
    uint8_t index(int v) const { const int i = (v + n) / 2; return static_cast<uint8_t>(i < n ? i : n - 1); }
    int8_t coord(uint8_t i, bool flip) const { return static_cast<int8_t>(2 * (flip ? n - 1 - i : i) - (n - 1)); }

    void facet(const int8_t p[3], uint8_t& f, uint8_t& r, uint8_t& c) const {
        uint8_t axis = 0;
        while (p[axis] != n && p[axis] != -n) axis++;
        f = faceOf(axis, p[axis] > 0);
        const FaceAxes& a = kFaces[f];
        r = index(p[a.row]); if (a.rowFlip) r = static_cast<uint8_t>(n - 1 - r);
        c = index(p[a.col]); if (a.colFlip) c = static_cast<uint8_t>(n - 1 - c);
    }
    /// A right-handed quarter turn about the axis.
    static void quarter(int8_t p[3], uint8_t axis) {
        const uint8_t a = (axis + 1) % 3, b = (axis + 2) % 3;
        const int8_t pa = p[a];
        p[a] = static_cast<int8_t>(-p[b]);
        p[b] = pa;
    }
};

/// The beginner's method on an order-3 cube, layer by layer with the down face first: each call plans the turns that solve one more piece, from the cube as it stands: @xref{the-beginners-method-as-a-search}.
class Solver {
public:
    /// Find the pieces once: which stickers each of the 20 moving pieces carries.
    Solver() { findPieces(); }

    /// Plan the turns that solve the next piece, or the whole last stage; false when the cube is solved or is no order-3 cube, or when the search gives up.
    bool next(const Cube& cube) {
        length_ = at_ = 0;
        offset_ = 0;
        if (cube.n != 3) return false;
        uint8_t st[54];
        compact(cube, st);
        for (uint8_t stage = 0; stage < kSearchedStages; stage++) {
            const uint8_t have = count(stage, st);
            if (keeps(stage, st) && have >= 4) continue;
            target_ = stage >= kWholeFrom ? 4 : static_cast<uint8_t>(have + 1);
            stage_ = stage;
            return search(st);
        }
        return twistCorners(st);
    }

    /// The plan's next turn, false once it is played.
    bool nextTurn(Turn& t) {
        while (at_ < length_) {
            const Move& m = move_[path_[at_]];
            const char* s = m.seq + offset_;
            if (readRinged(s, m.ring, t)) {
                offset_ = static_cast<uint8_t>(s - m.seq);
                return true;
            }
            at_++;
            offset_ = 0;
        }
        return false;
    }

private:
    /// A piece: its stickers as compact indices (face * 9 + row * 3 + column) and its layer, 0 up, 1 middle, 2 down.
    struct Piece { uint8_t sticker[3]; uint8_t count, layer; };

    static constexpr uint8_t kUp = 4, kDown = 5;
    static constexpr uint8_t kSearchedStages = 7;   ///< daisy, cross, down corners, middle edges, up cross, up edges, up corners placed
    static constexpr uint8_t kWholeFrom = 4;        ///< from the up cross on, a stage's four pieces are searched at once
    static constexpr uint8_t kMaxDepth = 6;
    static constexpr uint32_t kMaxNodes = 400000;   ///< a bound on the nodes one search expands, each up to 17 gathers, so a search that cannot finish gives up
    static constexpr uint8_t kMaxMoves = 18;
    static constexpr uint8_t kMaxPath = 16;         ///< the longest plan: the corner twists, two and a U for each of four corners, and four U

    /// A move of the stage: a sequence, the turns about the up axis it is relabeled by, and its group, of moves the search skips after one another, such as U after U'.
    struct Move { const char* seq; uint8_t ring, group; };

    Piece piece_[20] = {};
    uint8_t perm_[kMaxMoves][54] = {};   ///< each move as a sticker permutation: after[i] = before[perm[i]], so a search step is one 54-byte gather
    Move move_[kMaxMoves] = {};
    uint8_t path_[kMaxPath] = {};        ///< the plan: the moves in order
    uint8_t moves_ = 0, stage_ = 0, target_ = 0, length_ = 0, at_ = 0, offset_ = 0;
    uint32_t nodes_ = 0;

    static uint8_t center(uint8_t i) { return static_cast<uint8_t>(i / 9 * 9 + 4); }
    static bool solved(const Piece& p, const uint8_t* st) {
        for (uint8_t k = 0; k < p.count; k++)
            if (st[p.sticker[k]] != st[center(p.sticker[k])]) return false;
        return true;
    }
    /// The right colors in the slot, turned or not.
    static bool placed(const Piece& p, const uint8_t* st) {
        uint8_t have = 0, want = 0;
        for (uint8_t k = 0; k < p.count; k++) {
            have |= static_cast<uint8_t>(1u << st[p.sticker[k]]);
            want |= static_cast<uint8_t>(1u << st[center(p.sticker[k])]);
        }
        return have == want;
    }
    /// The piece's sticker on the given face shows that face's color.
    static bool showsOn(const Piece& p, const uint8_t* st, uint8_t face) {
        for (uint8_t k = 0; k < p.count; k++)
            if (p.sticker[k] / 9 == face) return st[p.sticker[k]] == st[center(p.sticker[k])];
        return false;
    }
    /// An edge with the down color whose down-colored sticker faces up, a petal of the daisy.
    static bool petal(const Piece& p, const uint8_t* st) {
        for (uint8_t k = 0; k < p.count; k++)
            if (st[p.sticker[k]] == st[kDown * 9 + 4]) return p.sticker[k] / 9 == kUp;
        return false;
    }

    /// What a stage counts: edges or corners, in which layer (3 for any), and the test each must pass.
    enum Test : uint8_t { kSolved, kPetalOrSolved, kShowsUp, kPlaced };
    struct StageSpec { bool edge; uint8_t layer; Test test; };
    static constexpr StageSpec kStages[kSearchedStages] = {
        {true, 3, kPetalOrSolved}, {true, 2, kSolved}, {false, 2, kSolved}, {true, 1, kSolved},
        {true, 0, kShowsUp},       {true, 0, kSolved}, {false, 0, kPlaced}};

    static bool passes(Test test, const Piece& p, const uint8_t* st) {
        switch (test) {
            case kSolved: return solved(p, st);
            case kPetalOrSolved: return petal(p, st) || (p.layer == 2 && solved(p, st));
            case kShowsUp: return showsOn(p, st, kUp);
            default: return placed(p, st);
        }
    }

    /// How many of the stage's pieces sit as the stage wants them.
    uint8_t count(uint8_t stage, const uint8_t* st) const {
        const StageSpec& spec = kStages[stage];
        uint8_t n = 0;
        for (const Piece& p : piece_)
            if ((p.count == 2) == spec.edge && (spec.layer == 3 || p.layer == spec.layer)) n += passes(spec.test, p, st);
        return n;
    }
    /// What a stage keeps from the ones before it.
    bool keeps(uint8_t stage, const uint8_t* st) const {
        if (stage == 0) return true;
        if (stage == 1) return count(0, st) == 4;
        if (stage == 2) return count(1, st) == 4;
        if (stage == 3) return count(1, st) == 4 && count(2, st) == 4;
        const bool lower = count(1, st) == 4 && count(2, st) == 4 && count(3, st) == 4;
        return stage == 6 ? lower && count(5, st) == 4 : lower;
    }
    bool met(const uint8_t* st) const { return keeps(stage_, st) && count(stage_, st) >= target_; }

    /// Iterative deepening over the stage's moves, the textbook search for a shortest sequence.
    bool search(const uint8_t* st) {
        loadMoves();
        nodes_ = 0;
        for (uint8_t depth = 0; depth <= kMaxDepth; depth++)
            if (dfs(st, 0, depth, 0xFF)) { length_ = depth; return true; }
        return false;
    }
    bool dfs(const uint8_t* st, uint8_t at, uint8_t depth, uint8_t prev) {
        if (at == depth) return met(st);
        if (++nodes_ > kMaxNodes) return false;
        uint8_t next[54];
        for (uint8_t m = 0; m < moves_; m++) {
            if (prev != 0xFF && move_[m].group == move_[prev].group) continue;
            for (uint8_t i = 0; i < 54; i++) next[i] = st[perm_[m][i]];
            path_[at] = m;
            if (dfs(next, static_cast<uint8_t>(at + 1), depth, m)) return true;
        }
        return false;
    }

    /// The last stage, the up corners turned in place: R' D' R D twice until the front-right-up corner shows up, then U to the next; the lower layers come back once all four are done.
    bool twistCorners(const uint8_t* from) {
        uint8_t st[54];
        std::memcpy(st, from, sizeof st);
        if (solvedState(st)) return false;
        moves_ = 0;
        addMove(kTwist, 0, 0);
        addMove("U", 0, 1);
        for (uint8_t corner = 0; corner < 4; corner++) {
            while (st[kUp * 9 + 8] != st[kUp * 9 + 4] && length_ < kMaxPath - 5) play(st, 0);
            play(st, 1);
        }
        for (uint8_t i = 0; i < 4 && !solvedState(st) && length_ < kMaxPath; i++) play(st, 1);
        return solvedState(st);
    }
    /// Append a move to the plan and turn the stickers by it.
    void play(uint8_t* st, uint8_t m) {
        path_[length_++] = m;
        uint8_t next[54];
        for (uint8_t i = 0; i < 54; i++) next[i] = st[perm_[m][i]];
        std::memcpy(st, next, sizeof next);
    }
    /// Whether every face of a compact state shows one color.
    static bool solvedState(const uint8_t* st) {
        for (uint8_t i = 0; i < 54; i++)
            if (st[i] != st[i / 9 * 9 + 4]) return false;
        return true;
    }

    /// The stage's moves, each a sequence and the permutation it makes.
    void loadMoves() {
        moves_ = 0;
        const char* const* algs = nullptr;
        uint8_t algCount = 0;
        if (stage_ == 0) {
            for (uint8_t i = 0; i < 18; i++) addMove(kSingles[i], 0, static_cast<uint8_t>(i / 3));
            return;
        }
        for (uint8_t i = 0; i < 3; i++) addMove(kSingles[i], 0, 0);
        stageAlgs(algs, algCount);
        for (uint8_t a = 0; a < algCount; a++)
            for (uint8_t k = 0; k < (stage_ == 4 ? 1 : 4); k++) addMove(algs[a], k, static_cast<uint8_t>(1 + moves_));
    }
    void stageAlgs(const char* const*& algs, uint8_t& count) const {
        switch (stage_) {
            case 1: algs = kCross; count = 1; break;
            case 2: algs = kCorners; count = 3; break;
            case 3: algs = kMiddle; count = 2; break;
            case 4: algs = kUpCross; count = 1; break;
            case 5: algs = kUpEdges; count = 1; break;
            default: algs = kUpCorners; count = 1; break;
        }
    }
    void addMove(const char* seq, uint8_t ring, uint8_t group) {
        if (moves_ >= kMaxMoves) return;
        move_[moves_] = {seq, ring, group};
        permOf(seq, ring, perm_[moves_]);
        moves_++;
    }
    /// The permutation a sequence makes, turned on a cube whose stickers are numbered: a call of its own, so its cube stays off the frames that call it.
    MM_NOINLINE static void permOf(const char* seq, uint8_t ring, uint8_t* perm) {
        Cube c;
        c.init(3);
        for (uint8_t i = 0; i < 54; i++) c.sticker[i / 9][i / 3 % 3][i % 3] = i;
        applyRinged(c, seq, ring);
        compact(c, perm);
    }

    /// Read the next turn of a sequence as it reads with the cube turned `ring` times about the up axis: F, R, B and L each become the face `ring` places on.
    static bool readRinged(const char*& s, uint8_t ring, Turn& t) {
        while (*s == ' ') s++;
        if (!*s) return false;
        const char* at = std::strchr(kRing, *s);
        char token[3] = {at ? kRing[(at - kRing + ring) % 4] : *s, 0, 0};
        s++;
        if (*s == '\'' || *s == '2') token[1] = *s++;
        const char* read = token;
        return readTurn(read, 3, t);
    }
    static void applyRinged(Cube& c, const char* seq, uint8_t ring) {
        Turn t;
        while (readRinged(seq, ring, t)) c.turn(t);
    }

    static void compact(const Cube& c, uint8_t* st) {
        for (uint8_t i = 0; i < 54; i++) st[i] = c.sticker[i / 9][i / 3 % 3][i % 3];
    }

    /// Group the 54 stickers into the 20 moving pieces by the cubie their place falls in.
    void findPieces() {
        Cube c;
        c.init(3);
        uint8_t keyOf[27];
        std::memset(keyOf, 0xFF, sizeof keyOf);
        uint8_t pieces = 0;
        for (uint8_t i = 0; i < 54; i++) {
            int8_t p[3];
            c.position(static_cast<uint8_t>(i / 9), static_cast<uint8_t>(i / 3 % 3), static_cast<uint8_t>(i % 3), p);
            const int sx = (p[0] > 0) - (p[0] < 0), sy = (p[1] > 0) - (p[1] < 0), sz = (p[2] > 0) - (p[2] < 0);
            if ((sx != 0) + (sy != 0) + (sz != 0) < 2) continue;   // a center
            const uint8_t key = static_cast<uint8_t>((sx + 1) * 9 + (sy + 1) * 3 + (sz + 1));
            if (keyOf[key] == 0xFF) {
                keyOf[key] = pieces;
                piece_[pieces++].layer = static_cast<uint8_t>(sy + 1);
            }
            Piece& pc = piece_[keyOf[key]];
            pc.sticker[pc.count++] = i;
        }
    }

    /// The beginner's sequences, each for the front-right slot; relabel turns them to the other three.
    static constexpr const char* kTwist = "R' D' R D R' D' R D";
    static constexpr const char* kCross[] = {"F2"};
    static constexpr const char* kCorners[] = {"R U R' U'", "R U R' U' R U R' U' R U R' U'",
                                               "R U R' U' R U R' U' R U R' U' R U R' U' R U R' U'"};
    static constexpr const char* kMiddle[] = {"U R U' R' U' F' U F", "U' L' U L U F U' F'"};
    static constexpr const char* kUpCross[] = {"F R U R' U' F'"};
    static constexpr const char* kUpEdges[] = {"R U R' U R U2 R' U"};
    static constexpr const char* kUpCorners[] = {"U R U' L' U R' U' L"};
    static constexpr const char* kSingles[18] = {"U", "U'", "U2", "D", "D'", "D2", "L", "L'", "L2",
                                                 "R", "R'", "R2", "F", "F'", "F2", "B", "B'", "B2"};
    static constexpr char kRing[] = "FRBL";
};

} // namespace rubiks

} // namespace mm
