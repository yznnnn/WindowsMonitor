#include "app/app.h"

#include "platform/autostart.h"
#include "ui/flyout.h"
#include "ui/mini_bar.h"
#include "platform/settings.h"
#include "core/format.h"
#include "ui/taskbar_bar.h"
#include "ui/tray_icon.h"
#include "ui/ui_actions.h"
#include "ui/ui_fonts.h"
#include "platform/win32_utils.h"
#include "core/hardware_info.h"
#include "core/sampler.h"
#include "core/temperature_client.h"
#include "core/view_model.h"
#include "wm_version.h"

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
    kCommandTemperature = 1006,
    kCommandTemperatureElevated = 1007,
    kCommandTaskbarBar = 1008,
    kCommandAbout = 1009,
};

constexpr wchar_t kMutexName[] = L"Local\\WindowsMonitor.SingleInstance";

bool IsProcessElevated() {
    HANDLE token = nullptr;
    if (OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token) == FALSE) {
        return false;
    }
    TOKEN_ELEVATION elevation{};
    DWORD size = sizeof(elevation);
    const BOOL got = GetTokenInformation(token, TokenElevation, &elevation, sizeof(elevation),
                                         &size);
    CloseHandle(token);
    return got != FALSE && elevation.TokenIsElevated != 0;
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

    LoadBrandFonts();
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
    windowClass.hIcon = LoadAppBrandIcon(GetSystemMetrics(SM_CXICON));
    windowClass.hIconSm = LoadAppBrandIcon(GetSystemMetrics(SM_CXSMICON));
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
    flyout_ = std::make_unique<Flyout>(instance_, window_);
    hardwareInfo_ = std::make_unique<HardwareInventory>();
    if (hardwareInfo_->Start()) {
        // WMI may finish while sampling is paused. Poll only until the
        // inventory is published so hardware details still appear promptly.
        SetTimer(window_, kHardwareReadyTimerId, 100, nullptr);
    }
    sampler_ = std::make_unique<Sampler>(window_);

    wtsRegistered_ = WTSRegisterSessionNotification(window_, NOTIFY_FOR_THIS_SESSION) != FALSE;

    uiSettings_ = LoadUiSettings();
    lightPanelTheme_ = ResolvePanelLightTheme(uiSettings_);
    lightTaskbarTheme_ = IsSystemLightTheme(false);
    sampler_->SetIntervalMs(uiSettings_.intervalMs);

    UpdateTray(true);
    tray_->Add();
    sampler_->Start();
    miniBarSettings_ = LoadMiniBarSettings();
    taskbarBarEnabled_ = LoadTaskbarBarEnabled();
    temperatureEnabled_ = LoadTemperatureEnabled();
    if (temperatureEnabled_) {
        temperature_ = std::make_unique<TemperatureClient>();
        temperature_->Start(false);
    }
    RefreshTemperatureState();
    UpdateBarsAndDetails();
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
    if (temperature_) {
        temperature_->Stop();
        temperature_.reset();
    }
    miniBar_.reset();
    taskbarBar_.reset();
    flyout_.reset();
    if (hardwareInfo_) {
        hardwareInfo_.reset();
    }
    if (window_ != nullptr && IsWindow(window_)) {
        DestroyWindow(window_);
    }
    window_ = nullptr;
    if (mutex_ != nullptr) {
        CloseHandle(mutex_);
        mutex_ = nullptr;
    }
    UnloadBrandFonts();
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
        UpdateBarsAndDetails();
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

        case ui::kMiniBarMovedMessage: {
            if (!miniBarSettings_.enabled) {
                return 0;
            }
            miniBarSettings_.hasPosition = true;
            miniBarSettings_.x = static_cast<int>(static_cast<INT_PTR>(wParam));
            miniBarSettings_.y = static_cast<int>(static_cast<INT_PTR>(lParam));
            SaveMiniBarPosition(miniBarSettings_.x, miniBarSettings_.y);
            return 0;
        }

        case kTaskbarBarClickMessage: {
            if (flyout_ && flyout_->IsVisible()) {
                flyout_->Hide();
                UpdateBarsAndDetails();
                return 0;
            }
            const HWND barWindow = reinterpret_cast<HWND>(wParam);
            RECT anchor{};
            if (barWindow != nullptr && IsWindow(barWindow) &&
                GetWindowRect(barWindow, &anchor)) {
                ShowFlyout(&anchor);
            } else {
                ShowFlyout();
            }
            return 0;
        }

        case ui::kTaskbarSettingsMessage: {
            const HWND barWindow = reinterpret_cast<HWND>(wParam);
            RECT anchor{};
            if (barWindow != nullptr && IsWindow(barWindow) &&
                GetWindowRect(barWindow, &anchor)) {
                ShowFlyout(&anchor, true);
            } else {
                ShowFlyout(nullptr, true);
            }
            return 0;
        }

        case ui::kFlyoutActionMessage:
            HandleUiAction(static_cast<int>(wParam), static_cast<int>(lParam));
            return 0;

        case WM_TIMER:
            if (wParam == kHardwareReadyTimerId) {
                if (CurrentHardwareInfo() != nullptr) {
                    KillTimer(window_, kHardwareReadyTimerId);
                    RefreshFlyout();
                    UpdateBarsAndDetails();
                }
                return 0;
            }
            break;

        case WM_SETTINGCHANGE:
            if (lParam != 0 && wcscmp(reinterpret_cast<LPCWSTR>(lParam), L"ImmersiveColorSet") == 0) {
                RefreshThemeFromSystem(false);
            }
            return 0;

        case WM_DISPLAYCHANGE:
            UpdateBarsAndDetails();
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
    RefreshTemperatureState();
    history_.Append(latest_);
    hasSnapshot_ = true;
    RefreshThemeFromSystem(false);
    UpdateTray(false);
    RefreshFlyout();
    UpdateBarsAndDetails();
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
    if (latest_.temperatureEnabled) {
        const ThermalState cpu = ResolveCpuThermal(latest_, CurrentHardwareInfo());
        ThermalState gpu;
        if (latest_.gpus.empty()) {
            // GPU details are disabled in some taskbar modes, but temperature
            // monitoring can still be on. The tooltip must not lose that value.
            gpu = ResolveAnyGpuThermal(latest_);
        } else {
            const int gpuIndex = ResolveTaskbarGpuIndex(latest_.gpus, uiSettings_.taskbarGpu);
            gpu = ResolveGpuThermal(latest_, static_cast<std::size_t>(gpuIndex));
        }
        if (cpu.hasReading || gpu.hasReading) {
            wchar_t temperatureBuffer[96]{};
            if (cpu.hasReading && gpu.hasReading) {
                StringCchPrintfW(temperatureBuffer, _countof(temperatureBuffer),
                                 L"CPU %.0f°C  ·  GPU %.0f°C", cpu.celsius, gpu.celsius);
            } else if (cpu.hasReading) {
                StringCchPrintfW(temperatureBuffer, _countof(temperatureBuffer), L"CPU %.0f°C",
                                 cpu.celsius);
            } else {
                StringCchPrintfW(temperatureBuffer, _countof(temperatureBuffer), L"GPU %.0f°C",
                                 gpu.celsius);
            }
            tip += L"\n";
            tip += temperatureBuffer;
        }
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
    if (!force && trayIconInitialized_ && trayIconLight_ == lightTaskbarTheme_) {
        return;
    }

    // The D2 tray icon is a static native entry point. It follows the system
    // taskbar theme, not the optional taskbar readout or the panel theme.
    HICON icon = LoadTrayBrandIcon(lightTaskbarTheme_, GetSystemMetrics(SM_CXSMICON));
    if (icon == nullptr) {
        return;
    }
    if (!tray_->SetIcon(icon)) {
        DestroyIcon(icon);
        return;
    }
    trayIconInitialized_ = true;
    trayIconLight_ = lightTaskbarTheme_;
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

void App::ShowFlyout(const RECT* anchorOverride, bool openSettings) {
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
    flyout_->Show(latest_, paused_, history_, uiSettings_, CurrentHardwareInfo(), lightPanelTheme_,
                  anchor, anchorValid, openSettings);
    UpdateBarsAndDetails();
}

void App::ShowContextMenu() {
    HMENU menu = CreatePopupMenu();
    if (menu == nullptr) {
        return;
    }
    AppendMenuW(menu, MF_STRING, kCommandShow, L"打开详情");
    AppendMenuW(menu, MF_STRING, kCommandPause, paused_ ? L"继续刷新" : L"暂停刷新");
    AppendMenuW(menu, MF_STRING | (miniBarSettings_.enabled ? MF_CHECKED : MF_UNCHECKED),
                kCommandMiniBar, L"显示迷你条");
    AppendMenuW(menu, MF_STRING | (taskbarBarEnabled_ ? MF_CHECKED : MF_UNCHECKED),
                kCommandTaskbarBar, L"在任务栏显示监控");
    AppendMenuW(menu, MF_STRING | (temperatureEnabled_ ? MF_CHECKED : MF_UNCHECKED),
                kCommandTemperature, L"温度监控");
    if (!IsProcessElevated()) {
        AppendMenuW(menu, MF_STRING, kCommandTemperatureElevated, L"以管理员身份重启温度监控");
    }
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING | (IsAutostartEnabled() ? MF_CHECKED : MF_UNCHECKED),
                kCommandAutostart, L"开机启动");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, kCommandAbout, L"关于 WindowsMonitor");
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
            SetMiniBarEnabled(!miniBarSettings_.enabled);
            break;

        case kCommandTaskbarBar:
            SetTaskbarBarEnabled(!taskbarBarEnabled_);
            break;

        case kCommandTemperature:
            SetTemperatureEnabled(!temperatureEnabled_);
            break;

        case kCommandTemperatureElevated:
            RestartTemperature(true);
            break;

        case kCommandAbout: {
            std::wstring text = L"WindowsMonitor ";
            text += wm::kVersion;
            if (std::wstring(wm::kBuildCommit) != L"unknown") {
                text += L"（";
                text += wm::kBuildCommit;
                text += L"）";
            }
            text += L"\n\n低占用 Windows 托盘性能监控工具。";
            MessageBoxW(window_, text.c_str(), L"关于 WindowsMonitor",
                        MB_OK | MB_ICONINFORMATION);
            break;
        }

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
    RefreshFlyout();
    UpdateBarsAndDetails();
}

void App::EnsureMiniBar() {
    if (!miniBar_) {
        miniBar_ = std::make_unique<MiniBar>(instance_, window_, kMiniBarClickMessage,
                                              kMiniBarMenuMessage, miniBarSettings_);
    }
}

void App::SetMiniBarEnabled(bool enabled) {
    miniBarSettings_.enabled = enabled;
    SaveMiniBarEnabled(enabled);
    if (enabled) {
        EnsureMiniBar();
    } else if (miniBar_) {
        miniBar_->Hide();
    }
    UpdateBarsAndDetails();
    RefreshFlyout();
}

void App::SetTaskbarBarEnabled(bool enabled) {
    taskbarBarEnabled_ = enabled;
    SaveTaskbarBarEnabled(enabled);
    if (enabled) {
        if (!taskbarBar_) {
            taskbarBar_ = std::make_unique<TaskbarBar>(instance_, window_, kTaskbarBarClickMessage,
                                                       ui::kTaskbarSettingsMessage);
        }
    } else {
        taskbarBar_.reset();
    }
    UpdateBarsAndDetails();
}

void App::UpdateBarsAndDetails() {
    const bool fullscreen = miniBarSettings_.enabled && IsFullscreenOrPresentationActive();
    const bool flyoutVisible = flyout_ && flyout_->IsVisible();
    const bool taskbarVisible = taskbarBarEnabled_;
    if (miniBarSettings_.enabled && !fullscreen) {
        EnsureMiniBar();
        if (!miniBar_->IsVisible()) {
            miniBar_->Show(latest_, paused_);
        } else {
            miniBar_->Update(latest_, paused_);
        }
    } else if (miniBar_) {
        miniBar_->Hide();
    }

    if (taskbarBarEnabled_) {
        if (!taskbarBar_) {
            taskbarBar_ = std::make_unique<TaskbarBar>(instance_, window_, kTaskbarBarClickMessage,
                                                       ui::kTaskbarSettingsMessage);
        }
        taskbarBar_->Update(latest_, paused_, history_, uiSettings_, CurrentHardwareInfo(),
                            lightTaskbarTheme_);
    } else if (taskbarBar_) {
        taskbarBar_->Hide();
    }

    if (sampler_) {
        // The GPU rows in the taskbar (all / hardware-only modes) need the
        // on-demand GPU detail collector. The network-only mode does not.
        const bool taskbarNeedsDetails =
            taskbarVisible && uiSettings_.taskbarMode != TaskbarMode::NetworkOnly;
        const bool detailsActive =
            flyoutVisible || (miniBarSettings_.enabled && !fullscreen) || taskbarNeedsDetails;
        sampler_->SetDetailsActive(detailsActive);
        const bool taskbarNeedsNetwork =
            taskbarVisible && uiSettings_.taskbarMode != TaskbarMode::HardwareOnly;
        sampler_->SetNetworkActive(flyoutVisible || taskbarNeedsNetwork);
    }
}

void App::SetTemperatureEnabled(bool enabled) {
    temperatureEnabled_ = enabled;
    SaveTemperatureEnabled(enabled);
    if (enabled) {
        if (!temperature_) {
            temperature_ = std::make_unique<TemperatureClient>();
        }
        if (!temperature_->IsRunning()) {
            temperature_->Start(false);
        }
    } else if (temperature_) {
        temperature_->Stop();
    }
    RefreshTemperatureState();
    UpdateTray(true);
    RefreshFlyout();
    UpdateBarsAndDetails();
}

void App::RestartTemperature(bool elevate) {
    if (!temperature_) {
        temperature_ = std::make_unique<TemperatureClient>();
    }
    temperatureEnabled_ = true;
    SaveTemperatureEnabled(true);
    temperature_->Stop();
    temperature_->Start(elevate);
    RefreshTemperatureState();
    UpdateTray(true);
    RefreshFlyout();
    UpdateBarsAndDetails();
}

void App::RefreshTemperatureState() {
    latest_.temperatureEnabled = temperatureEnabled_;
    latest_.temperatureConnected = false;
    latest_.temperatureElevated = false;
    latest_.temperatureStatus.clear();
    latest_.temperatures.clear();
    if (temperatureEnabled_ && temperature_) {
        const TemperatureState state = temperature_->Latest();
        latest_.temperatureConnected = state.connected;
        latest_.temperatureElevated = state.elevated;
        latest_.temperatureStatus = state.status;
        latest_.temperatures = state.readings;
    } else if (temperatureEnabled_) {
        latest_.temperatureStatus = L"温度辅助进程未启动";
    }
}

void App::RefreshFlyout() {
    if (flyout_ && flyout_->IsVisible()) {
        flyout_->Update(latest_, paused_, history_, uiSettings_, CurrentHardwareInfo(),
                        lightPanelTheme_);
    }
}

const HardwareInfo* App::CurrentHardwareInfo() const {
    return hardwareInfo_ ? hardwareInfo_->TryGet() : nullptr;
}

void App::RefreshThemeFromSystem(bool force) {
    const bool panelLight = ResolvePanelLightTheme(uiSettings_);
    const bool taskbarLight = IsSystemLightTheme(false);
    const bool changed = force || panelLight != lightPanelTheme_ ||
                         taskbarLight != lightTaskbarTheme_;
    lightPanelTheme_ = panelLight;
    lightTaskbarTheme_ = taskbarLight;
    if (!changed) {
        return;
    }
    UpdateTrayIcon(true);
    RefreshFlyout();
    if (taskbarBar_ && taskbarBarEnabled_) {
        taskbarBar_->Update(latest_, paused_, history_, uiSettings_, CurrentHardwareInfo(),
                            lightTaskbarTheme_);
    }
}

void App::HandleUiAction(int action, int value) {
    switch (static_cast<ui::Action>(action)) {
        case ui::Action::TogglePause:
            SetPaused(!paused_);
            break;

        case ui::Action::SetTheme:
            if (value == 1 || value == 2) {
                uiSettings_.themePreference = static_cast<ThemePreference>(value);
                SaveUiSettings(uiSettings_);
                RefreshThemeFromSystem(true);
            }
            break;

        case ui::Action::SetTaskbarMode:
            if (value >= 0 && value <= 2) {
                uiSettings_.taskbarMode = static_cast<TaskbarMode>(value);
                SaveUiSettings(uiSettings_);
                RefreshFlyout();
                UpdateBarsAndDetails();
            }
            break;

        case ui::Action::SetTaskbarGpu:
            if (value >= 0 && value <= 64) {
                uiSettings_.taskbarGpu = value;
                SaveUiSettings(uiSettings_);
                RefreshFlyout();
                UpdateBarsAndDetails();
            }
            break;

        case ui::Action::SetIntervalMs:
            if (value == 1000 || value == 2000) {
                uiSettings_.intervalMs = value;
                SaveUiSettings(uiSettings_);
                if (sampler_) {
                    sampler_->SetIntervalMs(value);
                }
                RefreshFlyout();
                UpdateBarsAndDetails();
            }
            break;

        case ui::Action::SetHistorySec:
            if (value == 30 || value == 60) {
                uiSettings_.panelHistorySec = value;
                SaveUiSettings(uiSettings_);
                RefreshFlyout();
            }
            break;

        case ui::Action::FlyoutHidden:
            UpdateBarsAndDetails();
            break;
    }
}

}  // namespace wm
