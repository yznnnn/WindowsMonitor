#pragma once

#include "core/app_settings.h"
#include "core/metrics.h"

#include <windows.h>

namespace wm {

// A small always-on-top summary strip: CPU / memory / GPU. It is created
// lazily and does not activate when clicked or dragged.
class MiniBar {
public:
    MiniBar(HINSTANCE instance, HWND owner, UINT clickMessage, UINT menuMessage,
            MiniBarSettings settings);
    ~MiniBar();

    MiniBar(const MiniBar&) = delete;
    MiniBar& operator=(const MiniBar&) = delete;

    bool EnsureCreated();
    void Show(const Snapshot& snapshot, bool paused);
    void Update(const Snapshot& snapshot, bool paused);
    void Hide();
    bool IsVisible() const;
    HWND Handle() const { return window_; }

private:
    static constexpr wchar_t kClassName[] = L"WindowsMonitor.MiniBar";

    static LRESULT CALLBACK WindowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam);
    LRESULT HandleMessage(UINT message, WPARAM wParam, LPARAM lParam);

    void Paint(HDC dc);
    void UpdateRegion();
    void ApplyDpi();
    void PositionFromSettingsOrDefault();
    void SnapToWorkArea();
    void NotifyMoved();

    HINSTANCE instance_ = nullptr;
    HWND owner_ = nullptr;
    UINT clickMessage_ = 0;
    UINT menuMessage_ = 0;
    HWND window_ = nullptr;
    UINT dpi_ = 96;
    MiniBarSettings settings_{};
    Snapshot snapshot_{};
    bool paused_ = false;
    bool positionInitialized_ = false;
    bool dragging_ = false;
    bool dragMoved_ = false;
    POINT dragStartCursor_{};
    RECT dragStartRect_{};
};

}  // namespace wm
