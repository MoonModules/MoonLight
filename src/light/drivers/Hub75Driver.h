#pragma once

#include "core/util/format.h"
#include "light/drivers/DriverBase.h"
#include "light/drivers/Hub75BusOutput.h"   // the output that drives the LCD_CAM and Parlio backends
#include "light/drivers/Hub75GpioOutput.h"  // the output that drives the Pi 3/4's GPIO backend
#include "light/drivers/Hub75Output.h"      // the strategy that takes the corrected frame to the panel
#include "light/drivers/Hub75PioOutput.h"   // the output that drives the Pi 5's PIO backend
#include "light/layers/Layer.h"
#include "platform/machine.h"      // which machine this is: the output follows it
#include "platform/platform_leds.h"   // Hub75Backend, hub75BackendLabel, hub75BackendAvailable

#include <algorithm>
#include <cstring>
#include <type_traits>

namespace mm {

/// What the driver holds in a Pi output's place where no Pi can have one: an empty type, so an ESP32 image carries none of it.
struct NoPiOutput {
    /// Takes the driver as a Pi output does, and discards it.
    explicit NoPiOutput(MoonModule& /*owner*/) {}
};

/// `output` as a Hub75Output: the PIO output itself.
inline Hub75Output* asHub75Output(Hub75PioOutput& output) { return &output; }
/// `output` as a Hub75Output: the GPIO output itself.
inline Hub75Output* asHub75Output(Hub75GpioOutput& output) { return &output; }
/// Where no Pi output exists there is no output to give.
inline Hub75Output* asHub75Output(NoPiOutput& /*output*/) { return nullptr; }

/// Drives HUB75 LED panels straight from the board's own pins, with no receiving card in between.
/// @card Hub75Driver.png
///
/// The sibling of @ref PanelCardDriver, which drives the same panels over Ethernet. A [MoonHub75](https://moonmodules.org/projects/hardware/#moonhub75-pcb) runs a 64x64 1/32-scan panel at 6-bit and 1,627 Hz; larger walls wait on reports.
///
/// @attribution LostHope, Delphium, RobWomp, mrcodetastic, hzeller, ESPHome, Adafruit, Waveshare
///
/// @guide
///
/// ## Which of the two paths
///
/// A receiving card (@ref PanelCardDriver) earns its place above roughly 16,384 pixels; below that this driver is the small end of the split. [HUB75 panels](https://moonmodules.org/MoonLight/reference/hardware/hub75-panels.html#which-of-the-two-paths) has the choice.
///
/// @technical
///
/// **One driver per peripheral.** A second driver that asks for LCD_CAM, Parlio or a Pi's header while another holds it stays idle with a status naming why, whichever of the two prepares first keeping it. This applies to the ESP32 too: a HUB75 driver yields to a strip driver holding LCD_CAM, and the strip driver to it.
///
/// **Outputs.** The driver corrects the layout into one 3-channel frame for a Hub75Output, in light order and the fixture profile's color order. The bus output reads a row-major raster; a Pi output's canvas stacks lanes of panels, so it places its lights first (Hub75Canvas.h). All three are held by value, so the driver's memory readout counts them; the Pi outputs are empty off a Pi.
///
/// **Continuous output.** A HUB75 panel is lit only while clocked, so on an ESP32 the platform re-sends one buffer forever and the bus output writes the next frame into it while it scans, a tear lasting at most one scan, while tick() starts no transfer; a Pi output hands each frame to its seam, which hands it to the engine's threads.
///
/// **Brightness.** Binary coded modulation lights plane `p` for 2^p time units. Each plane is stored once, not 2^p times: `Hub75Geometry::frameSlots()` has the sizes.
///
/// **The output follows the machine** (platform/machine.h), a case tree with one case per kind and no default. An ESP32 takes the bus output and the backends it offers, LCD_CAM and Parlio per chip. A Pi 5 takes the PIO output, which stays selected when the PIO is refused and shows the reason as its status.
///
/// An earlier Pi takes the GPIO output, which likewise stays selected when the engine refuses. Any other host takes the bus output and its refusal, or the test port's backends.
///
/// **Latch blanking** applies to every output, live: see the `blankBefore` and `blankAfter` controls.
///
/// **Pi settings.** Both outputs set the lane count. PIO sets the pixel clock. GPIO sets multiplexing, carry, LSB time and slowdown.
///
/// **Swapping outputs.** A machine that changes, which a test makes, quiesces the render worker, which reads the output in tick(), closes the running output and points the driver at the other, moving the depth into its range. The change reaches prepare() as a whole-tree re-prepare, the default prepare scope, which joins the encode worker before the output closes.
///
/// **Pins.** The first definition fills them from the chip's first board; the members stay -1, since a blind guess lands on octal PSRAM, USB, UART0 or a strapping pin. WLED's pin array ends `...LAT,OE,CLK`, so a map transcribed as `...CLK,LAT,OE` swaps three lines silently.
class Hub75Driver : public DriverBase, public Hub75Settings {
public:
    /// What drives the panel: LCD_CAM, Parlio, a Pi 5's PIO or a Pi 3/4's GPIO.
    /// @guide A P4 has one LCD_CAM and one Parlio: a board driving WS2812 strips from one takes the panel on the other.
    uint8_t peripheralSel_ = 0;

    /// Bind every output to this driver, which they read their settings through.
    Hub75Driver() : pioOutput_(*this), gpioOutput_(*this) {
        setDefaultFixtureName("RGB");
        lightCurrent_ = kPanelLightCurrent;
        busOutput_.attach(this);
        if (Hub75Output* pio = asHub75Output(pioOutput_)) pio->attach(this);
        if (Hub75Output* gpio = asHub75Output(gpioOutput_)) gpio->attach(this);
    }

    /// Test-only: the output the driver calls through, which a test reads, or replaces with a counting double before the card is defined; a swap here skips selectOutput()'s quiesce and clamp, and defineControls() reverts it.
    Hub75Output*& outputForTest() { return output_; }
    /// The panel's headroom, from its output.
    std::optional<uint8_t> headroom() const override { return output_ ? output_->headroom() : std::nullopt; }
    /// The panel's DMA frame, from its output.
    size_t dmaBytes() const override { return output_ ? output_->dmaBytes() : 0; }

    /// The backend the `peripheral` select names, for the output that drives it.
    platform::Hub75Backend selectedBackend() const override {
        return backendIndex_[peripheralSel_ < backendOptionCount_ ? peripheralSel_ : 0];
    }

    /// The layer this driver reads its layout from, which the outputs read panel geometry from.
    Layer* drivenLayer() const override { return layer(); }

    /// A panel shows a level only as lit time, so brightness shortens the planes' windows rather than scaling values.
    bool dimsByTime() const MM_NONBLOCKING override { return true; }
    /// The panel chips draw per chip rather than per light.
    uint16_t idleCurrent() const override { return 0; }

    /// The peripheral block this driver holds while the panel runs, so a block is claimed only by an init that succeeded; the sibling claim guard reads it.
    LedHwBlock hwBlock() const override {
        return running_ ? output_->hwBlock() : LedHwBlock::None;
    }

    /// Bind the rendered frame this driver corrects from.
    void setSourceBuffer(Buffer* buf) override { sourceBuffer_ = buf; }

    /// No window: the panels open at the layer's full size and take its lights in one pass.
    bool hasWindowControls() const override { return false; }

    /// Publish the Pi's lane and timing settings where a Pi can run, the output's wiring, the peripheral select, then the output's own controls, the output being the one the select names.
    void defineDriverControls() override {
        buildBackendOptions();
        selectOutput();
        if constexpr (platform::hasHub75Pio || platform::hasHub75Gpio) addLaneControls();
        output_->addWiringControls(controls_);
        controls_.addSelect("peripheral", peripheralSel_, backendOptions_, backendOptionCount_);
        output_->addControls(controls_);
    }

    /// Rebuild the card when a change altered it: the output says so (a board writing its pins), or another peripheral changes the depth range and which controls apply.
    void onControlChanged(const char* name) override {
        // rebuildControls CLEARS first; a bare defineControls would append the rows again.
        if (name && (std::strcmp(name, "peripheral") == 0 || output_->onControlChanged(name))) rebuildControls();
        DriverBase::onControlChanged(name);
        // Blanking applies live: the duty it leaves is what the budget prices, and the status quotes it.
        if (name && running_ && isBlankingControl(name)) {
            applyCurrentLimit(static_cast<nrOfLightsType>(lights_));
            prepareStatus();
        }
    }

    /// Whether changing `name` forces a re-prepare: the peripheral and what the output says; a correction control, such as the fixture, regrows a short frame through onCorrectionChanged instead.
    bool affectsPrepare(const char* name) const override {
        return (isBlankingControl(name) && !running_) ||   // live while the panel runs; a refused open waits for the pair that fits
               std::strcmp(name, "peripheral") == 0 || isLightsControl(name) || output_->affectsPrepare(name);
    }

    /// Stop the scan, release the panel's peripheral, and free the correction scratch; a close the kernel left unfinished leaves its reason as the status.
    void release() override {
        stopScan();
        DriverBase::release();
        if (const char* why = output_->warning()) setStatus(why, Severity::Warning);
    }

    /// Refuse a block a sibling holds, open the output, then size the correction scratch to its box.
    void prepare() override {
        stopScan();   // a reinit keeps the correction scratch, which release() frees
        if (!layer_) {
            setStatus("no layer", Severity::Warning);
            return;
        }
        // One block per peripheral, so a sibling holding it means idle with a status rather than fight; claimBlocked has it claim again once the holder lets go.
        if (claimBlocked(output_->hwBlock())) {
            setConfigErr(kBlockInUse);
            return;
        }
        if (const char* why = output_->open(static_cast<uint16_t>(layer_->physicalWidth()),
                                            static_cast<uint16_t>(layer_->physicalHeight()))) {
            setStatus(why, Severity::Error);
            return;
        }
        // The output's box is fixed while it runs, so it is read here once and tick() reuses it.
        lights_ = output_->lights();
        applyCurrentLimit(static_cast<nrOfLightsType>(lights_));
        // One whole frame of packed RGB: the output needs the frame, not one light at a time.
        ensureWire(lights_ * 3, ScratchRam::AboveFloor);
        if (!wire_) {
            setStatus("not enough memory for the correction buffer", Severity::Error);
            output_->close();
            return;
        }

        running_ = true;
        prepareStatus();   // a rebuild before this prepare may have left the gains waiting for tables, which the status says too
    }

    /// Correct the frame into one 3-byte frame in the profile's order and hand it to the output.
    void tick() MM_NONBLOCKING override {
        if (!running_ || !sourceBuffer_ || !sourceBuffer_->data()) return;

        const uint8_t srcCh = sourceBuffer_->channelsPerLight();
        const nrOfLightsType lights = static_cast<nrOfLightsType>(lights_);
        if (srcCh < 3 || lights == 0) return;   // a pixel takes three source channels
        if (!wire_ || wire_.bytes() < static_cast<size_t>(lights) * 3) return;   // not ready
        // A layout with fewer lights than the panel's box leaves the rest of the panel dark.
        const nrOfLightsType have = std::min({sourceBuffer_->count(), lights, litLights()});   // past the current budget's lights, dark too

        // A plane reads (x, r) and the pixel half a panel below in one pass, so correct first: each light's first three channels on the panel's lines, in the profile's order.
        correctFrameToPixels(sourceBuffer_->data(), srcCh, wire_.data(), have);
        std::memset(wire_.data() + static_cast<size_t>(have) * 3, 0, static_cast<size_t>(lights - have) * 3);

        // Brightness is the planes' lit time, read each frame so the slider applies on the next one.
        output_->show(wire_.data(), effectiveBrightness());
    }

    /// Regrow a frame that came up short, once core 1 has finished the frame it writes through it; a profile change keeps its three bytes a light.
    void onCorrectionChanged() override {
        if (!running_) return;
        const size_t frameBytes = lights_ * 3;
        if (wire_.bytes() < frameBytes) {
            if (parent()) parent()->quiesce();   // a resize frees the block the encode worker may be writing
            ensureWire(frameBytes, ScratchRam::AboveFloor);
        }
        prepareStatus();   // the rebuild's verdicts take their place in the order
    }

    /// Let the output publish its measured readouts, then show the status its warning and the base's verdicts decide; MM_NONBLOCKING stays, or the base's contract widens and the compiler refuses.
    void tick1s() MM_NONBLOCKING override {
        if (!running_) return;
        output_->tick1s();
        showStatus();
    }

private:
    /// Fit a realizable pulse to the budget, then price the pixels at that pulse.
    CurrentLimit priceLights(nrOfLightsType lights) const override {
        CurrentLimit c;
        if (!output_) return c;
        // Divide in clock units. A pulse exactly on the budget boundary always fits.
        const uint64_t full = output_->budgetPulse(255);
        const uint64_t capacity = static_cast<uint64_t>(maxCurrent_) * output_->scan() * output_->budgetPeriod() / lightCurrent_;
        const uint64_t affordable = capacity / lights;
        if (affordable >= full) return c;
        c.ceiling = output_->timeCeiling(std::max(affordable, full / kLimitDivisor));
        const uint64_t pulse = output_->budgetPulse(c.ceiling);
        c.limit = static_cast<float>(pulse) / static_cast<float>(full);
        if (pulse > affordable) {
            c.lit = static_cast<nrOfLightsType>(capacity / pulse);
            c.verdict = LimitVerdict::Floor;
        }
        return c;
    }
    ScratchBuffer<char> combinedWarning_{*this};   ///< space for a full output warning and the lit count when the budget cuts pixels

    /// Allocate off the tick, only when the budget cuts lights and the output has a warning to join. The short driver line still carries the count if memory is tight.
    void prepareStatus() {
        if (litLights() < lights_ && output_->warning() && !combinedWarning_) combinedWarning_.resize(kHub75MessageMax + kFailBufLen);
        showStatus();
    }

    /// Keep the current verdict visible alongside output warnings, including on the once-a-second refresh.
    void showStatus() MM_NONBLOCKING {
        if (const char* warn = output_->warning()) {
            if (litLights() < lights_ && (combinedWarning_ || failBuf())) {
                char* line = combinedWarning_ ? combinedWarning_.data() : failBuf();
                formatTo(line, combinedWarning_ ? combinedWarning_.count() : kFailBufLen, "maxCurrent: %u of %u lights lit. %s",
                         static_cast<unsigned>(litLights()), static_cast<unsigned>(lights_), warn);
                warn = line;
            }
            setStatus(warn, Severity::Warning);
            return;
        }
        if (gainsDropped_) { setStatus(kNoGainMemory, Severity::Warning); return; }
        showStatusLine(output_->describe());
    }

    /// Stop the scan and release the panel's peripheral, the reinit both release() and prepare() begin with.
    void stopScan() {
        output_->close();
        running_ = false;
    }

    /// The output a backend drives: each Pi's has its own, and LCD_CAM and Parlio share the bus output.
    Hub75Output* outputFor(platform::Hub75Backend backend) {
        if (backend == platform::Hub75Backend::Pio) {
            if (Hub75Output* pio = asHub75Output(pioOutput_)) return pio;
        }
        if (backend == platform::Hub75Backend::Gpio) {
            if (Hub75Output* gpio = asHub75Output(gpioOutput_)) return gpio;
        }
        return &busOutput_;
    }

    /// Point the driver at the output the selected backend drives, when that is not the one it holds; LCD_CAM and Parlio share the bus output, which keeps its state across them.
    void selectOutput() {
        Hub75Output* want = outputFor(selectedBackend());
        if (want != output_) {
            MoonModule::notifyQuiesceRender();   // the encode worker reads output_ in tick()
            stopScan();
            output_ = want;
        }
        // The depth is one setting for every output and backend, so it moves into the range of the one selected.
        const DepthRange range = output_->depthRange();
        bitDepth = std::clamp(bitDepth, range.min, range.max);
    }

    /// Add the Pi's lane and clock settings, hidden while another output runs: they stay bound, so a saved card keeps them.
    void addLaneControls() {
        const bool shown = output_->hwBlock() == LedHwBlock::PiHeader;
        const bool clockShown = shown && selectedBackend() == platform::Hub75Backend::Pio;   // the PIO's clock: the GPIO output has its own timing controls
        controls_.addControl("lanes", lanes, 1, static_cast<uint8_t>(platform::kHub75Lanes));   // parallel HUB75 ribbons driven at once; hidden on ESP32 (one bus)
        controls_.setHidden(controls_.count() - 1, !shown);
        controls_.addControl("pixelClock", pixelClockKhz, 1000, 40000);   // 1 to 40 MHz: below 1 MHz the wall crawls, above 40 the divider bottoms out
        controls_.setUnit(controls_.count() - 1, "kHz");
        controls_.setHidden(controls_.count() - 1, !clockShown);
    }

    /// Offer the backends the machine has, one case per machine: re-pointing by label, so a dropped backend cannot select another.
    void buildBackendOptions() {
        const char* current = (peripheralSel_ < backendOptionCount_)
                                  ? backendOptions_[peripheralSel_] : nullptr;
        backendOptionCount_ = 0;
        switch (platform::machine()) {
            case platform::Machine::Pi5:   // the PIO is offered whether or not it opens, so a refused boot keeps its card
                offer(platform::Hub75Backend::Pio);
                break;
            case platform::Machine::PiGpio:   // the GPIO is offered whether or not it opens, for the same reason
                offer(platform::Hub75Backend::Gpio);
                break;
            case platform::Machine::Esp32:
            case platform::Machine::Other:
                offerBus();
                break;
        }
        uint8_t sel = 0;
        if (current) {
            for (uint8_t k = 0; k < backendOptionCount_; k++) {
                if (std::strcmp(backendOptions_[k], current) == 0) { sel = k; break; }
            }
        }
        peripheralSel_ = sel;
    }

    /// Add `backend` to the offer under its label.
    void offer(platform::Hub75Backend backend) {
        backendOptions_[backendOptionCount_] = platform::hub75BackendLabel(backend);
        backendIndex_[backendOptionCount_] = backend;
        backendOptionCount_++;
    }

    /// Offer the bus backends this silicon has and that can carry this geometry, or "(none)" when there are none (a host, a classic ESP32).
    void offerBus() {
        for (uint8_t i = 0; i < kBackendCount; i++) {
            const auto b = static_cast<platform::Hub75Backend>(i);
            // Each backend priced at the depth it takes; zero while the layer is unknown, which asks only whether the silicon exists.
            const size_t bytes = layer_
                ? output_->frameBytes(static_cast<uint16_t>(layer_->physicalWidth()),
                                      static_cast<uint16_t>(layer_->physicalHeight()), platform::hub75MaxBitDepth(b))
                : 0;
            if (platform::hub75BackendAvailable(b, bytes)) offer(b);
        }
        if (backendOptionCount_ == 0) {
            backendOptions_[0] = "(none)";
            backendIndex_[0] = platform::Hub75Backend::LcdCam;
            backendOptionCount_ = 1;
        }
    }

    /// The output's lines for the pin map, since their hidden controls read as free there.
    uint8_t fixedPins(FixedPin* out, uint8_t max) const override {
        return output_->fixedPins(out, max);
    }

    static constexpr uint8_t kBackendCount = 2;   // the bus backends, LCD_CAM and Parlio
    const char* backendOptions_[kBackendCount + 1] = {};
    platform::Hub75Backend backendIndex_[kBackendCount + 1] = {};
    uint8_t backendOptionCount_ = 0;

    /// The three outputs, held by value so the driver's size and memory readout count them; a Pi output is an empty type where its `hasHub75*` is false.
    Hub75BusOutput busOutput_;
    std::conditional_t<platform::hasHub75Pio, Hub75PioOutput, NoPiOutput> pioOutput_;
    std::conditional_t<platform::hasHub75Gpio, Hub75GpioOutput, NoPiOutput> gpioOutput_;
    Hub75Output* output_ = &busOutput_;   // the strategy every call goes through
    Buffer* sourceBuffer_ = nullptr;
    size_t lights_ = 0;   ///< the output's lights() as prepare() read it, the length of the frame tick() hands over
    bool running_ = false;
};

}  // namespace mm
