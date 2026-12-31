#pragma once

#include "core/app_settings.h"

namespace wm {

// Expensive collectors only run for surfaces that are actually visible. The
// policy is kept pure so App does not duplicate the UI/feature combinations
// and so the combinations can be covered without Windows or a window.
struct SamplingPlan {
    bool detailsActive = false;          // GPU utilization and memory
    bool perCoreActive = false;          // per-core CPU usage (CPU detail page)
    bool networkActive = false;          // network rates
    bool networkMetadataActive = false;  // IP addresses and interface metrics
};

SamplingPlan BuildSamplingPlan(bool flyoutVisible, bool taskbarBarVisible,
                               TaskbarMode taskbarMode) noexcept;

}  // namespace wm
