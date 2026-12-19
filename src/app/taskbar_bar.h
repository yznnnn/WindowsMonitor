#pragma once

#include "core/metrics.h"

#include <windows.h>

#include <vector>

namespace wm {

// A compact network/CPU/memory readout attached to every Windows taskbar.
// One transparent child window is kept for the primary taskbar and for each
// Shell_SecondaryTrayWnd, so the readout follows every display's taskbar
// without using a global hook or a topmost floating window.
class TaskbarBar {
public:
    TaskbarBar(HINSTANCE instance, HWND owner, UINT clickMessage, UINT menuMessage);
    ~TaskbarBar();

    TaskbarBar(const TaskbarBar&) = delete;
    TaskbarBar& operator=(const TaskbarBar&) = delete;

    void Update(const Snapshot& snapshot, bool paused);
    void Refresh();
    void Hide();
    bool IsVisible() const;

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
    bool paused_ = false;
    bool classRegistered_ = false;
    std::vector<Bar> bars_;
};

}  // namespace wm
