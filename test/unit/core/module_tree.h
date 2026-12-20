#pragma once

/// A module tree built at runtime in a test, as the UI's add builds one: the look types registered, and a child added with the lifecycle its caller owns (MoonModule.h's contract).

#include "doctest.h"

#include "core/util/ModuleFactory.h"
#include "light/effects/NoiseEffect.h"
#include "light/effects/RainbowEffect.h"
#include "light/layers/Effects.h"
#include "light/layers/Layer.h"

namespace {
/// Register Effects, Layer and the two effects a look test swaps between.
inline void registerLookTypes() {
    mm::ModuleFactory::registerType<mm::Effects>("Effects");
    mm::ModuleFactory::registerType<mm::Layer>("Layer");
    mm::ModuleFactory::registerType<mm::NoiseEffect>("NoiseEffect");
    mm::ModuleFactory::registerType<mm::RainbowEffect>("RainbowEffect");
}

/// A new `type` under `parent`, its controls defined and set up.
inline mm::MoonModule* addModule(mm::MoonModule* parent, const char* type) {
    auto* m = mm::ModuleFactory::create(type);
    REQUIRE(m != nullptr);
    parent->addChild(m);
    m->defineControls();
    m->setup();
    return m;
}
}  // namespace
