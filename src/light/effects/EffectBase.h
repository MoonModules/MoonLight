#pragma once

#include "core/module/MoonModule.h"
#include "core/util/ActiveInstance.h"   // the seat the Effects card's tempo and density are read at
#include "light/util/light_types.h" // lengthType, nrOfLightsType, Dim

#include <cstdint>

namespace mm::draw { struct Canvas; }   // draw.h comes in at the bottom, so the accessor's return type is declared here

namespace mm {

class Layer; // forward declaration, defined in light/layers/Layer.h and included at the bottom

/// An effect draws: each frame it writes a color per light into its @ref Layer's buffer, which modifiers reshape and a driver sends out.
///
/// Effects are built from the shared [power functions](https://moonmodules.org/MoonLight/moonmodules/light/power-functions.html), the drawing, field and motion routines every effect composes. One that names an index color reads the global palette, the `palette` control on @ref Drivers.
///
/// Each card's emoji are its tags, as the [tag emoji legend](https://moonmodules.org/MoonLight/explanation/architecture/index.html#tag-emoji-legend) explains, and its dimension is its native axes: a Layer extrudes a lower-dimensional effect onto a bigger grid.
///
/// @technical
///
/// ## Writing an effect
///
/// Derive from EffectBase and include this one file, the whole surface an effect may use. A scripted MoonLive effect gets the same one, and an effect needing more adds one include. EffectBase holds no picture state of its own: its accessors forward to the parent Layer, the one holder of the extents. `DriverBase` does the same for drivers.
///
/// ## Animation
///
/// An effect that moves follows the Effects card's `tempo()` and says what a beat moves; one that lights a share of its lights follows the card's `density()`. Both are shown on that card alone, as the palette is on the Drivers card, so an effect's own card holds what only that effect has, and both are read where the card seats them, one value with no copy.
///
/// A reference effect's card says which of the two it follows, on its status line.
///
/// Speed controls use BPM, so 60 BPM is one beat a second, and animation follows `elapsed()` rather than a frame count, so speed holds at any frame rate. Multiply a time offset by the panel dimension, or a large display looks sluggish.
///
/// ## Why the helper includes sit at the bottom
///
/// Layer.h includes this file, since a Layer holds effect children, so this file forward-declares Layer and pulls Layer.h in once the class is complete. Layer.h re-enters harmlessly through its include guard and defines the accessor bodies.
class EffectBase : public MoonModule {
public:
    /// An effect, so a layer accepts it as a child.
    ModuleRole role() const MM_NONBLOCKING override { return ModuleRole::Effect; }

    /// Which axes the effect iterates, read at frame time: a hardcoded bound is a buffer overrun.
    virtual Dim dimensions() const { return Dim::D3; }

    /// How many times the effect reached its own end, as a recorded show its last frame, which a playlist item playing until its look ends moves on at; an endless effect answers 0.
    virtual uint32_t ends() const MM_NONBLOCKING { return 0; }

    /// Whether the frame arrives in the order the lights are wired, so a layer showing it alone hands it to the output unmapped.
    virtual bool deliversWiringOrder() const MM_NONBLOCKING { return false; }
    /// Copy that wiring-order frame into the output, all of it when `force` says the output holds something else.
    virtual void copyWiringFrame(uint8_t* /*out*/, size_t /*bytes*/, bool /*force*/) {}

    /// Structural work this effect's tick decided on, run on the render loop before the next frame renders: create, destroy and reparent belong to a serial phase, so they wait for the render loop.
    virtual void applyPending() {}

    /// The parent, always a Layer, defined in Layer.h once Layer is complete.
    Layer* layer() const;

    /// The layer's pixel buffer, sized to width x height x depth x channels.
    uint8_t* buffer();
    /// Lights along x.
    lengthType width() const;
    /// Lights along y.
    lengthType height() const;
    /// Lights along z, which is 1 on a panel or a strip.
    lengthType depth() const;
    /// Bytes each light occupies in the buffer.
    uint8_t channelsPerLight() const;
    /// Lights in the whole layer.
    nrOfLightsType nrOfLights() const;
    /// Milliseconds since render start, which @xref{animation|animation} follows rather than a frame count.
    uint32_t elapsed() const;
    /// This frame's length in local milliseconds, 0 on the first: the step for anything integrated frame by frame, which a fleet-clock step leaves alone.
    uint32_t frameMs() const MM_NONBLOCKING;

    /// The Effects card's tempo in beats a minute, which an effect that moves follows; 0 holds it still. The read is noted, so the card says it follows.
    uint8_t tempo() MM_NONBLOCKING { follows_ |= kFollowsTempo; return common().tempo; }
    /// The Effects card's density in percent, the share of its lights an effect lights; noted as `tempo()` is.
    uint8_t density() MM_NONBLOCKING { follows_ |= kFollowsDensity; return common().density; }
    /// What the seated Effects card holds for every effect, and the starting values where no card is seated.
    static EffectsCommon common() MM_NONBLOCKING {
        const EffectsCommon* c = ActiveInstance<EffectsCommon>::active();
        return c ? *c : EffectsCommon{};
    }
    /// A density in percent as a share of 255, rounded: 0 at 0, 128 at 50, 255 at 100.
    static constexpr uint8_t densityShare(uint8_t percent) { return static_cast<uint8_t>((static_cast<uint32_t>(percent > 100 ? 100 : percent) * 255u + 50u) / 100u); }

    /// How much of a wall of several devices this effect computes: mirrored draws this device's lights as their own whole picture, region draws them as their part of the wall's one picture.
    enum class Footprint : uint8_t { Mirrored, Region };
    /// This effect's footprint, mirrored unless its split-equals-whole test shows its parts make the whole.
    virtual Footprint footprint() const MM_NONBLOCKING { return Footprint::Mirrored; }

    /// The layer's surface as one value, placed in the wall for a region effect, read once a frame since extents can change between ticks.
    mm::draw::Canvas canvas();
    /// `dimensions()` as the layer read it before this frame's tick, which `canvas()` shapes a region picture by: a stored value keeps `canvas()` a call the compiler verifies as nonblocking.
    Dim drawn = Dim::D3;

    /// Aim a fixture, a no-op on an absent channel, and never scaled by brightness.
    void setPan(nrOfLightsType index, uint8_t value);
    /// Tilt the fixture, under the same contract as `setPan`.
    void setTilt(nrOfLightsType index, uint8_t value);
    /// Zoom the beam, under the same contract as `setPan`.
    void setZoom(nrOfLightsType index, uint8_t value);
    /// Spin the gobo or prism, under the same contract as `setPan`.
    void setRotate(nrOfLightsType index, uint8_t value);
    /// Select the gobo pattern, whose byte is a range per slot on most heads rather than an index.
    void setGobo(nrOfLightsType index, uint8_t value);

    /// True when the lights carry pan or tilt, so an effect can skip motion math on a strip.
    bool movable() const;

    /// True when the lights carry a gobo or rotate channel, which plenty of moving heads lack.
    bool hasBeam() const;

protected:
    /// Start a frame's note of what it follows.
    void followsNone() MM_NONBLOCKING { follows_ = 0; }
    /// Say on the card which of the Effects card's two this frame read, when that changed and the status line is free or this note's: an effect's own status stays.
    void showFollows() MM_NONBLOCKING {
        if (follows_ == shownFollows_ || status() != kFollowLines[shownFollows_]) return;
        shownFollows_ = follows_;
        if (follows_) setStatus(kFollowLines[follows_]);
        else clearStatus();
    }

private:
    static constexpr uint8_t kFollowsTempo = 1, kFollowsDensity = 2;
    static constexpr const char* kFollowLines[] = {nullptr, "follows tempo", "follows density", "follows tempo and density"};   ///< by the two bits above
    uint8_t follows_ = 0;        ///< which of the Effects card's two this frame read
    uint8_t shownFollows_ = 0;   ///< what the card's status line says of it
};

} // namespace mm

// The effect author's helper surface (@xref{writing-an-effect}), pulled in after the class: @xref{why-the-helper-includes-sit-at-the-bottom}.
#include "light/layers/Layer.h"   // EffectBase's out-of-line accessors
#include "light/powerfunctions/draw.h"           // draw::pixel / fill / line / fade / blur: write pixels by coordinate
#include "light/util/Palette.h"        // colorFromPalette, Palettes::active: the palette system
#include "core/util/math8.h"           // beat8 / beatsin8 / sin8 / random8: the integer animation helpers
#include "core/util/noise.h"           // inoise8: the shared gradient-noise field
#include "core/util/color.h"           // RGB
#include "core/util/crc.h"             // crc16: grid and state fingerprints for stasis detection
#include "core/util/ScratchBuffer.h"   // ScratchBuffer<T>: self-sizing scratch memory for stateful effects
#include "core/util/oscillators.h"     // OscillatorBank / Wave: the motion kernel five effects share
#include "core/util/math16.h"          // angle16, kaleido, halfLifeKeep: the fixed-point trig and decay
#include "light/powerfunctions/polar.h"          // PolarLut: the per-pixel angle and radius four radial effects read
#include "core/services/AudioService.h"    // AudioService::latestFrame(): the shared audio source
#include "core/util/AudioFrame.h"      // AudioFrame: level and 16-band spectrum for an audio-reactive effect

#include <cstring>                // memset / memcpy / strcmp: buffer and control-name handling
#include <cmath>                  // sqrtf / sinf / log10f: per-frame float math, never per-light
#include <array>                  // std::array: fixed-size effect state tables
#include <algorithm>              // std::min / std::max / std::clamp: bounds on a size or a count
