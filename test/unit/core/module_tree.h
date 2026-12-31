#pragma once

/// A module tree built at runtime in a test, as the UI's add builds one: the look types registered, and a child added with the lifecycle its caller owns (MoonModule.h's contract).

#include "doctest.h"

#include "core/module/MoonModule.h"
#include "core/util/ModuleFactory.h"
#include "light/effects/GradientEffect.h"
#include "light/effects/NoiseEffect.h"
#include "light/layers/Effects.h"
#include "light/layers/Layer.h"

namespace mm {
/// Register Effects, Layer and the two effects a look test swaps between.
inline void registerLookTypes() {
    ModuleFactory::registerType<Effects>("Effects");
    ModuleFactory::registerType<Layer>("Layer");
    ModuleFactory::registerType<NoiseEffect>("NoiseEffect");
    ModuleFactory::registerType<GradientEffect>("GradientEffect");
}

/// A new `type` under `parent`, its controls defined and set up.
inline MoonModule* addModule(MoonModule* parent, const char* type) {
    auto* m = ModuleFactory::create(type);
    REQUIRE(m != nullptr);
    parent->addChild(m);
    m->defineControls();
    m->setup();
    return m;
}
}  // namespace mm
