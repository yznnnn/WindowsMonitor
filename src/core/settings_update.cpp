#include "core/settings_update.h"

namespace wm {

std::optional<UiSettingField> TryApplyUiSetting(UiSettings& settings, UiSettingField field,
                                                int value) noexcept {
    switch (field) {
        case UiSettingField::ThemePreference:
            if (value < static_cast<int>(ThemePreference::FollowSystem) ||
                value > static_cast<int>(ThemePreference::Dark)) {
                return std::nullopt;
            }
            settings.themePreference = static_cast<ThemePreference>(value);
            return field;

        case UiSettingField::TaskbarMode:
            if (value < static_cast<int>(TaskbarMode::AllMetrics) ||
                value > static_cast<int>(TaskbarMode::HardwareOnly)) {
                return std::nullopt;
            }
            settings.taskbarMode = static_cast<TaskbarMode>(value);
            return field;

        case UiSettingField::TaskbarGpu:
            if (value < -1 || value > 64) {
                return std::nullopt;
            }
            settings.taskbarGpu = value;
            return field;

        case UiSettingField::SamplingInterval:
            if (value != 1000 && value != 2000) {
                return std::nullopt;
            }
            settings.intervalMs = value;
            return field;

        case UiSettingField::HistoryWindow:
            if (value != 30 && value != 60) {
                return std::nullopt;
            }
            settings.panelHistorySec = value;
            return field;
    }
    return std::nullopt;
}

}  // namespace wm
