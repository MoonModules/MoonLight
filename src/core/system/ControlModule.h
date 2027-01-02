#pragma once

#include "core/util/format.h"   // formatTo: nonblocking formatting into a fixed buffer
#include "core/util/ActiveInstance.h"   // the boot-registry seat, so a surface can find this module
#include "core/util/ControlSurface.h"
#include "core/module/MoonModule.h"
#include "core/util/JsonSink.h"
#include "core/module/Scheduler.h"
#include "core/module/StateDocument.h"   // a preset is a state document
#include "core/system/LookTransition.h"   // how an applied look comes in
#include "core/system/FilesystemModule.h"   // readWholeFile: a preset read through one open
#include "core/system/PresetPrefetch.h"   // the next look read ahead, off the render loop
#include "core/util/JsonUtil.h"
#include "core/util/ModuleFactory.h"   // defaultNameOf: the name an effect applied at its defaults takes
#include "platform/platform_clock.h"   // millis, micros
#include "platform/platform_heap.h"   // free, alloc
#include "platform/platform_fs.h"   // fsMkdir, fsRemove, fsList

#include <cstdarg>   // setStatusf
#include <cstdio>
#include <algorithm>
#include <cstring>

namespace mm {

/// A control desk of switches, encoders, faders and preset pads that puts the device into a named state.
/// @card ControlModule.png
///
/// Eight switches, encoders and faders sit above 64 preset pads, laid out like a Mackie-style desk (X-Touch, QCon Pro G2), so a physical surface maps onto it.
///
/// @guide
///
/// ## The surface
///
/// Each switch, encoder and fader drives the control you assign: 🔗 in the header turns on assign mode, where a tap picks what it drives.
///
/// Unassigned, the first slots are on, brightness, palette, tempo and density; the rest follow the effect enabled last: its toggles, choices and numbers up to 255.
///
/// ## Presets
///
/// Saving, applying and arranging them: [Presets](https://moonmodules.org/MoonLight/reference/presets.html).
///
/// ## The gallery
///
/// Presets and scripts people shared, added with a click: a preset to a free pad, a script to this device. The browser fetches them, so the device needs no internet.
///
/// ## Home Assistant
///
/// Only effects presets reach Home Assistant, so a hub never rewires pins or geometry. [Home automation](https://moonmodules.org/MoonLight/reference/home-automation.html#presets-in-home-assistant) has the setup.
///
/// @technical
///
/// ## A device group
///
/// On a member of a device group, a switch, encoder or fader's change reaches the other members as what it drives, and an effects preset applied here is applied on each of them, as the Device group card says.
///
/// ## The three banks read as one desk
///
/// Switches, encoders and faders are declared in render order, and the preset grid sits after them so its pads never push the faders off the card.
///
/// ## What a preset holds
///
/// A state document, the one `PATCH /api/state` applies, so its top-level keys say which containers it sets. A save writes one container, so a look applies on any board and a driver preset, carrying pins, is specific.
///
/// Hand assignments persist with Control, so a look saved from Effects leaves them as they are, since a pad re-mapping them mid-set surprises a performer; an automapped slot follows the look's effect. A preset saved from the Control card holds them.
///
/// ## A transition between looks
///
/// A look that replaces the Effects container's layers can come in by a transition, a playlist item's or, from a pad, the pad transition.
///
/// Core knows presets and time, the light domain knows layers, so the fade goes through the `LookPlayer` the light domain seats: hold moves the look playing aside before the apply, restore puts it back when the apply fails. With no look player, every look comes in by a cut.
///
/// ## Reading a look ahead
///
/// A player that knows its next look, a playlist, names it through `readAhead`: a background task reads the file while the current look plays, and the apply takes it from memory, so the file read, most of an apply on an ESP32, leaves the frame.
///
/// The apply reads the file itself when the look read ahead is another one, is still being read, or was read before a save, rename or delete. What is read ahead is optional memory: a short heap skips the read ahead, and the low-memory signal stops the task.
///
/// ## Why files
///
/// One file per preset, free-form names: deleting is deleting a file, backing up is copying a folder. Applying one is applying a document, as every other writer does. On an ESP32 a folder walk costs about 15 ms per preset and a read about 20 ms, one lookup by path.
class ControlModule : public MoonModule, public ListSource {
public:
    /// Where the preset files live, one per preset: @xref{why-files}.
    static constexpr const char* kPresetDir = "/.config/presets";
    /// Preset `name`'s document whole, on the heap (caller frees), or null when absent: what a look pushes to its group.
    static char* readPreset(const char* name) {
        char path[128];
        pathFor(name, path, sizeof(path));
        return readFile(path);
    }
    /// Temporary until v10.0.0 (see MIGRATING): the pad an older preset file names at its root, read once at scan, moved into this module's file and dropped from the preset's.
    static constexpr const char* kSlotKey = "$slot";
    /// The surface is a fixed grid, so a pad has a POSITION rather than a place in a list:
    static constexpr uint8_t kGridCols = kSurfaceGridCols;
    /// How many rows the pad grid has.
    static constexpr uint8_t kGridRows = kSurfaceGridRows;
    /// How many presets the grid holds, which is every cell.
    static constexpr uint8_t kMaxPresets = surfaceBankSize(SurfaceControl::Pad);
    /// The longest preset name, which becomes a file name.
    static constexpr uint8_t kMaxNameLen = 32;
    /// What each surface control drives, as "Module.control", empty when unassigned.
    static constexpr uint8_t kTargetLen = 40;
    /// The top-level subtrees a preset can carry: @xref{what-a-preset-holds}.
    static constexpr const char* kCapturable[] = {"Layouts", "Effects", "Drivers", "Services", "Playlist"};
    /// What each capturable subtree covers, named after the CONTAINER rather than after a module.
    static constexpr const char* kCaptureRole[] = {"layout", "effects", "driver", "service", "playlist"};
    static constexpr uint8_t kCaptureCount = sizeof(kCapturable) / sizeof(kCapturable[0]);
    static_assert(sizeof(kCapturable) / sizeof(kCapturable[0]) ==
                  sizeof(kCaptureRole) / sizeof(kCaptureRole[0]),
                  "kCapturable and kCaptureRole are index-aligned");
    /// Index of "Effects" within kCapturable, the role a pure look occupies.
    static constexpr uint8_t kEffectsRole = 1;
    static_assert(kCapturable[kEffectsRole][0] == 'E' && kCapturable[kEffectsRole][1] == 'f' &&
                  kCapturable[kEffectsRole][6] == 's', "kEffectsRole must index Effects");
    /// Index of "Drivers" within kCapturable, whose own card holds the look-wide brightness, palette and power.
    static constexpr uint8_t kDriversRole = 2;
    static_assert(kCapturable[kDriversRole][0] == 'D' && kCapturable[kDriversRole][1] == 'r',
                  "kDriversRole must index Drivers");
    /// Index of "Playlist" within kCapturable, the role a playlist preset occupies.
    static constexpr uint8_t kPlaylistRole = 4;
    static_assert(kCapturable[kPlaylistRole][0] == 'P' && kCapturable[kPlaylistRole][1] == 'l',
                  "kPlaylistRole must index Playlist");
    /// What roleNamed answers for a name absent from the device's presets.
    static constexpr uint8_t kNoPreset = 0xFF;
    /// The control holding each container's active preset, index-aligned with kCapturable.
    static constexpr const char* kActiveNames[] = {"activeLayouts", "activeEffects", "activeDrivers", "activeServices", "activePlaylist"};
    static_assert(sizeof(kActiveNames) / sizeof(kActiveNames[0]) == kCaptureCount, "kActiveNames and kCapturable are index-aligned");

    /// How many faders the bank shows.
    static constexpr uint8_t kFaderCount = surfaceBankSize(SurfaceControl::Fader);
    /// A row of rotary encoders above the pads, mirroring where both the X-Touch and the QCon put.
    static constexpr uint8_t kEncoderCount = surfaceBankSize(SurfaceControl::Encoder);

    /// The switch row.
    static constexpr uint8_t kSwitchCount = surfaceBankSize(SurfaceControl::Switch);
    /// The slots a surface moves, switches first, then faders, then encoders.
    static constexpr uint8_t kSlotCount = kSwitchCount + kFaderCount + kEncoderCount;
    /// Every value one surface can be sent: the slots, then the preset pads.
    static constexpr uint8_t kSurfaceValues = kSlotCount + kMaxPresets;

    /// The boot ControlModule (exactly one exists).
    static ControlModule* active() { return ActiveInstance<ControlModule>::active(); }

    // --- Control surfaces -------------------------------------------------------------------  A.

    /// How a surface attaching learns the values: all at once, one per tick for a network that drops bursts, or not at all for one that passes on changes rather than showing the state.
    enum class Seed : uint8_t { Burst, Paced, None };

    /// Attach a surface, seeded as `seed` says.
    void addSurface(ControlSurface* s, Seed seed = Seed::Burst) {
        if (!s) return;
        for (uint8_t i = 0; i < surfaceCount_; i++)
            if (surfaces_[i] == s) return;
        if (surfaceCount_ >= kMaxSurfaces) return;
        touched_[surfaceCount_] = Touch{};
        resendNext_[surfaceCount_] = kSurfaceValues;
        surfaces_[surfaceCount_++] = s;
        // Read the targets BEFORE seeding:
        followTargets();
        if (seed == Seed::Paced) resendPaced(s);
        else if (seed == Seed::Burst) resendTo(s);
        s->sendDisplay(display_);
    }

    /// Push EVERY value to one surface, whatever the mirror last sent, the preset pads included.
    void resendTo(ControlSurface* s) {
        for (uint8_t n = 0; n < kSurfaceValues; n++) resendOne(s, n);
    }

    /// What a preset pad shows: empty, a stored preset, or the one applied.
    enum PadState : uint8_t { kPadEmpty = 0, kPadStored = 1, kPadActive = 2 };

    /// Every pad's state, one per grid cell, in one pass over the presets.
    void padStates(uint8_t out[kMaxPresets]) const {
        std::memset(out, kPadEmpty, kMaxPresets);
        for (uint8_t r = 0; r < presetCount_; r++)
            if (presets_[r].slot < kMaxPresets) out[presets_[r].slot] = padStateOf(presets_[r]);
    }

    /// The state of the pad on grid cell `slot`.
    uint8_t padState(uint8_t slot) const {
        for (uint8_t r = 0; r < presetCount_; r++)
            if (presets_[r].slot == slot) return padStateOf(presets_[r]);
        return kPadEmpty;
    }

    /// How a look applied from a pad comes in: the pad transition over its fade.
    LookTransition padTransition() const { return {static_cast<Transition>(padTransition_), padFade_ * 1000u}; }

    /// Apply the preset on grid cell `slot`, as a click on its pad does; false for an empty cell.
    bool pressPad(uint8_t slot) {
        for (uint8_t r = 0; r < presetCount_; r++)
            if (presets_[r].slot == slot) return applyPreset(presets_[r].name, StateSource::Request, padTransition());
        return false;
    }

    /// Push every value to one attached surface, one per tick20ms, starting over if one is running. A network surface asks for this rather than resendTo, since a burst of datagrams is what WiFi drops.
    void resendPaced(ControlSurface* s) {
        for (uint8_t i = 0; i < surfaceCount_; i++)
            if (surfaces_[i] == s) resendNext_[i] = 0;
    }

    /// Push value `slot`, counted as kSurfaceValues orders them, to one surface.
    void resendOne(ControlSurface* s, uint8_t slot) {
        if (!s || slot >= kSurfaceValues) return;
        if (slot >= kSlotCount) {
            s->sendValue(SurfaceControl::Pad, slot - kSlotCount, padState(slot - kSlotCount));
            return;
        }
        const SurfaceControl kind = slot < kSwitchCount               ? SurfaceControl::Switch
                                  : slot < kSwitchCount + kFaderCount ? SurfaceControl::Fader
                                                                      : SurfaceControl::Encoder;
        const uint8_t index = slot < kSwitchCount               ? slot
                            : slot < kSwitchCount + kFaderCount ? slot - kSwitchCount
                                                                : slot - kSwitchCount - kFaderCount;
        s->sendValue(kind, index, currentValue(kind, index));
    }

    /// Detach.
    void removeSurface(ControlSurface* s) {
        for (uint8_t i = 0; i < surfaceCount_; i++) {
            if (surfaces_[i] != s) continue;
            --surfaceCount_;
            surfaces_[i] = surfaces_[surfaceCount_];
            touched_[i] = touched_[surfaceCount_];
            resendNext_[i] = resendNext_[surfaceCount_];
            surfaces_[surfaceCount_] = nullptr;
            return;
        }
    }

    /// Set a switch, an encoder or a fader through the control path, so it drives its target exactly as a click does.
    void setValue(SurfaceControl kind, uint8_t index, uint8_t value) {
        const char* control = slotName(kind, index);
        auto* sched = Scheduler::instance();
        if (!control || !sched) return;
        char body[24];
        // A switch takes the literal, since the boolean parser reads true but not 255.
        if (kind == SurfaceControl::Switch) mm::formatTo(body, sizeof(body), "{\"value\":%s}", value ? "true" : "false");
        else mm::formatTo(body, sizeof(body), "{\"value\":%u}", static_cast<unsigned>(value));
        sched->setControl(name(), control, body);
    }

    /// The value a switch, an encoder or a fader holds now.
    uint8_t value(SurfaceControl kind, uint8_t index) const { return currentValue(kind, index); }

    /// A switch's, an encoder's or a fader's control name, null for anything else.
    static const char* slotName(SurfaceControl kind, uint8_t index) {
        switch (kind) {
            case SurfaceControl::Switch:  return index < kSwitchCount ? kSwitchNames[index] : nullptr;
            case SurfaceControl::Encoder: return index < kEncoderCount ? kEncoderNames[index] : nullptr;
            case SurfaceControl::Fader:   return index < kFaderCount ? kFaderNames[index] : nullptr;
            default: return nullptr;
        }
    }

    /// A TURN, not a position.
    void turn(uint8_t index, int8_t delta) {
        if (index >= kEncoderCount) return;
        // THE hardware boundary, and the only place a delta exists.
        const int v = static_cast<int>(encoders_[index]) + delta;
        encoders_[index] = static_cast<uint8_t>(v < 0 ? 0 : (v > 255 ? 255 : v));
        // driveEncoder clamps to the target's range and stores what it wrote, so a knob turned past.
        driveEncoder(index);
    }

    /// A hand is on this control of surface `by`, which holds back only `by`'s own motor or light; every other surface keeps following.
    void setTouched(ControlSurface* by, SurfaceControl kind, uint8_t index, bool held) {
        for (uint8_t s = 0; s < surfaceCount_; s++) {
            if (surfaces_[s] != by) continue;
            uint32_t* mask = touchMask(s, kind);
            if (!mask || index >= 32) return;
            if (held) { *mask |= (1u << index); return; }
            *mask &= ~(1u << index);
            // Let go: the value moved on while the hand was there, so the surface lands where it ended.
            by->sendValue(kind, index, currentValue(kind, index));
            return;
        }
    }

    /// Push changed values to every attached surface.
    void mirrorToSurfaces() {
        // FOLLOW first, and unconditionally:
        followTargets();
        if (surfaceCount_ == 0) return;
        if (displayMirrored_ != displayRevision_) {
            displayMirrored_ = displayRevision_;
            for (uint8_t i = 0; i < surfaceCount_; i++) surfaces_[i]->sendDisplay(display_);
        }
        for (uint8_t i = 0; i < kSwitchCount; i++)
            mirrorOne(SurfaceControl::Switch, i, switches_[i] ? 255 : 0, sentSwitches_[i]);
        for (uint8_t i = 0; i < kEncoderCount; i++)
            mirrorOne(SurfaceControl::Encoder, i, encoders_[i], sentEncoders_[i]);
        for (uint8_t i = 0; i < kFaderCount; i++)
            mirrorOne(SurfaceControl::Fader, i, faders_[i], sentFaders_[i]);
        // The pads change only when a preset is stored, moved, renamed, removed or applied, so they are read only then.
        if (padsMirrored_ == padsRevision_) return;
        padsMirrored_ = padsRevision_;
        uint8_t pads[kMaxPresets];
        padStates(pads);
        for (uint8_t i = 0; i < kMaxPresets; i++) mirrorOne(SurfaceControl::Pad, i, pads[i], sentPads_[i]);
    }

    /// Follow every assignment and push what moved, so a value changing underneath, such as a self-playing game, reaches a desk at once. A pass costs about 1.3 us with all 24 assigned, on a host; the preset pads add a pass only when one of them changed.
    void tick20ms() MM_NONBLOCKING override {
        MoonModule::tick20ms();
        mirrorToSurfaces();
        // One value of each paced resend.
        for (uint8_t i = 0; i < surfaceCount_; i++)
            if (resendNext_[i] < kSurfaceValues) resendOne(surfaces_[i], resendNext_[i]++);
    }

    /// Return the display strip to the device name once what it showed has gone stale.
    void tick1s() MM_NONBLOCKING override {
        MoonModule::tick1s();
        // The strip falls back to the device's name once what it was showing has gone stale.
        settleStrip();
    }

    /// Declare the strip, the switches, the encoders, the faders, the pads and the save form, in that order: the declaration order is the render order.
    void defineControls() override {
        // The display strip, ABOVE everything:
        controls_.addReadOnly("display", display_, sizeof(display_));
        controls_.setDisplayStrip(controls_.count() - 1);

        // The switch row sits at the TOP, above the encoders, matching the surfaces this mirrors.
        for (uint8_t i = 0; i < kSwitchCount; i++) {
            controls_.addControl(kSwitchNames[i], switches_[i]);
            controls_.setSwitchRow(controls_.count() - 1, true, switchTarget(i));
            controls_.setLive(controls_.count() - 1);
        }
        // Encoders next:
        for (uint8_t i = 0; i < kEncoderCount; i++) {
            controls_.addControl(kEncoderNames[i], encoders_[i]);
            controls_.setEncoder(controls_.count() - 1, true, encoderTarget(i));
            controls_.setLive(controls_.count() - 1);
        }
        // The ASSIGNMENTS, one hidden text control per surface control.
        for (uint8_t i = 0; i < kSwitchCount; i++) {
            std::snprintf(targetNames_[i], kTargetNameLen, "%sTarget", kSwitchNames[i]);
            controls_.addText(targetNames_[i], switchTargets_[i], kTargetLen);
            controls_.setHidden(controls_.count() - 1, true);
        }
        for (uint8_t i = 0; i < kEncoderCount; i++) {
            const uint8_t n = kSwitchCount + i;
            std::snprintf(targetNames_[n], kTargetNameLen, "%sTarget", kEncoderNames[i]);
            controls_.addText(targetNames_[n], encoderTargets_[i], kTargetLen);
            controls_.setHidden(controls_.count() - 1, true);
        }
        for (uint8_t i = 0; i < kFaderCount; i++) {
            const uint8_t n = kSwitchCount + kEncoderCount + i;
            std::snprintf(targetNames_[n], kTargetNameLen, "%sTarget", kFaderNames[i]);
            controls_.addText(targetNames_[n], faderTargets_[i], kTargetLen);
            controls_.setHidden(controls_.count() - 1, true);
        }
        // The fader bank, ABOVE the presets list, so the three surface banks read as one desk: @xref{the-three-banks-read-as-one-desk}.
        for (uint8_t i = 0; i < kFaderCount; i++) {
            controls_.addControl(kFaderNames[i], faders_[i]);
            controls_.setFader(controls_.count() - 1, true, surfaceTarget(i));
            controls_.setLive(controls_.count() - 1);
        }
        /// Click a pad to apply it, right-click or hold to edit it, drag to move it.
        /// @field name The preset's name, shown on its pad.
        /// @field captures Which containers the preset sets: Layouts, Effects, Drivers, Services or Playlist.
        /// @guide Kinds: Effects (violet), any board; Layouts (blue), geometry; Drivers (green), pins; Services (amber); Playlist (pink). Right-click an empty pad to save; a card's `{}` saves one module; a palette alone is a file in `/.config/presets/`.
        controls_.addList("presets", *this);
        // Which pad holds what is the device's own: saved here, left out of a preset, so applying a preset of Control leaves the pads where they are.
        controls_.setDeviceState(controls_.count() - 1);
        // The preset each container last applied, so the pads light the same after a reboot.
        for (uint8_t i = 0; i < kCaptureCount; i++) {
            controls_.addText(kActiveNames[i], current_[i], kMaxNameLen);
            controls_.setHidden(controls_.count() - 1, true);
            controls_.setDeviceState(controls_.count() - 1);
        }
        /// How a look applied from a pad comes in, as a lighting console fades a cue: a cut by default.
        controls_.addSelect("padTransition", padTransition_, kTransitionNames, static_cast<uint8_t>(Transition::Count));
        /// How many seconds a pad's transition takes.
        controls_.addControl("padFade", padFade_, 1, 60);
        controls_.setUnit(controls_.count() - 1, "s");
        controls_.setHidden(controls_.count() - 1, padTransition_ == static_cast<uint8_t>(Transition::Cut));   // a cut takes no time
        // The save form: input for the next save rather than configuration, so none of it is written to flash.
        controls_.addText("name", name_, sizeof(name_), validPresetName);
        controls_.setHidden(controls_.count() - 1, true);
        controls_.setLive(controls_.count() - 1);
        // The pad a save is aimed at:
        controls_.addControl("slot", saveSlot_, 0, kMaxPresets - 1);
        controls_.setHidden(controls_.count() - 1, true);
        controls_.setLive(controls_.count() - 1);
        controls_.addText("source", source_, sizeof(source_));
        controls_.setHidden(controls_.count() - 1, true);
        controls_.setLive(controls_.count() - 1);
        /// Saves the source module as the named preset.
        controls_.addButton("save");
        controls_.setHidden(controls_.count() - 1, true);
        MoonModule::defineControls();
    }

    /// A preset written or removed from outside (the File Manager, a restore, the gallery) updates its one row.
    void onFileChanged(const char* path) override {
        char name[kMaxNameLen];
        if (holdsPresetFolder(path)) rescan();   // the folder itself, or one holding it, went or came: every row may have changed
        else if (presetNameOf(path, name)) refreshPreset(name);
    }

    /// Whether `path` is the preset folder or a folder above it.
    static bool holdsPresetFolder(const char* path) {
        const size_t n = std::strlen(path);
        return n <= std::strlen(kPresetDir) && std::strncmp(kPresetDir, path, n) == 0 && (kPresetDir[n] == '/' || kPresetDir[n] == 0);
    }

    /// The preset a path names, a `.json` file directly in the folder, into `name`; false for any other path.
    static bool presetNameOf(const char* path, char (&name)[kMaxNameLen]) {
        const size_t dirLen = std::strlen(kPresetDir);
        if (std::strncmp(path, kPresetDir, dirLen) != 0 || path[dirLen] != '/') return false;
        const char* file = path + dirLen + 1;
        const size_t len = std::strlen(file);
        if (len < 6 || len - 5 >= kMaxNameLen || std::strcmp(file + len - 5, ".json") != 0 || std::strchr(file, '/')) return false;
        std::memcpy(name, file, len - 5);
        name[len - 5] = '\0';
        return true;
    }

    /// Take the surface seat, and scan the folder unless restoring the pads already did; a file with no pads list puts each preset on a free pad, as a build before that list did at every scan.
    void setup() override {
        // Take the seat before anything looks for us:
        seat_.claim();
        if (!scanned_) {
            rescan();
            placeOnFreePads();
        }
        dropStaleActive();   // the active names a boot restored, for files removed since
        MoonModule::setup();
    }

    /// `save` writes the current state; a fader drives whatever it targets; the rest is an assignment.
    void onControlChanged(const char* controlName) override {
        if (std::strcmp(controlName, "save") == 0) { savePreset(); return; }
        if (std::strncmp(controlName, "active", 6) == 0) { padsRevision_++; return; }   // another pad lights
        // An ASSIGNMENT changed:
        if (std::strstr(controlName, "Target") != nullptr) {
            rebuildControls();
            followTargets();
            resendEncoders();
            return;
        }
        driveNamed(controlName);
    }

    /// The switch, encoder or fader called `controlName` drives its target and reaches the surfaces.
    void driveNamed(const char* controlName) {
        for (uint8_t i = 0; i < kFaderCount; i++) {
            if (std::strcmp(controlName, kFaderNames[i]) != 0) continue;
            // Every writer reaches the surfaces, so nothing is marked sent beforehand; a touched control is held back only on the surface touching it.
            driveFader(i);
            // Pushed now rather than at the next 20 ms pass, so a forwarded move arrives at once.
            mirrorOne(SurfaceControl::Fader, i, faders_[i], sentFaders_[i]);
            return;
        }
        for (uint8_t i = 0; i < kEncoderCount; i++) {
            if (std::strcmp(controlName, kEncoderNames[i]) != 0) continue;
            // A transport writes a POSITION, exactly as it does for a fader, and the MOVEMENT is what.
            driveEncoder(i);
            mirrorOne(SurfaceControl::Encoder, i, encoders_[i], sentEncoders_[i]);
            return;
        }
        for (uint8_t i = 0; i < kSwitchCount; i++) {
            if (std::strcmp(controlName, kSwitchNames[i]) != 0) continue;
            // Not marked as already-sent, for the reason the fader branch above gives.
            driveSwitch(i);
            mirrorOne(SurfaceControl::Switch, i, switches_[i] ? 255 : 0, sentSwitches_[i]);
            return;
        }
    }

    // ---- ListSource: one row per preset file ----

    /// How many presets the folder holds.
    ListRow listRowCount() const override { return presetCount_; }

    /// Append one preset's row: its name, what it carries, and which roles it holds now.
    void writeListRow(JsonSink& sink, ListRow row) const override {
        if (row >= presetCount_) return;
        const Preset& p = presets_[row];
        // The name is written through writeJsonString, not raw; a preset on no pad has no slot.
        sink.appendf("{\"id\":%lu,", static_cast<unsigned long>(p.id));
        if (p.slot < kMaxPresets) sink.appendf("\"slot\":%u,", static_cast<unsigned>(p.slot));
        sink.append("\"name\":");
        sink.writeJsonString(p.name);
        sink.append(",\"captures\":");
        writeCaptured(sink, p);
        // The roles this preset covers, and which of them it holds now, as role NAMES:
        sink.append(",\"roles\":");
        writeRoleNames(sink, p.roles);
        const uint8_t active = activeRolesOf(p);
        sink.append(",\"activeRoles\":");
        writeRoleNames(sink, active);
        if (active) sink.append(",\"active\":true");
        // How much it holds: the layers it sets in Effects, and the effects and modifiers inside them.
        sink.appendf(",\"counts\":[%u,%u]", static_cast<unsigned>(p.counts[0]), static_cast<unsigned>(p.counts[1]));
        sink.append("}");
    }

    /// The expanded row:
    void writeListRowDetail(JsonSink& sink, ListRow row) const override {
        if (row >= presetCount_) return;
        const Preset& p = presets_[row];
        sink.append("{\"fields\":[{\"name\":\"name\",\"type\":\"text\",\"value\":");
        sink.writeJsonString(p.name);
        sink.append("},{\"name\":\"captures\",\"type\":\"text\",\"readonly\":true,\"value\":");
        writeCaptured(sink, p);
        sink.append("}]}");
    }

    // ---- Presets as an external surface (Home Assistant, and any future consumer).

    /// The containers a pad saves whole, named once here for the pad editor.
    void writeListOptionSets(JsonSink& sink) const override {
        sink.append("\"containers\":[");
        for (uint8_t i = 0; i < kCaptureCount; i++) sink.appendf("%s\"%s\"", i ? "," : "", kCapturable[i]);
        sink.append("]");
    }

    /// The one role this preset carries, or kCaptureCount when it sets none or several.
    uint8_t roleOf(uint8_t row) const {
        if (row >= presetCount_) return kCaptureCount;
        uint8_t found = kCaptureCount, n = 0;
        for (uint8_t i = 0; i < kCaptureCount; i++)
            if (presets_[row].roles & (1u << i)) { found = i; n++; }
        return n == 1 ? found : kCaptureCount;
    }

    /// Whether this preset is a pure look, which with one role each means its role is Effects.
    bool isLookOnly(uint8_t row) const { return roleOf(row) == kEffectsRole; }

    /// The preset's name, or null for an out-of-range row.
    const char* presetName(uint8_t row) const {
        return row < presetCount_ ? presets_[row].name : nullptr;
    }

    /// How many presets are on the device.
    uint8_t presetCount() const { return presetCount_; }

    /// Monotonic revision of the preset SET, bumped by every save, delete, rename and rescan.
    uint32_t presetsRevision() const { return presetsRevision_; }

    /// Apply a LOOK by name, coming in by `transition`, false for any other preset; a live apply, a playlist's step, leaves what it changes unmarked for saving.
    bool applyLookByName(const char* name, StateSource source = StateSource::Request, const LookTransition& transition = {}) {
        if (!name || !name[0]) return false;
        for (uint8_t i = 0; i < presetCount_; i++) {
            if (std::strcmp(presets_[i].name, name) != 0) continue;
            if (!isLookOnly(i)) return false;
            return applyPreset(presets_[i].name, source, transition);
        }
        return false;
    }

    /// Apply effect type `typeName` at its defaults as a live look, alone on one layer, coming in by `transition` and going to this device's groups: what a playlist's tag item steps through.
    bool applyEffectLook(const char* typeName, const LookTransition& transition = {}) {
        const char* shown = ModuleFactory::defaultNameOf(typeName);
        if (!shown) return false;
        Applying a;
        std::snprintf(a.name, sizeof(a.name), "%s", shown);   // copied at once: the display name sits in a shared buffer
        a.roles = 1u << kEffectsRole;
        a.look = a.replacesLook = true;
        a.source = StateSource::Live;
        a.readAtUs = platform::micros();
        // The look player writes its own part, since the tree an effect plays in is the light domain's to know.
        char body[192];
        const int at = mm::formatTo(body, sizeof(body), "{\"%s\":", kCapturable[kEffectsRole]);
        const LookPlayer* player = LookPlayer::active();
        if (!player || !player->writeEffectLook(body + at, sizeof(body) - static_cast<size_t>(at) - 1, a.name, typeName)) return false;
        std::strcat(body, "}");
        return applyDocument(a, body, transition);
    }

    /// Apply a look's document, the look playing going out by `t`: stepped aside first, a change by hand saved before a live step replaces it, and put back when the apply fails. The one apply a preset here and a group's look share.
    static StateDocumentResult applyLook(Scheduler& sched, const char* text, StateSource source, const LookTransition& t) {
        if (t.fades() && source == StateSource::Live) MoonModule::saveWaiting();
        LookPlayer* player = LookPlayer::active();   // asked for a cut too: it leaves the look in place and ends a fade under way
        const bool held = player && player->holdOutgoing(t);   // the look playing steps aside, to fade out while this one comes in
        const StateDocumentResult r = applyStateDocument(sched, text, source);
        if (!r.ok && held) player->restoreOutgoing();
        return r;
    }

    /// Read the look `name` ahead, off the render loop, so applying it next takes it from memory: @xref{reading-a-look-ahead}. Any other preset, or none, is left out.
    void readAhead(const char* name) {
        if (!effectivelyEnabled()) return;   // a disabled Control holds no task; the apply reads its file
        const Preset* p = name ? presetNamed(name) : nullptr;
        if (!p || !isLookOnly(static_cast<uint8_t>(p - presets_))) return;
        char path[128];
        pathFor(name, path, sizeof(path));
        if (prefetch_.request(path, kStateDocumentMax)) prefetchRevision_ = presetsRevision_;
    }

    /// What is read ahead, for a test.
    const PresetPrefetch& readAheadState() const { return prefetch_; }

    /// Disabled: the read-ahead task and what it read go with the module, and the next request starts it again.
    void release() override {
        prefetch_.stop();
        MoonModule::release();
    }

    /// Short of memory: the read-ahead task and what it read go at the frame boundary, and the next apply reads its file.
    void onLowMemory() MM_NONBLOCKING override {
        if (Scheduler* s = Scheduler::instance(); s && prefetch_.running()) s->callAtFrameBoundary(*this, &stopReadAhead);
        MoonModule::onLowMemory();
    }

    /// The one role the preset called `name` carries, kCaptureCount when it sets none or several, kNoPreset for a name absent from the device's presets.
    uint8_t roleNamed(const char* name) const {
        const Preset* p = name ? presetNamed(name) : nullptr;
        return p ? roleOf(static_cast<uint8_t>(p - presets_)) : kNoPreset;
    }

    /// The look applied most recently, or "" when none is.
    const char* currentLook() const { return liveLook_[0] ? liveLook_ : current_[kEffectsRole]; }

    /// Editable, since a pad is renamed and deleted from the surface.
    bool isEditableList() const override { return true; }
    /// The file keeps the pads: the presets on one, in pad order, which the rows already are.
    ListRow listSavedRowCount() const override {
        ListRow n = 0;
        while (n < presetCount_ && presets_[n].slot < kMaxPresets) n++;
        return n;
    }

    /// A pad as the file keeps it: the preset it holds, by name, since the name is the preset's key.
    void writeListRowSaved(JsonSink& sink, ListRow row) const override {
        if (row >= presetCount_) return;
        sink.append("{\"name\":");
        sink.writeJsonString(presets_[row].name);
        sink.appendf(",\"slot\":%u}", static_cast<unsigned>(presets_[row].slot));
    }

    /// Put each saved preset back on its pad; one whose file is gone, or whose pad another holds, stays off the grid.
    bool restoreList(const json::JsonDoc& doc, const json::JsonNode* rows) override {
        if (!scanned_) syncFolder();   // a boot restores the pads before setup scans
        for (uint8_t i = 0; i < presetCount_; i++) presets_[i].slot = kNoSlot;
        json::forEachObject(doc, rows, [&](const json::JsonNode* el) {
            char name[kMaxNameLen] = {};
            json::readString(json::member(doc, el, "name"), name, sizeof(name));
            const json::JsonNode* at = json::member(doc, el, "slot");
            const int slot = at ? static_cast<int>(json::readInt(at)) : -1;   // a row with no slot is on no pad, not on the first
            Preset* p = presetNamed(name);
            if (p && slot >= 0 && slot < kMaxPresets && !padHolder(static_cast<uint8_t>(slot))) p->slot = static_cast<uint8_t>(slot);
        });
        adoptFileSlots();
        sortBySlot();
        presetsRevision_++;
        padsRevision_++;
        return true;
    }

    /// Presets are triggered far more than they are edited, so the rows render as a grid of pads:
    bool listAsPads() const override { return true; }
    /// The preset on pad `slot`, by its row id.
    bool listRowAtPad(uint8_t slot, uint32_t& outId) const override {
        const Preset* p = padHolder(slot);
        if (p) outId = p->id;
        return p != nullptr;
    }

    /// The surface's shape.
    uint8_t listGridCols() const override { return kGridCols; }
    /// How many rows the surface renders.
    uint8_t listGridRows() const override { return kGridRows; }

    /// Deleting a row deletes the file.
    bool deleteListRow(uint32_t id) override {
        for (uint8_t i = 0; i < presetCount_; i++) {
            if (presets_[i].id != id) continue;
            char path[128];
            pathFor(presets_[i].name, path, sizeof(path));
            // Remember the name before the row goes:
            char goneName[kMaxNameLen];
            std::snprintf(goneName, sizeof(goneName), "%s", presets_[i].name);
            const bool ok = platform::fsRemove(path);
            if (ok) writeStrip("deleted %s", goneName);
            else    setStatusf(Severity::Error, "could not delete %s", goneName);
            refreshPreset(goneName);
            return ok;
        }
        return false;
    }

    /// A fader drives its target through Scheduler::setControl, the same domain-neutral primitive.
    const char* surfaceTarget(uint8_t index) const {
        return index < kFaderCount ? pickTarget(assigned(1, index), index, autoFaders_) : nullptr;
    }

    /// What a switch drives, as "Module.control", or null when it drives nothing yet.
    const char* switchTarget(uint8_t index) const {
        return index < kSwitchCount ? pickTarget(assigned(0, index), index, autoSwitches_) : nullptr;
    }

    /// What an encoder drives, as "Module.control", or null when it drives nothing yet.
    const char* encoderTarget(uint8_t index) const {
        return index < kEncoderCount ? pickTarget(assigned(2, index), index, autoEncoders_) : nullptr;
    }

    /// The effect the surface follows: the one enabled last, so switching a look on brings its controls to the desk, or else the first one running.
    static MoonModule* focusedEffect() {
        MoonModule* last = MoonModule::lastEnabledEffect();
        if (last && last->effectivelyEnabled()) return last;
        Scheduler* s = Scheduler::instance();
        for (uint8_t i = 0; s && i < s->moduleCount(); i++)
            if (MoonModule* first = firstEnabledEffect(s->module(i))) return first;
        return nullptr;
    }

    /// Map the focused effect's controls, in the order it declares them, onto every slot from the second on that nobody assigned by hand, as a desk's plug-in mode does. The first slot of each bank stays the device's own.
    void refreshAutomap() {
        char (*banks[3])[kTargetLen] = {autoSwitches_, autoFaders_, autoEncoders_};
        uint8_t next[3] = {};
        bool changed = false;
        // Whether bank `b` has a slot left that nobody assigned by hand, stepping over the ones somebody did.
        const auto freeSlot = [&](int b) {
            while (next[b] < kAutoSlots && assigned(static_cast<uint8_t>(b), next[b] + 1)[0]) changed |= setAuto(banks[b][next[b]++], nullptr, nullptr);
            return next[b] < kAutoSlots;
        };
        if (MoonModule* focus = focusedEffect()) {
            const ControlList& cs = focus->controls();
            for (uint8_t i = 0; i < cs.count(); i++) {
                const int b = autoBank(cs[i], freeSlot(1));
                if (b >= 0 && freeSlot(b)) changed |= setAuto(banks[b][next[b]++], focus, cs[i].name);
            }
        }
        for (uint8_t b = 0; b < 3; b++)
            for (; next[b] < kAutoSlots; next[b]++) changed |= setAuto(banks[b][next[b]], nullptr, nullptr);
        if (!changed) return;
        rebuildControls();   // the cards show what each slot drives now
        followTargets();
        resendEncoders();
    }

    /// Show every encoder again, since a ring is scaled by what its knob drives, which just changed.
    void resendEncoders() {
        for (uint8_t s = 0; s < surfaceCount_; s++)
            for (uint8_t i = 0; i < kEncoderCount; i++) surfaces_[s]->sendValue(SurfaceControl::Encoder, i, encoders_[i]);
    }

    /// Automap after every rebuild walk, which is when the focus and a script's controls can change.
    void onTreePrepared() override { refreshAutomap(); }

    /// A binding names its module, so a rename rewrites every binding that named the old one, and the card saves them; one the new name makes too long says so.
    void onModuleRenamed(const char* from, const char* to) override {
        uint8_t moved = 0, tooLong = 0;
        char (*hand[3])[kTargetLen] = {switchTargets_, faderTargets_, encoderTargets_};
        for (uint8_t b = 0; b < 3; b++)
            for (uint8_t i = 0; i <= kAutoSlots; i++) {
                char* t = hand[b][i];
                const bool own = t[0];
                if (!own) std::snprintf(t, kTargetLen, "%s", assigned(b, i));   // a default names its module too, written down where the rename moves it
                const Retarget r = retarget(t, from, to);
                if (!own && r != Retarget::Moved) t[0] = 0;
                moved += r == Retarget::Moved;
                tooLong += r == Retarget::TooLong;
            }
        if (moved) markDirty();
        if (tooLong) setStatusf(Severity::Warning, "%u binding(s) to %s no longer fit after its rename: assign them again", tooLong, to);
    }

    enum class Retarget : uint8_t { None, Moved, TooLong };

    /// `target` as "<from>.<control>" becomes "<to>.<control>"; None when it names another module, TooLong when the new one does not fit and the binding stays as it was.
    static Retarget retarget(char* target, const char* from, const char* to) {   // a kTargetLen buffer, declared below
        const size_t n = std::strlen(from);
        if (std::strncmp(target, from, n) != 0 || target[n] != '.') return Retarget::None;
        char moved[kTargetLen];
        const int len = std::snprintf(moved, sizeof(moved), "%s%s", to, target + n);
        if (len < 0 || len >= static_cast<int>(sizeof(moved))) return Retarget::TooLong;
        std::memcpy(target, moved, static_cast<size_t>(len) + 1);
        return Retarget::Moved;
    }

    /// Drives whatever `switchTarget` declares.
    void driveSwitch(uint8_t index) {
        if (index >= kSwitchCount) return;
        char module[24];
        const char* name = splitTarget(switchTarget(index), module);
        if (!name) return;
        auto* sched = Scheduler::instance();
        if (!sched) return;
        // A button takes every write as a press, so a switch drives one on the way down only.
        const ControlDescriptor* tc = findControl(module, name);
        if (tc && tc->type == ControlType::Button && !switches_[index]) return;
        // An unchanged target is not rewritten, as in driveSurface; `enabled` is no declared control yet reads back the same way, and rewriting it rebuilds the tree.
        int32_t current = 0;
        if ((!tc || tc->type != ControlType::Button) && sched->getControlWide(module, name, current)
            && (current != 0) == switches_[index]) return;
        char body[32];
        std::snprintf(body, sizeof(body), "{\"value\":%s}", switches_[index] ? "true" : "false");
        sched->setControl(module, name, body);
        // On or off rather than 1 or 0, and a module's `enabled` named by its module, since every such switch drives `enabled`.
        writeStrip("%s %s", std::strcmp(name, "enabled") == 0 ? module : name, switches_[index] ? "on" : "off");
    }

    /// Read every bound control back, so a surface FOLLOWS what it drives.
    void followTargets() {
        auto* sched = Scheduler::instance();
        if (!sched) return;
        for (uint8_t i = 0; i < kFaderCount; i++) pullTarget(SurfaceControl::Fader, i, faders_[i]);
        // Encoders follow too.
        for (uint8_t i = 0; i < kEncoderCount; i++) pullTarget(SurfaceControl::Encoder, i, encoders_[i]);
        for (uint8_t i = 0; i < kSwitchCount; i++) {
            uint8_t v = switches_[i] ? 255 : 0;
            if (pullTarget(SurfaceControl::Switch, i, v)) switches_[i] = v != 0;
        }
    }

    /// A target control's descriptor, for its type and bounds.
    static const ControlDescriptor* findControl(const char* moduleName, const char* controlName) {
        auto* sched = Scheduler::instance();
        MoonModule* m = sched ? sched->firstByName(moduleName) : nullptr;
        if (!m) return nullptr;
        const ControlList& cs = m->controls();
        for (uint8_t i = 0; i < cs.count(); i++)
            if (std::strcmp(cs[i].name, controlName) == 0) return &cs[i];
        return nullptr;
    }

    /// What a surface control drives, as "Module.control", or null when it drives nothing yet.
    const char* targetOf(SurfaceControl kind, uint8_t index) const {
        return kind == SurfaceControl::Switch  ? switchTarget(index)
             : kind == SurfaceControl::Encoder ? encoderTarget(index)
                                               : surfaceTarget(index);
    }

    /// Split "Module.control" into the module's name, written to `module`, and the control's, returned; null when there is none.
    static const char* splitTarget(const char* target, char (&module)[24]) {
        const char* dot = target ? std::strchr(target, '.') : nullptr;
        if (!dot) return nullptr;
        const size_t n = std::min(static_cast<size_t>(dot - target), sizeof(module) - 1);
        std::memcpy(module, target, n);
        module[n] = '\0';
        return dot + 1;
    }

    /// The values a control takes, from `lo` to `hi`, a choice counted to its last option.
    static void rangeOf(const ControlDescriptor& c, int& lo, int& hi) {
        lo = c.min;
        hi = (c.type == ControlType::Select || c.type == ControlType::Palette) ? static_cast<int>(c.max) - 1
                                                                               : static_cast<int>(c.max);
    }

    /// The values what a surface control drives takes; false when it drives nothing.
    bool targetRange(SurfaceControl kind, uint8_t index, int& lo, int& hi) const {
        char module[24];
        const char* name = splitTarget(targetOf(kind, index), module);
        const ControlDescriptor* tc = name ? findControl(module, name) : nullptr;
        if (tc) rangeOf(*tc, lo, hi);
        return tc != nullptr;
    }

    /// One control's read-back.
    bool pullTarget(SurfaceControl kind, uint8_t index, uint8_t& value) {
        char module[24];
        const char* name = splitTarget(targetOf(kind, index), module);
        if (!name) return false;                      // unassigned: nothing to follow
        auto* sched = Scheduler::instance();
        if (!sched) return false;
        uint8_t live = 0;
        if (!sched->getControl(module, name, live)) return false;
        if (live == value) return false;
        value = live;
        return true;
    }

    /// Write a surface control's value onto whatever it targets.
    void driveSurface(SurfaceControl kind, uint8_t index) {
        char module[24];
        const char* name = splitTarget(targetOf(kind, index), module);
        if (!name) return;                            // unassigned
        auto* sched = Scheduler::instance();
        if (!sched) return;
        uint8_t value = kind == SurfaceControl::Encoder ? encoders_[index] : faders_[index];
        // Clamped to the TARGET's range before writing:
        if (const ControlDescriptor* tc = findControl(module, name)) {
            int lo = 0, hi = 255;
            rangeOf(*tc, lo, hi);
            if (value > hi) value = static_cast<uint8_t>(hi < 0 ? 0 : hi);
            if (value < lo) value = static_cast<uint8_t>(lo);
        }
        // And the control itself holds what it wrote, so the next read agrees with the target.
        if (kind == SurfaceControl::Encoder) encoders_[index] = value; else faders_[index] = value;
        // An unchanged target is not rewritten: an OSC echo of a sent value would otherwise read as a player taking a self-playing game's control.
        int32_t current = 0;
        if (sched->getControlWide(module, name, current) && current == value) return;
        char body[32];
        std::snprintf(body, sizeof(body), "{\"value\":%u}", static_cast<unsigned>(value));
        sched->setControl(module, name, body);
        showOnStrip(module, name, value);
        followTargets();   // siblings on the same target update now, not at the next pass
    }

    /// Write one fader's value onto whatever it targets.
    void driveFader(uint8_t index)   { driveSurface(SurfaceControl::Fader, index); }
    /// Write one encoder's value onto whatever it targets.
    void driveEncoder(uint8_t index) { driveSurface(SurfaceControl::Encoder, index); }

    /// Put text on the display strip, and start its five-second life.
    void writeStrip(const char* fmt, ...) {
        va_list ap;
        va_start(ap, fmt);
        char text[sizeof(display_)];
        std::vsnprintf(text, sizeof(text), fmt, ap);
        va_end(ap);
        showDisplay(text);
        stripWrittenMs_ = platform::millis();
        stripActive_ = true;
    }

    /// Put `text` on the display, telling the surfaces only when it changed.
    void showDisplay(const char* text) {
        if (std::strcmp(text, display_) == 0) return;
        mm::formatTo(display_, sizeof(display_), "%s", text);
        displayRevision_++;
    }

    /// Settle the strip once nothing has happened for a while:
    void settleStrip() {
        if (!stripActive_) return;
        // ELAPSED time, never a comparison of two absolute stamps:
        const uint32_t age = platform::millis() - stripWrittenMs_;
        if (age < kStripHoldMs) return;                        // still showing the change
        const char* name = deviceName();
        // Two holds after the change: the product, then the device. Beyond that, nothing to do.
        showDisplay(age >= kStripHoldMs * 2 && name && name[0] ? name : "MoonLight");
    }

    /// The device's name, read through the control system rather than by reaching into SystemModule:
    static const char* deviceName() {
        const ControlDescriptor* c = findControl("System", "deviceName");
        return (c && c->ptr && c->type == ControlType::Text) ? static_cast<const char*>(c->ptr)
                                                             : nullptr;
    }

    /// How long the strip holds what it was told, before falling back to the device's name.
    static constexpr uint32_t kStripHoldMs = 5000;

    /// Write the last thing that happened onto the display strip.
    static bool paletteNameAt(uintptr_t optionsFn, uint8_t index, char* out, size_t outLen) {
        JsonSink sink(out, outLen);
        sink.requestName(index);
        reinterpret_cast<PaletteOptionsFn>(optionsFn)(sink);
        return out[0] != 0 && !sink.overflowed();
    }

    /// Write the last change onto the strip, an option's name rather than its index.
    void showOnStrip(const char* module, const char* control, uint8_t value) {
        auto* sched = Scheduler::instance();
        MoonModule* target = sched ? sched->firstByName(module) : nullptr;
        if (!target) return;
        const ControlList& cs = target->controls();
        for (uint8_t i = 0; i < cs.count(); i++) {
            if (std::strcmp(cs[i].name, control) != 0) continue;
            // A Select carries its options in the descriptor:
            const bool isSelect = cs[i].type == ControlType::Select && cs[i].aux;
            char paletteName[24] = {};
            // "control value", with the name first:
            if (isSelect && value < cs[i].max) {
                const auto* opts = reinterpret_cast<const char* const*>(cs[i].aux);
                writeStrip("%s %s", control, opts[value] ? opts[value] : "");   // a released list holds null rows
            } else if (cs[i].type == ControlType::Palette && cs[i].aux && value < cs[i].max
                       && paletteNameAt(cs[i].aux, value, paletteName, sizeof(paletteName))) {
                // The NAME, not "37":
                writeStrip("%s %s", control, paletteName);
            } else {
                writeStrip("%s %u", control, static_cast<unsigned>(value));
            }
            return;
        }
    }

    /// Reorder:
    bool moveListRow(uint32_t id, uint8_t to) override {
        if (to >= kMaxPresets) return false;
        Preset* moving = nullptr;
        for (uint8_t i = 0; i < presetCount_; i++) if (presets_[i].id == id) { moving = &presets_[i]; break; }
        if (!moving) return false;
        if (moving->slot == to) return true;

        Preset* occupant = nullptr;
        for (uint8_t i = 0; i < presetCount_; i++)
            if (presets_[i].slot == to && presets_[i].id != id) { occupant = &presets_[i]; break; }

        // Swap rather than overwrite: an occupant takes the moving preset's pad, or leaves the grid when it had none.
        if (occupant) occupant->slot = moving->slot;
        moving->slot = to;
        markDirty();          // the pads are this module's file
        presetsRevision_++;   // the surface changed: consumers caching the list must re-read
        padsRevision_++;
        sortBySlot();
        return true;
    }

    /// A pad's action applies its preset.
    bool applyListRow(uint32_t id) override {
        for (uint8_t i = 0; i < presetCount_; i++)
            if (presets_[i].id == id) return applyPreset(presets_[i].name, StateSource::Request, padTransition());
        return false;
    }

    /// A preset's name is its file name, so it is unique and addresses the row.
    bool listRowNamed(const char* name, uint32_t& outId) const override {
        for (uint8_t i = 0; name && i < presetCount_; i++)
            if (std::strcmp(presets_[i].name, name) == 0) { outId = presets_[i].id; return true; }
        return false;
    }

    /// A row's one editable field is its name.
    bool setListRowField(uint32_t id, const char* field, const char* valueJson) override {
        for (uint8_t i = 0; i < presetCount_; i++) {
            if (presets_[i].id != id) continue;
            if (std::strcmp(field, "name") == 0) {
                char newName[kMaxNameLen] = {};
                mm::json::parseString(valueJson, "value", newName, sizeof(newName));
                return renamePreset(presets_[i].name, newName);
            }
            return false;
        }
        return false;
    }

private:
    struct Preset {
        uint32_t id = 0;
        char name[kMaxNameLen] = {};
        uint8_t roles = 0;        // bit i: the document sets kCapturable[i]
        bool older = false;       // written in the flat format before presets were documents
        uint8_t slot = kNoSlot;   // its pad (0..kMaxPresets-1), kNoSlot when it is on none
        uint8_t fileSlot = kNoSlot;   // the pad an older file names at its root, until adoptFileSlots moves it here
        bool seen = false;        // found by the folder walk syncFolder is running
        uint8_t counts[2] = {};   // the layers it sets in Effects, and the effects and modifiers inside them
        bool replacesLook = false;   // it replaces the Effects container's layers, so the look playing can fade out beside it
    };

    /// A stored preset's pad: applied when it is the current preset of any role.
    PadState padStateOf(const Preset& p) const { return activeRolesOf(p) ? kPadActive : kPadStored; }

    /// The roles `p` holds now, bit i for kCapturable[i].
    uint8_t activeRolesOf(const Preset& p) const {
        uint8_t mask = 0;
        for (uint8_t i = 0; i < kCaptureCount; i++)
            if (p.name[0] && std::strcmp(p.name, heldBy(i)) == 0) mask |= 1u << i;
        return mask;
    }

    /// The preset holding role `i` now: the playlist's live look while one runs, else the configured one.
    const char* heldBy(uint8_t i) const { return i == kEffectsRole && liveLook_[0] ? liveLook_ : current_[i]; }

    /// The roles in `mask` as a JSON array of role names.
    static void writeRoleNames(JsonSink& sink, uint8_t mask) {
        sink.append("[");
        bool first = true;
        for (uint8_t i = 0; i < kCaptureCount; i++) {
            if (!(mask & (1u << i))) continue;
            sink.appendf("%s\"%s\"", first ? "" : ",", kCaptureRole[i]);
            first = false;
        }
        sink.append("]");
    }

    /// Re-read the folder.
    void rescan() {
        presetsRevision_++;   // consumers caching the list re-read it
        padsRevision_++;
        syncFolder();
        dropStaleActive();
        adoptFileSlots();
        sortBySlot();
    }

    /// Clear each active name whose preset file is gone.
    void dropStaleActive() {
        for (auto& held : current_)
            if (held[0] && !presetNamed(held)) { held[0] = '\0'; markDirty(); }
        if (liveLook_[0] && !presetNamed(liveLook_)) liveLook_[0] = '\0';
    }

    /// Each preset on no pad takes the first free one, in folder order, while pads are free.
    void placeOnFreePads() {
        uint8_t pad = 0;
        for (uint8_t i = 0; i < presetCount_; i++) {
            if (presets_[i].slot != kNoSlot) continue;
            while (pad < kMaxPresets && padHolder(pad)) pad++;
            if (pad == kMaxPresets) break;
            presets_[i].slot = pad;
            markDirty();
        }
        sortBySlot();
    }

    /// Make the rows the folder's files, each preset keeping its row, and so its id and its pad, by name.
    void syncFolder() {
        platform::fsMkdir(kPresetDir);
        for (uint8_t i = 0; i < presetCount_; i++) presets_[i].seen = false;
        turnedAway_ = false;
        platform::fsList(kPresetDir, &onEntry, this);
        uint8_t kept = 0;
        for (uint8_t i = 0; i < presetCount_; i++)
            if (presets_[i].seen) presets_[kept++] = presets_[i];
        if (kept != presetCount_) markDirty();   // a file gone takes its pad with it
        presetCount_ = kept;
        if (turnedAway_ && presetCount_ < kMaxPresets) {   // the files a full table turned away, in the room the gone ones left
            turnedAway_ = false;
            platform::fsList(kPresetDir, &onEntry, this);
        }
        if (turnedAway_) warnTableFull();
        for (uint8_t i = 0; i < presetCount_; i++) readHeader(presets_[i]);
        scanned_ = true;
    }

    /// The status when a file in the folder has no row: the table holds kMaxPresets.
    void warnTableFull() {
        setStatusf(Severity::Warning, "the device holds %u presets: a file in the folder is not listed", static_cast<unsigned>(kMaxPresets));
    }

    /// Re-read one preset after its file changed, which costs one file where a folder walk on an ESP32 costs tens of milliseconds per preset.
    void refreshPreset(const char* name) {
        presetsRevision_++;
        padsRevision_++;
        uint8_t at = 0;
        while (at < presetCount_ && std::strcmp(presets_[at].name, name) != 0) at++;
        char path[128];
        pathFor(name, path, sizeof(path));
        if (platform::fsSize(path) < 0) {   // gone: its row and any pad it held
            if (at < presetCount_) {
                if (presets_[at].slot < kMaxPresets) markDirty();   // its pad comes free
                for (uint8_t i = at; i + 1 < presetCount_; i++) presets_[i] = presets_[i + 1];
                presetCount_--;
            }
            clearCurrentIfNamed(name);
            return;
        }
        if (at == presetCount_) {   // a new file arrives on no pad
            if (presetCount_ >= kMaxPresets) { warnTableFull(); return; }   // the file is written and stays unlisted, which the status says
            Preset& added = presets_[presetCount_++];
            added = Preset{};
            added.id = ++nextId_;
            std::snprintf(added.name, sizeof(added.name), "%s", name);
        }
        readHeader(presets_[at]);   // the row keeps its id, so the UI keeps it open, and its pad
        adoptFileSlots();
        sortBySlot();
    }

    /// The first pad nobody holds, or kNoSlot when the grid is full.
    uint8_t firstFreePad() const {
        for (uint8_t s = 0; s < kMaxPresets; s++)
            if (!padHolder(s)) return s;
        return kNoSlot;
    }

    /// Move the pad an older file names into this module's file: the preset takes it when it is on no pad and the pad is free, and the file loses the key.
    void adoptFileSlots() {
        for (uint8_t i = 0; i < presetCount_; i++) {
            Preset& p = presets_[i];
            if (p.fileSlot == kNoSlot) continue;
            if (p.slot == kNoSlot && p.fileSlot < kMaxPresets && !padHolder(p.fileSlot)) p.slot = p.fileSlot;
            p.fileSlot = kNoSlot;
            if (!stripFileSlot(p)) setStatusf(Severity::Error, "could not move the pad out of %s", p.name);
            markDirty();
        }
    }

    /// Pad order, the presets on no pad last, so the saved rows are the first ones.
    void sortBySlot() {
        for (uint8_t i = 1; i < presetCount_; i++) {
            Preset key = presets_[i];
            int j = i - 1;
            while (j >= 0 && presets_[j].slot > key.slot) { presets_[j + 1] = presets_[j]; j--; }
            presets_[j + 1] = key;
        }
    }

    static void onEntry(const char* name, bool isDir, uint32_t /*size*/, void* user) {
        auto* self = static_cast<ControlModule*>(user);
        if (isDir) return;
        const size_t len = std::strlen(name);
        if (len < 6 || std::strcmp(name + len - 5, ".json") != 0) return;   // only our files
        // Skip a name too long to hold, rather than truncating it:
        const size_t stem = len - 5;
        if (stem >= sizeof(Preset::name)) return;
        char stemName[kMaxNameLen];
        std::memcpy(stemName, name, stem);
        stemName[stem] = '\0';
        if (Preset* known = self->presetNamed(stemName)) { known->seen = true; return; }
        if (self->presetCount_ >= kMaxPresets) { self->turnedAway_ = true; return; }   // a known row is marked first, so a full table keeps every row it has
        Preset& p = self->presets_[self->presetCount_];
        p = Preset{};   // the row is reused across scans
        std::memcpy(p.name, stemName, stem + 1);
        p.id = ++self->nextId_;
        p.seen = true;
        self->presetCount_++;
    }

    /// Drop any active-role claim held by `name`, called when its file goes away.
    void clearCurrentIfNamed(const char* name) {
        for (uint8_t i = 0; i < kCaptureCount; i++)
            if (std::strcmp(current_[i], name) == 0) { current_[i][0] = '\0'; markDirty(); }
        if (std::strcmp(liveLook_, name) == 0) liveLook_[0] = '\0';
        padsRevision_++;
    }

    /// Move an active-role claim to a preset's new name, so a rename does not silently unlight it.
    void renameCurrent(const char* from, const char* to) {
        for (uint8_t i = 0; i < kCaptureCount; i++)
            if (std::strcmp(current_[i], from) == 0)
                std::snprintf(current_[i], sizeof(current_[i]), "%s", to);
        if (std::strcmp(liveLook_, from) == 0) std::snprintf(liveLook_, sizeof(liveLook_), "%s", to);
        markDirty();
        padsRevision_++;
    }

    /// A preset name becomes a FILE name, so it must not be able to steer the path.
    static bool validPresetName(const char* value) {
        if (!value) return false;
        const size_t n = std::strlen(value);
        if (n == 0 || n >= kMaxNameLen) return false;
        for (size_t i = 0; i < n; i++) {
            const unsigned char b = static_cast<unsigned char>(value[i]);
            if (b < 0x20 || b > 0x7E) return false;          // printable ASCII only
            if (b == '/' || b == '\\' || b == '.') return false;   // no separator, no dot-segment
        }
        return true;
    }

    /// Read what a preset sets, from the document's top-level keys, and the pad an older file names.
    void readHeader(Preset& p) {
        p.roles = 0;
        p.older = false;
        p.counts[0] = p.counts[1] = 0;
        p.fileSlot = kNoSlot;
        p.replacesLook = false;
        char path[128];
        pathFor(p.name, path, sizeof(path));
        char* body = readFile(path);
        if (!body) return;
        json::JsonDoc doc;
        if (json::parse(body, doc)) {
            const json::JsonNode* root = doc.rootNode();
            if (root && root->type == json::JsonType::Object)
                for (const json::JsonNode* m = doc.node(root->firstChild); m; m = doc.node(m->next)) readRootKey(p, doc, *m);
        }
        platform::free(body);
    }

    /// What one root key says about a preset: the flat format's header, its pad, or a container it sets.
    static void readRootKey(Preset& p, const json::JsonDoc& doc, const json::JsonNode& m) {
        if (std::strcmp(m.key, "captures") == 0) p.older = true;
        if (std::strcmp(m.key, kSlotKey) == 0 && m.type == json::JsonType::Int)
            p.fileSlot = m.intValue >= 0 && m.intValue < kMaxPresets ? static_cast<uint8_t>(m.intValue) : kMaxPresets;   // out of range: stripped, on no pad
        for (uint8_t r = 0; m.type == json::JsonType::Object && r < kCaptureCount; r++)
            if (std::strcmp(m.key, kCapturable[r]) == 0) {
                p.roles |= 1u << r;
                // The Effects container alone: its layers and their modules are what an effects pad names.
                if (r != kEffectsRole) continue;
                countModules(p, doc, m);
                p.replacesLook = replacesChildren(doc, &m);   // the applier's own predicate, so the fade and the apply agree
            }
    }

    /// Whether a document node is a module: an object that names its type, as every module in a state document does.
    static bool isModuleNode(const json::JsonDoc& doc, const json::JsonNode& n) {
        if (n.type != json::JsonType::Object) return false;
        for (const json::JsonNode* k = doc.node(n.firstChild); k; k = doc.node(k->next))
            if (k->key && std::strcmp(k->key, "type") == 0) return true;
        return false;
    }

    /// Count the layers an Effects container sets and the modules inside them, while the file is parsed anyway, so a pad can say how much it holds.
    static void countModules(Preset& p, const json::JsonDoc& doc, const json::JsonNode& container) {
        for (const json::JsonNode* c = doc.node(container.firstChild); c; c = doc.node(c->next)) {
            if (!isModuleNode(doc, *c)) continue;
            if (p.counts[0] < UINT8_MAX) p.counts[0]++;
            for (const json::JsonNode* g = doc.node(c->firstChild); g; g = doc.node(g->next))
                if (isModuleNode(doc, *g) && p.counts[1] < UINT8_MAX) p.counts[1]++;
        }
    }

    /// The low-memory signal's call at the frame boundary, where stopping a task may wait for it.
    static void stopReadAhead(MoonModule& m) { static_cast<ControlModule&>(m).prefetch_.stop(); }

    /// A preset file whole, on the heap (caller frees), or null when absent, empty or past the largest state document; one open, FilesystemModule::readWholeFile.
    static char* readFile(const char* path) { return FilesystemModule::readWholeFile(path, kStateDocumentMax); }

    /// What a row says the preset sets: the containers by name, or that it predates documents.
    static void writeCaptured(JsonSink& sink, const Preset& p) {
        if (p.older) { sink.writeJsonString("an older format"); return; }
        char list[48] = {};
        for (uint8_t i = 0; i < kCaptureCount; i++)
            if (p.roles & (1u << i))
                std::snprintf(list + std::strlen(list), sizeof(list) - std::strlen(list), "%s%s", list[0] ? "," : "", kCapturable[i]);
        sink.writeJsonString(list[0] ? list : "(unknown)");
    }

    /// The preset of this name, or null.
    const Preset* presetNamed(const char* name) const {
        for (uint8_t i = 0; i < presetCount_; i++)
            if (std::strcmp(presets_[i].name, name) == 0) return &presets_[i];
        return nullptr;
    }
    Preset* presetNamed(const char* name) {
        return const_cast<Preset*>(static_cast<const ControlModule*>(this)->presetNamed(name));
    }

    /// Rewrite an older preset file with the pad dropped from its root.
    bool stripFileSlot(const Preset& p) {
        char path[128];
        pathFor(p.name, path, sizeof(path));
        char* body = readFile(path);
        if (!body) return false;
        JsonSink sink;
        withoutSlot(sink, body);
        platform::free(body);
        return sink.size() > 0 && !sink.overflowed() && platform::fsWriteAtomic(path, sink.data(), sink.size());
    }

    /// A preset file's text with the pad dropped from its root, wherever the member stands: parsed, and written back with every other member.
    static void withoutSlot(JsonSink& sink, const char* body) {
        json::JsonDoc doc;
        if (!json::parse(body, doc)) return;
        const json::JsonNode* root = doc.rootNode();
        if (!root || root->type != json::JsonType::Object) return;
        sink.append("{");
        bool first = true;
        for (const json::JsonNode* m = doc.node(root->firstChild); m; m = doc.node(m->next)) {
            if (std::strcmp(m->key, kSlotKey) == 0) continue;
            if (!first) sink.append(",");
            first = false;
            sink.writeJsonString(m->key);
            sink.append(":");
            json::write(sink, doc, m);
        }
        sink.append("}");
    }

    static void pathFor(const char* name, char* out, size_t n) {
        std::snprintf(out, n, "%s/%s.json", kPresetDir, name);
    }

    /// Write the source module as a state document.
    void savePreset() {
        // A pad names one save, refused or not, so the next save from a card is never aimed at it.
        struct AimOnce { uint8_t& slot; ~AimOnce() { slot = kNoSlot; } } aimOnce{saveSlot_};
        MoonModule* m = saveSource();
        if (!m) return;
        if (const char* why = m->refuseSaveAs(name_)) { setStatusf(Severity::Warning, "%s", why); return; }
        // A pad can hold one preset:
        if (const Preset* holder = padHolder(saveSlot_); holder && std::strcmp(holder->name, name_) != 0) {
            setStatusf(Severity::Warning, "pad %u is taken by %s", static_cast<unsigned>(saveSlot_ + 1), holder->name);
            return;
        }
        // The chosen pad; with none chosen, the pad of the preset it overwrites, else the first free one.
        const Preset* same = presetNamed(name_);
        const uint8_t held = same ? same->slot : kNoSlot;
        storePreset(*m, saveSlot_ < kMaxPresets ? saveSlot_ : held < kMaxPresets ? held : firstFreePad());
    }

    /// The module a save writes, or null with the reason shown.
    MoonModule* saveSource() {
        if (name_[0] == 0) { setStatusf(Severity::Warning, "name the preset first"); return nullptr; }
        auto* sched = Scheduler::instance();
        MoonModule* m = sched ? sched->firstByName(source_) : nullptr;
        if (!m) setStatusf(Severity::Error, "%s is not on this device", source_[0] ? source_ : "(no source)");
        return m;
    }

    /// Write `m` as the preset called name_, on pad `slot` when it names one.
    void storePreset(MoonModule& m, uint8_t slot) {
        JsonSink sink;
        if (!writePresetFile(sink, m)) return;
        char path[128];
        pathFor(name_, path, sizeof(path));
        const bool ok = platform::fsWriteAtomic(path, sink.data(), sink.size());
        setStatusf(ok ? Severity::Status : Severity::Error, ok ? "saved %s" : "could not save %s", name_);
        refreshPreset(name_);
        Preset* p = presetNamed(name_);
        if (!ok || !p || slot >= kMaxPresets || p->slot == slot) return;
        p->slot = slot;
        markDirty();
        sortBySlot();
    }

    /// The preset on pad `slot`, or null when it is free or no pad is named.
    const Preset* padHolder(uint8_t slot) const {
        for (uint8_t i = 0; slot < kMaxPresets && i < presetCount_; i++)
            if (presets_[i].slot == slot) return &presets_[i];
        return nullptr;
    }

    /// A preset file's text, `m` as a document; false, with the reason shown, when it does not fit.
    bool writePresetFile(JsonSink& sink, MoonModule& m) {
        sink.append("{");
        writeStateMember(sink, m);
        sink.append("}");
        if (sink.overflowed()) { setStatusf(Severity::Error, "out of memory saving"); return false; }
        if (sink.size() > kStateDocumentMax) { setStatusf(Severity::Error, "%s is larger than a preset holds", m.name()); return false; }
        return true;
    }

    /// What is being applied: its name, the roles it sets, whether it is a look and replaces the one playing, where it comes from and when its read began.
    struct Applying {
        char name[kMaxNameLen] = {};
        uint8_t roles = 0;
        bool look = false;
        bool replacesLook = false;
        StateSource source = StateSource::Request;
        uint32_t readAtUs = 0;
    };

    /// Apply the document `body` as `a` says: by `transition` when it replaces the look playing, then the status, the pads and the surfaces, a look's document and transition handed to them for the group.
    bool applyDocument(const Applying& a, const char* body, const LookTransition& transition) {
        auto* sched = Scheduler::instance();
        if (!sched) return false;
        transitionRng_.seed(transitionRng_.next16() ^ static_cast<uint32_t>(platform::micros()));   // a fresh draw each apply
        // Drawn here, once, so the group's members come in by the same style. A document that leaves the look playing in place leaves a fade under way running too.
        const LookTransition way = a.replacesLook ? drawn(transition, transitionRng_) : LookTransition{};
        const uint32_t applyAt = platform::micros();
        const StateDocumentResult r = a.replacesLook ? applyLook(*sched, body, a.source, way) : applyStateDocument(*sched, body, a.source);
        if (!r.ok) {
            setStatusf(Severity::Error, "%s: %s%s%s", a.name, r.error, r.where[0] ? " at " : "", r.where);
            return false;
        }
        const uint32_t prepareAt = platform::micros();
        sched->prepareRequested();   // the subtrees the look changed, as the document asked
        const uint32_t doneAt = platform::micros();
        reportApplied(a.name, {doneAt - a.readAtUs, applyAt - a.readAtUs, prepareAt - applyAt, doneAt - prepareAt});
        const bool live = a.source == StateSource::Live;
        // A live look lights its pad and stays out of the file; a saved apply holds each role it sets, the others keeping their holders.
        if (live) {
            if (a.roles & (1u << kEffectsRole)) std::snprintf(liveLook_, sizeof(liveLook_), "%s", a.name);
        } else {
            if (a.roles & (1u << kEffectsRole)) liveLook_[0] = '\0';
            for (uint8_t i = 0; i < kCaptureCount; i++)
                if (a.roles & (1u << i)) std::snprintf(current_[i], sizeof(current_[i]), "%s", a.name);
            markDirty();   // the active presets are this module's file, so the pads light the same after a reboot
        }
        padsRevision_++;
        // Only a look leaves the board, the rule Home Assistant follows, a playlist's live step among them. @xref{a-device-group}
        const AppliedLook sent{body, way, live};
        for (uint8_t s = 0; s < surfaceCount_; s++) surfaces_[s]->presetApplied(a.name, a.look ? &sent : nullptr);
        writeStrip("applied %s", a.name);
        return true;
    }

    /// The status after an apply: its total and its read, apply and prepare parts, in milliseconds to a tenth so a computer's sub-millisecond parts read too.
    void reportApplied(const char* presetName, const uint32_t (&partUs)[4]) {
        char partMs[4][12];
        for (uint8_t i = 0; i < 4; i++)
            mm::formatTo(partMs[i], sizeof(partMs[i]), "%u.%u", static_cast<unsigned>(partUs[i] / 1000), static_cast<unsigned>(partUs[i] / 100 % 10));
        setStatusf(Severity::Status, "applied %s in %s ms: read %s, apply %s, prepare %s", presetName, partMs[0], partMs[1], partMs[2], partMs[3]);
    }

    /// Apply a preset's document; a look goes to this device's groups too and comes in by `transition`, a live one unsaved: @xref{a-transition-between-looks}.
    bool applyPreset(const char* requested, StateSource source = StateSource::Request, const LookTransition& transition = {}) {
        const Preset* p = presetNamed(requested);
        if (p && p->older) {
            setStatusf(Severity::Warning, "%s predates presets as documents: Restore a backup to convert it", requested);
            return false;
        }
        Applying a;
        // Copied before the apply: a document that writes this module's presets list re-sorts presets_, which `requested` and `p` may point into.
        std::snprintf(a.name, sizeof(a.name), "%s", requested);
        a.roles = p ? p->roles : 0;
        a.look = p && isLookOnly(static_cast<uint8_t>(p - presets_));
        a.replacesLook = a.look && p->replacesLook;
        a.source = source;
        char path[128];
        pathFor(a.name, path, sizeof(path));
        // Each part timed, so the status names where an apply spends its time: reading the file, changing the tree, rebuilding it.
        a.readAtUs = platform::micros();
        char* body = prefetch_.take(path);   // read ahead while the look before played
        if (body && prefetchRevision_ != presetsRevision_) { platform::free(body); body = nullptr; }   // a preset saved, renamed or deleted since
        if (!body) body = readFile(path);
        if (!body) { setStatusf(Severity::Error, "could not read %s", a.name); return false; }
        const bool ok = applyDocument(a, body, transition);
        platform::free(body);
        return ok;
    }

    bool renamePreset(const char* from, const char* to) {
        if (!validPresetName(to)) return false;   // the new name becomes a file name (see validPresetName)
        if (std::strcmp(from, to) == 0) return true;   // renaming to itself is a no-op, not a failure
        char src[128], dst[128];
        pathFor(from, src, sizeof(src));
        pathFor(to, dst, sizeof(dst));
        // Refuse a rename onto an existing preset:
        if (platform::fsSize(dst) >= 0) {
            setStatusf(Severity::Warning, "%s already exists", to);
            return false;
        }
        const int64_t size = platform::fsSize(src);
        if (size <= 0) return false;
        char* buf = static_cast<char*>(platform::alloc(static_cast<size_t>(size) + 1));
        if (!buf) return false;
        const int n = platform::fsRead(src, buf, static_cast<size_t>(size) + 1);
        bool ok = false;
        const Preset* was = presetNamed(from);
        const uint8_t pad = was ? was->slot : kNoSlot;   // the pad follows the name
        if (n > 0 && platform::fsWriteAtomic(dst, buf, static_cast<size_t>(n))) {
            // The destination now exists; the rename is only complete once the source is gone.
            if (platform::fsRemove(src)) {
                renameCurrent(from, to);   // the active look follows its new name
                if (auto* sched = Scheduler::instance()) sched->notifyPresetRenamed(from, to);   // a playlist item naming it follows
                renameInSavedPlaylists(from, to);   // and so does one in a playlist saved as a preset
                ok = true;
            } else {
                platform::fsRemove(dst);   // roll back, so a half-rename never ships
            }
        }
        platform::free(buf);
        refreshPreset(from);
        refreshPreset(to);
        if (Preset* renamed = presetNamed(to); ok && renamed && pad < kMaxPresets && !padHolder(pad)) {
            renamed->slot = pad;
            sortBySlot();
        }
        return ok;
    }

    /// A rename reaches every playlist saved as a preset, each item naming `from` by value then naming `to`; one the new name carries past the document limit keeps its file, said so.
    void renameInSavedPlaylists(const char* from, const char* to) {
        for (uint8_t i = 0; i < presetCount_; i++) {
            if (!(presets_[i].roles & (1u << kPlaylistRole))) continue;
            char path[128];
            pathFor(presets_[i].name, path, sizeof(path));
            char* body = readFile(path);
            if (!body) continue;
            json::JsonDoc doc;
            const bool parsed = json::parse(body, doc);   // the document keeps its own copy
            platform::free(body);
            const Renamed r = parsed ? renameItems(doc, from, to) : Renamed::None;
            if (r == Renamed::None) continue;
            if (r == Renamed::Failed) { setStatusf(Severity::Warning, "%s still names %s: out of memory renaming it", presets_[i].name, from); continue; }
            JsonSink out;
            json::write(out, doc, doc.rootNode());
            if (out.overflowed() || out.size() > kStateDocumentMax)
                setStatusf(Severity::Warning, "%s still names %s: renamed, it would pass the document limit", presets_[i].name, from);
            else if (!platform::fsWriteAtomic(path, out.data(), out.size()))
                setStatusf(Severity::Warning, "%s still names %s: its file could not be written", presets_[i].name, from);
        }
    }
    /// What renaming a document's items came to: none matched, all renamed, or an edit failed, which leaves the file as it was.
    enum class Renamed : uint8_t { None, All, Failed };
    /// Set `to` on every item of the document's playlist whose preset is `from`.
    static Renamed renameItems(json::JsonDoc& doc, const char* from, const char* to) {
        const json::JsonNode* items = json::member(doc, json::member(doc, doc.rootNode(), "Playlist"), "items");
        if (!items || items->type != json::JsonType::Array) return Renamed::None;
        bool any = false;
        int index = 0;
        for (int i = items->firstChild; i >= 0; index++) {
            const json::JsonNode* item = doc.node(i);
            if (!item) break;
            i = item->next;   // read before the edit, which may reuse nodes
            const json::JsonNode* preset = json::member(doc, item, "preset");
            if (!preset || preset->type != json::JsonType::String || std::strcmp(preset->str, from) != 0) continue;
            char pointer[40];
            mm::formatTo(pointer, sizeof(pointer), "/Playlist/items/%d/preset", index);
            if (!json::setString(doc, pointer, to)) return Renamed::Failed;
            any = true;
        }
        return any ? Renamed::All : Renamed::None;
    }

    /// Report through the base's status, the way every module does, so the UI shows it in the card's status chip.
    void setStatusf(Severity sev, const char* fmt, ...) {
        va_list ap;
        va_start(ap, fmt);
        std::vsnprintf(statusBuf_, sizeof(statusBuf_), fmt, ap);
        va_end(ap);
        setStatus(statusBuf_, sev);
    }

    /// Fader names are their position, so a surface binds to "fader1" rather than to a label a user may change.
    static constexpr const char* kFaderNames[kFaderCount] =
        {"fader1", "fader2", "fader3", "fader4", "fader5", "fader6", "fader7", "fader8"};
    static constexpr const char* kEncoderNames[kEncoderCount] =
        {"encoder1", "encoder2", "encoder3", "encoder4", "encoder5", "encoder6", "encoder7", "encoder8"};
    ActiveInstance<ControlModule> seat_{*this};

    /// Attached surfaces. A small fixed array: a rig has a desk and a phone, not thirty.
    static constexpr uint8_t kMaxSurfaces = 4;
    ControlSurface* surfaces_[kMaxSurfaces] = {};
    uint8_t surfaceCount_ = 0;
    /// Per surface, the value a paced resend sends next, kSurfaceValues when none is running.
    uint8_t resendNext_[kMaxSurfaces] = {};
    /// The last value KNOWN to a surface, so only changes go out.
    uint8_t sentSwitches_[kSwitchCount] = {};
    uint8_t sentFaders_[kFaderCount] = {};
    uint8_t sentPads_[kMaxPresets] = {};   ///< per preset pad, the PadState surfaces were last sent
    /// One bit per control, per bank, per attached surface: a hand is on it there. See setTouched.
    struct Touch { uint32_t switches = 0, encoders = 0, faders = 0; };
    Touch touched_[kMaxSurfaces] = {};

    uint32_t* touchMask(uint8_t surface, SurfaceControl kind) {
        Touch& t = touched_[surface];
        switch (kind) {
            case SurfaceControl::Switch:  return &t.switches;
            case SurfaceControl::Encoder: return &t.encoders;
            case SurfaceControl::Fader:   return &t.faders;
            default: return nullptr;   // a pad has no travel to fight over
        }
    }

    /// The value a surface control holds now, as surfaces are sent it.
    uint8_t currentValue(SurfaceControl kind, uint8_t index) const {
        switch (kind) {
            case SurfaceControl::Switch:  return index < kSwitchCount && switches_[index] ? 255 : 0;
            case SurfaceControl::Encoder: return index < kEncoderCount ? encoders_[index] : 0;
            case SurfaceControl::Fader:   return index < kFaderCount ? faders_[index] : 0;
            default: return 0;
        }
    }

    /// Push one control if it changed, to every surface without a hand on it.
    void mirrorOne(SurfaceControl kind, uint8_t index, uint8_t value, uint8_t& sent) {
        if (value == sent) return;
        for (uint8_t s = 0; s < surfaceCount_; s++) {
            const uint32_t* mask = touchMask(s, kind);
            if (mask && index < 32 && (*mask & (1u << index))) continue;
            surfaces_[s]->sendValue(kind, index, value);
        }
        sent = value;
    }

    static constexpr const char* kSwitchNames[kSwitchCount] =
        {"switch1", "switch2", "switch3", "switch4", "switch5", "switch6", "switch7", "switch8"};
    /// The strip above the desk: what the surface last touched, in words.
    /// @guide Five seconds after a touch it shows MoonLight, and five more the device's name.
    char     display_[32] = "MoonLight";
    /// WHEN the strip was last written.
    uint32_t stripWrittenMs_ = 0;
    /// Whether a settle sequence is running.
    bool     stripActive_ = true;
    /// Each fader sets what it drives; the first one sets the global brightness.
    uint8_t faders_[kFaderCount] = {};
    /// Each knob turns what it drives up or down, endlessly, as a desk's encoders do.
    uint8_t encoders_[kEncoderCount] = {};
    /// What each attached surface was last SENT, so a value it already has is not echoed back.
    uint8_t sentEncoders_[kEncoderCount] = {};

    /// The control NAMES for those assignments ("fader1Target"), built once and borrowed by the control descriptors.
    static constexpr uint8_t kTargetNameLen = 20;
    char targetNames_[kSwitchCount + kEncoderCount + kFaderCount][kTargetNameLen] = {};
    char faderTargets_[kFaderCount][kTargetLen]     = {};
    char switchTargets_[kSwitchCount][kTargetLen]   = {};
    char encoderTargets_[kEncoderCount][kTargetLen] = {};
    /// What a slot drives until somebody assigns it, per bank in automap's order: switches, faders, encoders.
    static constexpr uint8_t kDefaultSlots = 3;
    static constexpr const char* kDefaultTargets[3][kDefaultSlots] = {{"Drivers.on"}, {"Drivers.brightness"}, {"Drivers.palette", "Effects.tempo", "Effects.density"}};
    /// The slots of each bank automap fills: all but the first.
    static constexpr uint8_t kAutoSlots = 7;
    static_assert(kSwitchCount == kAutoSlots + 1 && kFaderCount == kAutoSlots + 1 && kEncoderCount == kAutoSlots + 1, "automap leaves the first slot of each bank");
    char autoSwitches_[kAutoSlots][kTargetLen] = {};   ///< what automap gives switch 2 onward
    char autoFaders_[kAutoSlots][kTargetLen]   = {};   ///< fader 2 onward
    char autoEncoders_[kAutoSlots][kTargetLen] = {};   ///< encoder 2 onward

    /// What slot `index` of bank `b` is assigned to: an empty assignment reads as the slot's default, so clearing a slot returns it there and a default added later reaches a card saved before it.
    const char* assigned(uint8_t b, uint8_t index) const {
        const char (*hand[3])[kTargetLen] = {switchTargets_, faderTargets_, encoderTargets_};
        const char* own = hand[b][index];
        return !own[0] && index < kDefaultSlots && kDefaultTargets[b][index] ? kDefaultTargets[b][index] : own;
    }

    /// An assigned target wins, then automap's, which starts at the second slot.
    static const char* pickTarget(const char* hand, uint8_t index, const char (*autoTargets)[kTargetLen]) {
        if (hand[0]) return hand;
        return index > 0 && autoTargets[index - 1][0] ? autoTargets[index - 1] : nullptr;
    }

    /// The bank automap gives a control: switches (0) for a toggle, faders (1) for a number a byte holds while one is free, encoders (2) for the rest, -1 for none, a color and a wider range among them.
    static int autoBank(const ControlDescriptor& c, bool faderFree) {
        if (c.hidden || c.readonly || c.color) return -1;
        if (c.type == ControlType::Bool) return 0;
        const bool number = c.type == ControlType::Uint8 || c.type == ControlType::Uint16
                         || c.type == ControlType::Int16 || c.type == ControlType::Int32;
        int lo = 0, hi = 0;
        rangeOf(c, lo, hi);
        if (number) return lo < 0 || hi > 255 ? -1 : faderFree ? 1 : 2;
        return c.type == ControlType::Select ? 2 : -1;
    }

    /// Write `module.control`, or nothing, into an automap slot, and say whether it changed.
    static bool setAuto(char (&slot)[kTargetLen], const MoonModule* module, const char* control) {
        char t[kTargetLen] = {};
        if (module) std::snprintf(t, sizeof(t), "%s.%s", module->name(), control);
        if (std::strcmp(t, slot) == 0) return false;
        std::memcpy(slot, t, sizeof(t));
        return true;
    }

    /// The first running effect in `m` or under it, in tree order.
    static MoonModule* firstEnabledEffect(MoonModule* m) {
        if (!m) return nullptr;
        if (m->role() == ModuleRole::Effect && m->effectivelyEnabled()) return m;
        for (uint8_t i = 0; i < m->childCount(); i++)
            if (MoonModule* f = firstEnabledEffect(m->child(i))) return f;
        return nullptr;
    }
    /// Each switch turns what it drives on or off; the first one is the master on/off.
    bool switches_[kSwitchCount] = {};
    /// Which pad the next save fills, set by the surface popup.
    static constexpr uint8_t kNoSlot = 0xFF;
    /// Whether the folder was walked, by setup or by a boot restoring the pads first.
    bool scanned_ = false;
    /// The pad the next save lands on.
    /// @guide Unset, a save takes the pad its preset already holds, else the first free pad.
    uint8_t saveSlot_ = kNoSlot;

    Preset presets_[kMaxPresets];
    uint8_t presetCount_ = 0;
    bool turnedAway_ = false;        ///< a folder walk met a new file while the table was full
    uint32_t presetsRevision_ = 0;   ///< see presetsRevision(): drives HA's preset re-fetch
    uint32_t padsRevision_ = 1;      ///< bumped by every change to what a preset pad shows
    uint32_t padsMirrored_ = 0;      ///< the padsRevision_ surfaces were last mirrored at
    uint32_t displayRevision_ = 1;   ///< bumped by every change to the display line
    uint32_t displayMirrored_ = 0;   ///< the displayRevision_ surfaces were last sent
    uint32_t nextId_ = 0;
    Random transitionRng_;   ///< draws a random transition
    uint8_t padTransition_ = static_cast<uint8_t>(Transition::Cut);   ///< how a pad's look comes in
    uint8_t padFade_ = 2;                                            ///< seconds a pad's transition takes
    /// The name the next save gives its preset.
    /// @guide Printable characters, up to 31, without slash, backslash or dot: it becomes the file name.
    char name_[kMaxNameLen] = {};
    /// The module the next save writes, by name.
    /// @guide A container from the pad editor, or any card from its own save button.
    char source_[16] = "Effects";
    /// Which preset currently holds each capturable role, index-aligned with kCapturable.
    char current_[kCaptureCount][kMaxNameLen] = {};
    /// The look a live step applied, held in memory: it lights its pad and leaves current_, and so the file, naming the configured look.
    char liveLook_[kMaxNameLen] = {};
    PresetPrefetch prefetch_;          ///< the next look, read ahead: @xref{reading-a-look-ahead}
    uint32_t prefetchRevision_ = 0;   ///< presetsRevision_ when the read ahead was asked
    /// Backing store for the status text: setStatus borrows the pointer, so it must outlive the call; sized for a preset name, an error and its full path.
    char statusBuf_[kMaxNameLen + 128] = {};
};

}  // namespace mm
