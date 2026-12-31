#pragma once

#include "core/vnt_types.h"

#include <vector>

namespace wm {

// True while a profile is starting or holds a live instance in vnt2_web.
bool VntPhaseActive(VntPhase phase);

// Merges saved profiles (display order) with the client's runtime statuses into
// the render-ready snapshot. Missing statuses fall back to Stopped.
VntSnapshot BuildVntSnapshot(const std::vector<VntProfile>& profiles,
                             const VntClientSnapshot& client);

}  // namespace wm
