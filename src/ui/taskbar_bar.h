#pragma once

#include "core/app_settings.h"
#include "core/history.h"
#include "core/metrics.h"

#include <windows.h>

#include <vector>

namespace wm {

struct HardwareInfo;

// Transparent D2 pulse readout attached to every Windows taskbar. One layered
// child window is kept per Shell_TrayWnd / Shell_SecondaryTrayWnd. The view is
// a pure projection of the shared snapshot + timestamped history: painting
// never appends samples or queries hardware.
class TaskbarBar {
public:
    static constexpr int kAllLogicalWidth = 306;
    static constexpr int kNetworkLogicalWidth = 92;
    static constexpr int kHardwareLogicalWidth = 204;
    static constexpr int kLogicalHeight = 44;

    TaskbarBar(HINSTANCE instance, HWND owner, UINT clickMessage, UINT menuMessage);
    ~TaskbarBar();

    TaskbarBar(const TaskbarBar&) = delete;
    TaskbarBar& operator=(const TaskbarBar&) = delete;

    void Update(const Snapshot& snapshot, bool paused, const SampleHistory& history,
                const UiSettings& settings, const HardwareInfo* hardware, bool lightTheme);
    void Refresh();
    void Hide();
    bool IsVisible() const;

    static int ModeLogicalWidth(TaskbarMode taskbarMode);

private:
    struct Bar {
        HWND host = nullptr;
        HWND window = nullptr;
        UINT dpi = 96;
        RECT bounds{};
        bool horizontal = true;
        bool layeredAlpha = true;
    };

    static constexpr wchar_t kClassName[] = L"WindowsMonitor.TaskbarBar";

    static LRESULT CALLBACK WindowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam);
    LRESULT HandleMessage(HWND window, UINT message, WPARAM wParam, LPARAM lParam);

    bool EnsureClassRegistered();
    void SyncBars();
    void LayoutAndPaint(Bar& bar);
    void PaintBar(HWND window, HDC targetDc);
    Bar* FindBar(HWND window);

    HINSTANCE instance_ = nullptr;
    HWND owner_ = nullptr;
    UINT clickMessage_ = 0;
    UINT menuMessage_ = 0;
    Snapshot snapshot_{};
    UiSettings settings_{};
    const SampleHistory* history_ = nullptr;
    const HardwareInfo* hardware_ = nullptr;
    bool paused_ = false;
    bool lightTheme_ = true;
    bool classRegistered_ = false;
    std::vector<Bar> bars_;
};

}  // namespace wm
