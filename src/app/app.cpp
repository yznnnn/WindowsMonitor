#include "app/app.h"

#include "platform/autostart.h"
#include "ui/flyout.h"
#include "platform/settings.h"
#include "ui/taskbar_bar.h"
#include "ui/tray_icon.h"
#include "ui/ui_actions.h"
#include "ui/ui_fonts.h"
#include "platform/win32_utils.h"
#include "core/hardware_info.h"
#include "core/network_control.h"
#include "core/sampling_policy.h"
#include "core/sampler.h"
#include "core/settings_update.h"
#include "core/temperature_client.h"
#include "core/tray_tooltip.h"
#include "core/vnt_profile.h"
#include "core/vnt_state.h"
#include "vnt/vnt_client.h"
#include "vnt/vnt_store.h"
#include "wm_version.h"

#include <objidl.h>
#include <gdiplus.h>
#include <shellapi.h>
#include <wtsapi32.h>

#include <algorithm>
#include <atomic>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

namespace wm {

struct AutostartCacheState {
    std::mutex mutex;
    std::mutex opMutex;
    std::atomic<std::uint64_t> latestRequested{0};
    bool initialQueryDone = false;
    bool initialQueryEnabled = false;
    bool known = false;
    bool enabled = false;
};

namespace {

enum : UINT {
    kCommandShow = 1001,
    kCommandPause = 1002,
    kCommandAutostart = 1003,
    kCommandExit = 1004,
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

constexpr UINT kLicenseClosedMessage = WM_APP + 13;
constexpr wchar_t kLicenseClassName[] = L"WindowsMonitor.LicenseWindow";

struct LicenseDialogState {
    HFONT font = nullptr;
    HWND edit = nullptr;
    HWND okButton = nullptr;
    HWND owner = nullptr;
};

std::wstring LoadEmbeddedLicenseText() {
    const HMODULE module = GetModuleHandleW(nullptr);
    const HRSRC resource =
        FindResourceW(module, MAKEINTRESOURCEW(205), RT_RCDATA);
    if (resource == nullptr) {
        return L"未找到内嵌许可资源。";
    }
    const DWORD size = SizeofResource(module, resource);
    const HGLOBAL loaded = LoadResource(module, resource);
    const void* data = loaded != nullptr ? LockResource(loaded) : nullptr;
    if (data == nullptr || size == 0) {
        return L"内嵌许可资源为空。";
    }
    const int wideLen = MultiByteToWideChar(
        CP_UTF8, 0, static_cast<const char*>(data), static_cast<int>(size), nullptr, 0);
    if (wideLen <= 0) {
        return L"许可文本解码失败。";
    }
    std::wstring raw(static_cast<std::size_t>(wideLen), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, static_cast<const char*>(data), static_cast<int>(size),
                        raw.data(), wideLen);
    std::wstring normalized;
    normalized.reserve(raw.size() + raw.size() / 16);
    for (std::size_t i = 0; i < raw.size(); ++i) {
        if (raw[i] == L'\r') {
            continue;
        }
        if (raw[i] == L'\n') {
            normalized += L"\r\n";
        } else {
            normalized.push_back(raw[i]);
        }
    }
    return normalized;
}

void LayoutLicenseDialog(HWND dialog, LicenseDialogState* state) {
    if (state == nullptr) {
        return;
    }
    RECT client{};
    GetClientRect(dialog, &client);
    const int width = client.right - client.left;
    const int height = client.bottom - client.top;
    const int margin = 12;
    const int buttonWidth = 88;
    const int buttonHeight = 30;
    if (state->edit != nullptr) {
        SetWindowPos(state->edit, nullptr, margin, margin,
                     std::max(10, width - 2 * margin),
                     std::max(10, height - buttonHeight - 3 * margin),
                     SWP_NOZORDER | SWP_NOACTIVATE);
    }
    if (state->okButton != nullptr) {
        SetWindowPos(state->okButton, nullptr, width - buttonWidth - margin,
                     height - buttonHeight - margin, buttonWidth, buttonHeight,
                     SWP_NOZORDER | SWP_NOACTIVATE);
    }
}

LRESULT CALLBACK LicenseDialogProc(HWND dialog, UINT message, WPARAM wParam, LPARAM lParam) {
    auto* state = reinterpret_cast<LicenseDialogState*>(
        GetWindowLongPtrW(dialog, GWLP_USERDATA));
    switch (message) {
        case WM_SIZE:
            LayoutLicenseDialog(dialog, state);
            return 0;

        case WM_COMMAND:
            if (LOWORD(wParam) == IDOK || LOWORD(wParam) == IDCANCEL) {
                DestroyWindow(dialog);
                return 0;
            }
            break;

        case WM_KEYDOWN:
            if (wParam == VK_ESCAPE) {
                DestroyWindow(dialog);
                return 0;
            }
            break;

        case WM_CLOSE:
            DestroyWindow(dialog);
            return 0;

        case WM_NCDESTROY: {
            const LRESULT result = DefWindowProcW(dialog, message, wParam, lParam);
            if (state != nullptr) {
                if (state->font != nullptr) {
                    DeleteObject(state->font);
                }
                const HWND owner = state->owner;
                delete state;
                SetWindowLongPtrW(dialog, GWLP_USERDATA, 0);
                if (owner != nullptr && IsWindow(owner)) {
                    PostMessageW(owner, kLicenseClosedMessage, 0, 0);
                }
            }
            return result;
        }

        default:
            break;
    }
    return DefWindowProcW(dialog, message, wParam, lParam);
}

void ShowLicenseDialog(HWND owner) {
    static bool classRegistered = false;
    if (!classRegistered) {
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = &LicenseDialogProc;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_WINDOW + 1);
        wc.lpszClassName = kLicenseClassName;
        if (RegisterClassExW(&wc) != 0 || GetLastError() == ERROR_CLASS_ALREADY_EXISTS) {
            classRegistered = true;
        }
    }

    const std::wstring text = LoadEmbeddedLicenseText();
    auto* state = new LicenseDialogState();
    state->owner = owner;
    NONCLIENTMETRICSW metrics{};
    metrics.cbSize = sizeof(metrics);
    if (SystemParametersInfoW(SPI_GETNONCLIENTMETRICS, sizeof(metrics), &metrics, 0) != FALSE) {
        state->font = CreateFontIndirectW(&metrics.lfMessageFont);
    }

    UINT dpi = owner != nullptr ? GetDpiForWindow(owner) : 96;
    if (dpi == 0) {
        dpi = 96;
    }
    const int width = static_cast<int>(820.0 * dpi / 96.0);
    const int height = static_cast<int>(600.0 * dpi / 96.0);
    RECT work{0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN)};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
    const int workW = static_cast<int>(work.right - work.left);
    const int workH = static_cast<int>(work.bottom - work.top);
    const int x = static_cast<int>(work.left) + std::max(0, (workW - width) / 2);
    const int y = static_cast<int>(work.top) + std::max(0, (workH - height) / 2);

    HWND dialog = CreateWindowExW(
        WS_EX_DLGMODALFRAME, kLicenseClassName, L"第三方许可声明",
        WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_THICKFRAME, x, y, width, height, owner, nullptr,
        GetModuleHandleW(nullptr), nullptr);
    if (dialog == nullptr) {
        if (state->font != nullptr) {
            DeleteObject(state->font);
        }
        delete state;
        return;
    }
    SetWindowLongPtrW(dialog, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(state));

    state->edit = CreateWindowExW(
        WS_EX_CLIENTEDGE, L"EDIT", L"",
        WS_CHILD | WS_VISIBLE | ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL | WS_VSCROLL |
            WS_TABSTOP,
        0, 0, 10, 10, dialog, reinterpret_cast<HMENU>(static_cast<INT_PTR>(1)),
        GetModuleHandleW(nullptr), nullptr);
    state->okButton = CreateWindowExW(
        0, L"BUTTON", L"确定", WS_CHILD | WS_VISIBLE | BS_DEFPUSHBUTTON | WS_TABSTOP, 0, 0, 10,
        10, dialog, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDOK)),
        GetModuleHandleW(nullptr), nullptr);
    if (state->font != nullptr) {
        if (state->edit != nullptr) {
            SendMessageW(state->edit, WM_SETFONT, reinterpret_cast<WPARAM>(state->font), TRUE);
        }
        if (state->okButton != nullptr) {
            SendMessageW(state->okButton, WM_SETFONT,
                         reinterpret_cast<WPARAM>(state->font), TRUE);
        }
    }
    if (state->edit != nullptr) {
        SetWindowTextW(state->edit, text.c_str());
        SendMessageW(state->edit, EM_SETSEL, 0, 0);
    }
    LayoutLicenseDialog(dialog, state);

    if (owner != nullptr) {
        EnableWindow(owner, FALSE);
    }
    ShowWindow(dialog, SW_SHOW);
    UpdateWindow(dialog);
    if (state->okButton != nullptr) {
        SetFocus(state->okButton);
    }

    MSG msg{};
    for (;;) {
        const BOOL ret = GetMessageW(&msg, nullptr, 0, 0);
        if (ret == 0) {
            PostQuitMessage(static_cast<int>(msg.wParam));
            break;
        }
        if (ret == -1 || !IsWindow(dialog)) {
            break;
        }
        if (!IsDialogMessageW(dialog, &msg)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }
    if (IsWindow(dialog)) {
        DestroyWindow(dialog);
    }
    if (owner != nullptr) {
        EnableWindow(owner, TRUE);
    }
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
    for (;;) {
        const BOOL ret = GetMessageW(&message, nullptr, 0, 0);
        if (ret == 0) {
            break;
        }
        if (ret == -1) {
            Cleanup();
            return 1;
        }
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }

    Cleanup();
    return static_cast<int>(message.wParam);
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
    // Allow cross-integrity single-instance wake-up (for example when a second
    // instance runs at a lower integrity level via RunAsInvoker).
    ChangeWindowMessageFilterEx(window_, kShowMessage, MSGFLT_ALLOW, nullptr);
    autostartState_ = std::make_shared<AutostartCacheState>();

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
    taskbarBarEnabled_ = LoadTaskbarBarEnabled();
    temperatureEnabled_ = LoadTemperatureEnabled();
    if (temperatureEnabled_) {
        temperatureLastElevate_ = false;
        temperature_ = std::make_unique<TemperatureClient>();
        temperature_->Start(false);
        EnsureTemperatureWatchdog();
    }
    RefreshTemperatureState();
    vnt::LoadVntProfiles(vntProfiles_, nullptr);
    vntClient_ = std::make_unique<vnt::VntClient>(window_, kVntStateMessage);
    vntClient_->SetProfiles(vntProfiles_);
    vntClient_->Start();
    RefreshVntState();
    for (const VntProfile& profile : vntProfiles_) {
        if (profile.autoConnect && vntClient_) {
            vntClient_->RequestStart(profile);
        }
    }
    UpdateBarsAndDetails();
    StartAutostartStatusQuery();
    return true;
}

void App::Cleanup() {
    if (vntClient_) {
        vntClient_->Stop();
        vntClient_.reset();
    }
    if (temperatureWatchdogActive_ && window_ != nullptr) {
        KillTimer(window_, kTemperatureWatchdogTimerId);
        temperatureWatchdogActive_ = false;
    }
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
        if (taskbarBar_) {
            taskbarBar_->Refresh(true);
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

        case ui::kTaskbarMenuMessage:
            ShowContextMenu();
            return 0;

        case ui::kFlyoutActionMessage:
            HandleUiAction(static_cast<int>(wParam), static_cast<int>(lParam));
            return 0;

        case ui::kNetworkMetricMessage: {
            const auto* request =
                reinterpret_cast<const ui::NetworkMetricRequest*>(lParam);
            if (request != nullptr) {
                return HandleNetworkMetricRequest(*request);
            }
            return ERROR_INVALID_PARAMETER;
        }

        case ui::kVntProfileMessage: {
            auto* request = reinterpret_cast<ui::VntProfileRequest*>(lParam);
            if (request != nullptr) {
                HandleVntProfileRequest(*request);
                return request->ok ? 1 : 0;
            }
            return 0;
        }

        case kVntStateMessage:
            RefreshVntState();
            return 0;

        case kAutostartQueryDoneMessage:
            if (!autostartKnown_ && autostartState_) {
                std::lock_guard<std::mutex> lock(autostartState_->mutex);
                if (autostartState_->initialQueryDone) {
                    autostartEnabled_ = autostartState_->initialQueryEnabled;
                    autostartKnown_ = true;
                }
            }
            return 0;

        case kAutostartOpDoneMessage: {
            const auto generation = static_cast<std::uint64_t>(wParam);
            const bool ok = (lParam & 1) != 0;
            const bool target = (lParam & 2) != 0;
            if (generation == autostartOpGeneration_) {
                autostartEnabled_ = ok ? target : !target;
                autostartKnown_ = true;
                if (!ok) {
                    MessageBoxW(window_,
                                L"无法修改开机启动设置（可能存在任务归属冲突或权限不足）。",
                                L"WindowsMonitor", MB_OK | MB_ICONWARNING);
                }
            }
            return 0;
        }

        case WM_TIMER:
            if (wParam == kHardwareReadyTimerId) {
                if (CurrentHardwareInfo() != nullptr) {
                    KillTimer(window_, kHardwareReadyTimerId);
                    RefreshFlyout();
                    UpdateBarsAndDetails();
                }
                return 0;
            }
            if (wParam == kTemperatureWatchdogTimerId) {
                TickTemperatureWatchdog();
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
    // Drain every sample queued by the sampler instead of reading only the
    // latest one: if the UI thread was busy for a beat, reading Latest() per
    // notification would skip samples and leave visible breaks in the graphs.
    const std::vector<Snapshot> pending = sampler_->TakePending();
    if (pending.empty()) {
        return;
    }
    const double qpcFrequency = static_cast<double>(PerformanceCounterFrequency());
    for (const Snapshot& snapshot : pending) {
        latest_ = snapshot;
        history_.Append(latest_, qpcFrequency);
    }
    RefreshTemperatureState();
    hasSnapshot_ = true;
    // Theme changes arrive via WM_SETTINGCHANGE and HandleUiAction; do not
    // poll the registry on every sample.
    UpdateTray(false);
    RefreshFlyout();
    UpdateBarsAndDetails();
}

std::wstring App::MakeTooltip() const {
    return BuildTrayTooltip(latest_, paused_, hasSnapshot_, uiSettings_, CurrentHardwareInfo());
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
    flyout_->Show(latest_, paused_, history_, uiSettings_, CurrentHardwareInfo(), &vntSnapshot_,
                  lightPanelTheme_, anchor, anchorValid);
    UpdateBarsAndDetails();
}

void App::ShowContextMenu() {
    HMENU menu = CreatePopupMenu();
    if (menu == nullptr) {
        return;
    }
    AppendMenuW(menu, MF_STRING, kCommandShow, L"打开详情");
    AppendMenuW(menu, MF_STRING, kCommandPause, paused_ ? L"继续刷新" : L"暂停刷新");
    AppendMenuW(menu, MF_STRING | (taskbarBarEnabled_ ? MF_CHECKED : MF_UNCHECKED),
                kCommandTaskbarBar, L"在任务栏显示监控");
    AppendMenuW(menu, MF_STRING | (temperatureEnabled_ ? MF_CHECKED : MF_UNCHECKED),
                kCommandTemperature, L"温度监控");
    if (!IsProcessElevated()) {
        AppendMenuW(menu, MF_STRING, kCommandTemperatureElevated, L"以管理员身份重启温度监控");
    }
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING | (autostartEnabled_ ? MF_CHECKED : MF_UNCHECKED),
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
            const bool target = !autostartEnabled_;
            autostartEnabled_ = target;
            autostartKnown_ = true;
            LaunchAutostartChange(target, ++autostartOpGeneration_);
            break;
        }

        case kCommandExit:
            DestroyWindow(window_);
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
            text += L"\n\n是否查看内嵌的第三方开源许可与字体授权声明？";
            if (MessageBoxW(window_, text.c_str(), L"关于 WindowsMonitor",
                            MB_YESNO | MB_ICONINFORMATION) == IDYES) {
                ShowLicenseDialog(window_);
            }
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

void App::SetTaskbarBarEnabled(bool enabled) {
    taskbarBarEnabled_ = enabled;
    SaveTaskbarBarEnabled(enabled);
    if (enabled) {
        if (!taskbarBar_) {
            taskbarBar_ = std::make_unique<TaskbarBar>(instance_, window_, kTaskbarBarClickMessage,
                                                       ui::kTaskbarMenuMessage);
        }
    } else {
        taskbarBar_.reset();
    }
    UpdateBarsAndDetails();
}

void App::UpdateBarsAndDetails() {
    const bool flyoutVisible = flyout_ && flyout_->IsVisible();
    const bool taskbarVisible = taskbarBarEnabled_;

    if (taskbarBarEnabled_) {
        if (!taskbarBar_) {
            taskbarBar_ = std::make_unique<TaskbarBar>(instance_, window_, kTaskbarBarClickMessage,
                                                       ui::kTaskbarMenuMessage);
        }
        taskbarBar_->Update(latest_, paused_, history_, uiSettings_, CurrentHardwareInfo(),
                            lightTaskbarTheme_);
    } else if (taskbarBar_) {
        taskbarBar_->Hide();
    }

    if (sampler_) {
        const SamplingPlan plan =
            BuildSamplingPlan(flyoutVisible, taskbarVisible, uiSettings_.taskbarMode);
        sampler_->SetDetailsActive(plan.detailsActive);
        sampler_->SetPerCoreActive(plan.perCoreActive);
        sampler_->SetNetworkActive(plan.networkActive);
        sampler_->SetNetworkMetadataActive(plan.networkMetadataActive);
    }
}

void App::ResetTemperatureRetryState() {
    temperatureRetryAttempts_ = 0;
    temperatureStableSeconds_ = 0;
    temperatureNextRetryTickMs_ = 0;
}

void App::EnsureTemperatureWatchdog() {
    if (!temperatureWatchdogActive_ && window_ != nullptr) {
        if (SetTimer(window_, kTemperatureWatchdogTimerId, 1000, nullptr) != 0) {
            temperatureWatchdogActive_ = true;
        }
    }
}

void App::TickTemperatureWatchdog() {
    if (!temperatureEnabled_ || !temperature_) {
        if (temperatureWatchdogActive_ && window_ != nullptr) {
            KillTimer(window_, kTemperatureWatchdogTimerId);
        }
        temperatureWatchdogActive_ = false;
        return;
    }

    if (temperature_->IsRunning()) {
        const TemperatureState state = temperature_->Latest();
        if (state.connected) {
            if (++temperatureStableSeconds_ >= 30) {
                temperatureRetryAttempts_ = 0;
            }
        } else {
            temperatureStableSeconds_ = 0;
        }
        temperatureNextRetryTickMs_ = 0;
        return;
    }

    temperatureStableSeconds_ = 0;
    const ULONGLONG now = GetTickCount64();
    if (temperatureNextRetryTickMs_ == 0) {
        if (temperatureRetryAttempts_ >= 3) {
            RefreshTemperatureState();
            UpdateTray(false);
            RefreshFlyout();
            if (temperatureWatchdogActive_ && window_ != nullptr) {
                KillTimer(window_, kTemperatureWatchdogTimerId);
                temperatureWatchdogActive_ = false;
            }
            return;
        }
        temperatureNextRetryTickMs_ = now + 5000;
        return;
    }

    if (now >= temperatureNextRetryTickMs_) {
        temperatureNextRetryTickMs_ = 0;
        ++temperatureRetryAttempts_;
        temperature_->Start(temperatureLastElevate_);
        RefreshTemperatureState();
        UpdateTray(false);
        RefreshFlyout();
    }
}

void App::SetTemperatureEnabled(bool enabled) {
    temperatureEnabled_ = enabled;
    SaveTemperatureEnabled(enabled);
    ResetTemperatureRetryState();
    if (enabled) {
        if (!temperature_) {
            temperature_ = std::make_unique<TemperatureClient>();
        }
        temperatureLastElevate_ = false;
        if (!temperature_->IsRunning()) {
            temperature_->Start(false);
        }
        EnsureTemperatureWatchdog();
    } else {
        if (temperature_) {
            temperature_->Stop();
        }
        if (temperatureWatchdogActive_ && window_ != nullptr) {
            KillTimer(window_, kTemperatureWatchdogTimerId);
            temperatureWatchdogActive_ = false;
        }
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
    ResetTemperatureRetryState();
    temperatureLastElevate_ = elevate;
    temperature_->Stop();
    temperature_->Start(elevate);
    EnsureTemperatureWatchdog();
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
        if (temperatureRetryAttempts_ >= 3 && !temperature_->IsRunning()) {
            latest_.temperatureStatus +=
                L"（已停止自动重连，可手动重开温度监控）";
        }
    } else if (temperatureEnabled_) {
        latest_.temperatureStatus = L"温度辅助进程未启动";
    }
}

void App::RefreshFlyout() {
    if (flyout_ && flyout_->IsVisible()) {
        flyout_->Update(latest_, paused_, history_, uiSettings_, CurrentHardwareInfo(),
                        &vntSnapshot_, lightPanelTheme_);
    }
}

void App::RefreshVntState() {
    if (!vntClient_) {
        return;
    }
    vntSnapshot_ = BuildVntSnapshot(vntProfiles_, vntClient_->Latest());
    RefreshFlyout();
}

std::wstring App::NextVntProfileId() const {
    for (;;) {
        const std::wstring candidate = vnt::NewVntProfileId();
        bool exists = false;
        for (const VntProfile& profile : vntProfiles_) {
            if (profile.id == candidate) {
                exists = true;
                break;
            }
        }
        if (!exists) {
            return candidate;
        }
    }
}

void App::HandleVntProfileRequest(ui::VntProfileRequest& request) {
    VntProfile profile = request.profile;
    if (profile.id.empty()) {
        profile.id = NextVntProfileId();
    }
    const VntProfileValidation validation = ValidateVntProfile(profile);
    if (!validation.ok) {
        request.ok = false;
        request.error = validation.error;
        return;
    }
    std::vector<VntProfile> updated = vntProfiles_;
    bool replaced = false;
    for (VntProfile& existing : updated) {
        if (existing.id == profile.id) {
            existing = profile;
            replaced = true;
            break;
        }
    }
    if (!replaced) {
        updated.push_back(profile);
    }
    std::wstring saveError;
    if (!vnt::SaveVntProfiles(updated, &saveError)) {
        request.ok = false;
        request.error = saveError.empty() ? L"无法保存组网配置" : saveError;
        return;
    }
    vntProfiles_ = std::move(updated);
    request.ok = true;
    request.error.clear();
    if (vntClient_) {
        vntClient_->SetProfiles(vntProfiles_);
    }
    RefreshVntState();
}

void App::HandleVntConnect(int index, bool restart) {
    if (!vntClient_ || index < 0 || static_cast<std::size_t>(index) >= vntProfiles_.size()) {
        return;
    }
    const VntProfile profile = vntProfiles_[static_cast<std::size_t>(index)];
    if (restart) {
        vntClient_->RequestRestart(profile);
    } else {
        vntClient_->RequestStart(profile);
    }
    RefreshVntState();
}

void App::HandleVntDisconnect(int index) {
    if (!vntClient_ || index < 0 || static_cast<std::size_t>(index) >= vntProfiles_.size()) {
        return;
    }
    vntClient_->RequestStop(vntProfiles_[static_cast<std::size_t>(index)].id);
    RefreshVntState();
}

void App::HandleVntDelete(int index) {
    if (!vntClient_ || index < 0 || static_cast<std::size_t>(index) >= vntProfiles_.size()) {
        return;
    }
    const VntProfile& profile = vntProfiles_[static_cast<std::size_t>(index)];
    const std::wstring prompt =
        L"删除组网配置「" + (profile.name.empty() ? profile.id : profile.name) + L"」？";
    if (MessageBoxW(window_, prompt.c_str(), L"WindowsMonitor",
                    MB_YESNO | MB_ICONQUESTION) != IDYES) {
        return;
    }
    const std::wstring id = profile.id;
    std::vector<VntProfile> updated;
    for (const VntProfile& existing : vntProfiles_) {
        if (existing.id != id) {
            updated.push_back(existing);
        }
    }
    std::wstring saveError;
    if (!vnt::SaveVntProfiles(updated, &saveError)) {
        MessageBoxW(window_,
                    saveError.empty() ? L"无法保存组网配置" : saveError.c_str(),
                    L"WindowsMonitor", MB_OK | MB_ICONWARNING);
        return;
    }
    vntProfiles_ = std::move(updated);
    vntClient_->RequestDelete(id);
    RefreshVntState();
}

const HardwareInfo* App::CurrentHardwareInfo() const {
    if (hardwareInfo_) {
        if (auto current = hardwareInfo_->TryGet()) {
            hardwareSnapshot_ = std::move(current);
        }
    }
    return hardwareSnapshot_.get();
}

void App::StartAutostartStatusQuery() {
    if (!autostartState_) {
        return;
    }
    const HWND window = window_;
    try {
        std::thread worker([state = autostartState_, window]() mutable {
            try {
                const bool enabled = IsAutostartEnabled();
                {
                    std::lock_guard<std::mutex> lock(state->mutex);
                    state->initialQueryEnabled = enabled;
                    state->initialQueryDone = true;
                }
                if (window != nullptr && IsWindow(window)) {
                    PostMessageW(window, kAutostartQueryDoneMessage, 0, 0);
                }
            } catch (...) {
                // Leave initial query unpublished on allocation/COM failure.
            }
        });
        worker.detach();
    } catch (...) {
        // Autostart cache stays unknown until the user opens/toggles the menu.
    }
}

void App::LaunchAutostartChange(bool target, std::uint64_t generation) {
    if (!autostartState_) {
        autostartState_ = std::make_shared<AutostartCacheState>();
    }
    autostartState_->latestRequested.store(generation, std::memory_order_release);
    const HWND window = window_;
    try {
        std::thread worker([state = autostartState_, target, generation, window]() mutable {
            try {
                std::lock_guard<std::mutex> serial(state->opMutex);
                if (generation != state->latestRequested.load(std::memory_order_acquire)) {
                    return;  // Superseded by a newer toggle before running.
                }
                const bool ok = SetAutostartEnabled(target);
                if (ok) {
                    std::lock_guard<std::mutex> lock(state->mutex);
                    state->enabled = target;
                    state->known = true;
                }
                if (window != nullptr && IsWindow(window)) {
                    PostMessageW(window, kAutostartOpDoneMessage,
                                 static_cast<WPARAM>(generation),
                                 static_cast<LPARAM>((ok ? 1 : 0) | (target ? 2 : 0)));
                }
            } catch (...) {
                if (window != nullptr && IsWindow(window)) {
                    PostMessageW(window, kAutostartOpDoneMessage,
                                 static_cast<WPARAM>(generation),
                                 static_cast<LPARAM>(target ? 2 : 0));
                }
            }
        });
        worker.detach();
    } catch (...) {
        autostartEnabled_ = !target;
        MessageBoxW(window_, L"无法启动后台任务以修改开机启动设置。", L"WindowsMonitor",
                    MB_OK | MB_ICONWARNING);
    }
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
    const ui::Action requested = static_cast<ui::Action>(action);
    if (requested == ui::Action::TogglePause) {
        SetPaused(!paused_);
        return;
    }
    if (requested == ui::Action::FlyoutHidden) {
        UpdateBarsAndDetails();
        return;
    }
    switch (requested) {
        case ui::Action::VntConnect:
            HandleVntConnect(value, false);
            return;
        case ui::Action::VntRestart:
            HandleVntConnect(value, true);
            return;
        case ui::Action::VntDisconnect:
            HandleVntDisconnect(value);
            return;
        case ui::Action::VntDelete:
            HandleVntDelete(value);
            return;
        case ui::Action::VntWatch:
            if (vntClient_) {
                vntClient_->SetWatchActive(value != 0);
            }
            return;
        default:
            break;
    }

    const std::optional<UiSettingField> field = ui::SettingFieldForAction(requested);
    if (!field || !TryApplyUiSetting(uiSettings_, *field, value)) {
        return;
    }
    SaveUiSettings(uiSettings_);

    switch (*field) {
        case UiSettingField::ThemePreference:
            RefreshThemeFromSystem(true);
            break;
        case UiSettingField::TaskbarMode:
        case UiSettingField::TaskbarGpu:
            RefreshFlyout();
            UpdateBarsAndDetails();
            break;
        case UiSettingField::SamplingInterval:
            if (sampler_) {
                sampler_->SetIntervalMs(uiSettings_.intervalMs);
            }
            RefreshFlyout();
            UpdateBarsAndDetails();
            break;
        case UiSettingField::HistoryWindow:
            RefreshFlyout();
            break;
    }
}

LRESULT App::HandleNetworkMetricRequest(const ui::NetworkMetricRequest& request) {
    const InterfaceMetricChange result =
        ChangeInterfaceMetric(request.luid, request.metric);
    if (!result.ok) {
        return static_cast<LRESULT>(result.error);
    }
    if (sampler_) {
        sampler_->InvalidateNetworkCache();
    }
    for (NetworkInterfaceSample& network : latest_.networks) {
        if (network.luid == request.luid) {
            network.ipv4Metric = result.metrics.ipv4;
            network.ipv6Metric = result.metrics.ipv6;
            break;
        }
    }
    RefreshFlyout();
    return 0;
}

}  // namespace wm
