#pragma once

#include "core/settings_update.h"
#include "core/vnt_types.h"

#include <windows.h>

#include <cstdint>
#include <optional>
#include <string>

namespace wm::ui {

// Flyout -> hidden owner window. wParam is UiAction, lParam is its value.
inline constexpr UINT kFlyoutActionMessage = WM_APP + 8;
// Taskbar bar -> hidden owner window (right click opens the shared context menu).
inline constexpr UINT kTaskbarMenuMessage = WM_APP + 9;
// Flyout -> hidden owner window. The request is a synchronous, stack-owned
// NetworkMetricRequest; the result is zero on success or a Win32 error code.
inline constexpr UINT kNetworkMetricMessage = WM_APP + 10;
// Flyout -> hidden owner window. The request is a synchronous, stack-owned
// VntProfileRequest; App fills in `ok` and `error`.
inline constexpr UINT kVntProfileMessage = WM_APP + 14;

struct NetworkMetricRequest {
    std::uint64_t luid = 0;
    // nullopt restores automatic metrics for the adapter.
    std::optional<std::uint32_t> metric;
};

// Save request for a VNT profile edited inside the flyout. An empty profile id
// means "new profile"; App validates, persists and assigns an id.
struct VntProfileRequest {
    VntProfile profile;
    bool ok = false;
    std::wstring error;
};

enum class Action : int {
    TogglePause = 1,
    SetTheme = 2,       // value: 1 light, 2 dark
    SetTaskbarMode = 3, // value: 0 all, 1 network, 2 hardware
    SetTaskbarGpu = 4,  // value: GPU index
    SetIntervalMs = 5,  // value: 1000 or 2000
    SetHistorySec = 6,  // value: 30 or 60
    FlyoutHidden = 7,
    VntConnect = 8,     // value: profile index in VntSnapshot::entries
    VntDisconnect = 9,  // value: profile index
    VntRestart = 10,    // value: profile index
    VntDelete = 11,     // value: profile index
    VntWatch = 12,      // value: 1 while the VNT page is visible, 0 otherwise
};

// Maps UI-only actions to the model field they update. Non-setting actions
// (pause, flyout visibility, VNT commands) return nullopt and stay
// orchestration concerns.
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
        case Action::VntConnect:
        case Action::VntDisconnect:
        case Action::VntRestart:
        case Action::VntDelete:
        case Action::VntWatch:
            return std::nullopt;
    }
    return std::nullopt;
}

}  // namespace wm::ui
