#pragma once

#include <windows.h>

namespace wm {

struct MiniBarSettings {
    bool enabled = false;
    bool hasPosition = false;
    int x = 0;
    int y = 0;
};

// HKCU\Software\WindowsMonitor. No administrator rights are required.
MiniBarSettings LoadMiniBarSettings();
void SaveMiniBarEnabled(bool enabled);
void SaveMiniBarPosition(int x, int y);
bool LoadTemperatureEnabled();
void SaveTemperatureEnabled(bool enabled);
// The per-monitor taskbar readout is on for new installations. Existing users
// can turn it off from the tray menu; that choice is persisted here.
bool LoadTaskbarBarEnabled();
void SaveTaskbarBarEnabled(bool enabled);

// User-visible display options from the flyout's "显示设置" page.
struct UiSettings {
    // 1 = light (Blue White), 2 = dark (Dracula, the default). 0 is kept for
    // legacy records that explicitly asked to follow the Windows app theme.
    int themePreference = 2;
    // 0 = all metrics, 1 = network only, 2 = hardware only.
    int taskbarMode = 0;
    // Index into Snapshot::gpus for the taskbar's GPU row. -1 means automatic:
    // prefer the first discrete GPU, falling back to the first adapter.
    int taskbarGpu = -1;
    // 1000 or 2000 milliseconds.
    int intervalMs = 1000;
    // 30 or 60 seconds for the main panel trend lines.
    int panelHistorySec = 60;
};

UiSettings LoadUiSettings();
void SaveUiSettings(const UiSettings& settings);
void SaveUiSettingValue(const wchar_t* name, int value);
// Reads the user's Windows app/taskbar colour preference from the registry.
bool IsSystemLightTheme(bool appsTheme);
// The panel defaults to the dark Dracula theme (ThemePreference=2). ThemePreference=0
// is a legacy "follow Windows" record and is still honoured when read.
bool ResolvePanelLightTheme(const UiSettings& settings);

}  // namespace wm
