#pragma once

#include "core/settings_update.h"

#include <windows.h>

#include <optional>

namespace wm::ui {

// Flyout -> hidden owner window. wParam is UiAction, lParam is its value.
inline constexpr UINT kFlyoutActionMessage = WM_APP + 8;
// Taskbar bar -> hidden owner window (right click opens display settings).
inline constexpr UINT kTaskbarSettingsMessage = WM_APP + 9;
// Mini bar -> hidden owner window after a drag (wParam=x, lParam=y in screen
// pixels). The view never persists its own position.
inline constexpr UINT kMiniBarMovedMessage = WM_APP + 10;

enum class Action : int {
    TogglePause = 1,
    SetTheme = 2,       // value: 1 light, 2 dark
    SetTaskbarMode = 3, // value: 0 all, 1 network, 2 hardware
    SetTaskbarGpu = 4,  // value: GPU index
    SetIntervalMs = 5,  // value: 1000 or 2000
    SetHistorySec = 6,  // value: 30 or 60
    FlyoutHidden = 7,
};

// Maps UI-only actions to the model field they update. Non-setting actions
// (pause, flyout visibility) return nullopt and stay orchestration concerns.
inline std::optional<UiSettingField> SettingFieldForAction(Action action) noexcept {
    switch (action) {
        case Action::SetTheme:
            return UiSettingField::ThemePreference;
        case Action::SetTaskbarMode:
            return UiSettingField::TaskbarMode;
        case Action::SetTaskbarGpu:
            return UiSettingField::TaskbarGpu;
        case Action::SetIntervalMs:
            return UiSettingField::SamplingInterval;
        case Action::SetHistorySec:
            return UiSettingField::HistoryWindow;
        case Action::TogglePause:
        case Action::FlyoutHidden:
            return std::nullopt;
    }
    return std::nullopt;
}

}  // namespace wm::ui
