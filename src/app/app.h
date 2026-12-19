#pragma once

#include "core/metrics.h"

#include <windows.h>

#include <memory>
#include <string>

namespace wm {

class Flyout;
class Sampler;
class TrayIcon;

class App {
public:
    explicit App(HINSTANCE instance);
    ~App();

    App(const App&) = delete;
    App& operator=(const App&) = delete;

    int Run();

private:
    static constexpr wchar_t kHiddenClassName[] = L"WindowsMonitor.HiddenWindow";
    static constexpr UINT kTrayMessage = WM_APP + 1;
    static constexpr UINT kShowMessage = WM_APP + 3;
    static constexpr UINT kTrayIconId = 1;

    static LRESULT CALLBACK HiddenWindowProc(HWND window, UINT message, WPARAM wParam,
                                             LPARAM lParam);
    LRESULT HandleMessage(UINT message, WPARAM wParam, LPARAM lParam);

    bool Initialize();
    void Cleanup();
    void OnSnapshot();
    void UpdateTray(bool forceIcon);
    void UpdateTrayIcon(bool force);
    void ShowFlyout();
    void ShowContextMenu();
    void HandleMenuCommand(UINT command);
    void SetPaused(bool paused);
    RECT GetTrayAnchor(bool& anchorValid) const;
    std::wstring MakeTooltip() const;

    HINSTANCE instance_ = nullptr;
    HWND window_ = nullptr;
    HANDLE mutex_ = nullptr;
    UINT taskbarCreatedMessage_ = 0;
    bool wtsRegistered_ = false;

    std::unique_ptr<Sampler> sampler_;
    std::unique_ptr<TrayIcon> tray_;
    std::unique_ptr<Flyout> flyout_;

    ULONG_PTR gdiplusToken_ = 0;
    bool gdiplusStarted_ = false;

    Snapshot latest_{};
    bool hasSnapshot_ = false;
    bool paused_ = false;
    int lastIconBucket_ = -1;
};

}  // namespace wm
