#include "app/taskbar_bar.h"

#include "app/theme.h"
#include "app/ui_data.h"
#include "app/ui_fonts.h"
#include "app/ui_paint.h"
#include "app/win32_utils.h"

#include <objidl.h>
#include <gdiplus.h>
#include <strsafe.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <string>
#include <vector>

namespace wm {
namespace {

using Gdiplus::Color;
using Gdiplus::Font;
using Gdiplus::FontFamily;
using Gdiplus::FontStyleBold;
using Gdiplus::FontStyleRegular;
using Gdiplus::Graphics;
using Gdiplus::Pen;
using Gdiplus::RectF;
using Gdiplus::UnitPixel;

constexpr int kFallbackTrayLogicalWidth = 88;
constexpr int kVerticalLogicalHeight = 104;
constexpr COLORREF kFallbackColorKey = RGB(255, 0, 255);
constexpr double kTaskbarWindowSeconds = 30.0;
constexpr std::size_t kTaskbarPoints = 15;
constexpr float kTaskbarPointX = 32.0f;
constexpr float kTaskbarPointStep = 2.5f;
constexpr float kTaskbarWaveHeight = 12.8f;
constexpr float kTaskbarBaselineOffset = 0.9f;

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

bool SameRect(const RECT& a, const RECT& b) {
    return a.left == b.left && a.top == b.top && a.right == b.right && a.bottom == b.bottom;
}

int RectWidth(const RECT& rect) {
    return static_cast<int>(rect.right - rect.left);
}

int RectHeight(const RECT& rect) {
    return static_cast<int>(rect.bottom - rect.top);
}

void SplitRate(const std::wstring& formatted, std::wstring& number, std::wstring& unit) {
    const std::size_t space = formatted.rfind(L' ');
    if (space == std::wstring::npos) {
        number = formatted;
        unit.clear();
        return;
    }
    number = formatted.substr(0, space);
    unit = formatted.substr(space + 1);
}

void DrawValuePercent(Graphics& graphics, Font& valueFont, Font& percentFont, float rightX,
                      float baseline, int amount, const Color& color) {
    const std::wstring number = std::to_wstring(amount);
    const std::wstring suffix = L"%";
    const float numberWidth = paint::MeasureText(graphics, number, valueFont);
    const float suffixWidth = paint::MeasureText(graphics, suffix, percentFont);
    const float gap = 0.6f;
    const float start = rightX - numberWidth - gap - suffixWidth;
    paint::DrawTextAt(graphics, number, valueFont, color, start, baseline, paint::HAlign::Left);
    paint::DrawTextAt(graphics, suffix, percentFont, color, start + numberWidth + gap, baseline,
                    paint::HAlign::Left);
}

void DrawValuePercentCentered(Graphics& graphics, Font& valueFont, Font& percentFont, float centerX,
                              float baseline, int amount, const Color& color) {
    const std::wstring number = std::to_wstring(amount);
    const std::wstring suffix = L"%";
    const float numberWidth = paint::MeasureText(graphics, number, valueFont);
    const float suffixWidth = paint::MeasureText(graphics, suffix, percentFont);
    const float gap = 0.6f;
    const float start = centerX - (numberWidth + gap + suffixWidth) / 2.0f;
    paint::DrawTextAt(graphics, number, valueFont, color, start, baseline, paint::HAlign::Left);
    paint::DrawTextAt(graphics, suffix, percentFont, color, start + numberWidth + gap, baseline,
                    paint::HAlign::Left);
}

void DrawWave(Graphics& graphics,
              const std::array<std::optional<double>, SampleHistory::kTaskbarBuckets>& wave,
              float baselineY, const Color& color) {
    std::vector<std::vector<Gdiplus::PointF>> segments;
    bool inRun = false;
    for (std::size_t i = 0; i < wave.size(); ++i) {
        if (!wave[i]) {
            inRun = false;
            continue;
        }
        if (!inRun) {
            segments.emplace_back();
            inRun = true;
        }
        const double clamped = std::clamp(*wave[i], 0.0, 100.0);
        const float x = kTaskbarPointX + kTaskbarPointStep * static_cast<float>(i);
        const float y = baselineY - kTaskbarBaselineOffset -
                        kTaskbarWaveHeight * static_cast<float>(clamped / 100.0);
        segments.back().emplace_back(x, y);
    }
    for (const std::vector<Gdiplus::PointF>& points : segments) {
        if (points.empty()) {
            continue;
        }
        if (points.size() == 1) {
            Gdiplus::SolidBrush dot(color);
            graphics.FillEllipse(&dot, points[0].X - 0.9f, points[0].Y - 0.9f, 1.8f, 1.8f);
            continue;
        }
        Gdiplus::GraphicsPath fill;
        fill.AddLines(points.data(), static_cast<INT>(points.size()));
        fill.AddLine(points.back(), Gdiplus::PointF(points.back().X, baselineY + 1.0f));
        fill.AddLine(Gdiplus::PointF(points.back().X, baselineY + 1.0f),
                     Gdiplus::PointF(points.front().X, baselineY + 1.0f));
        fill.CloseFigure();
        Gdiplus::SolidBrush fillBrush(WithAlpha(color, 33));
        graphics.FillPath(&fillBrush, &fill);

        Gdiplus::GraphicsPath stroke;
        stroke.AddLines(points.data(), static_cast<INT>(points.size()));
        Pen pen(color, 1.35f);
        pen.SetStartCap(Gdiplus::LineCapRound);
        pen.SetEndCap(Gdiplus::LineCapRound);
        pen.SetLineJoin(Gdiplus::LineJoinRound);
        graphics.DrawPath(&pen, &stroke);
    }
}

void DrawMemoryDial(Graphics& graphics, Font& valueFont, Font& percentFont, Font& labelFont,
                    const Snapshot& snapshot, const Palette& palette) {
    bool valid = snapshot.memory.valid && snapshot.memory.totalBytes > 0;
    double percent = 0.0;
    if (valid) {
        percent = std::clamp(
            ComputeMemoryUsagePercent(snapshot.memory.totalBytes, snapshot.memory.availableBytes),
            0.0, 100.0);
    }
    Gdiplus::RectF arc(183.0f - 17.6f, 22.0f - 17.6f, 35.2f, 35.2f);
    Pen track(WithAlpha(palette.ram, 56), 2.8f);
    track.SetStartCap(Gdiplus::LineCapRound);
    track.SetEndCap(Gdiplus::LineCapRound);
    graphics.DrawArc(&track, arc, 143.0f, 254.0f);
    if (valid && percent > 0.0) {
        Pen level(palette.ram, 2.8f);
        level.SetStartCap(Gdiplus::LineCapRound);
        level.SetEndCap(Gdiplus::LineCapRound);
        graphics.DrawArc(&level, arc, 143.0f, static_cast<float>(254.0 * percent / 100.0));
    }
    if (valid) {
        const int rounded = static_cast<int>(std::lround(percent));
        if (rounded == 100) {
            const FontFamily& numberFamily = BrandNumberFontFamily();
            Font fullValue(&numberFamily, 10.6f, FontStyleBold, UnitPixel);
            Font fullPercent(&numberFamily, 8.27f, FontStyleRegular, UnitPixel);
            paint::RegisterFontMetrics(fullValue, numberFamily);
            paint::RegisterFontMetrics(fullPercent, numberFamily);
            DrawValuePercentCentered(graphics, fullValue, fullPercent, 183.0f, 24.0f, rounded,
                                     palette.white);
        } else {
            DrawValuePercentCentered(graphics, valueFont, percentFont, 183.0f, 24.0f, rounded,
                                     palette.white);
        }
    } else {
        paint::DrawTextAt(graphics, L"—", valueFont, palette.muted, 183.0f, 24.0f,
                        paint::HAlign::Center);
    }
    paint::DrawTextAt(graphics, L"内存", labelFont, palette.mid, 183.0f, 38.5f,
                    paint::HAlign::Center);
}

void DrawNetworkPair(Graphics& graphics, Font& valueFont, Font& unitFont, bool netOnly,
                     const NetworkRateSummary& rate, const Palette& palette) {
    // In all-metrics mode the group starts at X=216; network-only mode shifts it
    // to the origin. Value right edge / unit left edge stay locked to the
    // design's 268/272 coordinates (or 52/56 when shifted).
    const float groupX = netOnly ? 0.0f : 216.0f;
    const float valueRight = groupX + 52.0f;
    const float unitLeft = groupX + 56.0f;
    const float arrowX = groupX + 6.0f;
    for (int row = 0; row < 2; ++row) {
        const bool download = row == 0;
        const float baseline = download ? 17.0f : 36.0f;
        const Color ink = download ? palette.down : palette.up;
        paint::DrawIcon(graphics, download ? paint::Icon::Down : paint::Icon::Up, arrowX,
                        baseline - 4.5f, 15.0f, ink, 2.1f);
        std::wstring number = L"—";
        std::wstring unit;
        if (rate.valid) {
            std::wstring formatted = FormatByteRate(download ? rate.receiveBytesPerSecond
                                                              : rate.transmitBytesPerSecond);
            SplitRate(formatted, number, unit);
        }
        paint::DrawTextAt(graphics, number, valueFont, palette.white, valueRight, baseline,
                        paint::HAlign::Right);
        if (!unit.empty()) {
            paint::DrawTextAt(graphics, unit, unitFont, palette.mid, unitLeft, baseline,
                            paint::HAlign::Left);
        }
    }
}

void DrawHorizontalContent(Graphics& graphics, const Snapshot& snapshot,
                           const SampleHistory& history, const UiSettings& settings,
                           const Palette& palette, float width, float height) {
    // The design's 44-DIP coordinates assume the Windows 11 taskbar. If the
    // host taskbar is taller, centre the 44-DIP composition vertically.
    const float offsetY = std::max(0.0f, (height - 44.0f) / 2.0f);
    graphics.TranslateTransform(0.0f, offsetY);

    const FontFamily& family = BrandUiFontFamily();
    const FontFamily& numberFamily = BrandNumberFontFamily();
    Font label(&numberFamily, 11.2f, FontStyleBold, UnitPixel);
    Font value(&numberFamily, 13.5f, FontStyleBold, UnitPixel);
    Font percent(&numberFamily, 10.53f, FontStyleRegular, UnitPixel);
    Font temperature(&numberFamily, 12.0f, FontStyleBold, UnitPixel);
    Font memoryValue(&numberFamily, 12.2f, FontStyleBold, UnitPixel);
    Font memoryPercent(&numberFamily, 9.52f, FontStyleRegular, UnitPixel);
    Font memoryLabel(&family, 10.2f, FontStyleRegular, UnitPixel);
    Font netValue(&numberFamily, 13.0f, FontStyleBold, UnitPixel);
    Font netUnit(&numberFamily, 11.5f, FontStyleRegular, UnitPixel);
    paint::RegisterFontMetrics(label, numberFamily);
    paint::RegisterFontMetrics(value, numberFamily);
    paint::RegisterFontMetrics(percent, numberFamily);
    paint::RegisterFontMetrics(temperature, numberFamily);
    paint::RegisterFontMetrics(memoryValue, numberFamily);
    paint::RegisterFontMetrics(memoryPercent, numberFamily);
    paint::RegisterFontMetrics(memoryLabel, family);
    paint::RegisterFontMetrics(netValue, numberFamily);
    paint::RegisterFontMetrics(netUnit, numberFamily);

    const int mode = settings.taskbarMode;
    const bool all = mode != 1;
    const bool netOnly = mode == 1;
    const bool hardwareOnly = mode == 2;
    const std::size_t gpuIndex = settings.taskbarGpu >= 0
                                     ? static_cast<std::size_t>(settings.taskbarGpu)
                                     : 0;
    const GpuAdapterSample* gpu = gpuIndex < snapshot.gpus.size() ? &snapshot.gpus[gpuIndex]
                                                                   : nullptr;

    std::array<std::optional<double>, kTaskbarPoints> emptyWave{};
    if (all) {
        // CPU row.
        paint::DrawTextAt(graphics, L"CPU", label, palette.mid, 1.0f, 17.0f);
        const auto cpuWave = history.TaskbarWave(HistorySeries::Cpu, 0);
        DrawWave(graphics, cpuWave, 17.0f, palette.cpu);
        if (snapshot.cpu.valid) {
            DrawValuePercent(graphics, value, percent, 106.0f, 17.0f,
                             static_cast<int>(std::lround(snapshot.cpu.percent)), palette.white);
        } else {
            paint::DrawTextAt(graphics, L"—", value, palette.mid, 106.0f, 17.0f,
                            paint::HAlign::Right);
        }
        const ThermalState cpuThermal = ResolveCpuThermal(snapshot);
        if (cpuThermal.hasReading) {
            wchar_t text[32]{};
            StringCchPrintfW(text, _countof(text), L"%.0f°C", cpuThermal.celsius);
            paint::DrawTextAt(graphics, text, temperature, ThermalColor(palette, cpuThermal.band),
                            151.0f, 17.0f, paint::HAlign::Right);
        } else {
            paint::DrawTextAt(graphics, L"—", temperature, palette.muted, 151.0f, 17.0f,
                            paint::HAlign::Right);
        }

        // GPU row (selected adapter's own history).
        paint::DrawTextAt(graphics, L"GPU", label, palette.mid, 1.0f, 36.0f);
        if (gpu != nullptr) {
            const std::uint64_t key = GpuHistoryKey(gpu->luidHigh, gpu->luidLow, gpuIndex);
            const auto gpuWave = history.TaskbarWave(HistorySeries::Gpu, key);
            DrawWave(graphics, gpuWave, 36.0f, palette.gpu);
            if (snapshot.detailsSampled && gpu->utilizationValid) {
                DrawValuePercent(graphics, value, percent, 106.0f, 36.0f,
                                 static_cast<int>(std::lround(gpu->utilizationPercent)),
                                 palette.white);
            } else {
                paint::DrawTextAt(graphics, L"—", value, palette.mid, 106.0f, 36.0f,
                                paint::HAlign::Right);
            }
            const ThermalState gpuThermal = ResolveGpuThermal(snapshot, gpuIndex);
            if (gpuThermal.hasReading) {
                wchar_t text[32]{};
                StringCchPrintfW(text, _countof(text), L"%.0f°C", gpuThermal.celsius);
                paint::DrawTextAt(graphics, text, temperature,
                                ThermalColor(palette, gpuThermal.band), 151.0f, 36.0f,
                                paint::HAlign::Right);
            } else {
                paint::DrawTextAt(graphics, L"—", temperature, palette.muted, 151.0f, 36.0f,
                                paint::HAlign::Right);
            }
        } else {
            DrawWave(graphics, emptyWave, 36.0f, palette.gpu);
            paint::DrawTextAt(graphics, L"—", value, palette.mid, 106.0f, 36.0f,
                            paint::HAlign::Right);
            paint::DrawTextAt(graphics, L"—", temperature, palette.muted, 151.0f, 36.0f,
                            paint::HAlign::Right);
        }

        DrawMemoryDial(graphics, memoryValue, memoryPercent, memoryLabel, snapshot, palette);
    }

    if (!hardwareOnly) {
        NetworkRateSummary rate;
        const NetworkInterfaceSample* primary = SelectPrimaryNetwork(snapshot.networks);
        if (snapshot.networkSampled && primary != nullptr && primary->connected &&
            primary->ratesValid) {
            rate.valid = true;
            rate.receiveBytesPerSecond = primary->receiveBytesPerSecond;
            rate.transmitBytesPerSecond = primary->transmitBytesPerSecond;
        }
        DrawNetworkPair(graphics, netValue, netUnit, netOnly, rate, palette);
    }
    (void)width;
}

void DrawVerticalContent(Graphics& graphics, const Snapshot& snapshot, const SampleHistory& history,
                         const UiSettings& settings, const Palette& palette) {
    (void)history;
    (void)settings;
    const FontFamily& family = BrandUiFontFamily();
    Font small(&family, 11.0f, FontStyleRegular, UnitPixel);
    paint::RegisterFontMetrics(small, family);
    const int cpu = snapshot.cpu.valid ? static_cast<int>(std::lround(snapshot.cpu.percent)) : -1;
    const double memoryPercent =
        snapshot.memory.valid ? ComputeMemoryUsagePercent(snapshot.memory.totalBytes,
                                                           snapshot.memory.availableBytes)
                              : -1.0;
    const int mem = memoryPercent >= 0.0 ? static_cast<int>(std::lround(memoryPercent)) : -1;
    wchar_t cpuText[48]{};
    wchar_t memText[48]{};
    if (cpu >= 0) {
        StringCchPrintfW(cpuText, _countof(cpuText), L"CPU %d%%", cpu);
    } else {
        StringCchCopyW(cpuText, _countof(cpuText), L"CPU —");
    }
    if (mem >= 0) {
        StringCchPrintfW(memText, _countof(memText), L"内存 %d%%", mem);
    } else {
        StringCchCopyW(memText, _countof(memText), L"内存 —");
    }
    const wchar_t* lines[] = {cpuText, memText};
    const float base = 20.0f;
    for (std::size_t i = 0; i < 2; ++i) {
        paint::DrawTextAt(graphics, lines[i], small, palette.white, 4.0f,
                          base + static_cast<float>(i) * 18.0f);
    }
}

void DrawContent(Graphics& graphics, int pixelWidth, int pixelHeight, bool horizontal, bool paused,
                 UINT dpi, const Snapshot& snapshot, const SampleHistory& history,
                 const UiSettings& settings, bool lightTheme, bool alphaBackground) {
    (void)paused;
    if (alphaBackground) {
        // An almost-transparent fill keeps the entire monitor strip hit-testable
        // through UpdateLayeredWindow while showing the real taskbar beneath.
        graphics.Clear(Color(1, 0, 0, 0));
    } else {
        graphics.Clear(Color(255, 255, 0, 255));
    }
    const Palette palette = MakePalette(lightTheme);
    const float scale = dpi > 0 ? static_cast<float>(dpi) / 96.0f : 1.0f;
    graphics.ScaleTransform(scale, scale);
    const float logicalWidth = static_cast<float>(pixelWidth) / scale;
    const float logicalHeight = static_cast<float>(pixelHeight) / scale;
    if (horizontal) {
        DrawHorizontalContent(graphics, snapshot, history, settings, palette, logicalWidth,
                              logicalHeight);
    } else {
        DrawVerticalContent(graphics, snapshot, history, settings, palette);
    }
}

}  // namespace

int TaskbarBar::ModeLogicalWidth(int taskbarMode) {
    switch (taskbarMode) {
        case 1:
            return kNetworkLogicalWidth;
        case 2:
            return kHardwareLogicalWidth;
        default:
            return kAllLogicalWidth;
    }
}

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
        // Create hidden as a top-level layered window, then reparent into the
        // Explorer taskbar. See Win32-Handoff.md for the layered-child reason.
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

void TaskbarBar::Update(const Snapshot& snapshot, bool paused, const SampleHistory& history,
                        const UiSettings& settings, bool lightTheme) {
    snapshot_ = snapshot;
    paused_ = paused;
    history_ = &history;
    settings_ = settings;
    lightTheme_ = lightTheme;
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
        windowWidth = ScaleForDpi(TaskbarBar::ModeLogicalWidth(settings_.taskbarMode), dpi);
        windowHeight = std::max(1, hostHeight - 2 * margin);

        int xScreen = 0;
        if (hasNotify) {
            xScreen = static_cast<int>(notifyRect.left) - windowWidth - gap;
        } else {
            // Windows 11 secondary taskbars have no TrayNotifyWnd. Leave room
            // for the clock at the right edge.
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
            // The D2 design routes right-click straight to the display
            // settings page instead of the tray context menu.
            PostMessageW(owner_, menuMessage_, reinterpret_cast<WPARAM>(window), 0);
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
    if (bar == nullptr || history_ == nullptr) {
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
                    graphics.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
                    graphics.SetTextRenderingHint(Gdiplus::TextRenderingHintAntiAliasGridFit);
                    graphics.SetPageUnit(UnitPixel);
                    paint::BeginGdiMaskTextPass(static_cast<float>(bar->dpi) / 96.0f);
                    DrawContent(graphics, width, height, bar->horizontal, paused_, bar->dpi,
                                snapshot_, *history_, settings_, lightTheme_, true);
                    graphics.Flush();
                }
                paint::FlushGdiMaskTextPass(bits, width, height);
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
    graphics.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
    graphics.SetTextRenderingHint(Gdiplus::TextRenderingHintAntiAliasGridFit);
    graphics.SetPageUnit(UnitPixel);
    DrawContent(graphics, width, height, bar->horizontal, paused_, bar->dpi, snapshot_, *history_,
                settings_, lightTheme_, false);
}

// Design-verification helper for the offline preview harness. It uses the
// exact same DrawContent path as the live layered window, only with an
// explicitly supplied Graphics/DPI. Not called by the application.
void PaintTaskbarForPreview(Gdiplus::Graphics& graphics, int pixelWidth, int pixelHeight, UINT dpi,
                            const Snapshot& snapshot, const SampleHistory& history,
                            const UiSettings& settings, bool lightTheme, bool paused) {
    graphics.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
    graphics.SetTextRenderingHint(Gdiplus::TextRenderingHintAntiAliasGridFit);
    graphics.SetPageUnit(UnitPixel);
    std::vector<std::uint8_t> bits(static_cast<std::size_t>(pixelWidth) * pixelHeight * 4);
    Gdiplus::Bitmap image(pixelWidth, pixelHeight, pixelWidth * 4, PixelFormat32bppPARGB,
                          bits.data());
    {
        Gdiplus::Graphics preview(&image);
        preview.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
        preview.SetTextRenderingHint(Gdiplus::TextRenderingHintAntiAliasGridFit);
        preview.SetPageUnit(UnitPixel);
        paint::BeginGdiMaskTextPass(static_cast<float>(dpi) / 96.0f);
        DrawContent(preview, pixelWidth, pixelHeight, true, paused, dpi, snapshot, history,
                    settings, lightTheme, true);
        preview.Flush();
    }
    paint::FlushGdiMaskTextPass(bits.data(), pixelWidth, pixelHeight);
    graphics.DrawImage(&image, 0, 0);
}

}  // namespace wm
