/// The out-of-line half of Demand: telling the provider through the Scheduler, whose definition the header does not include.

#include "core/module/Demand.h"

#include <cstring>

#include "core/module/Scheduler.h"

namespace mm {

void Demand::set(bool on) {
    if (on == on_) return;
    on_ = on;
    if (Scheduler* tree = Scheduler::instance()) tree->demandChanged(provider_);
}

void Demand::setTarget(const char* name) {
    target_ = name;
    if (!on_) return;
    if (Scheduler* tree = Scheduler::instance()) tree->demandChanged(provider_);   // every instance counts again: one gains the need, another may lose it
}

uint8_t Demand::demandsOf(const char* provider, const char* instance, bool isDefault) const {
    if (!on_ || std::strcmp(provider_, provider) != 0) return 0;
    if (!instance) return bit_;
    const bool named = target_ && target_[0];
    return (named ? std::strcmp(target_, instance) == 0 : isDefault) ? bit_ : 0;
}

} // namespace mm
