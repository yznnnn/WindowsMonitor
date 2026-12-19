#include "app/mini_bar.h"

#include "app/settings.h"
#include "app/win32_utils.h"

#include <objidl.h>
#include <gdiplus.h>
#include <strsafe.h>

#include <algorithm>
#include <cmath>
#include <string>

namespace wm {
namespace {

constexpr int kLogicalWidth = 300;
constexpr int kLogicalHeight = 32;
constexpr int kLogicalMargin = 8;
constexpr int kLogicalSnapDistance = 24;
constexpr int kDragThreshold = 3;

Gdiplus::Color Rgb(int r, int g, int b, int a = 255) {
    return Gdiplus::Color(static_cast<BYTE>(a), static_cast<BYTE>(r), static_cast<BYTE>(g),
                          static_cast<BYTE>(b));
}

void AddRoundedRectangle(Gdiplus::GraphicsPath& path, float x, float y, float width,
                         float height, float radius) {
    radius = std::min(radius, std::min(width, height) / 2.0f);
    const float diameter = radius * 2.0f;
    if (diameter <= 0.01f) {
        path.AddRectangle(Gdiplus::RectF(x, y, width, height));
        return;
    }
    path.AddArc(x, y, diameter, diameter, 180.0f, 90.0f);
    path.AddArc(x + width - diameter, y, diameter, diameter, 270.0f, 90.0f);
    path.AddArc(x + width - diameter, y + height - diameter, diameter, diameter, 0.0f, 90.0f);
    path.AddArc(x, y + height - diameter, diameter, diameter, 90.0f, 90.0f);
    path.CloseFigure();
}

void DrawLeft(Gdiplus::Graphics& graphics, const std::wstring& text, Gdiplus::Font& font,
              Gdiplus::Brush& brush, float x, float y) {
    graphics.DrawString(text.c_str(), -1, &font, Gdiplus::PointF(x, y), &brush);
}

}  // namespace

MiniBar::MiniBar(HINSTANCE instance, HWND owner, UINT clickMessage, UINT menuMessage)
    : instance_(instance), owner_(owner), clickMessage_(clickMessage), menuMessage_(menuMessage) {}

MiniBar::~MiniBar() {
    if (window_ != nullptr) {
        DestroyWindow(window_);
        window_ = nullptr;
    }
}

bool MiniBar::EnsureCreated() {
    if (window_ != nullptr) {
        return true;
    }

    WNDCLASSEXW windowClass{};
    windowClass.cbSize = sizeof(windowClass);
    windowClass.style = CS_HREDRAW | CS_VREDRAW;
    windowClass.lpfnWndProc = &MiniBar::WindowProc;
    windowClass.hInstance = instance_;
    windowClass.hCursor = LoadCursorW(nullptr, IDC_HAND);
    windowClass.lpszClassName = kClassName;
    if (RegisterClassExW(&windowClass) == 0 && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
        return false;
    }

    window_ = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_TOPMOST | WS_EX_NOACTIVATE, kClassName,
                              L"WindowsMonitor MiniBar", WS_POPUP, 0, 0, 1, 1, nullptr, nullptr,
                              instance_, this);
    if (window_ == nullptr) {
        return false;
    }
    dpi_ = GetWindowDpi(window_);
    return true;
}

bool MiniBar::IsVisible() const {
    return window_ != nullptr && IsWindowVisible(window_) != FALSE;
}

void MiniBar::Show(const Snapshot& snapshot, bool paused) {
    if (!EnsureCreated()) {
        return;
    }
    snapshot_ = snapshot;
    paused_ = paused;

    dpi_ = GetWindowDpi(window_);
    ApplyDpi();
    if (!positionInitialized_) {
        PositionFromSettingsOrDefault();
    } else {
        SetWindowPos(window_, HWND_TOPMOST, 0, 0, 0, 0,
                     SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    }

    ShowWindow(window_, SW_SHOWNOACTIVATE);
    SetWindowPos(window_, HWND_TOPMOST, 0, 0, 0, 0,
                 SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
    InvalidateRect(window_, nullptr, FALSE);
}

void MiniBar::Update(const Snapshot& snapshot, bool paused) {
    snapshot_ = snapshot;
    paused_ = paused;
    if (window_ != nullptr && IsWindowVisible(window_)) {
        InvalidateRect(window_, nullptr, FALSE);
    }
}

void MiniBar::Hide() {
    if (dragging_) {
        dragging_ = false;
        dragMoved_ = false;
        if (window_ != nullptr && GetCapture() == window_) {
            ReleaseCapture();
        }
    }
    if (window_ != nullptr && IsWindowVisible(window_)) {
        ShowWindow(window_, SW_HIDE);
    }
}

void MiniBar::ApplyDpi() {
    if (window_ == nullptr) {
        return;
    }
    const int width = ScaleForDpi(kLogicalWidth, dpi_);
    const int height = ScaleForDpi(kLogicalHeight, dpi_);
    SetWindowPos(window_, nullptr, 0, 0, width, height,
                 SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    UpdateRegion();
}

void MiniBar::PositionFromSettingsOrDefault() {
    RECT rect{};
    GetWindowRect(window_, &rect);
    const int width = rect.right - rect.left;
    const int height = rect.bottom - rect.top;
    const MiniBarSettings settings = LoadMiniBarSettings();

    int x = 0;
    int y = 0;
    if (settings.hasPosition) {
        x = settings.x;
        y = settings.y;
    } else {
        MONITORINFO monitorInfo{};
        monitorInfo.cbSize = sizeof(monitorInfo);
        const HMONITOR primary = MonitorFromPoint(POINT{0, 0}, MONITOR_DEFAULTTOPRIMARY);
        if (GetMonitorInfoW(primary, &monitorInfo)) {
            x = monitorInfo.rcWork.right - width - ScaleForDpi(24, dpi_);
            y = monitorInfo.rcWork.top + ScaleForDpi(12, dpi_);
        }
    }

    const POINT center{x + width / 2, y + height / 2};
    const HMONITOR monitor = MonitorFromPoint(center, MONITOR_DEFAULTTONEAREST);
    MONITORINFO monitorInfo{};
    monitorInfo.cbSize = sizeof(monitorInfo);
    if (GetMonitorInfoW(monitor, &monitorInfo)) {
        const RECT& work = monitorInfo.rcWork;
        const int margin = ScaleForDpi(kLogicalMargin, dpi_);
        const int maxX = std::max(static_cast<int>(work.left) + margin,
                                  static_cast<int>(work.right) - width - margin);
        const int maxY = std::max(static_cast<int>(work.top) + margin,
                                  static_cast<int>(work.bottom) - height - margin);
        x = std::clamp(x, static_cast<int>(work.left) + margin, maxX);
        y = std::clamp(y, static_cast<int>(work.top) + margin, maxY);
    }

    SetWindowPos(window_, HWND_TOPMOST, x, y, 0, 0, SWP_NOSIZE | SWP_NOACTIVATE);
    positionInitialized_ = true;
}

void MiniBar::SnapToWorkArea() {
    RECT rect{};
    GetWindowRect(window_, &rect);
    const int width = rect.right - rect.left;
    const int height = rect.bottom - rect.top;
    const HMONITOR monitor = MonitorFromRect(&rect, MONITOR_DEFAULTTONEAREST);
    MONITORINFO monitorInfo{};
    monitorInfo.cbSize = sizeof(monitorInfo);
    if (!GetMonitorInfoW(monitor, &monitorInfo)) {
        return;
    }

    const RECT& work = monitorInfo.rcWork;
    const int snap = ScaleForDpi(kLogicalSnapDistance, dpi_);
    const int margin = ScaleForDpi(kLogicalMargin, dpi_);
    int x = rect.left;
    int y = rect.top;
    if (x - work.left < snap) {
        x = work.left + margin;
    } else if (work.right - (x + width) < snap) {
        x = work.right - width - margin;
    }
    if (y - work.top < snap) {
        y = work.top + margin;
    } else if (work.bottom - (y + height) < snap) {
        y = work.bottom - height - margin;
    }

    const int maxX = std::max(static_cast<int>(work.left) + margin,
                              static_cast<int>(work.right) - width - margin);
    const int maxY = std::max(static_cast<int>(work.top) + margin,
                              static_cast<int>(work.bottom) - height - margin);
    x = std::clamp(x, static_cast<int>(work.left) + margin, maxX);
    y = std::clamp(y, static_cast<int>(work.top) + margin, maxY);
    SetWindowPos(window_, HWND_TOPMOST, x, y, 0, 0, SWP_NOSIZE | SWP_NOACTIVATE);
}

void MiniBar::SavePosition() {
    if (window_ == nullptr) {
        return;
    }
    RECT rect{};
    if (GetWindowRect(window_, &rect)) {
        SaveMiniBarPosition(rect.left, rect.top);
    }
}

void MiniBar::UpdateRegion() {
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
    const int radius = ScaleForDpi(9, dpi_);
    HRGN region = CreateRoundRectRgn(0, 0, width + 1, height + 1, radius, radius);
    if (region != nullptr) {
        if (!SetWindowRgn(window_, region, TRUE)) {
            DeleteObject(region);
        }
    }
}

LRESULT CALLBACK MiniBar::WindowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    MiniBar* miniBar = reinterpret_cast<MiniBar*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (message == WM_NCCREATE) {
        const auto* create = reinterpret_cast<const CREATESTRUCTW*>(lParam);
        miniBar = static_cast<MiniBar*>(create->lpCreateParams);
        SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(miniBar));
        miniBar->window_ = window;
    }
    if (miniBar == nullptr) {
        return DefWindowProcW(window, message, wParam, lParam);
    }
    return miniBar->HandleMessage(message, wParam, lParam);
}

LRESULT MiniBar::HandleMessage(UINT message, WPARAM wParam, LPARAM lParam) {
    switch (message) {
        case WM_MOUSEACTIVATE:
            return MA_NOACTIVATE;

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

        case WM_SIZE:
            UpdateRegion();
            InvalidateRect(window_, nullptr, FALSE);
            return 0;

        case WM_DPICHANGED: {
            dpi_ = HIWORD(wParam);
            ApplyDpi();
            if (positionInitialized_) {
                SnapToWorkArea();
            }
            InvalidateRect(window_, nullptr, FALSE);
            return 0;
        }

        case WM_LBUTTONDOWN:
            if (!dragging_) {
                SetCapture(window_);
                dragging_ = true;
                dragMoved_ = false;
                GetCursorPos(&dragStartCursor_);
                GetWindowRect(window_, &dragStartRect_);
            }
            return 0;

        case WM_MOUSEMOVE:
            if (dragging_) {
                POINT cursor{};
                GetCursorPos(&cursor);
                const int dx = cursor.x - dragStartCursor_.x;
                const int dy = cursor.y - dragStartCursor_.y;
                if (!dragMoved_ &&
                    (std::abs(dx) > kDragThreshold || std::abs(dy) > kDragThreshold)) {
                    dragMoved_ = true;
                }
                if (dragMoved_) {
                    SetWindowPos(window_, HWND_TOPMOST, dragStartRect_.left + dx,
                                 dragStartRect_.top + dy, 0, 0,
                                 SWP_NOSIZE | SWP_NOACTIVATE);
                }
            }
            return 0;

        case WM_LBUTTONUP:
            if (dragging_) {
                const bool moved = dragMoved_;
                dragging_ = false;
                if (GetCapture() == window_) {
                    ReleaseCapture();
                }
                if (moved) {
                    dragMoved_ = false;
                    SnapToWorkArea();
                    SavePosition();
                } else {
                    dragMoved_ = false;
                    PostMessageW(owner_, clickMessage_, 0, 0);
                }
            }
            return 0;

        case WM_CAPTURECHANGED:
            dragging_ = false;
            return 0;

        case WM_RBUTTONUP:
            PostMessageW(owner_, menuMessage_, 0, 0);
            return 0;

        case WM_SETCURSOR:
            SetCursor(LoadCursorW(nullptr, IDC_HAND));
            return TRUE;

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

void MiniBar::Paint(HDC dc) {
    RECT client{};
    GetClientRect(window_, &client);
    const int width = client.right - client.left;
    const int height = client.bottom - client.top;
    if (width <= 0 || height <= 0) {
        return;
    }

    Gdiplus::Bitmap bitmap(width, height, PixelFormat32bppPARGB);
    Gdiplus::Graphics graphics(&bitmap);
    graphics.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
    graphics.SetTextRenderingHint(Gdiplus::TextRenderingHintClearTypeGridFit);
    graphics.Clear(Rgb(28, 30, 35));

    const float scale = static_cast<float>(dpi_) / 96.0f;
    auto px = [scale](double value) { return static_cast<float>(value * scale); };

    const Gdiplus::Color mutedColor = Rgb(156, 162, 172);
    const Gdiplus::Color faintColor = Rgb(112, 118, 128);
    const Gdiplus::Color accentCpu = Rgb(75, 200, 120);
    const Gdiplus::Color accentMemory = Rgb(104, 170, 255);
    const Gdiplus::Color accentGpu = Rgb(160, 130, 255);
    const Gdiplus::Color accentPaused = Rgb(245, 180, 60);

    const wchar_t* familyName = L"Microsoft YaHei UI";
    Gdiplus::FontFamily probe(familyName);
    if (probe.GetLastStatus() != Gdiplus::Ok) {
        familyName = L"Segoe UI";
    }
    Gdiplus::FontFamily fontFamily(familyName);
    Gdiplus::Font labelFont(&fontFamily, px(11.5f), Gdiplus::FontStyleRegular,
                            Gdiplus::UnitPixel);
    Gdiplus::Font valueFont(&fontFamily, px(13.5f), Gdiplus::FontStyleBold,
                            Gdiplus::UnitPixel);

    Gdiplus::SolidBrush mutedBrush(mutedColor);
    Gdiplus::SolidBrush faintBrush(faintColor);
    Gdiplus::SolidBrush cpuBrush(accentCpu);
    Gdiplus::SolidBrush memoryBrush(accentMemory);
    Gdiplus::SolidBrush gpuBrush(accentGpu);
    Gdiplus::SolidBrush pausedBrush(accentPaused);

    // Subtle border and column separators.
    Gdiplus::Pen borderPen(Rgb(58, 61, 70), std::max(1.0f, scale));
    Gdiplus::GraphicsPath borderPath;
    AddRoundedRectangle(borderPath, px(0.5), px(0.5), static_cast<float>(width) - px(1.0),
                        static_cast<float>(height) - px(1.0), px(9));
    graphics.DrawPath(&borderPen, &borderPath);
    graphics.DrawLine(&borderPen, px(96), px(8), px(96), px(24));
    graphics.DrawLine(&borderPen, px(192), px(8), px(192), px(24));

    const float textY = px(6.0);
    DrawLeft(graphics, L"CPU", labelFont, mutedBrush, px(12), textY);
    DrawLeft(graphics, L"内存", labelFont, mutedBrush, px(104), textY);
    DrawLeft(graphics, paused_ ? L"状态" : L"GPU", labelFont, mutedBrush, px(200), textY);

    std::wstring cpuText = L"—";
    Gdiplus::Brush* cpuValueBrush = &faintBrush;
    if (snapshot_.cpu.valid) {
        wchar_t buffer[32]{};
        StringCchPrintfW(buffer, _countof(buffer), L"%.1f%%", snapshot_.cpu.percent);
        cpuText = buffer;
        cpuValueBrush = &cpuBrush;
    }
    DrawLeft(graphics, cpuText, valueFont, *cpuValueBrush, px(40), textY);

    std::wstring memoryText = L"—";
    Gdiplus::Brush* memoryValueBrush = &faintBrush;
    if (snapshot_.memory.valid) {
        const double percent = ComputeMemoryUsagePercent(snapshot_.memory.totalBytes,
                                                         snapshot_.memory.availableBytes);
        wchar_t buffer[32]{};
        StringCchPrintfW(buffer, _countof(buffer), L"%.1f%%", percent);
        memoryText = buffer;
        memoryValueBrush = &memoryBrush;
    }
    DrawLeft(graphics, memoryText, valueFont, *memoryValueBrush, px(134), textY);

    if (paused_) {
        DrawLeft(graphics, L"暂停", valueFont, pausedBrush, px(230), textY);
    } else {
        std::wstring gpuText = L"—";
        Gdiplus::Brush* gpuValueBrush = &faintBrush;
        double maxGpu = -1.0;
        for (const GpuAdapterSample& gpu : snapshot_.gpus) {
            if (gpu.utilizationValid && gpu.utilizationPercent > maxGpu) {
                maxGpu = gpu.utilizationPercent;
            }
        }
        if (maxGpu >= 0.0) {
            wchar_t buffer[32]{};
            StringCchPrintfW(buffer, _countof(buffer), L"%.0f%%", maxGpu);
            gpuText = buffer;
            gpuValueBrush = &gpuBrush;
        }
        DrawLeft(graphics, gpuText, valueFont, *gpuValueBrush, px(230), textY);
    }

    Gdiplus::Graphics target(dc);
    target.DrawImage(&bitmap, 0, 0);
}

}  // namespace wm
