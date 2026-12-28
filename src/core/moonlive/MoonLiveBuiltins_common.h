#pragma once

#include "core/moonlive/MoonLive.h"   // runDefineControls drives the engine
#include "core/moonlive/MoonLiveBuiltins.h"
#include "core/util/ThreadSlot.h"   // the per-thread table the control sink lives in
#include "core/util/math8.h"    // beatsin16: the shared time vocabulary
#include "core/util/math16.h"   // beat16 / sin16 / cos16: full-range waveforms; hashInt: the random generator
#include "core/util/noise.h"    // inoise8: the shared gradient-noise field

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <initializer_list>   // the same-type builtins register from a braced list

/// The domain-neutral half of the script vocabulary: arithmetic, waveforms, noise, randomness and print.
///
/// None of it is about light, so none of it belongs to the light domain.
///
/// @technical
///
/// ## Why it left the light header
///
/// A service script needs `print`, `addControl` and `sin` as an effect does, and a vocabulary in the light header would make core depend on a domain.
///
/// ## What stays on the light side
///
/// Whatever genuinely needs a canvas: the pixel writes, the palette and particle helpers, the audio frame, and the per-light coordinates.

namespace mm::moonlive {

/// A script argument read as signed, which is what every builtin taking a coordinate wants.
inline int32_t signedArg(uintptr_t a) {
    return static_cast<int32_t>(uint32_t(a));
}

/// The remaining print budget, reset by a binding when it compiles.
inline std::atomic<uint32_t>& printBudget() { static std::atomic<uint32_t> n{0}; return n; }

/// Grant a fresh print burst, called from a binding's prepare alongside the compile.
inline void resetPrintBudget() { printBudget().store(32, std::memory_order_relaxed); }

/// What a keyed run draws its randoms from: the place it is visiting, the moment, and how many draws that place made this moment.
struct RandomKey {
    /// Where the run writes the place it visits: three 32-bit values in a row, x, y and z, read when a draw is made, so only a run that draws pays for them.
    const uint8_t* place = nullptr;
    uint32_t tick = 0;    ///< the moment, the same on every device
    uint32_t draws = 0;   ///< draws made at this place, which the run zeroes at each one
};

namespace detail {
/// One thread's random key, owned by the thread whose id it holds.
struct RandomSlot { std::atomic<uintptr_t> owner{0}; RandomKey key; };
/// The random-key slots, one for each render thread and one for the caller.
inline constinit RandomSlot gRandomSlots[platform::renderThreads + 1]{};
/// How many keyed runs are under way, so a draw outside one costs a single load.
inline constinit std::atomic<uint32_t> gKeyedRuns{0};
}  // namespace detail

/// Key this thread's `random16` for a run that visits places, one call a place, on the place `place` names and the moment `tick`. Null when the table is full, and the run then draws from the sequence.
inline RandomKey* claimRandomKey(const uint8_t* place, uint32_t tick) MM_NONBLOCKING {
    detail::RandomSlot* s = ownedThreadSlot(detail::gRandomSlots, true);
    if (!s) return nullptr;
    s->key = {place, tick, 0};
    detail::gKeyedRuns.fetch_add(1, std::memory_order_relaxed);
    return &s->key;
}

/// End the keyed run `key` names, so this thread's `random16` draws from the sequence again.
inline void releaseRandomKey(RandomKey* key) MM_NONBLOCKING {
    if (!key) return;
    detail::gKeyedRuns.fetch_sub(1, std::memory_order_relaxed);
    releaseThreadSlot(ownedThreadSlot(detail::gRandomSlots, false));
}

/// A hash of three values, 0..65535: random-looking and the same on every device, so a script keys a draw on a place or a moment.
extern "C" inline uint32_t mm_ml_hash(const uintptr_t* args, uint32_t, const uint8_t*) {
    return hashInt(uint32_t(args[0]), uint32_t(args[1]), uint32_t(args[2]));
}

/// A value in `[0, n)` from the one generator: keyed on the place and the moment inside a keyed run, the next of this device's sequence elsewhere.
extern "C" inline uint32_t mm_ml_random16(const uintptr_t* args, uint32_t, const uint8_t*) {
    const uint32_t n = uint32_t(args[0]);
    if (!n) return 0u;
    detail::RandomSlot* s = detail::gKeyedRuns.load(std::memory_order_relaxed) ? ownedThreadSlot(detail::gRandomSlots, false) : nullptr;
    if (s) {
        RandomKey& k = s->key;
        uint32_t at[3];
        std::memcpy(at, k.place, sizeof(at));
        // The moment and the draw's number share the seed, each spread by an odd multiplier of its own: a seed one above another gives a dependent draw, and one multiplier for both would make a moment's second draw the next moment's first.
        return hashInt(at[0], at[1], at[2], k.tick * 0x9E3779B1u + k.draws++ * 0x85EBCA6Bu) % n;
    }
    // Atomic: two threads run scripts at once, and a lost update repeats a "random" value.
    static std::atomic<uint32_t> count{0};
    return Random::at(0x2545F491u, count.fetch_add(1, std::memory_order_relaxed)) % n;
}

/// The signed remainder, which is the wrap a cyclic animation needs; zero divisor answers 0.
extern "C" inline uint32_t mm_ml_mod(const uintptr_t* args, uint32_t, const uint8_t*) {
    const int32_t a = static_cast<int32_t>(uint32_t(args[0]));
    const int32_t b = static_cast<int32_t>(uint32_t(args[1]));
    // INT32_MIN % -1 traps on x86-64 where the other ISAs wrap, so a bench never shows it.
    if (b == 0 || (a == INT32_MIN && b == -1)) return 0;
    return static_cast<uint32_t>(a % b);
}

/// The signed quotient, which the `/` operator lowers to; a zero divisor saturates toward the numerator's sign, so a ripple's center reads as its peak.
extern "C" inline uint32_t mm_ml_div(const uintptr_t* args, uint32_t, const uint8_t*) {
    const int32_t a = static_cast<int32_t>(uint32_t(args[0]));
    const int32_t b = static_cast<int32_t>(uint32_t(args[1]));
    if (b == 0)
        return static_cast<uint32_t>(a > 0 ? INT32_MAX : a < 0 ? INT32_MIN : 0);
    // INT32_MIN / -1 is a SIGFPE on x86-64, and saturating reads better than "division broke".
    if (a == INT32_MIN && b == -1) return static_cast<uint32_t>(INT32_MAX);
    return static_cast<uint32_t>(a / b);
}

/// The Q16.16 quotient, which `/` lowers to when both sides are fixed; the numerator widens in int64, since a register shift wraps past |128.0|.
extern "C" inline uint32_t mm_ml_fdiv(const uintptr_t* args, uint32_t, const uint8_t*) {
    const int32_t a = static_cast<int32_t>(uint32_t(args[0]));
    const int32_t b = static_cast<int32_t>(uint32_t(args[1]));
    if (b == 0)
        return static_cast<uint32_t>(a > 0 ? INT32_MAX : a < 0 ? INT32_MIN : 0);
    const int64_t q = (static_cast<int64_t>(a) << 16) / b;
    if (q > INT32_MAX) return static_cast<uint32_t>(INT32_MAX);
    if (q < INT32_MIN) return static_cast<uint32_t>(INT32_MIN);
    return static_cast<uint32_t>(static_cast<int32_t>(q));
}


/// A rising sawtooth at a given BPM, full scale, so scaling it sweeps any fixture size.
extern "C" inline uint32_t mm_ml_beat(const uintptr_t* args, uint32_t, const uint8_t*) {
    const uint32_t bpm = uint32_t(args[0]), ms = uint32_t(args[1]);
    return beat16(static_cast<uint8_t>(bpm), ms);
}

extern "C" inline uint32_t mm_ml_beatsin(const uintptr_t* args, uint32_t, const uint8_t*) {
    const uint32_t bpm = uint32_t(args[0]), ms = uint32_t(args[1]), high = uint32_t(args[2]);
    // A Call carries three arguments, so the low bound is 0 rather than a packed pair.
    return beatsin16(static_cast<uint8_t>(bpm), ms, 0, static_cast<uint16_t>(high));
}

/// The gradient-noise field at a point, whose high byte picks the cell and low byte interpolates.
extern "C" inline uint32_t mm_ml_noise(const uintptr_t* args, uint32_t, const uint8_t*) {
    return inoise8(uint32_t(args[0]), uint32_t(args[1]), uint32_t(args[2]));
}

extern "C" inline uint32_t mm_ml_sin(const uintptr_t* args, uint32_t, const uint8_t*) {
    const uint32_t angle = uint32_t(args[0]);
    return static_cast<uint32_t>(sin16(static_cast<angle16>(angle)) + 32768);
}

extern "C" inline uint32_t mm_ml_cos(const uintptr_t* args, uint32_t, const uint8_t*) {
    const uint32_t angle = uint32_t(args[0]);
    return static_cast<uint32_t>(cos16(static_cast<angle16>(angle)) + 32768);
}

/// The angle step dividing one revolution into n parts; a builtin because a full turn is 65536, one past the largest number a script can write.
extern "C" inline uint32_t mm_ml_turn(const uintptr_t* args, uint32_t, const uint8_t*) {
    const uint32_t n = uint32_t(args[0]);
    return n ? 65536u / n : 0u;
}

extern "C" inline uint32_t mm_ml_scale(const uintptr_t* args, uint32_t, const uint8_t*) {
    const uint32_t value = uint32_t(args[0]), n = uint32_t(args[1]);
    return (value * n) >> 16;
}

extern "C" inline uint32_t mm_ml_print(const uintptr_t* args, uint32_t, const uint8_t*) {
    const uint32_t v = uint32_t(args[0]);
    // Claimed before printing, since `if (left > 0) --left` underflows when two threads race.
    auto& left = printBudget();
    uint32_t have = left.load(std::memory_order_relaxed);
    while (have > 0 && !left.compare_exchange_weak(have, have - 1, std::memory_order_relaxed)) {}
    if (have > 0) {
        std::printf("[script] %u\n", static_cast<unsigned>(v));
        if (have == 1) std::printf("[script] (burst spent; edit the script for a fresh one)\n");
    }
    return v;
}

/// Where a running `defineControls()` sends each `addControl`; a builtin has no receiver, so the binding installs one for the run.
using AddControlFn = void (*)(void* ctx, const char* name, uint8_t offset,
                              int32_t lo, int32_t hi, CtrlType type, const char* options);
/// The control sink one thread's run installed.
struct AddControlSink { AddControlFn fn = nullptr; void* ctx = nullptr; };

namespace detail {
/// One thread's control sink, in the slot it claims.
struct ControlSlot { std::atomic<uintptr_t> owner{0}; AddControlSink sink; };
/// The control-sink slots, constinit rather than a function-local static, whose thread-safe guard is a lock.
inline constinit ControlSlot gControlSlots[2]{};
}  // namespace detail

/// The control sink for this thread, or an empty one; reading claims no slot.
inline const AddControlSink& addControlSink() {
    detail::ControlSlot* s = ownedThreadSlot(detail::gControlSlots, false);
    static constinit AddControlSink none{};
    return s ? s->sink : none;
}

/// Point addControl at a consumer for one defineControls run, nullptr to detach; false when the table is full, which the caller must not treat as an installed sink.
inline bool setAddControlSink(AddControlFn fn, void* ctx) {
    detail::ControlSlot* s = ownedThreadSlot(detail::gControlSlots, fn != nullptr);
    if (!s) return false;
    s->sink = {fn, ctx};
    if (!fn) releaseThreadSlot(s);
    return true;
}

/// Surface a member as a control within a range. Its declared type decides the kind, and the compiler packs args[1] as the arena offset in the low byte and the type in the next.
extern "C" inline uint32_t mm_ml_addControl(const uintptr_t* args, uint32_t, const uint8_t*) {
    // The name points into the compiled program's string pool, which outlives the run.
    const char* name = reinterpret_cast<const char*>(args[0]);
    const CtrlType type = static_cast<CtrlType>((args[1] >> 8) & 0xff);
    const AddControlSink s = addControlSink();
    if (!name || !s.fn || !s.ctx) return 0;      // no binding listening: the call is a no-op
    // An arbitrary expression can exceed the member's type, and a wrapped slider top is invisible.
    const int32_t lo = int32_t(args[2]), hi = int32_t(args[3]);
    const int32_t limit = (type == CtrlType::Byte) ? 255 : (type == CtrlType::Bool) ? 1 : INT32_MAX;
    if (lo > limit || hi > limit) return 0;
    // A byte and a bool are unsigned, so a negative low bound became min 251 with max 100.
    if ((type == CtrlType::Byte || type == CtrlType::Bool) && lo < 0) return 0;
    // With min above max the write path rejects every value the slider could offer.
    if (lo > hi) return 0;
    s.fn(s.ctx, name, static_cast<uint8_t>(args[1] & 0xff), lo, hi, type, nullptr);
    return 0;
}

/// Surface a byte member as a dropdown of the names in "a|b|c", its value the index of the one picked.
extern "C" inline uint32_t mm_ml_addSelect(const uintptr_t* args, uint32_t, const uint8_t*) {
    const char* name = reinterpret_cast<const char*>(args[0]);
    const char* options = reinterpret_cast<const char*>(args[2]);
    const CtrlType type = static_cast<CtrlType>((args[1] >> 8) & 0xff);
    const AddControlSink s = addControlSink();
    if (!name || !options || !s.fn || !s.ctx) return 0;
    if (type != CtrlType::Byte) return 0;   // the dropdown binds one byte, which a store to a byte member keeps whole; a bool is a switch
    s.fn(s.ctx, name, static_cast<uint8_t>(args[1] & 0xff), 0, 0, type, options);
    return 0;
}

/// The magnitude of a value, widened so the most negative int does not overflow; abs, min, max and clamp are signed and work on fixed values too.
extern "C" inline uint32_t mm_ml_abs(const uintptr_t* args, uint32_t, const uint8_t*) {
    const int64_t v = signedArg(args[0]);
    return static_cast<uint32_t>(v < 0 ? -v : v);
}
/// The smaller of two values.
extern "C" inline uint32_t mm_ml_min(const uintptr_t* args, uint32_t, const uint8_t*) {
    const int32_t a = signedArg(args[0]), b = signedArg(args[1]);
    return static_cast<uint32_t>(a < b ? a : b);
}
/// The larger of two values.
extern "C" inline uint32_t mm_ml_max(const uintptr_t* args, uint32_t, const uint8_t*) {
    const int32_t a = signedArg(args[0]), b = signedArg(args[1]);
    return static_cast<uint32_t>(a > b ? a : b);
}
/// A value held between a low and a high bound.
extern "C" inline uint32_t mm_ml_clamp(const uintptr_t* args, uint32_t, const uint8_t*) {
    const int32_t v = signedArg(args[0]), lo = signedArg(args[1]), hi = signedArg(args[2]);
    return static_cast<uint32_t>(v < lo ? lo : (v > hi ? hi : v));
}

/// Register the neutral builtins into whatever table asks; both vocabularies call this first and then add their own, so a name means one thing everywhere.
inline void addCommonBuiltins(BuiltinTable& t) {
    // mod/div: the operators a script cannot spell, since `%` and `/` are not in the grammar.
    t.add({"mod", 2, /*returns*/ true, BuiltinKind::Call, &mm_ml_mod, {}});
    t.add({"div", 2, /*returns*/ true, BuiltinKind::Call, &mm_ml_div, {}});
    // fdiv: the fixed-point divide, whose operands and result are Q16.16.
    t.add({"fdiv", 2, /*returns*/ true, BuiltinKind::Call, &mm_ml_fdiv, {},
           /*byRef*/ 0, /*byStr*/ 0, /*fixedArgs*/ 0x3, /*fixedReturn*/ true});
    // The time vocabulary: a beat, and a sine riding it.
    t.add({"beat", 2, /*returns*/ true, BuiltinKind::Call, &mm_ml_beat, {}});
    t.add({"beatsin", 3, /*returns*/ true, BuiltinKind::Call, &mm_ml_beatsin, {}});
    t.add({"noise", 3, /*returns*/ true, BuiltinKind::Call, &mm_ml_noise, {}});
    // The circle. One turn is 0..65535, so a loop over N points steps by turn(N).
    t.add({"sin", 1, /*returns*/ true, BuiltinKind::Call, &mm_ml_sin, {}});
    t.add({"cos", 1, /*returns*/ true, BuiltinKind::Call, &mm_ml_cos, {}});
    t.add({"turn", 1, /*returns*/ true, BuiltinKind::Call, &mm_ml_turn, {}});
    t.add({"scale", 2, /*returns*/ true, BuiltinKind::Call, &mm_ml_scale, {}});
    t.add({"random16", 1, /*returns*/ true, BuiltinKind::Call, &mm_ml_random16, {}});
    t.add({"hash", 3, /*returns*/ true, BuiltinKind::Call, &mm_ml_hash, {}});
    // print: the script author's only debugger.
    t.add({"print", 1, /*returns*/ true, BuiltinKind::Call, &mm_ml_print, {}});
    // addControl declares a setting; bit 1 of byRef passes the member's offset and type, not its value.
    t.add({"addControl", 4, /*returns*/ false, BuiltinKind::Call, &mm_ml_addControl, {},
           /*byRef*/ 0x2, /*byStr*/ 0x1});
    // addSelect declares a dropdown: a name, the member, and its option names in one quoted "a|b|c".
    t.add({"addSelect", 3, /*returns*/ false, BuiltinKind::Call, &mm_ml_addSelect, {},
           /*byRef*/ 0x2, /*byStr*/ 0x5});
    // The arithmetic a shape needs, whole or fixed: the arguments agree and the result follows them.
    for (const Builtin& b : {Builtin{"abs", 1, true, BuiltinKind::Call, &mm_ml_abs, {}},
                             Builtin{"min", 2, true, BuiltinKind::Call, &mm_ml_min, {}},
                             Builtin{"max", 2, true, BuiltinKind::Call, &mm_ml_max, {}},
                             Builtin{"clamp", 3, true, BuiltinKind::Call, &mm_ml_clamp, {}}}) {
        Builtin same = b;
        same.sameTypeArgs = true;
        t.add(same);
    }
}

/// The entry a binding runs once after a successful compile, so the controls a script declares exist.
inline constexpr const char* kEntryDefineControls = "defineControls";

/// The moments a binding is told about: a compile starting, which frees the last program's buffers first, and the defineControls run that sizes the new ones.
enum class DefinePhase : uint8_t { Compiling, Attach, Detach };

/// What a binding does at each of those moments, for the sizing its own builtins ask for.
using DefineHook = void (*)(void* ctx, DefinePhase phase);

/// Run a script's defineControls, so the controls it declares exist; re-runnable, since the declared list is cleared first.
inline void runDefineControls(MoonLive& engine, DefineHook hook = nullptr, void* hookCtx = nullptr) {
    if (!engine.hasEntry(kEntryDefineControls)) return;   // nothing to clear and nothing to run
    // Install before clearing, since a clear-then-run with the table full would drop every control.
    if (!setAddControlSink([](void* ctx, const char* n, uint8_t off,
                              int32_t lo, int32_t hi, CtrlType type, const char* options) {
            static_cast<MoonLive*>(ctx)->addDeclaredControl(n, off, lo, hi, type, options);
        }, &engine)) return;
    if (hook) hook(hookCtx, DefinePhase::Attach);
    engine.clearDeclaredControls();      // re-runnable: rebuild rather than append
    // This entry point writes no pixels, but `run` refuses a null or undersized buffer.
    uint8_t scratch[3] = {};
    engine.run(scratch, 1, 3, 0, kEntryDefineControls);
    if (hook) hook(hookCtx, DefinePhase::Detach);
    setAddControlSink(nullptr, nullptr);
}

}  // namespace mm::moonlive
