#pragma once

#include "core/app_settings.h"

#include <optional>

namespace wm {

enum class UiSettingField {
    ThemePreference,
    TaskbarMode,
    TaskbarGpu,
    SamplingInterval,
    HistoryWindow,
};

// The one place that validates values entering UiSettings from either the
// registry or a UI command. On success the field is updated; invalid input
// leaves the settings untouched.
std::optional<UiSettingField> TryApplyUiSetting(UiSettings& settings, UiSettingField field,
                                                int value) noexcept;

}  // namespace wm
