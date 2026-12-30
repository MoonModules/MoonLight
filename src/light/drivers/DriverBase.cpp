/// The bodies of DriverBase.h with logic beyond a line: the correction rebuild, the fixture profile resolution, the scratch lifecycle and the status verdicts, so a change to any of them rebuilds one object.

#include "light/drivers/DriverBase.h"
#include "core/module/Scheduler.h"   // the render rate, the pace of an output that keeps no count
#include "core/util/format.h"        // formatTo: the status line and its cap

#include <cmath>
#include <cstdio>
#include <cstring>

namespace mm {

uint32_t DriverBase::paceFps() const {
    const std::optional<uint32_t> own = framesPerSecond();
    return own ? *own : (Scheduler::instance() ? Scheduler::instance()->fps() : 0);
}

bool DriverBase::placeWindowed(LayoutPicture& picture, const Layer& layer, const Buffer* buffer) const {
    const lengthType w = layer.physicalWidth() > 0 ? layer.physicalWidth() : 1;
    const lengthType h = layer.physicalHeight() > 0 ? layer.physicalHeight() : 1;
    const nrOfLightsType total = buffer ? buffer->count() : static_cast<nrOfLightsType>(static_cast<size_t>(w) * h);
    nrOfLightsType from = 0, len = 0;
    windowSlice(total, from, len);
    const bool narrowed = from > 0 || len < total;
    return picture.place(layer, w, h, narrowed ? from : 0, narrowed ? len : 0);
}

void DriverBase::rebuildCorrection(uint8_t globalBrightness) {
    // Applied unconditionally, so brightness works even before the fixture-profile library is up.
    const uint8_t tableBrightness = adoptBrightness(globalBrightness);
    correction_.whiteMode = static_cast<WhiteMode>(whiteMode_);
    correction_.whiteKelvin = whiteTemperature_;
    correction_.warmWhiteKelvin = warmWhiteTemperature_;
    correction_.curve = static_cast<Correction::Curve>(curveSel_);
    // A missing id falls back to the default, so a driver degrades rather than crashing.
    if (auto* lib = FixtureProfilesModule::active()) {
        if (profileId_ == 0) profileId_ = lib->defaultId();
        if (!lib->deriveCorrection(profileId_, tableBrightness, correction_)) {
            profileId_ = lib->defaultId();                       // dangling → re-point to default
            lib->deriveCorrection(profileId_, tableBrightness, correction_);
        }
    } else {
        // No library yet, so apply brightness and the dies' colors here, as deriveCorrection would have.
        correction_.resolveWhites();
        correction_.rebuildBrightness(tableBrightness);
    }
    // Allocated the first time the table is wanted and kept until release, since the encode task may be reading it while this rebuild runs.
    const bool firstTable = correction_.wantsTable() && !lut16_;
    if (firstTable) lut16_.resize(256);
    correction_.lut16 = lut16_.data();
    const bool firstGain = resolveGainTables();
    if (firstTable || firstGain) correction_.rebuildBrightness(tableBrightness);   // a table that existed was filled by the rebuild above
    showGainShortage();
    if (budgetsCurrent() != budgeted_) applyCurrentLimit(limitLights_);   // a DMX head picked or left: the driver's prepare may not rerun
    recomposeDrivingLine();   // a curve change moves the ceiling the status names
    onCorrectionChanged();      // let a driver resize its correction-applied buffer
}

void DriverBase::onControlChanged(const char* name) {
    // The chosen row maps to a stable id, so the reference survives a later reorder.
    if (std::strcmp(name, "fixture") == 0) {
        if (auto* lib = FixtureProfilesModule::active()) profileId_ = lib->idAt(fixtureSel_);
    }
    if (isCorrectionControl(name)) rebuildCorrection(lastGlobalBrightness_);
    MoonModule::onControlChanged(name);
}

void DriverBase::onListChanged(const MoonModule& owner) {
    if (&owner == static_cast<const MoonModule*>(FixtureProfilesModule::active()))
        rebuildCorrection(lastGlobalBrightness_);
}

DriverBase::CurrentLimit DriverBase::currentLimitFor(nrOfLightsType lights) const {
    if (!budgetsCurrent() || maxCurrent_ <= 0 || lightCurrent_ == 0 || lights == 0) return {};
    return priceLights(lights);
}

DriverBase::CurrentLimit DriverBase::priceLights(nrOfLightsType lights) const {
    CurrentLimit c;
    const float perLight = lightCurrent_ * load();   // one light at full white, above its idle draw
    const float available = static_cast<float>(maxCurrent_) - static_cast<float>(lights) * idleCurrent();
    // A budget below the idle draw is not the supply's rating, since the lights idle whatever they show: the floor count comes from the budget alone.
    const float spend = available > 0 ? available : static_cast<float>(maxCurrent_);
    const float allowed = spend / (perLight * static_cast<float>(lights));
    c.limit = std::clamp(allowed, kLimitFloor, 1.0f);
    if (allowed < c.limit) {
        c.lit = static_cast<nrOfLightsType>(spend / (perLight * c.limit));
        c.verdict = LimitVerdict::Floor;
    }
    if (available <= 0) c.verdict = LimitVerdict::Idle;
    return c;
}

bool DriverBase::budgetsCurrent() const {
    const auto* lib = FixtureProfilesModule::active();
    return limitsCurrent() && !(lib && lib->profileOwnsSupply(profileId_));
}

void DriverBase::applyCurrentLimit(nrOfLightsType lights) {
    limitLights_ = lights;
    budgeted_ = budgetsCurrent();
    const CurrentLimit c = currentLimitFor(lights);
    limitVerdict_ = c.verdict;
    litLights_ = c.lit;
    // Rebaked only when the held level moves or a table top clipped or would clip full white: a ceiling change above the brightness in use changes no light, so the table stays.
    if (c.limit != limit_ || c.ceiling != timeCeiling_) {
        const uint8_t level = levelFor(lastGlobalBrightness_);
        const uint8_t before = std::min(level, brightnessCeiling());
        const int top8 = correction_.limitedTop(255), top16 = correction_.limitedTop(65535);
        timeCeiling_ = c.ceiling;
        limit_ = c.limit;
        correction_.limit = dimsByTime() ? 1.0f : c.limit;
        if (std::min(level, brightnessCeiling()) != before || !correction_.tablesHold(top8, top16)) rampBrightness(lastGlobalBrightness_);
    }
    writeLimitLine(lights);
}

void DriverBase::writeLimitLine(nrOfLightsType lights) {
    // The lines are taken here, off the tick, whenever a status will carry the cap, so showStatusLine only formats into them.
    if (limitVerdict_ == LimitVerdict::None) { retractLimitLine(); if (limit_ < 1.0f) ensureLines(); return; }
    if (!ensureLines()) return;
    // Tenths of an amp from integers, since a board's printf may carry no float.
    const auto amps = [](uint32_t mA, unsigned& whole, unsigned& tenth) {
        const uint32_t t = (mA + 50) / 100;
        whole = static_cast<unsigned>(t / 10);
        tenth = static_cast<unsigned>(t % 10);
    };
    unsigned bw, bt;
    amps(static_cast<uint32_t>(maxCurrent_), bw, bt);
    if (limitVerdict_ == LimitVerdict::Idle) {
        // In mA, the control's unit, since the two values compared can round to the same tenth of an amp.
        std::snprintf(limitLine(), kFailBufLen, "maxCurrent %u mA is at or below the %u mA these lights idle at: set it to the supply's rating",
                      static_cast<unsigned>(maxCurrent_), static_cast<unsigned>(static_cast<uint32_t>(lights) * idleCurrent()));
    } else {
        std::snprintf(limitLine(), kFailBufLen, "%u of %u lights lit: %u.%u A carries no more at %u%%, set maxCurrent to the supply's rating",
                      static_cast<unsigned>(std::min(litLights_, lights)), static_cast<unsigned>(lights), bw, bt, static_cast<unsigned>(std::lround(limit_ * 100.0f)));
    }
}

void DriverBase::showStatusLine(const char* line) MM_NONBLOCKING {
    char* limit = limitLine();
    if (limitVerdict_ != LimitVerdict::None && limit && limit[0]) {
        setStatus(limit, limitVerdict_ == LimitVerdict::Idle ? Severity::Error : Severity::Warning);
        return;
    }
    if (limit_ >= 1.0f || (limit && line == limit) || !lines_) { setStatus(line, Severity::Status); return; }
    limit = limitLine();
    // The limit slot is free while every light is lit, so the line and its cap are composed there.
    const uint32_t tenths = (static_cast<uint32_t>(maxCurrent_) + 50) / 100;
    composedFrom_ = line;
    formatTo(limit, kFailBufLen, "%s, brightness stops at %u for %u.%u A", line, static_cast<unsigned>(brightnessCeiling()),
             static_cast<unsigned>(tenths / 10), static_cast<unsigned>(tenths % 10));
    setStatus(limit, Severity::Status);
}

void DriverBase::recomposeDrivingLine() {
    if (composedFrom_ && composedFrom_ == failBuf() && status() == limitLine()) showStatusLine(failBuf());
}

void DriverBase::retractLimitLine() {
    if (lines_ && status() == limitLine()) clearStatus();
}

void DriverBase::release() {
    correction_.lut16 = nullptr;   // the table goes with the module's scratch buffers below
    correction_.gainLut = nullptr;
    correction_.gainLut16 = nullptr;
    correction_.resolveTables();   // back onto the curve, so no row points into a freed table
    clearFailBuf();
    retractLimitLine();
    claimRefused_ = false;
    clearConfigErr();
    setConfigWarn(nullptr);
    MoonModule::release();
}

uint8_t DriverBase::holdersOf(LedHwBlock block) const {
    uint8_t holders = 0;
    forEachDriverSibling([&](const DriverBase* sib) {
        if (sib != this && sib->holdsHardware() && sib->hwBlock() == block) holders++;
    });
    return holders;
}

void DriverBase::onTreePrepared() {
    if (!claimRefused_ || holdersOf(refusedBlock_) >= holdersAtRefusal_) return;
    claimRefused_ = false;
    if (effectivelyEnabled()) applyState();
}

void DriverBase::ensureWire(size_t bytes, ScratchRam ram) {
    if (wire_.bytes() >= bytes) return;
    wire_.resize(bytes, ram);   // a DMA frame keeps first claim on internal RAM, so a frame-sized scratch asks for AboveFloor
    frameReplaced();
}

void DriverBase::publishHeapBytes() {
    const HeapBytes now = driverHeapBytes();
    setDynamicBytes(heapBytes() - reportedHeapBytes_ + now);
    reportedHeapBytes_ = now;
}

void DriverBase::defineCorrectionControls() {
    controls_.addControl("localBrightness", localBrightness_, 0, 255);
    // Per driver, not global: a fixture that corrects its own pixels needs Linear here.
    controls_.addSelect("curve", curveSel_, kCurveOptions, kCurveCount);
    buildFixtureOptions();                        // fill fixtureOptions_ from the library, sync id and row
    controls_.addSelect("fixture", fixtureSel_, fixtureOptions_, fixtureOptionCount_);
    controls_.setPersistLabel(controls_.count() - 1);   // saved by name, so a longer or reordered library leaves it in place
    const bool budgeted = budgetsCurrent();   // a DMX head hides the budget its own supply makes moot
    const bool limiting = budgeted && maxCurrent_ > 0;   // no budget hides what only a budget uses: off shows the one 0
    if (limitsCurrent()) {
        controls_.addControl("maxCurrent", maxCurrent_, 0, 1000000);
        controls_.setUnit(controls_.count() - 1, "mA");
        controls_.setNumberField(controls_.count() - 1);   // typed: a supply's rating is a number to read, not a slider position
        controls_.setHidden(controls_.count() - 1, !budgeted);
        controls_.addControl("lightCurrent", lightCurrent_, 1, 1000);
        controls_.setUnit(controls_.count() - 1, "mA");
        controls_.setAdvanced(controls_.count() - 1);
        controls_.setHidden(controls_.count() - 1, !limiting);
    }
    controls_.addSelect("whiteMode", whiteMode_, kWhiteModeOptions, kWhiteModeCount);
    // Hidden unless the referenced profile carries a channel there is something to synthesize for.
    auto* lib = FixtureProfilesModule::active();
    controls_.setHidden(controls_.count() - 1, !(lib && lib->profileHasSynthChannel(profileId_)));
    // Each die's temperature shows where the profile carries that die.
    controls_.addControl("whiteTemperature", whiteTemperature_, kKelvinMin, kKelvinMax);
    controls_.setUnit(controls_.count() - 1, "K");
    controls_.setHidden(controls_.count() - 1, !(lib && lib->profileHasColdWhite(profileId_)));
    controls_.addControl("warmWhiteTemperature", warmWhiteTemperature_, kKelvinMin, kKelvinMax);
    controls_.setUnit(controls_.count() - 1, "K");
    controls_.setHidden(controls_.count() - 1, !(lib && lib->profileHasWarmWhite(profileId_)));
}

bool DriverBase::resolveGainTables() {
    const bool wants = correction_.wantsGains();
    const bool wide = wants && correction_.wantsTable();
    const bool freshGain = fitGainTable(gainLut_, wants);
    const bool freshWide = fitGainTable(gainLut16_, wide);
    correction_.gainLut = wants ? gainLut_.data() : nullptr;
    correction_.gainLut16 = gainLut16_ ? gainLut16_.data() : nullptr;
    return freshGain || freshWide;
}

void DriverBase::showGainShortage() {
    const bool dropped = correction_.wantsGains() && (!gainLut_ || (correction_.wantsTable() && !gainLut16_));
    if (dropped) setStatus(kNoGainMemory, Severity::Warning);
    else if (gainsDropped_ && status() == kNoGainMemory) clearStatus();
    gainsDropped_ = dropped;
}

void DriverBase::addWindowControls() {
    controls_.addControl("start", start_, 0);
    controls_.setNumberField(controls_.count() - 1);   // typed: a light index is a number to read, not a position on a 2-billion slider
    controls_.addControl("count", count_, 0);
    controls_.setNumberField(controls_.count() - 1);
}

void DriverBase::buildFixtureOptions() {
    fixtureOptionCount_ = 0;
    auto* lib = FixtureProfilesModule::active();
    if (!lib) { fixtureOptions_[0] = "(none)"; fixtureOptionCount_ = 1; fixtureSel_ = 0; return; }
    const uint8_t n = lib->profileCount();
    for (uint8_t i = 0; i < n; i++) fixtureOptions_[i] = lib->nameAt(i);
    fixtureOptionCount_ = n;
    reconcileProfile(*lib, n);
    fixtureSel_ = lib->indexOfId(profileId_);
}

void DriverBase::reconcileProfile(const FixtureProfilesModule& lib, uint8_t n) {
    if (fixtureSel_ < n && profileId_ != 0 && lib.idAt(fixtureSel_) != profileId_)
        profileId_ = lib.idAt(fixtureSel_);                 // a pick, by hand or by a saved name
    if (profileId_ == 0 && defaultFixture_) profileId_ = profileNamed(lib, defaultFixture_);
    if (profileId_ == 0) profileId_ = lib.defaultId();
}

uint32_t DriverBase::profileNamed(const FixtureProfilesModule& lib, const char* name) {
    for (uint8_t i = 0; i < lib.profileCount(); i++)
        if (std::strcmp(lib.nameAt(i), name) == 0) return lib.idAt(i);
    return 0;
}

void DriverBase::setConfigErr(const char* err) {
    configErr_ = err;
    setStatus(err, Severity::Error);
}

void DriverBase::clearConfigErr() {
    if (configErr_) {
        if (status() == configErr_) clearStatus();
        configErr_ = nullptr;
    }
}

void DriverBase::setConfigWarn(const char* warn) {
    if (warn) {
        configWarn_ = warn;
        setStatus(warn, Severity::Warning);
    } else if (configWarn_) {
        if (status() == configWarn_) clearStatus();
        configWarn_ = nullptr;
    }
}

void DriverBase::clearFailBuf() {
    if (lines_ && status() == failBuf()) clearStatus();
}

void DriverBase::setDrivingInfo(unsigned driven, unsigned total, unsigned channels, const char* mode) {
    if (gainsDropped_) { setStatus(kNoGainMemory, Severity::Warning); return; }
    if (char* buf = failBufEnsure()) {
        int n;
        if (channels > 1)
            n = std::snprintf(buf, kFailBufLen, "driving %u of %u lights (%u channels)",
                              driven, total, driven * channels);
        else
            n = std::snprintf(buf, kFailBufLen, "driving %u of %u lights", driven, total);
        if (mode && mode[0] && n > 0 && static_cast<size_t>(n) < kFailBufLen)
            std::snprintf(buf + n, kFailBufLen - static_cast<size_t>(n), ", %s", mode);
        showStatusLine(buf);
    }
}

} // namespace mm
