#pragma once

#include "core/metrics.h"

#include <windows.h>

namespace wm {

class Flyout {
public:
    explicit Flyout(HINSTANCE instance);
    ~Flyout();

    Flyout(const Flyout&) = delete;
    Flyout& operator=(const Flyout&) = delete;

    bool EnsureCreated();
    void Show(const Snapshot& snapshot, bool paused, const RECT& anchor, bool anchorValid);
    void Hide();
    void Update(const Snapshot& snapshot, bool paused);
    bool IsVisible() const;

private:
    static constexpr wchar_t kClassName[] = L"WindowsMonitor.Flyout";

    static LRESULT CALLBACK WindowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam);
    LRESULT HandleMessage(UINT message, WPARAM wParam, LPARAM lParam);

    void Paint(HDC dc);
    void UpdateRegion();
    void ApplyLayout(bool reposition);
    int ComputeLogicalHeight(const Snapshot& snapshot) const;
    void PositionForAnchor(const RECT& anchor, bool anchorValid);

    HINSTANCE instance_ = nullptr;
    HWND window_ = nullptr;
    UINT dpi_ = 96;
    Snapshot snapshot_{};
    bool paused_ = false;
    RECT anchor_{};
    bool anchorValid_ = false;
};

}  // namespace wm
