#pragma once

#include "core/app_settings.h"
#include "core/metrics.h"

#include <string>

namespace wm {

struct HardwareInfo;

// Builds the tray hover text from explicit state. Keeping the formatting and
// sensor-selection rules here lets App stay an orchestrator and makes the
// wording testable without a window.
std::wstring BuildTrayTooltip(const Snapshot& snapshot, bool paused, bool hasSnapshot,
                              const UiSettings& settings, const HardwareInfo* hardware);

}  // namespace wm
