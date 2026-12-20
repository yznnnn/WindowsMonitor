#pragma once

#include "core/app_settings.h"

namespace wm {

// Expensive collectors only run for surfaces that are actually visible. The
// policy is kept pure so App does not duplicate the UI/feature combinations
// and so the combinations can be covered without Windows or a window.
struct SamplingPlan {
    bool detailsActive = false;  // per-core CPU and GPU details
    bool networkActive = false;  // per-adapter rates and IP addresses
};

SamplingPlan BuildSamplingPlan(bool flyoutVisible, bool miniBarActive, bool taskbarBarVisible,
                               TaskbarMode taskbarMode) noexcept;

}  // namespace wm
