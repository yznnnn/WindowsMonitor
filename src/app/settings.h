#pragma once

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

}  // namespace wm
