#pragma once

namespace wm {

// Pure user preference values. Storage (the HKCU registry adapter) lives in
// src/platform/settings.h; UI components only need these plain types.
struct MiniBarSettings {
    bool enabled = false;
    bool hasPosition = false;
    int x = 0;
    int y = 0;
};

enum class ThemePreference : int {
    FollowSystem = 0,  // Legacy record for the Windows app theme.
    Light = 1,
    Dark = 2,
};

enum class TaskbarMode : int {
    AllMetrics = 0,
    NetworkOnly = 1,
    HardwareOnly = 2,
};

// Display options from the flyout settings page.
struct UiSettings {
    ThemePreference themePreference = ThemePreference::Dark;
    TaskbarMode taskbarMode = TaskbarMode::AllMetrics;
    // Index into Snapshot::gpus for the taskbar's GPU row. -1 means automatic:
    // prefer the first discrete GPU, falling back to the first adapter.
    int taskbarGpu = -1;
    // 1000 or 2000 milliseconds.
    int intervalMs = 1000;
    // 30 or 60 seconds for the main panel trend lines.
    int panelHistorySec = 60;
};

}  // namespace wm
