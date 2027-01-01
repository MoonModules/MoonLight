#pragma once

#include <cmath>   // powf: the gamma presets, off the per-frame path; the soft start rebakes them each tick for five seconds
#include "platform/nonblocking.h"   // MM_NONBLOCKING: the brightness table rebakes on the soft start's tick
#include "platform_config.h"   // MM_RAMFUNC: the ring's refill interrupt corrects every light it encodes

#include <algorithm>   // std::min, std::max: the synthesized emitters
#include <cstdint>
#include <initializer_list>   // anyPresent: the offsets a fixture may carry
#include <type_traits>   // std::conditional_t: the white math at the width of the output it serves

#include "core/util/color.h"   // kelvinToRgb: a white die's color from its temperature
#include "light/drivers/ChannelRole.h"
#include "light/util/FixtureChannels.h"   // kMotionBase + forEachMotionSlot: the layer-slot packing

namespace mm {

/// Brightness, channel reorder and white derivation, resolved once and applied per channel.
///
/// @technical
///
/// A light's wire format is a `ChannelRole` array, resolved from the fixture-profile library into a `Correction` at rebuild time. The curated orders are seeded rows in that library rather than an enum here.

/// How a white LED is set from a color. None keeps it off. Min adds it on top of the color, as the smallest of red, green and blue: brighter, and paler. Accurate moves that part onto the white LED, so the color stays as the effect drew it.
enum class WhiteMode : uint8_t { None, Min, Accurate };

inline constexpr const char* kWhiteModeOptions[] = {"None", "Min", "Accurate"};
inline constexpr uint8_t kWhiteModeCount =
    sizeof(kWhiteModeOptions) / sizeof(kWhiteModeOptions[0]);


/// One white die's color: how much red, green and blue its full light equals, in 256ths, and each share's reciprocal, so a light is fitted and reduced with multiplies.
struct WhiteDie {
    uint16_t share[3] = {256, 256, 256};   ///< red, green and blue at the die's full light, 256 for a channel's full
    uint32_t inv[3] = {256, 256, 256};     ///< 65536 over each share, 0 for a channel the die lacks
    uint16_t spare[3] = {0, 0, 0};         ///< 65535 for a channel the die lacks, which then limits no fit

    /// The sRGB white point, where a die counts as red, green and blue in equal parts.
    static constexpr uint16_t kNeutralKelvin = 6500;

    /// A die at a color temperature: the blackbody's color against the sRGB white point's, its largest channel at 256.
    static constexpr WhiteDie of(uint16_t kelvin) {
        const RGB c = kelvinToRgb(kelvin);
        const RGB ref = kelvinToRgb(kNeutralKelvin);
        const uint32_t ratio[3] = {c.r * 65536u / ref.r, c.g * 65536u / ref.g, c.b * 65536u / ref.b};
        const uint32_t top = std::max(ratio[0], std::max(ratio[1], ratio[2]));
        WhiteDie d;
        for (int k = 0; k < 3; k++) {
            const uint32_t share = ratio[k] * 256u / top;
            d.share[k] = static_cast<uint16_t>(share);
            d.inv[k] = share ? 65536u / share : 0;
            d.spare[k] = share ? 0 : 65535;   // a die under 1,900 K has no blue, so a color with no blue still fits it
        }
        return d;
    }

    /// Whether the die equals red, green and blue in equal parts, which fits a light with one minimum.
    constexpr bool neutral() const { return share[0] == 256 && share[1] == 256 && share[2] == 256; }

    /// The most of this die a color holds, at the color's own width of 8 or 16 bits: the channel that runs out first decides.
    template <typename V>
    [[gnu::always_inline]] constexpr V fit(V r, V g, V b) const {
        using Wide = std::conditional_t<sizeof(V) == 1, uint32_t, uint64_t>;   // a 16-bit value times a reciprocal passes 32 bits
        const Wide full = static_cast<V>(~V{0});
        const Wide v[3] = {static_cast<Wide>(r), static_cast<Wide>(g), static_cast<Wide>(b)};
        const Wide fits[3] = {((v[0] * inv[0]) >> 8) | spare[0], ((v[1] * inv[1]) >> 8) | spare[1], ((v[2] * inv[2]) >> 8) | spare[2]};
        return static_cast<V>(std::min(std::min(fits[0], fits[1]), std::min(fits[2], full)));
    }
};

/// The transform itself, its offsets derived cold from the role array so the hot path stays an indexed store per channel.
struct Correction {
    /// Marks a role this light does not carry.
    static constexpr uint8_t kAbsent = 255;   // color role not carried by this light

    /// The perceptual curve the output LUT is filled through; Linear is a requirement, not a fallback, since correcting twice darkens as the square.
    enum class Curve : uint8_t { Cie = 0, Gamma22, Gamma28, Linear };

    uint8_t briLut[256] = {};       // briLut[v] = curve(v * brightness / 255)
    /// The same curve to 16 bits, filled only when the table is wanted; the driver owns the 256 entries.
    uint16_t* lut16 = nullptr;
    /// Set by a driver whose output resolves more than a byte, so the 16-bit table is filled whatever the profile.
    bool wide = false;
    /// The fixture profile's per-channel gain, 255 where the LED type needs none, set before `rebuild`. One multiply on the emitted value, so it means emitted light: green at 128 is half the green.
    uint8_t gainRed = 255, gainGreen = 255, gainBlue = 255, gainWhite = 255;
    /// How many rows the gain lookup holds: red, green, blue and the white dies.
    static constexpr uint8_t kGainRows = 4;
    /// Where each emitted value's row starts in the lookup: red, green, blue, and one row for both white dies.
    static constexpr uint16_t kGainRow[5] = {0, 256, 512, 768, 768};
    /// The gain of every 8-bit emitted value, `kGainRows` of 256, which a driver gives a gained profile; null leaves the gain a multiply per channel, the same values slower.
    uint8_t* gainLut = nullptr;
    /// Which curve the brightness rebuild fills through; a driver's setting, not a global one.
    Curve curve = Curve::Cie;
    /// The current limit: the share of its full light each LED may emit, which sets the brightness ceiling, so brightness below it stays as it is and brightness above it stops there.
    float limit = 1.0f;
    /// Output byte position of the red role; each color role's position is recomputed from the role array.
    uint8_t offRed = 1;
    /// Output byte position of the green role.
    uint8_t offGreen = 0;
    /// Output byte position of the blue role.
    uint8_t offBlue = 2;
    uint8_t offWhite = kAbsent;     // derived white at this offset (kAbsent = light has no white)
    /// Output byte positions of the extra emitters beside cold white; warm white has a real achromatic basis, amber and UV are eyeball approximations.
    uint8_t offWarmWhite = kAbsent;
    /// Output byte position of the fixture's master dimmer, held wide open but always written: brightness is already in the colors, and 0 is dark.
    uint8_t offDimmer = kAbsent;
    /// Output byte positions of the fixture's motion channels, never scaled by brightness: dimming the rig would otherwise swing every head toward zero.
    uint8_t offPan = kAbsent, offTilt = kAbsent, offZoom = kAbsent;
    /// Output byte positions of the rotate and gobo channels.
    uint8_t offRotate = kAbsent, offGobo = kAbsent;
    /// Whether this fixture carries any motion channel, resolved once at rebuild so the hot path never scans five offsets.
    bool hasMotion = false;
    /// Output byte position of the amber role.
    uint8_t offYellow = kAbsent;
    /// Output byte position of the UV emitter.
    uint8_t offUV = kAbsent;
    /// Output byte positions of the fine (low) bytes of 16-bit red, green, blue, white and warm white.
    uint8_t offRedFine = kAbsent, offGreenFine = kAbsent, offBlueFine = kAbsent, offWhiteFine = kAbsent, offWarmWhiteFine = kAbsent;
    /// Output byte positions of the fine bytes of 16-bit pan, tilt and master dimmer.
    uint8_t offPanFine = kAbsent, offTiltFine = kAbsent, offDimmerFine = kAbsent;
    /// Whether any color or dimmer channel is 16-bit, resolved at rebuild so an 8-bit profile pays one predictable branch per light.
    bool hasFine = false;
    /// Whether the fixture carries red, green and blue alone at no gain, resolved at rebuild so a plain strip writes the curve and skips every optional step per light.
    bool plainRgb = true;
    /// Whether it carries those three alone, gained or not, so a gained strip skips the optional steps too.
    bool colorsOnly = true;
    /// Set by a rebuild that moves, drops or adds a role, when a frame a driver keeps holds bytes the new profile leaves unwritten; the driver reads and clears it.
    bool layoutChanged = true;
    uint8_t outChannels = 3;        // bytes emitted per light (= channelsPerLight of the wiring)
    WhiteMode whiteMode = WhiteMode::Accurate;   // how white is synthesized from RGB (white lights only): the color stays as the effect drew it
    /// The color temperature of the white die and of the warm white die, in K, which `resolveWhites` turns into their colors.
    uint16_t whiteKelvin = WhiteDie::kNeutralKelvin, warmWhiteKelvin = 2700;
    /// The two dies' colors, cold then warm.
    WhiteDie coldDie = WhiteDie::of(WhiteDie::kNeutralKelvin), warmDie = WhiteDie::of(2700);
    /// Whether the fixture carries each die, at either precision.
    bool hasCold = false, hasWarm = false;
    /// Whether white is one neutral die, the common RGBW strip, whose white is the smallest of red, green and blue.
    bool plainWhite = false;
    /// The two dies' shares of red and of `dieSecond` crossed, which a light's split between them divides by; 0 when the dies are one color.
    int32_t dieDet = 0;
    /// The channel the split is solved on beside red: blue, or green for two dies whose red and blue tell them no apart, as two under 1,900 K with no blue.
    uint8_t dieSecond = 2;

    /// CIE 1931 lightness, inverted: a control position to a luminance fraction; the constants place the toe so the two segments meet in slope.
    static float cieLuminance(float control255) MM_NONBLOCKING {
        const float L = control255 * 100.0f / 255.0f;
        return (L <= 8.0f) ? (L / 903.3f)
                           : ((L + 16.0f) / 116.0f) * ((L + 16.0f) / 116.0f) * ((L + 16.0f) / 116.0f);
    }


    /// Whether any channel carries a gain, which takes a strip off the plain path.
    bool wantsGains() const MM_NONBLOCKING {
        return gainRed != 255 || gainGreen != 255 || gainBlue != 255 || gainWhite != 255;
    }

    /// The highest brightness whose full white stays within the limit: a ceiling rather than a scale, so every level below it keeps its light and an effect keeps its contrast.
    uint8_t brightnessCeiling() const MM_NONBLOCKING {
        if (limit >= 1.0f) return 255;
        const float allowed = 255.0f * limit;
        // The curve rises with brightness, so a binary search finds the last level within the limit.
        int lo = 0, hi = 255;
        while (lo < hi) {
            const int mid = (lo + hi + 1) / 2;
            if (shape(static_cast<float>(mid)) <= allowed) lo = mid; else hi = mid - 1;
        }
        return static_cast<uint8_t>(lo);
    }

    /// Refresh the brightness LUT alone, leaving the channel offsets untouched; order is the design: brightness, held under the limit's ceiling, is a linear pre-scale, the curve lands next, and the white split and the gain follow per light.
    void rebuildBrightness(uint8_t brightness) MM_NONBLOCKING {
        const int top8 = limitedTop(255), top16 = limitedTop(65535);
        const uint8_t held = std::min(brightness, brightnessCeiling());
        for (int v = 0; v < 256; v++) {
            const float out = shape(static_cast<float>(v) * held / 255.0f);   // the ceiling first, then the curve
            const bool lit = v > 0 && held > 0;
            briLut[v] = static_cast<uint8_t>(quantize(out, top8, lit));
            if (wantsTable() && lut16) lut16[v] = static_cast<uint16_t>(quantize(out * 257.0f, top16, lit));   // 255 * 257 = 65535
        }
    }

    /// Whether the 16-bit table is filled: a profile with fine roles, or a wide driver.
    bool wantsTable() const MM_NONBLOCKING { return hasFine || wide; }

    /// The curve applied to a linear 0..255 value, still on the 0..255 scale.
    float shape(float linear) const MM_NONBLOCKING {
        switch (curve) {
            case Curve::Cie:     return cieLuminance(linear) * 255.0f;
            case Curve::Gamma22: return powf(linear / 255.0f, 2.2f) * 255.0f;
            case Curve::Gamma28: return powf(linear / 255.0f, 2.8f) * 255.0f;
            case Curve::Linear:  break;
        }
        return linear;
    }

    /// Whether tables built under tops `top8` and `top16` are what a rebuild under the current limit gives: an unchanged top, or full white below the old top and within the new one, so every entry keeps its value.
    bool tablesHold(int top8, int top16) const MM_NONBLOCKING {
        const auto holds = [](int entry, int before, int now) { return before == now || (entry < before && entry <= now); };
        return holds(briLut[255], top8, limitedTop(255)) && (!(wantsTable() && lut16) || holds(lut16[255], top16, limitedTop(65535)));
    }

    /// The highest entry a table of `full` holds under the limit, rounded down, so full white stays within the budget after rounding.
    int limitedTop(int full) const MM_NONBLOCKING { return limit < 1.0f ? static_cast<int>(static_cast<float>(full) * limit) : full; }

    /// Round a curved value to an integer of at most `top`, keeping a lit input above zero so a fade-out does not snap off partway down.
    static int quantize(float out, int top, bool lit) MM_NONBLOCKING {
        int q = static_cast<int>(out + 0.5f);
        if (q <= 0 && lit) q = 1;
        return q > top ? top : q;
    }

    /// Whether any of these offsets is carried.
    static bool anyPresent(std::initializer_list<uint8_t> offsets) {
        for (const uint8_t o : offsets) if (o != kAbsent) return true;
        return false;
    }

    /// The channel count and each role's offset as one number (FNV-1a), for telling whether a rebuild changed any.
    static uint32_t layoutOf(const Correction& c, const uint8_t Correction::* const* offsetOf, size_t roles) {
        uint32_t hash = 2166136261u ^ c.outChannels;
        for (size_t r = 0; r < roles; r++) hash = (hash ^ (offsetOf[r] ? c.*offsetOf[r] : kAbsent)) * 16777619u;
        return hash;
    }

    /// Refresh the LUT and derive each channel offset from the role array (cold path): a role at channel i sets offset i, an absent role stays absent.
    void rebuild(uint8_t brightness, const ChannelRole* roles, uint8_t nChannels) {
        // The offset each role sets, in ChannelRole order; None sets nothing.
        static constexpr uint8_t Correction::* kOffsetOf[] = {
            nullptr, &Correction::offRed, &Correction::offGreen, &Correction::offBlue, &Correction::offWhite,
            &Correction::offWarmWhite, &Correction::offYellow, &Correction::offUV,
            &Correction::offPan, &Correction::offTilt, &Correction::offZoom, &Correction::offRotate, &Correction::offGobo,
            &Correction::offDimmer, &Correction::offRedFine, &Correction::offGreenFine, &Correction::offBlueFine,
            &Correction::offWhiteFine, &Correction::offWarmWhiteFine, &Correction::offPanFine, &Correction::offTiltFine,
            &Correction::offDimmerFine};
        static_assert(sizeof(kOffsetOf) / sizeof(kOffsetOf[0]) == kChannelRoleCount, "one offset per ChannelRole, in enum order");
        const uint32_t was = layoutOf(*this, kOffsetOf, kChannelRoleCount);
        for (auto m : kOffsetOf) if (m) this->*m = kAbsent;
        for (uint8_t i = 0; i < nChannels; i++) {
            const uint8_t r = static_cast<uint8_t>(roles[i]);
            if (r < kChannelRoleCount && kOffsetOf[r]) this->*kOffsetOf[r] = i;   // the last channel of a role wins
        }
        hasMotion = anyPresent({offPan, offTilt, offZoom, offRotate, offGobo});
        hasFine = anyPresent({offRedFine, offGreenFine, offBlueFine, offWhiteFine, offWarmWhiteFine, offDimmerFine});
        colorsOnly = !hasMotion && !hasFine && !anyPresent({offDimmer, offWhite, offWarmWhite, offYellow, offUV});
        plainRgb = colorsOnly && !wantsGains();
        outChannels = nChannels;
        resolveWhites();
        if (layoutOf(*this, kOffsetOf, kChannelRoleCount) != was) layoutChanged = true;
        fillGains(gainLut);
        // After the offsets: whether the 16-bit table is filled depends on hasFine.
        rebuildBrightness(brightness);
    }

    /// Fill gain lookup `into` with `gained` of every 8-bit value under each row's gain (cold path). A new table is filled before `gainLut` names it, since the other core's encoder reads it from then.
    void fillGains(uint8_t* into) const {
        if (!into) return;
        const uint8_t gain[kGainRows] = {gainRed, gainGreen, gainBlue, gainWhite};
        for (int row = 0; row < kGainRows; row++)
            for (int v = 0; v < 256; v++) into[row * 256 + v] = gained(static_cast<uint8_t>(v), gain[row]);
    }

    /// Turn the two temperatures into the dies' colors and note which dies the fixture carries (cold path), after the offsets it reads.
    void resolveWhites() {
        coldDie = WhiteDie::of(whiteKelvin);
        warmDie = WhiteDie::of(warmWhiteKelvin);
        hasCold = anyPresent({offWhite, offWhiteFine});
        hasWarm = anyPresent({offWarmWhite, offWarmWhiteFine});
        plainWhite = hasCold != hasWarm && (hasCold ? coldDie : warmDie).neutral();
        for (const uint8_t second : {uint8_t{2}, uint8_t{1}}) {
            dieSecond = second;
            dieDet = static_cast<int32_t>(warmDie.share[0]) * coldDie.share[second] - static_cast<int32_t>(warmDie.share[second]) * coldDie.share[0];
            if (dieDet != 0) break;
        }
    }

    /// Hot path: transform one source light into its output bytes, integer-only and allocation-free.
    inline void apply(const uint8_t* src, uint8_t* out, uint8_t srcChannels) const { applyThrough(briLut, src, out, srcChannels); }

    /// Hot path, wide drivers only: the same transform through the 16-bit table, one value per channel; needs `lut16`.
    inline void applyWide(const uint8_t* src, uint16_t* out, uint8_t srcChannels) const { applyThrough(lut16, src, out, srcChannels); }

    /// The transform through a curve table of either width, so the 8-bit and 16-bit outputs share every line. A remap, not a copy: the layer's packed slots become the fixture's own offsets.
    template <typename T>
    inline void MM_RAMFUNC applyThrough(const T* table, const uint8_t* src, T* out, uint8_t srcChannels) const {
        // A plain strip: the curve on each color and nothing optional, the drivers' commonest light.
        if (plainRgb) { writePlain(table, src, out); return; }
        T lit[5];   // red, green, blue, the cold die and the warm die
        if (colorsOnly) { lit[0] = table[src[0]]; lit[1] = table[src[1]]; lit[2] = table[src[2]]; writeLit(lit, out, 3); return; }
        // Wide open, and written every frame, so a profile declaring one cannot be silently unlit.
        if (offDimmer != kAbsent) out[offDimmer] = static_cast<T>(~T{0});
        // A held rig's aim stays off the wire, so a fixture keeps its position: the Drivers card's flag, read here.
        if (hasMotion && srcChannels != 0 && !OutputCommon::current().motionHeld) writeMotion(src, out, srcChannels);
        // The steps from here inline, so they are RAM-resident with this function; a two-die split and the fine bytes, which few lights take, stay calls.
        writeAccents(table, src, out);
        emitted(table, src, lit);
        writeLit(lit, out, 5);
        if constexpr (sizeof(T) == 1) { if (hasFine) applyFine(src, out); }
    }

    /// Hot path step: a strip of red, green and blue at no gain, each color through the curve ONCE.
    template <typename T>
    [[gnu::always_inline]] inline void writePlain(const T* table, const uint8_t* src, T* out) const {
        if (offRed != kAbsent)   out[offRed] = table[src[0]];
        if (offGreen != kAbsent) out[offGreen] = table[src[1]];
        if (offBlue != kAbsent)  out[offBlue] = table[src[2]];
    }

    /// Hot path step: the aim, unscaled and by ASSIGNMENT, since additive semantics do not apply to positional signals.
    template <typename T>
    inline void writeMotion(const uint8_t* src, T* out, uint8_t srcChannels) const {
        constexpr T kFull = static_cast<T>(~T{0});   // 255 or 65535
        // Read the LAYER slot, write the FIXTURE channel: two layouts, mapped here.
        const bool present[5] = {offPan != kAbsent, offTilt != kAbsent, offZoom != kAbsent,
                                 offRotate != kAbsent, offGobo != kAbsent};
        const uint8_t chan[5] = {offPan, offTilt, offZoom, offRotate, offGobo};
        FixtureChannels::forEachMotionSlot(present, [&](uint8_t role, uint8_t slot) {
            if (slot < srcChannels) out[chan[role]] = static_cast<T>(src[slot] * (kFull / 255));
        });
        // The 8-bit aim widened by repeating its byte, so 255 reaches the fixture's 65535 rather than 65280.
        if (offPanFine != kAbsent && offPan != kAbsent)   out[offPanFine] = out[offPan];
        if (offTiltFine != kAbsent && offTilt != kAbsent) out[offTiltFine] = out[offTilt];
    }

    /// Hot path step: yellow and UV, read from the color as drawn, 0 with white synthesis off since the buffer is reused.
    template <typename T>
    [[gnu::always_inline]] inline void writeAccents(const T* table, const uint8_t* src, T* out) const {
        const bool on = whiteMode != WhiteMode::None;
        if (offYellow != kAbsent) out[offYellow] = on ? table[yellowOf(src)] : T{0};
        if (offUV != kAbsent) out[offUV] = on ? table[uvOf(src)] : T{0};
    }

    /// Yellow ≈ min(R,G), the shared red and green.
    [[gnu::always_inline]] static inline uint8_t yellowOf(const uint8_t* src) { return std::min(src[0], src[1]); }
    /// UV is driven from the blue with no red or green to pair with, so it stays dark on warm colors.
    [[gnu::always_inline]] static inline uint8_t uvOf(const uint8_t* src) { return static_cast<uint8_t>(src[2] - std::min(src[2], std::max(src[0], src[1]))); }

    /// Hot path step: one light as EMITTED light, after brightness and the curve: red, green, blue, the cold die and the warm die. The white math runs here, where values add as light does, so Accurate keeps the color under any curve.
    template <typename T>
    [[gnu::always_inline]] inline void emitted(const T* table, const uint8_t* src, T* lit) const {
        lit[0] = table[src[0]];
        lit[1] = table[src[1]];
        lit[2] = table[src[2]];
        lit[3] = lit[4] = 0;   // None keeps both dies dark, and writes that 0 into the reused buffer
        whites(lit);
    }

    /// Hot path step: the white dies' light out of an emitted red, green and blue, by the white mode.
    template <typename T>
    [[gnu::always_inline]] inline void whites(T* lit) const {
        if (whiteMode == WhiteMode::None || !(hasCold || hasWarm)) return;
        splitWhites(lit[0], lit[1], lit[2], lit[3], lit[4]);
        if (whiteMode == WhiteMode::Accurate) takeWhitesOut(lit);
    }

    /// The most one light emits against every die it has at full, which the current budget prices a light by (cold path): 1 on an RGB strip, 1/2 where Accurate moves white onto the white die. A light lacking red, green or blue prices as full.
    float worstShare() const {
        const bool die[7] = {anyPresent({offRed, offRedFine}), anyPresent({offGreen, offGreenFine}), anyPresent({offBlue, offBlueFine}), hasCold, hasWarm, offYellow != kAbsent, offUV != kAbsent};
        if (!(die[0] && die[1] && die[2])) return 1.0f;
        int worst = 0;   // the seven full colors answer: with red, green and blue the emitted sum peaks at one of them
        for (uint8_t color = 1; color < 8; color++) worst = std::max(worst, emittedAt(color, die));
        return static_cast<float>(worst) / (255.0f * static_cast<float>(std::count(die, die + 7, true)));
    }

    /// What full color `color` emits (bit 0 red, bit 1 green, bit 2 blue), summed over the dies the light has.
    int emittedAt(uint8_t color, const bool* die) const {
        const uint8_t src[3] = {static_cast<uint8_t>(color & 1 ? 255 : 0), static_cast<uint8_t>(color & 2 ? 255 : 0), static_cast<uint8_t>(color & 4 ? 255 : 0)};
        uint8_t lit[7] = {src[0], src[1], src[2], 0, 0, 0, 0};
        whites(lit);
        if (whiteMode != WhiteMode::None) { lit[5] = yellowOf(src); lit[6] = uvOf(src); }
        int sum = 0;
        for (int k = 0; k < 7; k++) sum += die[k] ? lit[k] : 0;
        return sum;
    }

    /// Hot path step: the first `count` emitted values under their channels' gains, at the fixture's own offsets: through the lookup for an 8-bit output that has one, else the multiply.
    template <typename T>
    [[gnu::always_inline]] inline void writeLit(const T* lit, T* out, int count) const {
        const uint8_t at[5] = {offRed, offGreen, offBlue, offWhite, offWarmWhite};
        // Read once: a rebuild on another task may take the lookup away meanwhile. A 16-bit output has none.
        if (const uint8_t* lut = sizeof(T) == 1 ? gainLut : nullptr) {
            for (int k = 0; k < count; k++) if (at[k] != kAbsent) out[at[k]] = lut[kGainRow[k] + lit[k]];
            return;
        }
        const uint8_t gain[5] = {gainRed, gainGreen, gainBlue, gainWhite, gainWhite};   // one gain for both white dies
        for (int k = 0; k < count; k++) if (at[k] != kAbsent) out[at[k]] = gained(lit[k], gain[k]);
    }

    /// An emitted value under a gain, rounded; a lit value under a gain above 0 stays lit, so a fade-out does not snap one channel off before the others.
    template <typename T>
    [[gnu::always_inline]] static inline T gained(T lit, uint8_t gain) {
        if (gain == 255) return lit;
        const uint32_t scaled = (static_cast<uint32_t>(lit) * gain + 127) / 255;
        return static_cast<T>(std::max<uint32_t>(scaled, lit != 0 && gain != 0));
    }

    /// Hot path step: how much of a color each white die carries. One die takes all that fits it, a neutral one the smallest of red, green and blue; two dies share it.
    template <typename V>
    [[gnu::always_inline]] inline void splitWhites(V r, V g, V b, V& cold, V& warm) const {
        if (plainWhite) { (hasCold ? cold : warm) = std::min(r, std::min(g, b)); return; }
        if (hasCold && hasWarm) { splitTwoDies(r, g, b, cold, warm); return; }
        if (hasCold) cold = coldDie.fit(r, g, b);
        if (hasWarm) warm = warmDie.fit(r, g, b);
    }

    /// Hot path step: a color shared by two dies by its warmth, solved where red and a second channel both run out (Cramer's rule), then held to the third. A color beyond one die's warmth is that die's alone.
    template <typename V>
    inline void splitTwoDies(V r, V g, V b, V& cold, V& warm) const {
        using Wide = std::conditional_t<sizeof(V) == 1, int32_t, int64_t>;   // a 16-bit value times a share times 256 passes 32 bits
        // Read once: a rebuild on another task may write both meanwhile, and the divisor is the value tested.
        const int32_t crossed = dieDet;
        const uint8_t second = dieSecond == 1 ? 1 : 2, third = static_cast<uint8_t>(3 - second);
        // Two dies of one color share the light evenly.
        if (crossed == 0) { cold = warm = static_cast<V>(coldDie.fit(r, g, b) / 2); return; }
        const Wide v[3] = {r, g, b};
        const Wide sign = crossed < 0 ? -1 : 1;
        const Wide nWarm = sign * (v[0] * coldDie.share[second] - v[second] * coldDie.share[0]);
        const Wide nCold = sign * (v[second] * warmDie.share[0] - v[0] * warmDie.share[second]);
        if (nWarm <= 0) { cold = coldDie.fit(r, g, b); return; }
        if (nCold <= 0) { warm = warmDie.fit(r, g, b); return; }
        const Wide det = sign * crossed;
        Wide a = nWarm * 256 / det, c = nCold * 256 / det;
        const Wide rest = (a * warmDie.share[third] + c * coldDie.share[third]) >> 8;
        if (rest > v[third]) { a = a * v[third] / rest; c = c * v[third] / rest; }
        const Wide full = static_cast<V>(~V{0});
        warm = static_cast<V>(std::min(a, full));
        cold = static_cast<V>(std::min(c, full));
    }

    /// Hot path step: the light the white dies carry, taken out of red, green and blue, so the fixture emits the color the effect drew.
    template <typename V>
    [[gnu::always_inline]] inline void takeWhitesOut(V* lit) const {
        for (int k = 0; k < 3; k++) {
            const uint32_t carried = (lit[3] * uint32_t{coldDie.share[k]} + lit[4] * uint32_t{warmDie.share[k]}) >> 8;
            lit[k] = static_cast<V>(lit[k] - std::min<uint32_t>(lit[k], carried));
        }
    }

    /// Hot path, 16-bit profiles only: each color channel with a fine role as its high and low byte, the same math run at 16 bits, and a fine dimmer wide open.
    void applyFine(const uint8_t* src, uint8_t* out) const {
        if (offDimmerFine != kAbsent) out[offDimmerFine] = 255;   // wide open is 65535, not 65280
        uint16_t lit[5] = {};
        if (lut16) emitted(lut16, src, lit);
        const uint8_t gain[5] = {gainRed, gainGreen, gainBlue, gainWhite, gainWhite};
        const uint8_t coarse[5] = {offRed, offGreen, offBlue, offWhite, offWarmWhite};
        const uint8_t fine[5] = {offRedFine, offGreenFine, offBlueFine, offWhiteFine, offWarmWhiteFine};
        for (uint8_t k = 0; k < 5; k++) {
            if (fine[k] == kAbsent) continue;
            // Without its table (an allocation that failed) the channel stays 8-bit: the coarse byte as written, the fine one 0.
            if (!lut16) { out[fine[k]] = 0; continue; }
            const uint16_t q = gained(lit[k], gain[k]);
            if (coarse[k] != kAbsent) out[coarse[k]] = static_cast<uint8_t>(q >> 8);
            out[fine[k]] = static_cast<uint8_t>(q & 0xFF);
        }
    }
};

} // namespace mm
