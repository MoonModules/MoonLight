#pragma once

/// A counting dirty hook for one test, removed however the test ends: the hook is process-wide, so one left installed would count the next test's saves.

#include "core/module/MoonModule.h"

namespace mm {

/// Install `fn` as MoonModule's dirty hook for this scope.
struct DirtyHookGuard {
    /// Install `fn`, replacing any hook before it.
    explicit DirtyHookGuard(MoonModule::DirtyFn fn) { MoonModule::setDirtyHook(fn); }
    /// Remove the hook, so the next test starts with none.
    ~DirtyHookGuard() { MoonModule::setDirtyHook(nullptr); }
    /// One guard per scope: a copy would remove the hook twice.
    DirtyHookGuard(const DirtyHookGuard&) = delete;
    /// One guard per scope, as the copy.
    DirtyHookGuard& operator=(const DirtyHookGuard&) = delete;
};

}  // namespace mm
