#include "core/sampling_policy.h"

namespace wm {

SamplingPlan BuildSamplingPlan(bool flyoutVisible, bool miniBarActive, bool taskbarBarVisible,
                               TaskbarMode taskbarMode) noexcept {
    const bool taskbarNeedsDetails =
        taskbarBarVisible && taskbarMode != TaskbarMode::NetworkOnly;
    const bool taskbarNeedsNetwork =
        taskbarBarVisible && taskbarMode != TaskbarMode::HardwareOnly;
    return SamplingPlan{flyoutVisible || miniBarActive || taskbarNeedsDetails,
                        flyoutVisible || taskbarNeedsNetwork};
}

}  // namespace wm
