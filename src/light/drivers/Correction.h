#pragma once

#include <cmath>   // powf: the gamma presets, off the per-frame path; the soft start rebakes them each tick for five seconds
#include "platform/nonblocking.h"   // MM_NONBLOCKING: the brightness table rebakes on the soft start's tick
#include "platform_config.h"   // MM_RAMFUNC: the ring's refill interrupt corrects every light it encodes

#include <algorithm>   // std::min, std::max: the synthesized emitters
#include <cstdint>
#include <initializer_list>   // anyPresent: the offsets a fixture may carry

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
    uint8_t spare[3] = {0, 0, 0};          ///< 255 for a channel the die lacks, which then limits no fit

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
            d.spare[k] = share ? 0 : 255;   // a die under 1,900 K has no blue, so a color with no blue still fits it
        }
        return d;
    }

    /// Whether the die equals red, green and blue in equal parts, which fits a light with one minimum.
    constexpr bool neutral() const { return share[0] == 256 && share[1] == 256 && share[2] == 256; }

    /// The most of this die a color holds, 0..255: the channel that runs out first decides.
    constexpr uint8_t fit(uint8_t r, uint8_t g, uint8_t b) const {
        const uint32_t fits[3] = {((r * inv[0]) >> 8) | spare[0], ((g * inv[1]) >> 8) | spare[1], ((b * inv[2]) >> 8) | spare[2]};
        const uint32_t w = std::min(std::min(fits[0], fits[1]), std::min<uint32_t>(fits[2], 255u));
        return static_cast<uint8_t>(w);
    }
};

/// What a correction resolves to, copied whole: the curve's table, the gains and the channel offsets.
struct CorrectionData {
    /// Marks a role this light does not carry.
    static constexpr uint8_t kAbsent = 255;   // color role not carried by this light

    /// How many gained rows the tables carry: red, green, blue and the white dies.
    static constexpr uint8_t kGainRows = 4;

    /// The tables one light is read through, so a channel's gain costs a pointer at rebuild and nothing per light.
    template <typename T>
    struct Tables {
        const T* base = nullptr;    ///< the ungained curve, which amber, UV and every channel at gain 255 read
        const T* red = nullptr;     ///< the red die's table, gained or the curve itself
        const T* green = nullptr;   ///< the green die's
        const T* blue = nullptr;    ///< the blue die's
        const T* white = nullptr;   ///< both white dies, which the RGB gains do not reach
    };

    /// The perceptual curve the output LUT is filled through; Linear is a requirement, not a fallback, since correcting twice darkens as the square.
    enum class Curve : uint8_t { Cie = 0, Gamma22, Gamma28, Linear };

    uint8_t briLut[256] = {};       // briLut[v] = curve(v * brightness / 255)
    /// The same curve to 16 bits, filled only when the table is wanted; the driver owns the 256 entries.
    uint16_t* lut16 = nullptr;
    /// Set by a driver whose output resolves more than a byte, so the 16-bit table is filled whatever the profile.
    bool wide = false;
    /// The fixture profile's per-channel gain, 255 where the LED type needs none. Applied after the curve, so the value means emitted light: green at 128 is half the green.
    uint8_t gainRed = 255, gainGreen = 255, gainBlue = 255, gainWhite = 255;
    /// The gained tables, `kGainRows` of 256, which a driver allocates only for a profile that carries a gain; null leaves every channel on the ungained curve.
    uint8_t* gainLut = nullptr;
    /// The same to 16 bits, so a wide output keeps its full resolution rather than the 8-bit table's levels.
    uint16_t* gainLut16 = nullptr;
    /// Which curve the brightness rebuild fills through; a driver's setting, not a global one.
    Curve curve = Curve::Cie;
    /// The current limit: the share of full white this output may emit, which sets the brightness ceiling, so brightness below it stays as it is and brightness above it stops there.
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
    /// Hold the rig's aim, so motion stops reaching the wire and a fixture keeps its position; a plain byte, since one frame late costs nothing.
    bool motionHeld = false;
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
    /// Whether the fixture carries red, green and blue alone, resolved at rebuild so a plain strip skips every optional role per light.
    bool plainRgb = true;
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
    /// The two dies' red and blue shares crossed, which a light's split between them divides by; 0 when the dies are one color.
    int32_t dieDet = 0;
};

/// The transform itself, its offsets derived cold from the role array so the hot path stays an indexed store per channel.
struct Correction : CorrectionData {
    /// A plain RGB strip on the CIE curve, every table on that curve.
    Correction() = default;
    /// A copy resolves its own tables, since the ungained ones point into the curve each correction carries.
    Correction(const Correction& o) : CorrectionData(o) { resolveTables(); }
    /// The same on assignment, which is how a driver is handed a correction.
    Correction& operator=(const Correction& o) {
        CorrectionData::operator=(o);
        resolveTables();
        return *this;
    }

    /// The 8-bit tables one light is read through, resolved at rebuild: each channel's gained row, or the curve itself.
    Tables<uint8_t> t8{briLut, briLut, briLut, briLut, briLut};
    /// The same to 16 bits, each row null where no table is filled, which leaves that channel 8-bit.
    Tables<uint16_t> t16{};

    /// CIE 1931 lightness, inverted: a control position to a luminance fraction; the constants place the toe so the two segments meet in slope.
    static float cieLuminance(float control255) MM_NONBLOCKING {
        const float L = control255 * 100.0f / 255.0f;
        return (L <= 8.0f) ? (L / 903.3f)
                           : ((L + 16.0f) / 116.0f) * ((L + 16.0f) / 116.0f) * ((L + 16.0f) / 116.0f);
    }


    /// Whether any channel carries a gain, so a driver allocates the gained tables only for a profile that needs them.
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

    /// Refresh the brightness LUT alone, leaving the channel offsets untouched; order is the design: brightness, held under the limit's ceiling, is a linear pre-scale, the curve lands next, then the gain, on emitted light.
    void rebuildBrightness(uint8_t brightness) MM_NONBLOCKING {
        const uint8_t gain[kGainRows] = {gainRed, gainGreen, gainBlue, gainWhite};
        const int top8 = limitedTop(255), top16 = limitedTop(65535);
        const uint8_t held = std::min(brightness, brightnessCeiling());
        for (int v = 0; v < 256; v++) {
            const float out = shape(static_cast<float>(v) * held / 255.0f);   // the ceiling first, then the curve
            const bool lit = v > 0 && held > 0;
            briLut[v] = static_cast<uint8_t>(quantize(out, top8, lit));
            if (wantsTable() && lut16) lut16[v] = static_cast<uint16_t>(quantize(out * 257.0f, top16, lit));   // 255 * 257 = 65535
            for (uint8_t g = 0; g < kGainRows; g++) {
                // From the curve's own float, so the gain does not quantize a value the curve already rounded.
                const float scaled = out * gain[g] / 255.0f;
                const bool onAtAll = lit && gain[g] > 0;
                if (gainLut) gainLut[g * 256 + v] = static_cast<uint8_t>(quantize(scaled, top8, onAtAll));
                if (gainLut16) gainLut16[g * 256 + v] = static_cast<uint16_t>(quantize(scaled * 257.0f, top16, onAtAll));
            }
        }
        resolveTables();
    }

    /// Point each channel at its gained row, or at the curve where its gain is 255 or the gained tables are absent, so a light reads its table without a test.
    void resolveTables() MM_NONBLOCKING {
        const uint8_t gain[kGainRows] = {gainRed, gainGreen, gainBlue, gainWhite};
        const uint8_t* row8[kGainRows];
        const uint16_t* row16[kGainRows];
        for (uint8_t g = 0; g < kGainRows; g++) {
            const bool gained = gain[g] != 255;
            row8[g] = gained && gainLut ? gainLut + g * 256 : briLut;
            row16[g] = gained && gainLut16 ? gainLut16 + g * 256 : lut16;
        }
        t8 = Tables<uint8_t>{briLut, row8[0], row8[1], row8[2], row8[3]};
        t16 = Tables<uint16_t>{lut16, row16[0], row16[1], row16[2], row16[3]};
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
        plainRgb = !hasMotion && !hasFine && offDimmer == kAbsent && !anyPresent({offWhite, offWarmWhite, offYellow, offUV});
        outChannels = nChannels;
        resolveWhites();
        if (layoutOf(*this, kOffsetOf, kChannelRoleCount) != was) layoutChanged = true;
        // After the offsets: whether the 16-bit table is filled depends on hasFine.
        rebuildBrightness(brightness);
    }

    /// Turn the two temperatures into the dies' colors and note which dies the fixture carries (cold path), after the offsets it reads.
    void resolveWhites() {
        coldDie = WhiteDie::of(whiteKelvin);
        warmDie = WhiteDie::of(warmWhiteKelvin);
        hasCold = anyPresent({offWhite, offWhiteFine});
        hasWarm = anyPresent({offWarmWhite, offWarmWhiteFine});
        plainWhite = hasCold != hasWarm && (hasCold ? coldDie : warmDie).neutral();
        dieDet = static_cast<int32_t>(warmDie.share[0]) * coldDie.share[2] - static_cast<int32_t>(warmDie.share[2]) * coldDie.share[0];
    }

    /// Hot path: transform one source light into its output bytes, integer-only and allocation-free.
    inline void apply(const uint8_t* src, uint8_t* out, uint8_t srcChannels) const { applyThrough(t8, src, out, srcChannels); }

    /// Hot path, wide drivers only: the same transform through the 16-bit table, one value per channel; needs `lut16`.
    inline void applyWide(const uint8_t* src, uint16_t* out, uint8_t srcChannels) const { applyThrough(t16, src, out, srcChannels); }

    /// The transform through a curve table of either width, so the 8-bit and 16-bit outputs share every line. A remap, not a copy: the layer's packed slots become the fixture's own offsets.
    template <typename T>
    inline void MM_RAMFUNC applyThrough(const Tables<T>& t, const uint8_t* src, T* out, uint8_t srcChannels) const {
        // A plain strip: the curve on each color and nothing optional, the drivers' commonest light.
        if (plainRgb) { writeColors(t, src[0], src[1], src[2], out); return; }
        // Wide open, and written every frame, so a profile declaring one cannot be silently unlit.
        if (offDimmer != kAbsent) out[offDimmer] = static_cast<T>(~T{0});
        if (hasMotion && srcChannels != 0 && !motionHeld) writeMotion(src, out, srcChannels);
        // The white math runs on the LINEAR source: on curved values it would not mean what it says.
        uint8_t r = src[0];
        uint8_t g = src[1];
        uint8_t b = src[2];
        uint8_t cold = 0, warm = 0;
        writeWhites(t, r, g, b, out, cold, warm);
        writeColors(t, r, g, b, out);
        if constexpr (sizeof(T) == 1) { if (hasFine) applyFine(r, g, b, cold, warm, out); }
    }

    /// Hot path step: the curve on each color, applied ONCE, since everything before it is linear light.
    template <typename T>
    inline void writeColors(const Tables<T>& t, uint8_t r, uint8_t g, uint8_t b, T* out) const {
        if (offRed != kAbsent)   out[offRed] = t.red[r];
        if (offGreen != kAbsent) out[offGreen] = t.green[g];
        if (offBlue != kAbsent)  out[offBlue] = t.blue[b];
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

    /// Hot path step: every synthesized emitter from the linear color, giving what each white die carries (0 when none is synthesized). Accurate mode takes that light out of `r`, `g` and `b`.
    template <typename T>
    inline void writeWhites(const Tables<T>& t, uint8_t& r, uint8_t& g, uint8_t& b, T* out, uint8_t& cold, uint8_t& warm) const {
        // One gate for every synthesised emitter; None zeroes them, since the buffer is reused.
        if (whiteMode == WhiteMode::None) { zeroWhites(out); return; }
        mixWhites(t, r, g, b, out, cold, warm);
    }

    /// Hot path step: the synthesized emitters at 0, for a reused buffer with white synthesis off.
    template <typename T>
    inline void zeroWhites(T* out) const {
        if (offWhite != kAbsent)     out[offWhite] = 0;
        if (offWarmWhite != kAbsent) out[offWarmWhite] = 0;
        if (offYellow != kAbsent)    out[offYellow] = 0;
        if (offUV != kAbsent)        out[offUV] = 0;
    }

    /// Hot path step: yellow, UV and the white dies from the linear color, giving what each die carries.
    template <typename T>
    inline void mixWhites(const Tables<T>& t, uint8_t& r, uint8_t& g, uint8_t& b, T* out, uint8_t& cold, uint8_t& warm) const {
        // Yellow and UV read the color before the whites take their part: yellow ≈ min(R,G), the shared red and green.
        if (offYellow != kAbsent) out[offYellow] = t.base[std::min(r, g)];
        // UV is driven from the blue with no red or green to pair with, so it stays dark on warm colors.
        if (offUV != kAbsent) out[offUV] = t.base[b - std::min(b, std::max(r, g))];
        // The whites last: they are the only emitters that rebalance RGB, and a light with no white LED skips them.
        if (!hasCold && !hasWarm) return;
        splitWhites(r, g, b, cold, warm);
        if (whiteMode == WhiteMode::Accurate) takeWhitesOut(r, g, b, cold, warm);
        if (offWhite != kAbsent)     out[offWhite] = t.white[cold];
        if (offWarmWhite != kAbsent) out[offWarmWhite] = t.white[warm];
    }

    /// Hot path step: how much of a color each white die carries. One die takes all that fits it, a neutral one the smallest of red, green and blue; two dies share it.
    inline void splitWhites(uint8_t r, uint8_t g, uint8_t b, uint8_t& cold, uint8_t& warm) const {
        if (plainWhite) { (hasCold ? cold : warm) = std::min(r, std::min(g, b)); return; }
        if (hasCold && hasWarm) { splitTwoDies(r, g, b, cold, warm); return; }
        if (hasCold) cold = coldDie.fit(r, g, b);
        if (hasWarm) warm = warmDie.fit(r, g, b);
    }

    /// Hot path step: a color shared by two dies by its warmth, solved where red and blue both run out (Cramer's rule), then held to the green. A color beyond one die's warmth is that die's alone.
    inline void splitTwoDies(uint8_t r, uint8_t g, uint8_t b, uint8_t& cold, uint8_t& warm) const {
        // Two dies of one color share the light evenly.
        if (dieDet == 0) { cold = warm = static_cast<uint8_t>(coldDie.fit(r, g, b) / 2); return; }
        const int32_t sign = dieDet < 0 ? -1 : 1;
        const int32_t nWarm = sign * (static_cast<int32_t>(r) * coldDie.share[2] - static_cast<int32_t>(b) * coldDie.share[0]);
        const int32_t nCold = sign * (static_cast<int32_t>(b) * warmDie.share[0] - static_cast<int32_t>(r) * warmDie.share[2]);
        if (nWarm <= 0) { cold = coldDie.fit(r, g, b); return; }
        if (nCold <= 0) { warm = warmDie.fit(r, g, b); return; }
        const int32_t det = sign * dieDet;
        int32_t a = nWarm * 256 / det, c = nCold * 256 / det;
        const int32_t green = (a * warmDie.share[1] + c * coldDie.share[1]) >> 8;
        if (green > g) { a = a * g / green; c = c * g / green; }
        warm = static_cast<uint8_t>(std::min<int32_t>(a, 255));
        cold = static_cast<uint8_t>(std::min<int32_t>(c, 255));
    }

    /// Hot path step: the light the white dies carry, taken out of red, green and blue, so the color stays what the effect drew.
    inline void takeWhitesOut(uint8_t& r, uint8_t& g, uint8_t& b, uint8_t cold, uint8_t warm) const {
        uint8_t* const channel[3] = {&r, &g, &b};
        for (int k = 0; k < 3; k++) {
            const uint32_t lit = (cold * coldDie.share[k] + warm * warmDie.share[k]) >> 8;
            *channel[k] = static_cast<uint8_t>(*channel[k] - std::min<uint32_t>(*channel[k], lit));
        }
    }

    /// Hot path, 16-bit profiles only: each color channel with a fine role as its high and low byte from the same table, and a fine dimmer wide open.
    void applyFine(uint8_t r, uint8_t g, uint8_t b, uint8_t cold, uint8_t warm, uint8_t* out) const {
        if (offDimmerFine != kAbsent) out[offDimmerFine] = 255;   // wide open is 65535, not 65280
        const uint8_t value[5] = {r, g, b, cold, warm};   // each white die's own part, 0 when none is synthesized
        // Each channel's own gained table, so a fine channel is gained exactly as an 8-bit one and at full resolution.
        const Tables<uint16_t>& w16 = t16;
        const Tables<uint8_t>& n8 = t8;
        const uint16_t* wide16[5] = {w16.red, w16.green, w16.blue, w16.white, w16.white};
        const uint8_t* narrow8[5] = {n8.red, n8.green, n8.blue, n8.white, n8.white};
        const uint8_t coarse[5] = {offRed, offGreen, offBlue, offWhite, offWarmWhite};
        const uint8_t fine[5] = {offRedFine, offGreenFine, offBlueFine, offWhiteFine, offWarmWhiteFine};
        for (uint8_t k = 0; k < 5; k++) {
            if (fine[k] == kAbsent) continue;
            // Without its table (an allocation that failed) the channel stays 8-bit: the coarse byte as written, the fine one 0.
            const uint16_t q = wide16[k] ? wide16[k][value[k]] : static_cast<uint16_t>(narrow8[k][value[k]] << 8);
            if (coarse[k] != kAbsent) out[coarse[k]] = static_cast<uint8_t>(q >> 8);
            out[fine[k]] = static_cast<uint8_t>(q & 0xFF);
        }
    }
};

} // namespace mm
