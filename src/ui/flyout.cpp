#include "ui/flyout.h"

#include "ui/flyout_render.h"
#include "ui/ui_actions.h"
#include "ui/ui_paint.h"
#include "platform/win32_utils.h"

#include <objidl.h>
#include <gdiplus.h>
#include <windowsx.h>

#include <algorithm>
#include <cmath>
#include <string>
#include <utility>
#include <vector>

namespace wm {
Flyout::Flyout(HINSTANCE instance, HWND owner) : instance_(instance), owner_(owner) {}

Flyout::~Flyout() {
    if (window_ != nullptr) {
        DestroyWindow(window_);
        window_ = nullptr;
    }
}

bool Flyout::EnsureCreated() {
    if (window_ != nullptr) {
        return true;
    }
    WNDCLASSEXW windowClass{};
    windowClass.cbSize = sizeof(windowClass);
    windowClass.style = CS_HREDRAW | CS_VREDRAW;
    windowClass.lpfnWndProc = &Flyout::WindowProc;
    windowClass.hInstance = instance_;
    windowClass.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    windowClass.lpszClassName = kClassName;
    if (RegisterClassExW(&windowClass) == 0 && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
        return false;
    }
    window_ = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_TOPMOST, kClassName, L"WindowsMonitor",
                              WS_POPUP, 0, 0, 1, 1, nullptr, nullptr, instance_, this);
    if (window_ == nullptr) {
        return false;
    }
    dpi_ = GetWindowDpi(window_);
    return true;
}

bool Flyout::IsVisible() const {
    return window_ != nullptr && IsWindowVisible(window_) != FALSE;
}

double Flyout::GapThresholdSeconds() const {
    const double interval = static_cast<double>(std::max(250, settings_.intervalMs)) / 1000.0;
    return std::max(1.75, interval * 1.75);
}

int Flyout::ComputeLogicalHeight() const {
    if (page_ == FlyoutPage::Main) {
        const float height = kHeaderHeight + kPrimaryHeight + 10.0f +
                             static_cast<float>(gpuRowSlots_) * kGpuRowHeight + 10.0f +
                             kNetworkHeight + kFooterHeight;
        return static_cast<int>(std::lround(height));
    }
    return 608;
}

void Flyout::ApplyLayout(bool reposition) {
    if (window_ == nullptr) {
        return;
    }
    const int logicalHeight = ComputeLogicalHeight();
    const int width = ScaleForDpi(static_cast<int>(kLogicalWidth), dpi_);
    const int height = ScaleForDpi(logicalHeight, dpi_);
    RECT current{};
    GetWindowRect(window_, &current);
    if (current.right - current.left == width && current.bottom - current.top == height) {
        return;
    }
    ResetHover();
    SetWindowPos(window_, nullptr, 0, 0, width, height,
                 SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    UpdateRegion();
    if (reposition && IsWindowVisible(window_) != FALSE) {
        PositionForAnchor(anchor_, anchorValid_);
    }
}

void Flyout::Show(const Snapshot& snapshot, bool paused, const SampleHistory& history,
                  const UiSettings& settings, const HardwareInfo* hardware, bool lightTheme,
                  const RECT& anchor, bool anchorValid, bool openSettings) {
    if (!EnsureCreated()) {
        return;
    }
    snapshot_ = snapshot;
    paused_ = paused;
    history_ = &history;
    settings_ = settings;
    hardware_ = hardware;
    lightTheme_ = lightTheme;
    anchor_ = anchor;
    anchorValid_ = anchorValid;
    page_ = openSettings ? FlyoutPage::Settings : FlyoutPage::Main;
    backStack_.clear();
    if (openSettings) {
        backStack_.push_back(FlyoutPage::Main);
    }
    detailGpu_ = 0;
    networkScroll_ = 0.0f;
    gpuRowSlots_ = std::max<std::size_t>(1, snapshot.gpus.size());
    ResetHover();

    dpi_ = GetWindowDpi(window_);
    ApplyLayout(false);
    PositionForAnchor(anchor_, anchorValid_);
    const UINT actualDpi = GetWindowDpi(window_);
    if (actualDpi != dpi_) {
        dpi_ = actualDpi;
        ApplyLayout(false);
        PositionForAnchor(anchor_, anchorValid_);
    }
    ShowWindow(window_, SW_SHOWNORMAL);
    SetForegroundWindow(window_);
    InvalidateRect(window_, nullptr, FALSE);
    UpdateWindow(window_);
}

void Flyout::Hide() {
    ResetHover();
    trackingMouse_ = false;
    if (window_ != nullptr && IsWindowVisible(window_) != FALSE) {
        ShowWindow(window_, SW_HIDE);
        PostAction(static_cast<int>(ui::Action::FlyoutHidden), 0);
    }
}

void Flyout::Update(const Snapshot& snapshot, bool paused, const SampleHistory& history,
                    const UiSettings& settings, const HardwareInfo* hardware, bool lightTheme) {
    snapshot_ = snapshot;
    paused_ = paused;
    history_ = &history;
    settings_ = settings;
    hardware_ = hardware;
    lightTheme_ = lightTheme;
    if (!snapshot.gpus.empty()) {
        gpuRowSlots_ = snapshot.gpus.size();
    } else if (snapshot.detailsSampled) {
        gpuRowSlots_ = 1;
    }
    ClampNetworkScroll();
    if (window_ != nullptr) {
        const bool visible = IsWindowVisible(window_) != FALSE;
        ApplyLayout(visible);
        if (visible) {
            InvalidateRect(window_, nullptr, FALSE);
        }
    }
}

void Flyout::PostAction(int action, int value) {
    if (owner_ != nullptr) {
        PostMessageW(owner_, ui::kFlyoutActionMessage, static_cast<WPARAM>(action),
                     static_cast<LPARAM>(value));
    }
}

void Flyout::ResetHover() {
    const bool hadHover = hoverCommand_ != 0;
    hoverCommand_ = 0;
    hoverValue_ = 0;
    if (hadHover && window_ != nullptr) {
        InvalidateRect(window_, nullptr, FALSE);
    }
}

int Flyout::HitTestLogical(float lx, float ly) const {
    for (std::size_t i = 0; i < hitTargets_.size(); ++i) {
        const FlyoutHitTarget& hit = hitTargets_[i];
        if (lx >= hit.left && lx < hit.right && ly >= hit.top && ly < hit.bottom) {
            return static_cast<int>(i);
        }
    }
    return -1;
}

void Flyout::HandleMouseMove(int x, int y) {
    if (window_ == nullptr) {
        return;
    }
    if (!trackingMouse_) {
        TRACKMOUSEEVENT event{};
        event.cbSize = sizeof(event);
        event.dwFlags = TME_LEAVE;
        event.hwndTrack = window_;
        if (TrackMouseEvent(&event) != FALSE) {
            trackingMouse_ = true;
        }
    }
    const float scale = static_cast<float>(dpi_) / 96.0f;
    const int index = HitTestLogical(static_cast<float>(x) / scale, static_cast<float>(y) / scale);
    int command = 0;
    int value = 0;
    if (index >= 0) {
        command = hitTargets_[static_cast<std::size_t>(index)].command;
        value = hitTargets_[static_cast<std::size_t>(index)].value;
    }
    if (command != hoverCommand_ || value != hoverValue_) {
        hoverCommand_ = command;
        hoverValue_ = value;
        InvalidateRect(window_, nullptr, FALSE);
    }
}

void Flyout::HandleMouseLeave() {
    trackingMouse_ = false;
    ResetHover();
}

void Flyout::Navigate(FlyoutPage page, int gpuIndex) {
    if (page == FlyoutPage::Main) {
        GoBack();
        return;
    }
    if (page == FlyoutPage::Gpu && gpuIndex >= 0) {
        detailGpu_ = gpuIndex;
    }
    if (page != page_) {
        backStack_.push_back(page_);
        page_ = page;
        networkScroll_ = 0.0f;
    }
    ResetHover();
    const bool visible = IsWindowVisible(window_) != FALSE;
    ApplyLayout(visible);
    InvalidateRect(window_, nullptr, FALSE);
    if (visible) {
        UpdateWindow(window_);
    }
}

void Flyout::GoBack() {
    if (page_ == FlyoutPage::Main) {
        Hide();
        return;
    }
    if (!backStack_.empty()) {
        page_ = backStack_.back();
        backStack_.pop_back();
    } else {
        page_ = FlyoutPage::Main;
    }
    networkScroll_ = 0.0f;
    ResetHover();
    const bool visible = IsWindowVisible(window_) != FALSE;
    ApplyLayout(visible);
    InvalidateRect(window_, nullptr, FALSE);
    if (visible) {
        UpdateWindow(window_);
    }
}

float Flyout::NetworkMaxScroll() const {
    if (page_ != FlyoutPage::Network) {
        return 0.0f;
    }
    return NetworkMaximumScroll(snapshot_);
}

void Flyout::ClampNetworkScroll() {
    if (page_ != FlyoutPage::Network) {
        networkScroll_ = 0.0f;
        return;
    }
    networkScroll_ = std::clamp(networkScroll_, 0.0f, NetworkMaxScroll());
}

void Flyout::ScrollNetwork(float delta) {
    if (page_ != FlyoutPage::Network) {
        return;
    }
    const float next = std::clamp(networkScroll_ + delta, 0.0f, NetworkMaxScroll());
    if (next == networkScroll_) {
        return;
    }
    networkScroll_ = next;
    if (window_ != nullptr) {
        InvalidateRect(window_, nullptr, FALSE);
    }
}

void Flyout::HandleClick(int x, int y) {
    const float scale = static_cast<float>(dpi_) / 96.0f;
    const int index = HitTestLogical(static_cast<float>(x) / scale, static_cast<float>(y) / scale);
    if (index < 0) {
        return;
    }
    const FlyoutHitTarget hit = hitTargets_[static_cast<std::size_t>(index)];
    switch (hit.command) {
        case kHitCpu:
            Navigate(FlyoutPage::Cpu);
            break;
        case kHitMemory:
            Navigate(FlyoutPage::Memory);
            break;
        case kHitGpu:
            Navigate(FlyoutPage::Gpu, hit.value);
            break;
        case kHitNetwork:
            Navigate(FlyoutPage::Network);
            break;
        case kHitSelf:
            Navigate(FlyoutPage::Self);
            break;
        case kHitRange:
            PostAction(static_cast<int>(ui::Action::SetHistorySec),
                       settings_.panelHistorySec == 60 ? 30 : 60);
            break;
        case kHitPause:
            PostAction(static_cast<int>(ui::Action::TogglePause));
            break;
        case kHitSettingsToggle:
            if (page_ == FlyoutPage::Settings) {
                GoBack();
            } else {
                Navigate(FlyoutPage::Settings);
            }
            break;
        case kHitBack:
            GoBack();
            break;
        case kHitOptionTheme:
            PostAction(static_cast<int>(ui::Action::SetTheme), hit.value == 1 ? 1 : 2);
            break;
        case kHitOptionTaskbarMode:
            PostAction(static_cast<int>(ui::Action::SetTaskbarMode), hit.value);
            break;
        case kHitOptionTaskbarGpu:
            PostAction(static_cast<int>(ui::Action::SetTaskbarGpu), hit.value);
            break;
        case kHitOptionInterval:
            PostAction(static_cast<int>(ui::Action::SetIntervalMs),
                       hit.value == 1 ? 2000 : 1000);
            break;
        case kHitOptionHistory:
            PostAction(static_cast<int>(ui::Action::SetHistorySec),
                       hit.value == 0 ? 30 : 60);
            break;
        default:
            break;
    }
}

void Flyout::PositionForAnchor(const RECT& anchor, bool anchorValid) {
    if (window_ == nullptr) {
        return;
    }
    RECT windowRect{};
    GetWindowRect(window_, &windowRect);
    const int width = windowRect.right - windowRect.left;
    const int height = windowRect.bottom - windowRect.top;

    POINT reference{};
    if (anchorValid) {
        reference.x = anchor.left + (anchor.right - anchor.left) / 2;
        reference.y = anchor.top + (anchor.bottom - anchor.top) / 2;
    } else {
        reference.x = anchor.left;
        reference.y = anchor.top;
    }
    const HMONITOR monitor = MonitorFromPoint(reference, MONITOR_DEFAULTTONEAREST);
    MONITORINFO monitorInfo{};
    monitorInfo.cbSize = sizeof(monitorInfo);
    if (!GetMonitorInfoW(monitor, &monitorInfo)) {
        return;
    }
    const RECT& work = monitorInfo.rcWork;

    int x = 0;
    int y = 0;
    if (anchorValid) {
        x = anchor.right - width + ScaleForDpi(8, dpi_);
        y = anchor.top - height - ScaleForDpi(8, dpi_);
        if (y < work.top) {
            y = anchor.bottom + ScaleForDpi(8, dpi_);
        }
    } else {
        x = anchor.left - width + ScaleForDpi(16, dpi_);
        y = anchor.top - height - ScaleForDpi(16, dpi_);
        if (y < work.top) {
            y = anchor.top + ScaleForDpi(16, dpi_);
        }
    }
    const int maxX = std::max<int>(work.left, work.right - width);
    const int maxY = std::max<int>(work.top, work.bottom - height);
    x = std::clamp(x, static_cast<int>(work.left), maxX);
    y = std::clamp(y, static_cast<int>(work.top), maxY);
    SetWindowPos(window_, HWND_TOPMOST, x, y, 0, 0,
                 SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
}

void Flyout::UpdateRegion() {
    if (window_ == nullptr) {
        return;
    }
    RECT rect{};
    GetWindowRect(window_, &rect);
    const int width = rect.right - rect.left;
    const int height = rect.bottom - rect.top;
    if (width <= 0 || height <= 0) {
        return;
    }
    const int corner = ScaleForDpi(static_cast<int>(kWindowRadius * 2.0f), dpi_);
    HRGN region = CreateRoundRectRgn(0, 0, width + 1, height + 1, corner, corner);
    if (region != nullptr) {
        if (!SetWindowRgn(window_, region, TRUE)) {
            DeleteObject(region);
        }
    }
}

LRESULT CALLBACK Flyout::WindowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    Flyout* flyout = reinterpret_cast<Flyout*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (message == WM_NCCREATE) {
        const auto* create = reinterpret_cast<const CREATESTRUCTW*>(lParam);
        flyout = static_cast<Flyout*>(create->lpCreateParams);
        SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(flyout));
        flyout->window_ = window;
    }
    if (flyout == nullptr) {
        return DefWindowProcW(window, message, wParam, lParam);
    }
    return flyout->HandleMessage(message, wParam, lParam);
}

LRESULT Flyout::HandleMessage(UINT message, WPARAM wParam, LPARAM lParam) {
    switch (message) {
        case WM_ACTIVATE:
            if (LOWORD(wParam) == WA_INACTIVE) {
                Hide();
            }
            return 0;

        case WM_ERASEBKGND:
            return 1;

        case WM_PAINT: {
            PAINTSTRUCT paint{};
            HDC dc = BeginPaint(window_, &paint);
            if (dc != nullptr) {
                Paint(dc);
                EndPaint(window_, &paint);
            }
            return 0;
        }

        case WM_PRINT:
        case WM_PRINTCLIENT: {
            // Allows PrintWindow / accessibility capture tools to render the
            // vector panel even when another topmost window covers it.
            HDC dc = reinterpret_cast<HDC>(wParam);
            if (dc != nullptr) {
                Paint(dc);
                return 0;
            }
            break;
        }

        case WM_SIZE:
            UpdateRegion();
            InvalidateRect(window_, nullptr, FALSE);
            return 0;

        case WM_DPICHANGED:
            dpi_ = HIWORD(wParam);
            ApplyLayout(true);
            InvalidateRect(window_, nullptr, FALSE);
            return 0;

        case WM_MOUSEMOVE:
            HandleMouseMove(GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam));
            return 0;

        case WM_MOUSELEAVE:
            HandleMouseLeave();
            return 0;

        case WM_MOUSEWHEEL: {
            if (page_ == FlyoutPage::Network) {
                const int delta = GET_WHEEL_DELTA_WPARAM(wParam);
                if (delta != 0) {
                    ScrollNetwork(-static_cast<float>(delta) /
                                  static_cast<float>(WHEEL_DELTA) * 96.0f);
                }
                return 0;
            }
            break;
        }

        case WM_LBUTTONUP:
            HandleClick(GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam));
            return 0;

        case WM_SETCURSOR:
            if (LOWORD(lParam) == HTCLIENT && hoverCommand_ != 0) {
                SetCursor(LoadCursorW(nullptr, IDC_HAND));
                return TRUE;
            }
            break;

        case WM_KEYDOWN:
            if (page_ == FlyoutPage::Network) {
                if (wParam == VK_NEXT) {
                    ScrollNetwork(440.0f);
                    return 0;
                }
                if (wParam == VK_PRIOR) {
                    ScrollNetwork(-440.0f);
                    return 0;
                }
                if (wParam == VK_DOWN) {
                    ScrollNetwork(48.0f);
                    return 0;
                }
                if (wParam == VK_UP) {
                    ScrollNetwork(-48.0f);
                    return 0;
                }
                if (wParam == VK_HOME) {
                    ScrollNetwork(-1000000.0f);
                    return 0;
                }
                if (wParam == VK_END) {
                    ScrollNetwork(1000000.0f);
                    return 0;
                }
            }
            if (wParam == VK_ESCAPE) {
                if (page_ == FlyoutPage::Main) {
                    Hide();
                } else {
                    GoBack();
                }
                return 0;
            }
            if (wParam == VK_SPACE) {
                PostAction(static_cast<int>(ui::Action::TogglePause));
                return 0;
            }
            break;

        case WM_CLOSE:
            Hide();
            return 0;

        case WM_DESTROY:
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

void Flyout::Paint(HDC dc) {
    RECT client{};
    GetClientRect(window_, &client);
    const int pixelWidth = client.right - client.left;
    const int pixelHeight = client.bottom - client.top;
    if (pixelWidth <= 0 || pixelHeight <= 0) {
        return;
    }

    // Compose shapes and ClearType text off-screen, then present once. Drawing
    // ClearType straight onto the window after the GDI+ image produced two
    // separate surface updates per paint and was visible as a ~1 Hz flash.
    HDC backDc = CreateCompatibleDC(dc);
    HBITMAP backBitmap =
        backDc != nullptr ? CreateCompatibleBitmap(dc, pixelWidth, pixelHeight) : nullptr;
    HGDIOBJ previousBackBitmap = nullptr;
    if (backBitmap != nullptr) {
        previousBackBitmap = SelectObject(backDc, backBitmap);
    } else {
        if (backDc != nullptr) {
            DeleteDC(backDc);
            backDc = nullptr;
        }
    }
    HDC textDc = backDc != nullptr ? backDc : dc;

    Gdiplus::Bitmap bitmap(pixelWidth, pixelHeight, PixelFormat32bppPARGB);
    Gdiplus::Graphics graphics(&bitmap);
    graphics.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
    graphics.SetTextRenderingHint(Gdiplus::TextRenderingHintAntiAliasGridFit);
    graphics.SetPageUnit(Gdiplus::UnitPixel);
    const float scale = static_cast<float>(dpi_) / 96.0f;
    graphics.ScaleTransform(scale, scale);

    // The opaque flyout draws all text with native GDI ClearType. GDI+ text
    // aliasing looked thin and fuzzy at non-integer DPI scales. Text operations
    // are collected while shapes render, then flushed into the same off-screen
    // buffer before a single BitBlt to the window.
    paint::BeginGdiTextPass(textDc, scale);

    if (page_ == FlyoutPage::Network) {
        networkScroll_ = std::clamp(networkScroll_, 0.0f, NetworkMaximumScroll(snapshot_));
    }
    static const SampleHistory kEmptyHistory;
    const FlyoutRenderInput input{graphics,
                                  pixelWidth,
                                  pixelHeight,
                                  scale,
                                  snapshot_,
                                  history_ != nullptr ? *history_ : kEmptyHistory,
                                  settings_,
                                  hardware_,
                                  page_,
                                  detailGpu_,
                                  gpuRowSlots_,
                                  paused_,
                                  lightTheme_,
                                  GapThresholdSeconds(),
                                  networkScroll_,
                                  hoverCommand_,
                                  hoverValue_};
    RenderFlyout(input, hitTargets_);


    if (backBitmap != nullptr) {
        {
            Gdiplus::Graphics target(backDc);
            target.DrawImage(&bitmap, 0, 0);
            target.Flush();
        }
        paint::FlushGdiTextPass();
        BitBlt(dc, 0, 0, pixelWidth, pixelHeight, backDc, 0, 0, SRCCOPY);
        SelectObject(backDc, previousBackBitmap);
        DeleteObject(backBitmap);
        DeleteDC(backDc);
    } else {
        // Allocation fallback: still functional, but may expose the intermediate
        // frame. The desktop normally has enough GDI bitmap memory for one panel.
        {
            Gdiplus::Graphics target(dc);
            target.DrawImage(&bitmap, 0, 0);
            target.Flush();
        }
        paint::FlushGdiTextPass();
    }
}

}  // namespace wm
