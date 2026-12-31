#include "core/sampling_policy.h"

namespace wm {

SamplingPlan BuildSamplingPlan(bool flyoutVisible, bool taskbarBarVisible,
                               TaskbarMode taskbarMode) noexcept {
    const bool taskbarNeedsDetails =
        taskbarBarVisible && taskbarMode != TaskbarMode::NetworkOnly;
    const bool taskbarNeedsNetwork =
        taskbarBarVisible && taskbarMode != TaskbarMode::HardwareOnly;
    return SamplingPlan{flyoutVisible || taskbarNeedsDetails, flyoutVisible,
                        flyoutVisible || taskbarNeedsNetwork, flyoutVisible};
}

}  // namespace wm
