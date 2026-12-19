#include "app/flyout.h"

#include "app/win32_utils.h"
#include "wm_version.h"

#include <objidl.h>
#include <gdiplus.h>
#include <strsafe.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <string>

namespace wm {
namespace {

constexpr int kLogicalWidth = 360;
constexpr int kCoreColumns = 16;
constexpr int kMaxVisibleCores = 64;
constexpr int kCoreBarHeight = 22;
constexpr int kCoreBarGap = 4;
constexpr int kCoreSectionAfterLabel = 20;
constexpr int kGpuBlockHeight = 68;
constexpr int kGpuBlockWithCudaHeight = 86;
constexpr int kNetworkBlockHeight = 48;
constexpr int kDisconnectedNetworkBlockHeight = 32;
constexpr int kNetworkSectionGap = 8;
constexpr std::uint32_t kNvidiaVendorId = 0x10DE;

Gdiplus::Color Rgb(int r, int g, int b, int a = 255) {
    return Gdiplus::Color(static_cast<BYTE>(a), static_cast<BYTE>(r), static_cast<BYTE>(g),
                          static_cast<BYTE>(b));
}

Gdiplus::Color CpuAccent(double percent) {
    if (percent >= 85.0) {
        return Rgb(238, 95, 95);
    }
    if (percent >= 60.0) {
        return Rgb(245, 180, 60);
    }
    return Rgb(75, 200, 120);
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

void DrawBar(Gdiplus::Graphics& graphics, float x, float y, float width, float height,
             double fraction, const Gdiplus::Color& color) {
    const float radius = height / 2.0f;
    Gdiplus::GraphicsPath background;
    AddRoundedRectangle(background, x, y, width, height, radius);
    Gdiplus::SolidBrush backgroundBrush(Rgb(55, 59, 68));
    graphics.FillPath(&backgroundBrush, &background);

    const double clamped = std::clamp(fraction, 0.0, 1.0);
    if (clamped <= 0.0) {
        return;
    }

    float fillWidth = static_cast<float>(width * clamped);
    if (fillWidth < height) {
        fillWidth = height;
    }
    Gdiplus::GraphicsPath foreground;
    AddRoundedRectangle(foreground, x, y, fillWidth, height, radius);
    Gdiplus::SolidBrush foregroundBrush(color);
    graphics.FillPath(&foregroundBrush, &foreground);
}

void DrawVerticalBar(Gdiplus::Graphics& graphics, float x, float y, float width, float height,
                     double fraction, const Gdiplus::Color& color) {
    const float radius = std::min(width / 2.0f, 3.0f * height / 22.0f);
    Gdiplus::GraphicsPath background;
    AddRoundedRectangle(background, x, y, width, height, radius);
    Gdiplus::SolidBrush backgroundBrush(Rgb(55, 59, 68));
    graphics.FillPath(&backgroundBrush, &background);

    const double clamped = std::clamp(fraction, 0.0, 1.0);
    if (clamped <= 0.0) {
        return;
    }
    float fillHeight = static_cast<float>(height * clamped);
    if (fillHeight < 1.0f) {
        fillHeight = 1.0f;
    }
    Gdiplus::GraphicsPath foreground;
    AddRoundedRectangle(foreground, x, y + height - fillHeight, width, fillHeight,
                        std::min(radius, fillHeight / 2.0f));
    Gdiplus::SolidBrush foregroundBrush(color);
    graphics.FillPath(&foregroundBrush, &foreground);
}

void DrawLeft(Gdiplus::Graphics& graphics, const std::wstring& text, Gdiplus::Font& font,
              Gdiplus::Brush& brush, float x, float y) {
    graphics.DrawString(text.c_str(), -1, &font, Gdiplus::PointF(x, y), &brush);
}

void DrawLeftEllipsis(Gdiplus::Graphics& graphics, const std::wstring& text, Gdiplus::Font& font,
                      Gdiplus::Brush& brush, float x, float y, float width, float height) {
    Gdiplus::StringFormat format;
    format.SetAlignment(Gdiplus::StringAlignmentNear);
    format.SetLineAlignment(Gdiplus::StringAlignmentNear);
    format.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap);
    format.SetTrimming(Gdiplus::StringTrimmingEllipsisCharacter);
    const Gdiplus::RectF layout(x, y, width, height);
    graphics.DrawString(text.c_str(), -1, &font, layout, &format, &brush);
}

void DrawRight(Gdiplus::Graphics& graphics, const std::wstring& text, Gdiplus::Font& font,
               Gdiplus::Brush& brush, float right, float y, float height) {
    Gdiplus::StringFormat format;
    format.SetAlignment(Gdiplus::StringAlignmentFar);
    format.SetLineAlignment(Gdiplus::StringAlignmentNear);
    format.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap);
    format.SetTrimming(Gdiplus::StringTrimmingEllipsisCharacter);
    const Gdiplus::RectF layout(0.0f, y, right, height);
    graphics.DrawString(text.c_str(), -1, &font, layout, &format, &brush);
}

std::size_t VisibleCoreCount(std::size_t count) {
    return std::min<std::size_t>(count, kMaxVisibleCores);
}

int CoreRows(std::size_t coreCount) {
    const std::size_t visible = VisibleCoreCount(coreCount);
    return visible == 0 ? 0 : static_cast<int>((visible + kCoreColumns - 1) / kCoreColumns);
}

int CoreGridHeight(std::size_t coreCount) {
    const int rows = CoreRows(coreCount);
    return rows == 0 ? 0 : rows * kCoreBarHeight + (rows - 1) * kCoreBarGap;
}

constexpr int kTemperatureLineHeight = 20;

bool HasCpuTemperature(const Snapshot& snapshot) {
    for (const TemperatureReading& reading : snapshot.temperatures) {
        if (reading.category == L"cpu") {
            return true;
        }
    }
    return false;
}

std::size_t VisibleTemperatureLines(const Snapshot& snapshot) {
    return std::min<std::size_t>(snapshot.temperatures.size(), 4);
}

std::wstring NetworkDisplayName(const std::vector<NetworkInterfaceSample>& networks,
                                std::size_t index) {
    const NetworkInterfaceSample& network = networks[index];
    if (network.description.empty() || network.description == network.name) {
        return network.name;
    }
    for (std::size_t i = 0; i < networks.size(); ++i) {
        if (i != index && networks[i].name == network.name) {
            return network.name + L" · " + network.description;
        }
    }
    return network.name;
}

std::wstring NetworkAddressText(const NetworkInterfaceSample& network) {
    std::wstring text;
    auto appendFamily = [&text](const std::vector<std::wstring>& addresses,
                                const wchar_t* label) {
        if (addresses.empty()) {
            return;
        }
        if (!text.empty()) {
            text += L"  ·  ";
        }
        text += label;
        text += L" ";
        for (std::size_t i = 0; i < addresses.size(); ++i) {
            if (i != 0) {
                text += L" / ";
            }
            text += addresses[i];
        }
    };
    appendFamily(network.ipv4Addresses, L"IPv4");
    appendFamily(network.ipv6Addresses, L"IPv6");
    return text;
}

int NetworkBlockHeight(const NetworkInterfaceSample& network) {
    return network.connected ? kNetworkBlockHeight : kDisconnectedNetworkBlockHeight;
}

bool ShowTemperatureAdminNote(const Snapshot& snapshot) {
    return snapshot.temperatureConnected && !snapshot.temperatureElevated &&
           !HasCpuTemperature(snapshot);
}

bool ShowCudaVersionLine(const GpuAdapterSample& gpu) {
    return gpu.vendorId == kNvidiaVendorId || !gpu.cudaVersion.empty();
}

int GpuBlockHeight(const GpuAdapterSample& gpu) {
    return ShowCudaVersionLine(gpu) ? kGpuBlockWithCudaHeight : kGpuBlockHeight;
}

}  // namespace

Flyout::Flyout(HINSTANCE instance) : instance_(instance) {}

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

int Flyout::ComputeLogicalHeight(const Snapshot& snapshot) const {
    int height = 100;  // title, CPU summary and bar

    height += kCoreSectionAfterLabel;
    if (VisibleCoreCount(snapshot.cores.size()) == 0) {
        height += 22;
    } else {
        height += CoreGridHeight(snapshot.cores.size()) + 10;
    }

    height += 48;  // memory summary and bar
    height += 20;  // GPU section label
    if (snapshot.gpus.empty()) {
        height += 22;
    } else {
        for (const GpuAdapterSample& gpu : snapshot.gpus) {
            height += GpuBlockHeight(gpu);
        }
    }

    height += 20;  // network section label
    if (snapshot.networks.empty()) {
        height += 22;
    } else {
        for (const NetworkInterfaceSample& network : snapshot.networks) {
            height += NetworkBlockHeight(network);
        }
    }
    height += kNetworkSectionGap;

    if (snapshot.temperatureEnabled) {
        height += 20;  // temperature section label
        if (snapshot.temperatures.empty()) {
            height += kTemperatureLineHeight;
        } else {
            height += static_cast<int>(VisibleTemperatureLines(snapshot)) * kTemperatureLineHeight;
        }
        if (ShowTemperatureAdminNote(snapshot)) {
            height += kTemperatureLineHeight;
        }
        height += 8;
    }

    height += 6 + 12 + 20 + 20 + 22 + 8;  // separator, self, GDI, footer, bottom margin
    return height;
}

void Flyout::ApplyLayout(bool reposition) {
    if (window_ == nullptr) {
        return;
    }

    const int logicalHeight = ComputeLogicalHeight(snapshot_);
    const int width = ScaleForDpi(kLogicalWidth, dpi_);
    const int height = ScaleForDpi(logicalHeight, dpi_);

    RECT current{};
    GetWindowRect(window_, &current);
    if (current.right - current.left == width && current.bottom - current.top == height) {
        return;
    }

    SetWindowPos(window_, nullptr, 0, 0, width, height,
                 SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    UpdateRegion();
    if (reposition && IsWindowVisible(window_)) {
        PositionForAnchor(anchor_, anchorValid_);
    }
}

void Flyout::Show(const Snapshot& snapshot, bool paused, const RECT& anchor, bool anchorValid) {
    if (!EnsureCreated()) {
        return;
    }
    snapshot_ = snapshot;
    paused_ = paused;
    anchor_ = anchor;
    anchorValid_ = anchorValid;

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
}

void Flyout::Hide() {
    if (window_ != nullptr && IsWindowVisible(window_)) {
        ShowWindow(window_, SW_HIDE);
    }
}

void Flyout::Update(const Snapshot& snapshot, bool paused) {
    snapshot_ = snapshot;
    paused_ = paused;
    if (window_ != nullptr) {
        const bool visible = IsWindowVisible(window_) != FALSE;
        ApplyLayout(visible);
        if (visible) {
            InvalidateRect(window_, nullptr, FALSE);
        }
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
    const int radius = ScaleForDpi(12, dpi_);
    HRGN region = CreateRoundRectRgn(0, 0, width + 1, height + 1, radius, radius);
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

        case WM_SIZE:
            UpdateRegion();
            InvalidateRect(window_, nullptr, FALSE);
            return 0;

        case WM_DPICHANGED:
            dpi_ = HIWORD(wParam);
            ApplyLayout(true);
            InvalidateRect(window_, nullptr, FALSE);
            return 0;

        case WM_KEYDOWN:
            if (wParam == VK_ESCAPE) {
                Hide();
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

    const Gdiplus::Color textColor = Rgb(238, 240, 244);
    const Gdiplus::Color mutedColor = Rgb(156, 162, 172);
    const Gdiplus::Color faintColor = Rgb(112, 118, 128);
    const Gdiplus::Color accentCpu = Rgb(75, 200, 120);
    const Gdiplus::Color accentMemory = Rgb(104, 170, 255);
    const Gdiplus::Color accentGpu = Rgb(160, 130, 255);
    const Gdiplus::Color accentDownload = Rgb(104, 170, 255);
    const Gdiplus::Color accentUpload = Rgb(75, 200, 120);

    const wchar_t* familyName = L"Microsoft YaHei UI";
    Gdiplus::FontFamily probe(familyName);
    if (probe.GetLastStatus() != Gdiplus::Ok) {
        familyName = L"Segoe UI";
    }
    Gdiplus::FontFamily fontFamily(familyName);

    Gdiplus::Font titleFont(&fontFamily, px(14), Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
    Gdiplus::Font bodyFont(&fontFamily, px(12.5f), Gdiplus::FontStyleRegular,
                           Gdiplus::UnitPixel);
    Gdiplus::Font sectionFont(&fontFamily, px(11.5f), Gdiplus::FontStyleRegular,
                              Gdiplus::UnitPixel);
    Gdiplus::Font valueFont(&fontFamily, px(20), Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
    Gdiplus::Font memoryValueFont(&fontFamily, px(14), Gdiplus::FontStyleBold,
                                  Gdiplus::UnitPixel);
    Gdiplus::Font smallFont(&fontFamily, px(11), Gdiplus::FontStyleRegular,
                            Gdiplus::UnitPixel);
    Gdiplus::Font footerFont(&fontFamily, px(10.5f), Gdiplus::FontStyleRegular,
                             Gdiplus::UnitPixel);

    Gdiplus::SolidBrush textBrush(textColor);
    Gdiplus::SolidBrush mutedBrush(mutedColor);
    Gdiplus::SolidBrush faintBrush(faintColor);
    Gdiplus::SolidBrush downloadBrush(accentDownload);
    Gdiplus::SolidBrush uploadBrush(accentUpload);

    const float margin = px(20);
    const float innerWidth = static_cast<float>(width) - margin * 2.0f;
    const float right = static_cast<float>(width) - margin;

    DrawLeft(graphics, L"WindowsMonitor", titleFont, textBrush, margin, px(12));
    DrawRight(graphics, std::wstring(L"v") + wm::kVersion + L" · 1 Hz", smallFont, faintBrush,
              right, px(16), px(20));

    // CPU summary.
    DrawLeft(graphics, L"CPU", bodyFont, mutedBrush, margin, px(48));
    std::wstring cpuValue = L"采样中…";
    double cpuFraction = 0.0;
    if (snapshot_.cpu.valid) {
        wchar_t buffer[32]{};
        StringCchPrintfW(buffer, _countof(buffer), L"%.1f%%", snapshot_.cpu.percent);
        cpuValue = buffer;
        cpuFraction = snapshot_.cpu.percent / 100.0;
    }
    DrawRight(graphics, cpuValue, valueFont, textBrush, right, px(41), px(34));
    DrawBar(graphics, margin, px(77), innerWidth, px(8), cpuFraction,
            snapshot_.cpu.valid ? CpuAccent(snapshot_.cpu.percent) : accentCpu);

    int y = 100;

    // Per-core CPU bars. This section only has data while the flyout is visible.
    DrawLeft(graphics, L"每核 CPU", sectionFont, mutedBrush, margin, px(y));
    if (!snapshot_.cores.empty()) {
        wchar_t countText[48]{};
        StringCchPrintfW(countText, _countof(countText), L"%zu 逻辑核", snapshot_.cores.size());
        DrawRight(graphics, countText, footerFont, faintBrush, right, px(y + 1), px(20));
    }
    y += kCoreSectionAfterLabel;

    const std::size_t coreCount = VisibleCoreCount(snapshot_.cores.size());
    if (coreCount == 0) {
        DrawLeft(graphics, snapshot_.detailsSampled ? L"不可用" : L"采样中…", smallFont,
                 faintBrush, margin, px(y));
        y += 22;
    } else {
        const int columns = std::min<int>(kCoreColumns, static_cast<int>(coreCount));
        const float gap = px(3);
        const float cellWidth =
            std::min(px(18), (innerWidth - gap * static_cast<float>(columns - 1)) /
                                 static_cast<float>(columns));
        const float barHeight = px(kCoreBarHeight);
        const float rowGap = px(kCoreBarGap);
        for (std::size_t i = 0; i < coreCount; ++i) {
            const int row = static_cast<int>(i) / kCoreColumns;
            const int column = static_cast<int>(i) % kCoreColumns;
            const float x = margin + static_cast<float>(column) * (cellWidth + gap);
            const float barY = px(y) + static_cast<float>(row) * (barHeight + rowGap);
            DrawVerticalBar(graphics, x, barY, cellWidth, barHeight,
                            snapshot_.cores[i] / 100.0, CpuAccent(snapshot_.cores[i]));
        }
        y += CoreGridHeight(snapshot_.cores.size()) + 10;
    }

    // Physical memory summary.
    DrawLeft(graphics, L"内存", bodyFont, mutedBrush, margin, px(y));
    std::wstring memoryValue = L"采样中…";
    double memoryFraction = 0.0;
    if (snapshot_.memory.valid) {
        const std::wstring used = FormatBytes(snapshot_.memory.usedBytes);
        const std::wstring total = FormatBytes(snapshot_.memory.totalBytes);
        memoryValue = used + L" / " + total;
        memoryFraction =
            ComputeMemoryUsagePercent(snapshot_.memory.totalBytes, snapshot_.memory.availableBytes) /
            100.0;
    }
    DrawRight(graphics, memoryValue, memoryValueFont, textBrush, right, px(y - 4), px(28));
    DrawBar(graphics, margin, px(y + 28), innerWidth, px(8), memoryFraction, accentMemory);
    y += 48;

    // GPU adapters. The adapter list comes from DXGI; values come from PDH.
    DrawLeft(graphics, L"GPU", sectionFont, mutedBrush, margin, px(y));
    y += 20;
    if (snapshot_.gpus.empty()) {
        DrawLeft(graphics, snapshot_.detailsSampled ? L"不可用" : L"采样中…", smallFont,
                 faintBrush, margin, px(y));
        y += 22;
    } else {
        for (const GpuAdapterSample& gpu : snapshot_.gpus) {
            std::wstring utilization = L"—";
            if (gpu.utilizationValid) {
                wchar_t buffer[32]{};
                StringCchPrintfW(buffer, _countof(buffer), L"%.0f%%", gpu.utilizationPercent);
                utilization = buffer;
            }
            DrawLeftEllipsis(graphics, gpu.name, smallFont, mutedBrush, margin, px(y),
                             innerWidth - px(56), px(20));
            DrawRight(graphics, utilization, smallFont, textBrush, right, px(y - 1), px(20));
            DrawBar(graphics, margin, px(y + 17), innerWidth, px(6),
                    gpu.utilizationValid ? gpu.utilizationPercent / 100.0 : 0.0, accentGpu);

            std::wstring memory = L"显存不可用";
            if (gpu.memoryValid) {
                memory = L"显存 " + FormatBytes(gpu.dedicatedUsageBytes);
                if (gpu.dedicatedVideoMemoryBytes > 0) {
                    memory += L" / " + FormatBytes(gpu.dedicatedVideoMemoryBytes);
                }
                memory += L"  ·  共享 " + FormatBytes(gpu.sharedUsageBytes);
            }
            DrawLeft(graphics, memory, footerFont, faintBrush, margin, px(y + 27));

            std::wstring driver = L"驱动版本不可用";
            if (!gpu.shortDriverVersion.empty()) {
                driver = L"驱动版本 " + gpu.shortDriverVersion;
                if (!gpu.driverVersion.empty()) {
                    driver += L"（Windows " + gpu.driverVersion + L"）";
                }
            } else if (!gpu.driverVersion.empty()) {
                driver = L"驱动版本 " + gpu.driverVersion;
            }
            DrawLeftEllipsis(graphics, driver, footerFont, faintBrush, margin, px(y + 44),
                             innerWidth, px(18));
            if (ShowCudaVersionLine(gpu)) {
                const std::wstring cuda = gpu.cudaVersion.empty()
                                              ? L"CUDA 版本不可用"
                                              : L"CUDA 版本 " + gpu.cudaVersion;
                DrawLeftEllipsis(graphics, cuda, footerFont, faintBrush, margin, px(y + 61),
                                 innerWidth, px(18));
            }
            y += GpuBlockHeight(gpu);
        }
    }

    // Per-adapter network rates. GetAdaptersAddresses supplies the adapter
    // list; counters are matched by LUID so filter layers are not duplicated.
    DrawLeft(graphics, L"网络", sectionFont, mutedBrush, margin, px(y));
    DrawRight(graphics, L"↓ 接收   ↑ 发送", footerFont, faintBrush, right, px(y + 1), px(20));
    y += 20;
    if (snapshot_.networks.empty()) {
        DrawLeft(graphics, snapshot_.networkSampled ? L"不可用" : L"采样中…", smallFont,
                 faintBrush, margin, px(y));
        y += 22;
    } else {
        const float rateColumnWidth = innerWidth * 0.5f - px(8);
        for (std::size_t i = 0; i < snapshot_.networks.size(); ++i) {
            const NetworkInterfaceSample& network = snapshot_.networks[i];
            const std::wstring displayName = NetworkDisplayName(snapshot_.networks, i);
            DrawLeftEllipsis(graphics, displayName, smallFont,
                             network.connected ? textBrush : mutedBrush, margin, px(y - 1),
                             innerWidth, px(20));
            if (!network.connected) {
                DrawLeft(graphics, L"已断开", footerFont, faintBrush, margin, px(y + 15));
                y += kDisconnectedNetworkBlockHeight;
                continue;
            }

            const std::wstring addressText = NetworkAddressText(network);
            if (!addressText.empty()) {
                DrawLeftEllipsis(graphics, addressText, footerFont, textBrush, margin, px(y + 15),
                                 innerWidth, px(18));
            } else {
                DrawLeft(graphics, L"无 IP 地址", footerFont, faintBrush, margin, px(y + 15));
            }
            if (network.ratesValid) {
                const float rateY = px(y + 31);
                DrawLeftEllipsis(graphics,
                                 L"↓ " + FormatByteRate(network.receiveBytesPerSecond), smallFont,
                                 downloadBrush, margin, rateY,
                                 rateColumnWidth, px(18));
                DrawLeftEllipsis(graphics,
                                 L"↑ " + FormatByteRate(network.transmitBytesPerSecond), smallFont,
                                 uploadBrush, margin + innerWidth * 0.5f,
                                 rateY, rateColumnWidth, px(18));
            } else {
                DrawLeft(graphics, L"采样中…", footerFont, faintBrush, margin, px(y + 31));
            }
            y += kNetworkBlockHeight;
        }
    }
    y += kNetworkSectionGap;

    if (snapshot_.temperatureEnabled) {
        DrawLeft(graphics, L"温度", sectionFont, mutedBrush, margin, px(y));
        y += 20;
        if (snapshot_.temperatures.empty()) {
            const std::wstring status =
                snapshot_.temperatureStatus.empty() ? L"等待温度辅助进程…" : snapshot_.temperatureStatus;
            DrawLeftEllipsis(graphics, status, smallFont, faintBrush, margin, px(y), innerWidth,
                             px(kTemperatureLineHeight));
            y += kTemperatureLineHeight;
        } else {
            const std::size_t shown = VisibleTemperatureLines(snapshot_);
            for (std::size_t i = 0; i < shown; ++i) {
                const TemperatureReading& reading = snapshot_.temperatures[i];
                const std::wstring label = reading.hardware + L" · " + reading.sensor;
                wchar_t value[32]{};
                StringCchPrintfW(value, _countof(value), L"%.0f°C", reading.celsius);
                DrawLeftEllipsis(graphics, label, smallFont, mutedBrush, margin, px(y),
                                 innerWidth - px(54), px(kTemperatureLineHeight));
                DrawRight(graphics, value, smallFont, textBrush, right, px(y - 1),
                          px(kTemperatureLineHeight));
                y += kTemperatureLineHeight;
            }
        }
        if (ShowTemperatureAdminNote(snapshot_)) {
            DrawLeft(graphics, L"CPU 温度需要管理员权限", footerFont, faintBrush, margin, px(y));
            y += kTemperatureLineHeight;
        }
        y += 8;
    }

    // Footer.
    y += 6;
    Gdiplus::Pen separator(Rgb(58, 61, 70), std::max(1.0f, scale));
    graphics.DrawLine(&separator, margin, px(y), right, px(y));
    y += 12;

    std::wstring selfLine = L"自身占用：采样中…";
    if (snapshot_.self.valid) {
        wchar_t buffer[160]{};
        const std::wstring privateMemory = FormatBytes(snapshot_.self.privateBytes);
        StringCchPrintfW(buffer, _countof(buffer), L"自身 CPU %.2f%%  ·  私有内存 %ls",
                         snapshot_.self.cpuPercent, privateMemory.c_str());
        selfLine = buffer;
    }
    DrawLeft(graphics, selfLine, smallFont, mutedBrush, margin, px(y));
    y += 20;

    wchar_t resources[96]{};
    StringCchPrintfW(resources, _countof(resources), L"GDI %u  ·  USER %u",
                     snapshot_.self.gdiObjects, snapshot_.self.userObjects);
    DrawLeft(graphics, resources, footerFont, faintBrush, margin, px(y));
    y += 20;

    DrawLeft(graphics, paused_ ? L"已暂停 · 右键托盘图标恢复" : L"每秒刷新 · 点击托盘图标关闭",
             footerFont, faintBrush, margin, px(y));

    Gdiplus::Graphics target(dc);
    target.DrawImage(&bitmap, 0, 0);
}

}  // namespace wm
