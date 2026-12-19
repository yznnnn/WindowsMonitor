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

}  // namespace wm
