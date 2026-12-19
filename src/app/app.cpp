#include "app/app.h"

#include "app/autostart.h"
#include "app/flyout.h"
#include "app/mini_bar.h"
#include "app/settings.h"
#include "app/tray_icon.h"
#include "app/win32_utils.h"
#include "core/sampler.h"

#include <objidl.h>
#include <gdiplus.h>
#include <shellapi.h>
#include <strsafe.h>
#include <wtsapi32.h>

#include <algorithm>
#include <cmath>
#include <string>

namespace wm {
namespace {

enum : UINT {
    kCommandShow = 1001,
    kCommandPause = 1002,
    kCommandAutostart = 1003,
    kCommandExit = 1004,
    kCommandMiniBar = 1005,
};

constexpr wchar_t kMutexName[] = L"Local\\WindowsMonitor.SingleInstance";

HICON CopyFallbackIcon() {
    const HICON systemIcon = LoadIconW(nullptr, IDI_APPLICATION);
    return systemIcon != nullptr ? CopyIcon(systemIcon) : nullptr;
}

}  // namespace

App::App(HINSTANCE instance) : instance_(instance) {}

App::~App() = default;

int App::Run() {
    Gdiplus::GdiplusStartupInput gdiplusInput;
    if (Gdiplus::GdiplusStartup(&gdiplusToken_, &gdiplusInput, nullptr) == Gdiplus::Ok) {
        gdiplusStarted_ = true;
    }

    mutex_ = CreateMutexW(nullptr, TRUE, kMutexName);
    if (mutex_ != nullptr && GetLastError() == ERROR_ALREADY_EXISTS) {
        const HWND existing = FindWindowW(kHiddenClassName, nullptr);
        if (existing != nullptr) {
            PostMessageW(existing, kShowMessage, 0, 0);
        }
        CloseHandle(mutex_);
        mutex_ = nullptr;
        if (gdiplusStarted_) {
            Gdiplus::GdiplusShutdown(gdiplusToken_);
            gdiplusStarted_ = false;
        }
        return 0;
    }

    taskbarCreatedMessage_ = RegisterWindowMessageW(L"TaskbarCreated");
    if (!Initialize()) {
        Cleanup();
        return 1;
    }

    MSG message{};
    while (GetMessageW(&message, nullptr, 0, 0) > 0) {
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }

    Cleanup();
    return 0;
}

bool App::Initialize() {
    WNDCLASSEXW windowClass{};
    windowClass.cbSize = sizeof(windowClass);
    windowClass.lpfnWndProc = &App::HiddenWindowProc;
    windowClass.hInstance = instance_;
    windowClass.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    windowClass.lpszClassName = kHiddenClassName;
    if (RegisterClassExW(&windowClass) == 0 && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
        return false;
    }

    // A hidden top-level window (not HWND_MESSAGE) receives broadcasts such as
    // TaskbarCreated and WM_POWERBROADCAST.
    window_ = CreateWindowExW(0, kHiddenClassName, L"WindowsMonitor", WS_OVERLAPPEDWINDOW, 0, 0,
                              0, 0, nullptr, nullptr, instance_, this);
    if (window_ == nullptr) {
        return false;
    }

    tray_ = std::make_unique<TrayIcon>(window_, kTrayMessage, kTrayIconId);
    flyout_ = std::make_unique<Flyout>(instance_);
    sampler_ = std::make_unique<Sampler>(window_);

    wtsRegistered_ = WTSRegisterSessionNotification(window_, NOTIFY_FOR_THIS_SESSION) != FALSE;

    UpdateTray(true);
    tray_->Add();
    sampler_->Start();
    miniBarEnabled_ = LoadMiniBarSettings().enabled;
    UpdateMiniBarAndDetails();
    return true;
}

void App::Cleanup() {
    if (sampler_) {
        sampler_->Stop();
        sampler_.reset();
    }
    if (wtsRegistered_ && window_ != nullptr) {
        WTSUnRegisterSessionNotification(window_);
        wtsRegistered_ = false;
    }
    if (tray_) {
        tray_->Remove();
        tray_.reset();
    }
    miniBar_.reset();
    flyout_.reset();
    if (window_ != nullptr && IsWindow(window_)) {
        DestroyWindow(window_);
    }
    window_ = nullptr;
    if (mutex_ != nullptr) {
        CloseHandle(mutex_);
        mutex_ = nullptr;
    }
    if (gdiplusStarted_) {
        Gdiplus::GdiplusShutdown(gdiplusToken_);
        gdiplusStarted_ = false;
    }
}

LRESULT CALLBACK App::HiddenWindowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    App* app = reinterpret_cast<App*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (message == WM_NCCREATE) {
        const auto* create = reinterpret_cast<const CREATESTRUCTW*>(lParam);
        app = static_cast<App*>(create->lpCreateParams);
        SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(app));
        app->window_ = window;
    }
    if (app == nullptr) {
        return DefWindowProcW(window, message, wParam, lParam);
    }
    return app->HandleMessage(message, wParam, lParam);
}

LRESULT App::HandleMessage(UINT message, WPARAM wParam, LPARAM lParam) {
    if (taskbarCreatedMessage_ != 0 && message == taskbarCreatedMessage_) {
        if (tray_) {
            tray_->ReAdd();
            UpdateTray(true);
        }
        return 0;
    }

    switch (message) {
        case Sampler::kSnapshotMessage:
            OnSnapshot();
            return 0;

        case kTrayMessage: {
            const UINT event = LOWORD(lParam);
            if (event == NIN_SELECT || event == NIN_KEYSELECT) {
                ShowFlyout();
            } else if (event == WM_CONTEXTMENU || event == WM_RBUTTONUP) {
                ShowContextMenu();
            }
            return 0;
        }

        case kShowMessage:
            ShowFlyout();
            return 0;

        case kMiniBarClickMessage:
            if (miniBar_ && miniBar_->IsVisible()) {
                RECT anchor{};
                if (GetWindowRect(miniBar_->Handle(), &anchor)) {
                    ShowFlyout(&anchor);
                } else {
                    ShowFlyout();
                }
            } else {
                ShowFlyout();
            }
            return 0;

        case kMiniBarMenuMessage:
            ShowContextMenu();
            return 0;

        case WM_WTSSESSION_CHANGE:
            if (wParam == WTS_SESSION_LOCK) {
                if (sampler_) {
                    sampler_->SetSessionSuspended(true);
                }
                if (flyout_) {
                    flyout_->Hide();
                }
                if (miniBar_) {
                    miniBar_->Hide();
                }
            } else if (wParam == WTS_SESSION_UNLOCK) {
                if (sampler_) {
                    sampler_->SetSessionSuspended(false);
                }
            }
            return 0;

        case WM_POWERBROADCAST:
            if (wParam == PBT_APMSUSPEND) {
                if (sampler_) {
                    sampler_->SetSessionSuspended(true);
                }
                if (flyout_) {
                    flyout_->Hide();
                }
                if (miniBar_) {
                    miniBar_->Hide();
                }
            } else if (wParam == PBT_APMRESUMEAUTOMATIC || wParam == PBT_APMRESUMESUSPEND) {
                if (sampler_) {
                    sampler_->SetSessionSuspended(false);
                }
            }
            return TRUE;

        case WM_QUERYENDSESSION:
            return TRUE;

        case WM_CLOSE:
            DestroyWindow(window_);
            return 0;

        case WM_DESTROY:
            if (sampler_) {
                sampler_->Stop();
            }
            if (tray_) {
                tray_->Remove();
            }
            if (wtsRegistered_ && window_ != nullptr) {
                WTSUnRegisterSessionNotification(window_);
                wtsRegistered_ = false;
            }
            PostQuitMessage(0);
            return 0;

        case WM_NCDESTROY: {
            const LRESULT result = DefWindowProcW(window_, message, wParam, lParam);
            window_ = nullptr;
            return result;
        }

        default:
            break;
    }
    return DefWindowProcW(window_, message, wParam, lParam);
}

void App::OnSnapshot() {
    if (!sampler_ || paused_) {
        return;
    }
    latest_ = sampler_->Latest();
    hasSnapshot_ = true;
    UpdateTray(false);
    if (flyout_ && flyout_->IsVisible()) {
        flyout_->Update(latest_, paused_);
    }
    UpdateMiniBarAndDetails();
}

std::wstring App::MakeTooltip() const {
    if (paused_) {
        return L"WindowsMonitor 已暂停 · 右键托盘图标恢复";
    }
    if (!hasSnapshot_) {
        return L"WindowsMonitor 正在采样…";
    }

    wchar_t buffer[160]{};
    if (latest_.cpu.valid && latest_.memory.valid) {
        const double usedGiB = static_cast<double>(latest_.memory.usedBytes) / 1073741824.0;
        const double totalGiB = static_cast<double>(latest_.memory.totalBytes) / 1073741824.0;
        StringCchPrintfW(buffer, _countof(buffer), L"CPU %.1f%%  ·  内存 %.1f / %.1f GB",
                         latest_.cpu.percent, usedGiB, totalGiB);
    } else if (latest_.memory.valid) {
        const double usedGiB = static_cast<double>(latest_.memory.usedBytes) / 1073741824.0;
        const double totalGiB = static_cast<double>(latest_.memory.totalBytes) / 1073741824.0;
        StringCchPrintfW(buffer, _countof(buffer), L"CPU 采样中…  ·  内存 %.1f / %.1f GB",
                         usedGiB, totalGiB);
    } else {
        return L"WindowsMonitor 正在采样…";
    }

    std::wstring tip = buffer;
    if (latest_.self.valid) {
        wchar_t selfBuffer[96]{};
        const std::wstring memory = FormatBytes(latest_.self.privateBytes);
        StringCchPrintfW(selfBuffer, _countof(selfBuffer), L"\n自身 %.2f%%  ·  %ls",
                         latest_.self.cpuPercent, memory.c_str());
        tip += selfBuffer;
    }
    return tip;
}

void App::UpdateTray(bool forceIcon) {
    if (!tray_) {
        return;
    }
    tray_->SetTip(MakeTooltip());
    UpdateTrayIcon(forceIcon);
}

void App::UpdateTrayIcon(bool force) {
    if (!tray_) {
        return;
    }

    int bucket = -1;
    if (paused_) {
        bucket = -2;
    } else if (latest_.cpu.valid) {
        bucket = static_cast<int>(std::lround(latest_.cpu.percent));
    }
    if (!force && bucket == lastIconBucket_) {
        return;
    }
    lastIconBucket_ = bucket;

    HICON icon = nullptr;
    if (gdiplusStarted_) {
        icon = CreateCpuIcon(GetSystemMetrics(SM_CXSMICON), latest_.cpu.percent,
                             latest_.cpu.valid && !paused_);
    } else {
        icon = CopyFallbackIcon();
    }
    if (icon == nullptr) {
        return;
    }
    if (!tray_->SetIcon(icon)) {
        DestroyIcon(icon);
    }
}

RECT App::GetTrayAnchor(bool& anchorValid) const {
    RECT anchor{};
    NOTIFYICONIDENTIFIER identifier{};
    identifier.cbSize = sizeof(identifier);
    identifier.hWnd = window_;
    identifier.uID = kTrayIconId;
    identifier.guidItem = GUID{};
    if (SUCCEEDED(Shell_NotifyIconGetRect(&identifier, &anchor))) {
        anchorValid = true;
        return anchor;
    }

    POINT cursor{};
    GetCursorPos(&cursor);
    anchor.left = cursor.x;
    anchor.top = cursor.y;
    anchor.right = cursor.x;
    anchor.bottom = cursor.y;
    anchorValid = false;
    return anchor;
}

void App::ShowFlyout(const RECT* anchorOverride) {
    if (!flyout_) {
        return;
    }
    bool anchorValid = false;
    RECT anchor{};
    if (anchorOverride != nullptr) {
        anchor = *anchorOverride;
        anchorValid = true;
    } else {
        anchor = GetTrayAnchor(anchorValid);
    }
    flyout_->Show(latest_, paused_, anchor, anchorValid);
    if (sampler_) {
        sampler_->SetDetailsActive(true);
    }
}

void App::ShowContextMenu() {
    HMENU menu = CreatePopupMenu();
    if (menu == nullptr) {
        return;
    }
    AppendMenuW(menu, MF_STRING, kCommandShow, L"打开详情");
    AppendMenuW(menu, MF_STRING, kCommandPause, paused_ ? L"继续刷新" : L"暂停刷新");
    AppendMenuW(menu, MF_STRING | (miniBarEnabled_ ? MF_CHECKED : MF_UNCHECKED),
                kCommandMiniBar, L"显示迷你条");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING | (IsAutostartEnabled() ? MF_CHECKED : MF_UNCHECKED),
                kCommandAutostart, L"开机启动");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, kCommandExit, L"退出");

    POINT cursor{};
    GetCursorPos(&cursor);
    SetForegroundWindow(window_);
    const UINT command = TrackPopupMenuEx(
        menu, TPM_RIGHTBUTTON | TPM_RETURNCMD | TPM_NONOTIFY, cursor.x, cursor.y, window_, nullptr);
    DestroyMenu(menu);
    PostMessageW(window_, WM_NULL, 0, 0);
    if (command != 0) {
        HandleMenuCommand(command);
    }
}

void App::HandleMenuCommand(UINT command) {
    switch (command) {
        case kCommandShow:
            ShowFlyout();
            break;

        case kCommandPause:
            SetPaused(!paused_);
            break;

        case kCommandAutostart: {
            const bool enabled = IsAutostartEnabled();
            if (!SetAutostartEnabled(!enabled)) {
                MessageBoxW(window_, L"无法修改开机启动设置。", L"WindowsMonitor",
                            MB_OK | MB_ICONWARNING);
            }
            break;
        }

        case kCommandExit:
            DestroyWindow(window_);
            break;

        case kCommandMiniBar:
            SetMiniBarEnabled(!miniBarEnabled_);
            break;

        default:
            break;
    }
}

void App::SetPaused(bool paused) {
    paused_ = paused;
    if (sampler_) {
        sampler_->SetUserPaused(paused);
    }
    UpdateTray(true);
    if (flyout_ && flyout_->IsVisible()) {
        flyout_->Update(latest_, paused_);
    }
    UpdateMiniBarAndDetails();
}

void App::SetMiniBarEnabled(bool enabled) {
    miniBarEnabled_ = enabled;
    SaveMiniBarEnabled(enabled);
    if (enabled) {
        if (!miniBar_) {
            miniBar_ = std::make_unique<MiniBar>(instance_, window_, kMiniBarClickMessage,
                                                  kMiniBarMenuMessage);
        }
    } else if (miniBar_) {
        miniBar_->Hide();
    }
    UpdateMiniBarAndDetails();
    if (flyout_ && flyout_->IsVisible()) {
        flyout_->Update(latest_, paused_);
    }
}

void App::UpdateMiniBarAndDetails() {
    const bool fullscreen = miniBarEnabled_ && IsFullscreenOrPresentationActive();
    if (miniBarEnabled_ && !fullscreen) {
        if (!miniBar_) {
            miniBar_ = std::make_unique<MiniBar>(instance_, window_, kMiniBarClickMessage,
                                                  kMiniBarMenuMessage);
        }
        if (!miniBar_->IsVisible()) {
            miniBar_->Show(latest_, paused_);
        } else {
            miniBar_->Update(latest_, paused_);
        }
    } else if (miniBar_) {
        miniBar_->Hide();
    }

    if (sampler_) {
        const bool detailsActive =
            (flyout_ && flyout_->IsVisible()) || (miniBarEnabled_ && !fullscreen);
        sampler_->SetDetailsActive(detailsActive);
    }
}

}  // namespace wm
