#pragma once

#include "core/app_settings.h"

namespace wm {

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

UiSettings LoadUiSettings();
void SaveUiSettings(const UiSettings& settings);
// Reads the user's Windows app/taskbar colour preference from the registry.
bool IsSystemLightTheme(bool appsTheme);
// The panel defaults to the dark Dracula theme (ThemePreference=2). ThemePreference=0
// is a legacy "follow Windows" record and is still honoured when read.
bool ResolvePanelLightTheme(const UiSettings& settings);

}  // namespace wm
