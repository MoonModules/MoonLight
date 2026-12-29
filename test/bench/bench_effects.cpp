/// Effect sweep: one effect or script through the six sizes a fixture comes in, measured against the hard checks of a reference effect, on the host.
///
/// The names come as arguments, a registered type or `<script>.mle` in the data folder, and each prints one tab-separated row per size; moondeck/check/bench_effects.py runs them in parallel and writes the table.
///
/// @technical
///
/// ## Method
///
/// Four layers run on one test clock and one simulated song, 20 ms a frame: the whole picture, its two halves along the longest axis placed as a wall, and the same box with only its outer lights. After a second to settle, each frame is measured.
///
/// - **lit** is the share of lights with a channel at 8 or more, **bright** the mean of each light's strongest channel, both over the run.
/// - **moves** is the share of frames that differ from the one before, **colors** the most distinct colors one frame held, counted up to 16.
/// - **jump** is the light that appears more than one light away from any light of the frame before, as a share of the frame's light: 0 for a motion of up to a light a frame, 1 for a picture redrawn elsewhere.
/// - **fine** is the energy the second difference holds, the largest of the axes: 1 for lights alternating on and off, 0.375 for lights unrelated to their neighbors, near 0 for a wide shape.
/// - **split** and **hollow** are the share of lights that differ from the whole picture's, at the worst frame.
///
/// ## A report, read per effect
///
/// Its verdicts are judgments about looks, read and weighed per effect; the behaviors a test can hold are pinned by the effect sweeps in test/unit/light.

#include "core/services/AudioService.h"
#include "core/system/Devices.h"
#include "core/util/ModuleFactory.h"
#include "light/effects/EffectBase.h"
#include "light/layers/Layer.h"
#include "light/layouts/LayoutBase.h"
#include "light/layouts/Layouts.h"
#include "light/moonlive/MoonLiveEffect.h"
#include "light/util/Palette.h"
#include "module_types.h"
#include "platform/platform_clock.h"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

using namespace mm;

namespace {

/// A box of lights and the frames it is measured for.
struct Box { lengthType w, h, d; int frames; };

/// The sizes: a strip along each axis, a small and a large panel, a cube, and a wall, which gets half the frames for its cost.
constexpr Box kBoxes[] = {{1, 60, 1, 400}, {60, 1, 1, 400}, {16, 16, 1, 400}, {64, 64, 1, 400}, {7, 7, 7, 400}, {128, 128, 1, 200}};
constexpr int kSettleFrames = 50;       ///< a second, so a look that builds up is measured built up
constexpr uint32_t kFrameMs = 20;       ///< 50 frames a second
constexpr uint8_t kLitFrom = 8;         ///< the channel value a light counts as lit from
constexpr size_t kColorsCounted = 16;   ///< where the count of colors stops

/// Call `fn(x, y, z)` for each cell of `b`, in row order.
template <typename Fn>
void eachCell(const Box& b, Fn fn) {
    const size_t cells = static_cast<size_t>(b.w) * b.h * b.d;
    for (size_t i = 0; i < cells; i++)
        fn(static_cast<lengthType>(i % b.w), static_cast<lengthType>(i / b.w % b.h), static_cast<lengthType>(i / b.w / b.h));
}

/// A box holding every light, or only its outer ones: a panel's edge, a cube's shell, a strip's outer thirds.
class BoxLayout : public LayoutBase {
public:
    Box box{1, 1, 1, 0};   ///< the box
    bool hollow = false;   ///< whether the inside is left out

    /// Whether the cell holds a light.
    bool holds(lengthType x, lengthType y, lengthType z) const {
        if (!hollow) return true;
        const lengthType at[3] = {x, y, z}, size[3] = {box.w, box.h, box.d};
        int axes = 0;
        for (lengthType s : size) axes += s > 1;
        for (int a = 0; a < 3; a++) {
            if (size[a] == 1) continue;
            const lengthType edge = static_cast<lengthType>(axes == 1 ? size[a] / 3 : 1);
            if (at[a] < edge || at[a] >= size[a] - edge) return true;
        }
        return false;
    }
    /// How many cells hold one.
    nrOfLightsType lightCount() const override {
        nrOfLightsType n = 0;
        each([&](lengthType, lengthType, lengthType) { n++; });
        return n;
    }
    /// The lights in row order.
    void placeLights(const CoordSink& sink) const override {
        nrOfLightsType i = 0;
        each([&](lengthType x, lengthType y, lengthType z) { sink.addLight(i++, x, y, z); });
    }

private:
    /// Call `fn` for each cell holding a light.
    template <typename Fn>
    void each(Fn fn) const {
        eachCell(box, [&](lengthType x, lengthType y, lengthType z) { if (holds(x, y, z)) fn(x, y, z); });
    }
};

/// The effect `name` asks for, or null.
MoonModule* makeEffect(const std::string& name) {
    if (!name.ends_with(".mle")) return ModuleFactory::create(name.c_str());
    auto* script = new MoonLiveEffect();
    script->setScript(name.c_str());
    return script;
}

/// One device: a box of lights, at a place in a wall when it is part of one, running its own copy of the effect.
struct Device {
    BoxLayout box;                        ///< its lights
    Layouts layouts;                      ///< the layouts holding them
    Layer layer;                          ///< the layer the effect draws on
    Devices devices;                      ///< the wall it is part of
    std::unique_ptr<MoonModule> effect;   ///< its copy of the effect

    /// Build it, `wall` null for a device alone.
    Device(const std::string& name, const Box& size, bool hollow, const Box* wall = nullptr, Coord3D at = {0, 0, 0}) : effect(makeEffect(name)) {
        box.box = size;
        box.hollow = hollow;
        layouts.addChild(&box);
        layer.setLayouts(&layouts);
        layer.setChannelsPerLight(3);
        if (wall) {
            devices.setWall(WallPlace{0, 0, 0, static_cast<uint16_t>(wall->w), static_cast<uint16_t>(wall->h), static_cast<uint16_t>(wall->d)});
            layouts.useDevices(&devices);
            layouts.superSync = true;
            layouts.positionX = at.x;
            layouts.positionY = at.y;
            layouts.positionZ = at.z;
        }
        effect->defineControls();
        layer.addChild(effect.get());
        layouts.applyState();
        layer.applyState();
        layouts.prepare();
        layouts.tick1s();   // the place out and the wall in
    }
    ~Device() {
        layer.release();
        layer.removeChild(effect.get());
    }
    Device(const Device&) = delete;
    Device& operator=(const Device&) = delete;
    /// The frame's bytes, three a light, box in row order.
    const uint8_t* frame() { return layer.buffer().data(); }
};

/// The strongest channel of a light.
uint8_t level(const uint8_t* p) { return std::max({p[0], p[1], p[2]}); }

/// What one size measured.
class Measure {
public:
    explicit Measure(const Box& b) : box_(b), n_(static_cast<size_t>(b.w) * b.h * b.d), last_(n_ * 3), now_(n_), before_(n_), reach_(n_) {}

    /// Take the whole picture's frame; the first one only starts the comparisons.
    void add(const uint8_t* f) {
        for (size_t i = 0; i < n_; i++) now_[i] = level(f + i * 3);
        if (frames_ > 0) {
            moved_ += std::memcmp(f, last_.data(), last_.size()) != 0;
            for (uint8_t v : now_) { lit_ += v >= kLitFrom; bright_ += v; }
            if (colors_ < kColorsCounted) countColors(f);
            addJump();
            addFine();
        }
        std::memcpy(last_.data(), f, last_.size());
        std::swap(before_, now_);
        frames_++;
    }
    /// Print the row.
    void print(const std::string& name, double split, double hollow) const {
        const double f = frames_ - 1, lights = f * static_cast<double>(n_);
        double fine = 0;
        for (int a = 0; a < 3; a++) if (energy_[a] > 0) fine = std::max(fine, second_[a] / energy_[a]);
        std::printf("%s\t%dx%dx%d\t%.4f\t%.4f\t%.3f\t%zu\t%.4f\t%.4f\t%.4f\t%.4f\n", name.c_str(), box_.w, box_.h, box_.d, static_cast<double>(lit_) / lights,
                    static_cast<double>(bright_) / lights / 255, moved_ / f, colors_, light_ > 0 ? jumped_ / light_ : 0, fine, split, hollow);
        std::fflush(stdout);
    }

private:
    /// Count this frame's distinct colors, keeping the most a frame held.
    void countColors(const uint8_t* f) {
        uint32_t seen[kColorsCounted];
        size_t count = 0;
        for (size_t i = 0; i < n_ && count < kColorsCounted; i++) {
            const uint32_t c = static_cast<uint32_t>(f[i * 3] << 16 | f[i * 3 + 1] << 8 | f[i * 3 + 2]);
            if (std::find(seen, seen + count, c) == seen + count) seen[count++] = c;
        }
        colors_ = std::max(colors_, count);
    }
    /// Run `fn(index, step, position, size)` over the cells of axis `a`.
    template <typename Fn>
    void alongAxis(int a, Fn fn) const {
        const size_t size[3] = {static_cast<size_t>(box_.w), static_cast<size_t>(box_.h), static_cast<size_t>(box_.d)};
        const size_t step[3] = {1, size[0], size[0] * size[1]};
        for (size_t i = 0; i < n_; i++) fn(i, step[a], i / step[a] % size[a], size[a]);
    }
    /// Light beyond one light's reach of the frame before, that frame widened by a light along each axis.
    void addJump() {
        reach_ = before_;
        std::vector<uint8_t>& from = scratch_;
        for (int a = 0; a < 3; a++) {
            from = reach_;
            alongAxis(a, [&](size_t i, size_t step, size_t at, size_t size) {
                if (at > 0) reach_[i] = std::max(reach_[i], from[i - step]);
                if (at + 1 < size) reach_[i] = std::max(reach_[i], from[i + step]);
            });
        }
        for (size_t i = 0; i < n_; i++) {
            light_ += now_[i];
            if (now_[i] > reach_[i]) jumped_ += now_[i] - reach_[i];
        }
    }
    /// The second difference's energy against the frame's, about its mean, on each axis of three lights or more.
    void addFine() {
        double mean = 0;
        for (uint8_t v : now_) mean += v;
        mean /= static_cast<double>(n_);
        for (int a = 0; a < 3; a++)
            alongAxis(a, [&](size_t i, size_t step, size_t at, size_t size) {
                if (at == 0 || at + 1 >= size) return;
                const double d = (2.0 * now_[i] - now_[i - step] - now_[i + step]) / 4, v = now_[i] - mean;
                second_[a] += d * d;
                energy_[a] += v * v;
            });
    }

    Box box_;
    size_t n_;
    std::vector<uint8_t> last_, now_, before_, reach_, scratch_;
    int frames_ = 0, moved_ = 0;
    uint64_t lit_ = 0, bright_ = 0;
    size_t colors_ = 0;
    double jumped_ = 0, light_ = 0, second_[3] = {}, energy_[3] = {};
};

/// The share of lights of `part`, its first at `at` in the whole, that differ from the whole's; `counts(x, y, z)` says which are compared.
template <typename Counts>
double differs(const uint8_t* part, const Box& p, Coord3D at, const uint8_t* whole, const Box& w, Counts counts) {
    size_t compared = 0, other = 0;
    eachCell(p, [&](lengthType x, lengthType y, lengthType z) {
        if (!counts(x, y, z)) return;
        const size_t mine = (static_cast<size_t>(z) * p.h + y) * p.w + x;
        const size_t there = (static_cast<size_t>(at.z + z) * w.h + at.y + y) * w.w + at.x + x;
        compared++;
        other += std::memcmp(part + mine * 3, whole + there * 3, 3) != 0;
    });
    return compared ? static_cast<double>(other) / static_cast<double>(compared) : 0;
}

/// Sweep one effect through one size.
void sweep(const std::string& name, const Box& size, const Palette& palette) {
    Palettes::setActiveDirect(palette);   // an effect may set the palette every effect reads
    uint32_t ms = 100000;
    platform::setTestNowMs(ms);
    auto audio = std::make_unique<AudioService>();
    audio->mode = AudioService::kSimMode;
    audio->setup();

    Box first = size, second = size;   // the halves, cut across the longest axis
    Coord3D at{0, 0, 0};
    if (size.d >= size.w && size.d >= size.h) { first.d = static_cast<lengthType>(size.d / 2); second.d = static_cast<lengthType>(size.d - first.d); at.z = first.d; }
    else if (size.h >= size.w) { first.h = static_cast<lengthType>(size.h / 2); second.h = static_cast<lengthType>(size.h - first.h); at.y = first.h; }
    else { first.w = static_cast<lengthType>(size.w / 2); second.w = static_cast<lengthType>(size.w - first.w); at.x = first.w; }

    auto whole = std::make_unique<Device>(name, size, false);
    auto partA = std::make_unique<Device>(name, first, false, &size);
    auto partB = std::make_unique<Device>(name, second, false, &size, at);
    auto shell = std::make_unique<Device>(name, size, true);

    Measure measure(size);
    double split = 0, hollow = 0;
    const auto all = [](lengthType, lengthType, lengthType) { return true; };
    for (int f = 0; f < kSettleFrames + size.frames; f++, ms += kFrameMs) {
        platform::setTestNowMs(ms);
        audio->tick();
        for (Device* d : {whole.get(), partA.get(), partB.get(), shell.get()}) d->layer.tick();
        if (f < kSettleFrames) continue;
        measure.add(whole->frame());
        if (f % 10) continue;   // the comparisons, five times a second
        split = std::max({split, differs(partA->frame(), first, {0, 0, 0}, whole->frame(), size, all), differs(partB->frame(), second, at, whole->frame(), size, all)});
        hollow = std::max(hollow, differs(shell->frame(), size, {0, 0, 0}, whole->frame(), size, [&](lengthType x, lengthType y, lengthType z) { return shell->box.holds(x, y, z); }));
    }
    measure.print(name, split, hollow);
    audio->release();
}

}  // namespace

int main(int argc, char** argv) {
    registerModuleTypes();
    if (argc < 2) {   // the effects to ask for
        for (uint8_t i = 0; i < ModuleFactory::typeCount(); i++)
            if (ModuleFactory::typeRole(i) == ModuleRole::Effect) std::printf("%s\n", ModuleFactory::typeName(i));
        return 0;
    }
    Palettes::setActive(0);
    const Palette palette = *Palettes::active();
    std::printf("effect\tsize\tlit\tbright\tmoves\tcolors\tjump\tfine\tsplit\thollow\n");   // the columns print() fills, which the reader names its rows by
    for (int a = 1; a < argc; a++) {
        const std::unique_ptr<MoonModule> known(makeEffect(argv[a]));
        if (!known) { std::fprintf(stderr, "no effect named %s\n", argv[a]); return 1; }
        for (const Box& b : kBoxes) sweep(argv[a], b, palette);
    }
    return 0;
}
