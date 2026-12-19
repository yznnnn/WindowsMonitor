#include "app/taskbar_bar.h"

#include "app/win32_utils.h"

#include <objidl.h>
#include <gdiplus.h>
#include <strsafe.h>

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

namespace wm {
namespace {

constexpr int kLogicalWidth = 176;
constexpr int kFallbackTrayLogicalWidth = 88;
constexpr int kVerticalLogicalHeight = 96;
constexpr COLORREF kFallbackColorKey = RGB(255, 0, 255);

bool IsTaskbarClassName(const wchar_t* name) {
    return wcscmp(name, L"Shell_TrayWnd") == 0 ||
           wcscmp(name, L"Shell_SecondaryTrayWnd") == 0;
}

BOOL CALLBACK CollectTaskbarsProc(HWND window, LPARAM lParam) {
    auto* hosts = reinterpret_cast<std::vector<HWND>*>(lParam);
    wchar_t className[64]{};
    if (GetClassNameW(window, className, _countof(className)) > 0 &&
        IsTaskbarClassName(className)) {
        hosts->push_back(window);
    }
    return TRUE;
}

bool IsLightTaskbarTheme() {
    DWORD value = 1;
    DWORD size = sizeof(value);
    const LSTATUS status = RegGetValueW(
        HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
        L"SystemUsesLightTheme", RRF_RT_REG_DWORD, nullptr, &value, &size);
    return status != ERROR_SUCCESS || value != 0;
}

bool SameRect(const RECT& a, const RECT& b) {
    return a.left == b.left && a.top == b.top && a.right == b.right && a.bottom == b.bottom;
}

int RectWidth(const RECT& rect) {
    return static_cast<int>(rect.right - rect.left);
}

int RectHeight(const RECT& rect) {
    return static_cast<int>(rect.bottom - rect.top);
}

Gdiplus::Color Rgb(int r, int g, int b, int a = 255) {
    return Gdiplus::Color(static_cast<BYTE>(a), static_cast<BYTE>(r), static_cast<BYTE>(g),
                          static_cast<BYTE>(b));
}

void MeasureText(Gdiplus::Graphics& graphics, const std::wstring& text, Gdiplus::Font& font,
                 const Gdiplus::StringFormat& format, float& width, float& height) {
    Gdiplus::RectF bounds;
    graphics.MeasureString(text.c_str(), -1, &font, Gdiplus::PointF(0.0f, 0.0f), &format, &bounds);
    width = bounds.Width;
    height = bounds.Height;
}

void DrawText(Gdiplus::Graphics& graphics, const std::wstring& text, Gdiplus::Font& font,
              Gdiplus::Brush& brush, const Gdiplus::StringFormat& format, float x, float y) {
    graphics.DrawString(text.c_str(), -1, &font, Gdiplus::PointF(x, y), &format, &brush);
}

void DrawCentered(Gdiplus::Graphics& graphics, const std::wstring& text, Gdiplus::Font& font,
                  Gdiplus::Brush& brush, const Gdiplus::StringFormat& format, int width,
                  int height) {
    float textWidth = 0.0f;
    float textHeight = 0.0f;
    MeasureText(graphics, text, font, format, textWidth, textHeight);
    DrawText(graphics, text, font, brush, format, (static_cast<float>(width) - textWidth) / 2.0f,
             (static_cast<float>(height) - textHeight) / 2.0f);
}

void DrawContent(Gdiplus::Graphics& graphics, int width, int height, bool horizontal, bool paused,
                 const Snapshot& snapshot, bool alphaBackground) {
    if (alphaBackground) {
        // A nearly transparent fill makes the whole strip hit-testable while
        // leaving the real taskbar background visible.
        graphics.Clear(Rgb(0, 0, 0, 1));
    } else {
        graphics.Clear(Rgb(255, 0, 255));
    }

    const bool light = IsLightTaskbarTheme();
    const Gdiplus::Color textColor =
        light ? Rgb(32, 32, 32) : Rgb(242, 242, 242);
    const Gdiplus::Color pausedColor =
        light ? Rgb(160, 98, 16) : Rgb(250, 194, 86);

    const wchar_t* familyName = L"Microsoft YaHei UI";
    Gdiplus::FontFamily probe(familyName);
    if (probe.GetLastStatus() != Gdiplus::Ok) {
        familyName = L"Segoe UI";
    }
    Gdiplus::FontFamily family(familyName);
    float fontPixels = 0.0f;
    if (horizontal) {
        fontPixels = std::clamp(static_cast<float>(height) * 0.30f, 11.0f, 19.0f);
    } else {
        fontPixels = std::clamp(static_cast<float>(width) * 0.14f, 9.0f, 15.0f);
    }
    Gdiplus::Font font(&family, fontPixels, Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
    Gdiplus::StringFormat format(Gdiplus::StringFormat::GenericTypographic());
    format.SetFormatFlags(format.GetFormatFlags() | Gdiplus::StringFormatFlagsNoWrap);

    Gdiplus::SolidBrush textBrush(textColor);
    Gdiplus::SolidBrush pausedBrush(pausedColor);

    if (paused) {
        DrawCentered(graphics, L"已暂停", font, pausedBrush, format, width, height);
        return;
    }

    const NetworkRateSummary network = AggregateNetworkRates(snapshot.networks);
    std::wstring uploadText = L"↑ ";
    uploadText += network.valid ? FormatByteRate(network.transmitBytesPerSecond) : L"—";
    std::wstring downloadText = L"↓ ";
    downloadText += network.valid ? FormatByteRate(network.receiveBytesPerSecond) : L"—";

    wchar_t buffer[64]{};
    std::wstring cpuText;
    if (snapshot.cpu.valid) {
        StringCchPrintfW(buffer, _countof(buffer), L"CPU: %.0f%%", snapshot.cpu.percent);
        cpuText = buffer;
    } else {
        cpuText = L"CPU: —";
    }

    std::wstring memoryText;
    if (snapshot.memory.valid) {
        const double percent =
            ComputeMemoryUsagePercent(snapshot.memory.totalBytes, snapshot.memory.availableBytes);
        StringCchPrintfW(buffer, _countof(buffer), L"内存: %.0f%%", percent);
        memoryText = buffer;
    } else {
        memoryText = L"内存: —";
    }

    float uploadWidth = 0.0f, uploadHeight = 0.0f;
    float downloadWidth = 0.0f, downloadHeight = 0.0f;
    float cpuWidth = 0.0f, cpuHeight = 0.0f;
    float memoryWidth = 0.0f, memoryHeight = 0.0f;
    MeasureText(graphics, uploadText, font, format, uploadWidth, uploadHeight);
    MeasureText(graphics, downloadText, font, format, downloadWidth, downloadHeight);
    MeasureText(graphics, cpuText, font, format, cpuWidth, cpuHeight);
    MeasureText(graphics, memoryText, font, format, memoryWidth, memoryHeight);

    const float padX = std::max(2.0f, static_cast<float>(width) * 0.025f);
    if (horizontal) {
        const float padY = std::max(1.0f, static_cast<float>(height) * 0.03f);
        const float rowHeight = (static_cast<float>(height) - 2.0f * padY) / 2.0f;
        const float topRow = padY;
        const float bottomRow = padY + rowHeight;
        DrawText(graphics, uploadText, font, textBrush, format, padX,
                 topRow + (rowHeight - uploadHeight) / 2.0f);
        DrawText(graphics, downloadText, font, textBrush, format, padX,
                 bottomRow + (rowHeight - downloadHeight) / 2.0f);
        DrawText(graphics, cpuText, font, textBrush, format,
                 static_cast<float>(width) - padX - cpuWidth,
                 topRow + (rowHeight - cpuHeight) / 2.0f);
        DrawText(graphics, memoryText, font, textBrush, format,
                 static_cast<float>(width) - padX - memoryWidth,
                 bottomRow + (rowHeight - memoryHeight) / 2.0f);
    } else {
        const float padY = std::max(1.0f, static_cast<float>(height) * 0.03f);
        const float rowHeight = (static_cast<float>(height) - 2.0f * padY) / 4.0f;
        const std::wstring rows[] = {uploadText, downloadText, cpuText, memoryText};
        const float widths[] = {uploadWidth, downloadWidth, cpuWidth, memoryWidth};
        const float heights[] = {uploadHeight, downloadHeight, cpuHeight, memoryHeight};
        for (int i = 0; i < 4; ++i) {
            const float x = std::max(padX, (static_cast<float>(width) - widths[i]) / 2.0f);
            const float y = padY + static_cast<float>(i) * rowHeight +
                            (rowHeight - heights[i]) / 2.0f;
            DrawText(graphics, rows[i], font, textBrush, format, x, y);
        }
    }
}

}  // namespace

TaskbarBar::TaskbarBar(HINSTANCE instance, HWND owner, UINT clickMessage, UINT menuMessage)
    : instance_(instance), owner_(owner), clickMessage_(clickMessage), menuMessage_(menuMessage) {}

TaskbarBar::~TaskbarBar() {
    Hide();
}

bool TaskbarBar::EnsureClassRegistered() {
    if (classRegistered_) {
        return true;
    }
    WNDCLASSEXW windowClass{};
    windowClass.cbSize = sizeof(windowClass);
    windowClass.style = CS_HREDRAW | CS_VREDRAW;
    windowClass.lpfnWndProc = &TaskbarBar::WindowProc;
    windowClass.hInstance = instance_;
    windowClass.hCursor = LoadCursorW(nullptr, IDC_HAND);
    windowClass.lpszClassName = kClassName;
    if (RegisterClassExW(&windowClass) == 0 && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
        return false;
    }
    classRegistered_ = true;
    return true;
}

void TaskbarBar::SyncBars() {
    std::vector<HWND> hosts;
    EnumWindows(&CollectTaskbarsProc, reinterpret_cast<LPARAM>(&hosts));

    bars_.erase(
        std::remove_if(bars_.begin(), bars_.end(),
                       [&hosts](Bar& bar) {
                           const bool windowAlive = bar.window != nullptr && IsWindow(bar.window);
                           const bool hostAlive = bar.host != nullptr && IsWindow(bar.host);
                           const bool hostListed =
                               std::find(hosts.begin(), hosts.end(), bar.host) != hosts.end();
                           if (!windowAlive || !hostAlive || !hostListed) {
                               if (windowAlive) {
                                   DestroyWindow(bar.window);
                               }
                               return true;
                           }
                           return false;
                       }),
        bars_.end());

    for (HWND host : hosts) {
        const auto existing = std::find_if(bars_.begin(), bars_.end(),
                                           [host](const Bar& bar) { return bar.host == host; });
        if (existing != bars_.end()) {
            continue;
        }
        // A layered child cannot be created directly under Explorer's taskbar
        // window (CreateWindowExW fails without invoking the window proc).
        // Create it as a hidden top-level layered window, then reparent it.
        HWND window = CreateWindowExW(
            WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_LAYERED, kClassName, L"", WS_POPUP, 0, 0,
            1, 1, nullptr, nullptr, instance_, this);
        if (window == nullptr) {
            continue;
        }
        SetParent(window, host);
        const LONG_PTR style = GetWindowLongPtrW(window, GWL_STYLE);
        SetWindowLongPtrW(window, GWL_STYLE,
                          (style & ~static_cast<LONG_PTR>(WS_POPUP)) |
                              static_cast<LONG_PTR>(WS_CHILD | WS_CLIPSIBLINGS));
        if (GetParent(window) != host) {
            DestroyWindow(window);
            continue;
        }
        Bar bar;
        bar.host = host;
        bar.window = window;
        bars_.push_back(bar);
    }
}

void TaskbarBar::Refresh() {
    if (!EnsureClassRegistered()) {
        return;
    }
    SyncBars();
    for (Bar& bar : bars_) {
        LayoutAndPaint(bar);
    }
}

void TaskbarBar::Update(const Snapshot& snapshot, bool paused) {
    snapshot_ = snapshot;
    paused_ = paused;
    Refresh();
}

void TaskbarBar::Hide() {
    for (Bar& bar : bars_) {
        if (bar.window != nullptr && IsWindow(bar.window)) {
            DestroyWindow(bar.window);
        }
    }
    bars_.clear();
}

bool TaskbarBar::IsVisible() const {
    for (const Bar& bar : bars_) {
        if (bar.window != nullptr && IsWindow(bar.window) && IsWindowVisible(bar.window)) {
            return true;
        }
    }
    return false;
}

TaskbarBar::Bar* TaskbarBar::FindBar(HWND window) {
    for (Bar& bar : bars_) {
        if (bar.window == window) {
            return &bar;
        }
    }
    return nullptr;
}

void TaskbarBar::LayoutAndPaint(Bar& bar) {
    if (bar.host == nullptr || bar.window == nullptr || !IsWindow(bar.host) ||
        !IsWindow(bar.window)) {
        return;
    }

    RECT hostRect{};
    if (!GetWindowRect(bar.host, &hostRect)) {
        return;
    }
    const int hostWidth = RectWidth(hostRect);
    const int hostHeight = RectHeight(hostRect);
    const int hostLeft = static_cast<int>(hostRect.left);
    const int hostTop = static_cast<int>(hostRect.top);
    const int hostRight = static_cast<int>(hostRect.right);
    const int hostBottom = static_cast<int>(hostRect.bottom);
    if (hostWidth <= 0 || hostHeight <= 0) {
        return;
    }

    UINT dpi = GetWindowDpi(bar.host);
    if (dpi == 0) {
        dpi = 96;
    }

    RECT notifyRect{};
    bool hasNotify = false;
    const HWND notify = FindWindowExW(bar.host, nullptr, L"TrayNotifyWnd", nullptr);
    if (notify != nullptr && GetWindowRect(notify, &notifyRect) &&
        RectWidth(notifyRect) > 0 && RectHeight(notifyRect) > 0) {
        hasNotify = true;
    }

    const bool horizontal = hostWidth >= hostHeight;
    const int margin = std::max(1, ScaleForDpi(2, dpi));
    const int gap = std::max(2, ScaleForDpi(4, dpi));
    int windowWidth = 1;
    int windowHeight = 1;
    POINT origin{0, 0};
    ClientToScreen(bar.host, &origin);

    if (horizontal) {
        windowWidth = ScaleForDpi(kLogicalWidth, dpi);
        windowHeight = std::max(1, hostHeight - 2 * margin);

        int xScreen = 0;
        if (hasNotify) {
            xScreen = static_cast<int>(notifyRect.left) - windowWidth - gap;
        } else {
            // Windows 11 secondary taskbars do not expose TrayNotifyWnd. The
            // clock sits at the far right; leave 88 logical pixels for it.
            xScreen = hostRight - ScaleForDpi(kFallbackTrayLogicalWidth, dpi) - windowWidth;
        }
        xScreen = std::max(hostLeft + margin, xScreen);
        const int available = hostRight - margin - xScreen;
        if (available < windowWidth) {
            windowWidth = std::max(1, available);
        }
        const int yScreen = hostTop + (hostHeight - windowHeight) / 2;

        RECT desired{xScreen - origin.x, yScreen - origin.y,
                     xScreen - origin.x + windowWidth, yScreen - origin.y + windowHeight};
        const bool changed = !SameRect(desired, bar.bounds) || bar.dpi != dpi ||
                             bar.horizontal != horizontal;
        bar.bounds = desired;
        bar.dpi = dpi;
        bar.horizontal = true;
        if (changed) {
            SetWindowPos(bar.window, HWND_TOP, desired.left, desired.top, windowWidth,
                         windowHeight, SWP_NOACTIVATE | SWP_SHOWWINDOW);
        } else {
            SetWindowPos(bar.window, HWND_TOP, 0, 0, 0, 0,
                         SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
        }
    } else {
        windowWidth = std::max(1, hostWidth - 2 * margin);
        windowHeight = std::min(std::max(1, hostHeight - 2 * margin),
                                ScaleForDpi(kVerticalLogicalHeight, dpi));
        int bottomScreen = 0;
        if (hasNotify) {
            bottomScreen = static_cast<int>(notifyRect.top) - gap;
        } else {
            bottomScreen = hostBottom - ScaleForDpi(kFallbackTrayLogicalWidth, dpi) - gap;
        }
        int yScreen = bottomScreen - windowHeight;
        yScreen = std::clamp(yScreen, hostTop + margin,
                             std::max(hostTop + margin,
                                      hostBottom - margin - windowHeight));
        const int xScreen = hostLeft + (hostWidth - windowWidth) / 2;
        RECT desired{xScreen - origin.x, yScreen - origin.y,
                     xScreen - origin.x + windowWidth, yScreen - origin.y + windowHeight};
        const bool changed = !SameRect(desired, bar.bounds) || bar.dpi != dpi ||
                             bar.horizontal != horizontal;
        bar.bounds = desired;
        bar.dpi = dpi;
        bar.horizontal = false;
        if (changed) {
            SetWindowPos(bar.window, HWND_TOP, desired.left, desired.top, windowWidth,
                         windowHeight, SWP_NOACTIVATE | SWP_SHOWWINDOW);
        } else {
            SetWindowPos(bar.window, HWND_TOP, 0, 0, 0, 0,
                         SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
        }
    }

    InvalidateRect(bar.window, nullptr, FALSE);
    UpdateWindow(bar.window);
}

LRESULT CALLBACK TaskbarBar::WindowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    TaskbarBar* taskbarBar =
        reinterpret_cast<TaskbarBar*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (message == WM_NCCREATE) {
        const auto* create = reinterpret_cast<const CREATESTRUCTW*>(lParam);
        taskbarBar = static_cast<TaskbarBar*>(create->lpCreateParams);
        SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(taskbarBar));
    }
    if (taskbarBar == nullptr) {
        return DefWindowProcW(window, message, wParam, lParam);
    }
    return taskbarBar->HandleMessage(window, message, wParam, lParam);
}

LRESULT TaskbarBar::HandleMessage(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    switch (message) {
        case WM_MOUSEACTIVATE:
            return MA_NOACTIVATE;

        case WM_ERASEBKGND:
            return 1;

        case WM_PAINT: {
            PAINTSTRUCT paint{};
            HDC dc = BeginPaint(window, &paint);
            if (dc != nullptr) {
                PaintBar(window, dc);
                EndPaint(window, &paint);
            }
            return 0;
        }

        case WM_SIZE:
        case WM_DPICHANGED:
        case WM_THEMECHANGED:
            InvalidateRect(window, nullptr, FALSE);
            return 0;

        case WM_LBUTTONUP:
            PostMessageW(owner_, clickMessage_, reinterpret_cast<WPARAM>(window), 0);
            return 0;

        case WM_RBUTTONUP:
            PostMessageW(owner_, menuMessage_, 0, 0);
            return 0;

        case WM_SETCURSOR:
            SetCursor(LoadCursorW(nullptr, IDC_HAND));
            return TRUE;

        case WM_NCHITTEST:
            return HTCLIENT;

        case WM_CLOSE:
            return 0;

        case WM_DESTROY:
            return 0;

        default:
            break;
    }
    return DefWindowProcW(window, message, wParam, lParam);
}

void TaskbarBar::PaintBar(HWND window, HDC targetDc) {
    Bar* bar = FindBar(window);
    if (bar == nullptr) {
        return;
    }
    RECT client{};
    GetClientRect(window, &client);
    const int width = RectWidth(client);
    const int height = RectHeight(client);
    if (width <= 0 || height <= 0) {
        return;
    }

    if (bar->layeredAlpha) {
        HDC memoryDc = CreateCompatibleDC(nullptr);
        if (memoryDc != nullptr) {
            BITMAPINFO bitmapInfo{};
            bitmapInfo.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
            bitmapInfo.bmiHeader.biWidth = width;
            bitmapInfo.bmiHeader.biHeight = -height;
            bitmapInfo.bmiHeader.biPlanes = 1;
            bitmapInfo.bmiHeader.biBitCount = 32;
            bitmapInfo.bmiHeader.biCompression = BI_RGB;
            void* bits = nullptr;
            HBITMAP bitmap = CreateDIBSection(memoryDc, &bitmapInfo, DIB_RGB_COLORS, &bits,
                                              nullptr, 0);
            if (bitmap != nullptr && bits != nullptr) {
                {
                    Gdiplus::Bitmap image(width, height, width * 4, PixelFormat32bppPARGB,
                                          static_cast<BYTE*>(bits));
                    Gdiplus::Graphics graphics(&image);
                    graphics.SetTextRenderingHint(Gdiplus::TextRenderingHintAntiAliasGridFit);
                    DrawContent(graphics, width, height, bar->horizontal, paused_, snapshot_,
                                true);
                }
                const HGDIOBJ oldBitmap = SelectObject(memoryDc, bitmap);
                SIZE size{width, height};
                POINT source{0, 0};
                BLENDFUNCTION blend{};
                blend.BlendOp = AC_SRC_OVER;
                blend.SourceConstantAlpha = 255;
                blend.AlphaFormat = AC_SRC_ALPHA;
                const BOOL updated = UpdateLayeredWindow(window, nullptr, nullptr, &size, memoryDc,
                                                         &source, 0, &blend, ULW_ALPHA);
                SelectObject(memoryDc, oldBitmap);
                DeleteObject(bitmap);
                DeleteDC(memoryDc);
                if (updated) {
                    return;
                }
            } else {
                if (bitmap != nullptr) {
                    DeleteObject(bitmap);
                }
                DeleteDC(memoryDc);
            }
        }
        bar->layeredAlpha = false;
        SetLayeredWindowAttributes(window, kFallbackColorKey, 0, LWA_COLORKEY);
    }

    Gdiplus::Graphics graphics(targetDc);
    graphics.SetTextRenderingHint(Gdiplus::TextRenderingHintSingleBitPerPixelGridFit);
    DrawContent(graphics, width, height, bar->horizontal, paused_, snapshot_, false);
}

}  // namespace wm
