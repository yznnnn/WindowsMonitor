#include "app/flyout.h"

#include "app/theme.h"
#include "app/ui_actions.h"
#include "app/ui_data.h"
#include "app/ui_fonts.h"
#include "app/ui_paint.h"
#include "app/win32_utils.h"
#include "core/hardware_info.h"
#include "wm_version.h"

#include <objidl.h>
#include <gdiplus.h>
#include <strsafe.h>
#include <windowsx.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cwchar>
#include <string>
#include <utility>
#include <vector>

namespace wm {
namespace {

using Gdiplus::Color;
using Gdiplus::Font;
using Gdiplus::FontFamily;
using Gdiplus::FontStyleBold;
using Gdiplus::FontStyleRegular;
using Gdiplus::Graphics;
using Gdiplus::GraphicsState;
using Gdiplus::PointF;
using Gdiplus::RectF;
using Gdiplus::SolidBrush;
using Gdiplus::UnitPixel;

constexpr float kLogicalWidth = 512.0f;
constexpr float kCardLeft = 16.0f;
constexpr float kCardWidth = 480.0f;
constexpr float kWindowRadius = 17.0f;
constexpr float kCardRadius = 12.0f;
constexpr float kHeaderHeight = 60.0f;
constexpr float kPrimaryHeight = 172.0f;
constexpr float kGpuRowHeight = 92.0f;
constexpr float kNetworkHeight = 134.0f;
constexpr float kFooterHeight = 38.0f;
constexpr float kDetailHeight = 608.0f;
constexpr float kScrollViewportTop = 56.0f;
constexpr float kNetworkListTop = 391.0f;
constexpr float kNetworkCardGap = 8.0f;
constexpr float kNetworkCardHeaderHeight = 60.0f;
constexpr float kNetworkAddressRowHeight = 32.0f;
constexpr float kNetworkCardBottomPadding = 8.0f;
constexpr float kNetworkListBottomPadding = 20.0f;
constexpr int kMaxVisibleCores = 64;
constexpr double kDownloadSparkMax = 3.0 * 1024.0 * 1024.0;
constexpr double kUploadSparkMax = 256.0 * 1024.0;

enum HitCommand : int {
    kHitNone = 0,
    kHitCpu = 1,
    kHitMemory = 2,
    kHitGpu = 3,
    kHitNetwork = 4,
    kHitSelf = 5,
    kHitRange = 6,
    kHitPause = 7,
    kHitSettingsToggle = 8,
    kHitBack = 9,
    kHitOptionTheme = 20,
    kHitOptionTaskbarMode = 21,
    kHitOptionTaskbarGpu = 22,
    kHitOptionInterval = 23,
    kHitOptionHistory = 24,
};

// One set of GDI+ fonts is built per paint. Sizes and weights follow the D2
// type scale from tokens.json / Preview.html. The Graphics transform handles
// per-monitor DPI, so these always remain logical pixels (DIP).
struct UiFonts {
    UiFonts()
        : uiFamily(&BrandUiFontFamily()),
          numberFamily(&BrandNumberFontFamily()),
          brand(numberFamily, 18.0f, FontStyleBold, UnitPixel),
          pageTitle(uiFamily, 17.0f, FontStyleBold, UnitPixel),
          status(uiFamily, 12.0f, FontStyleRegular, UnitPixel),
          cardTitle(uiFamily, 15.0f, FontStyleBold, UnitPixel),
          gpuTitle(uiFamily, 14.5f, FontStyleBold, UnitPixel),
          netTitle(uiFamily, 14.5f, FontStyleBold, UnitPixel),
          model(uiFamily, 12.5f, FontStyleRegular, UnitPixel),
          badge(uiFamily, 11.0f, FontStyleRegular, UnitPixel),
          hero(numberFamily, 34.0f, FontStyleBold, UnitPixel),
          heroUnit(numberFamily, 19.0f, FontStyleRegular, UnitPixel),
          gpuValue(numberFamily, 28.0f, FontStyleBold, UnitPixel),
          gpuUnit(numberFamily, 15.68f, FontStyleRegular, UnitPixel),
          netValue(numberFamily, 22.0f, FontStyleBold, UnitPixel),
          netUnit(numberFamily, 12.0f, FontStyleRegular, UnitPixel),
          temperature(numberFamily, 13.0f, FontStyleBold, UnitPixel),
          fieldLabel(uiFamily, 11.5f, FontStyleRegular, UnitPixel),
          fieldValue(numberFamily, 15.0f, FontStyleBold, UnitPixel),
          fieldSuffix(numberFamily, 12.5f, FontStyleRegular, UnitPixel),
          footer(uiFamily, 11.5f, FontStyleRegular, UnitPixel),
          footerBold(uiFamily, 11.5f, FontStyleBold, UnitPixel),
          sectionTitle(uiFamily, 13.0f, FontStyleBold, UnitPixel),
          sectionTail(uiFamily, 12.0f, FontStyleRegular, UnitPixel),
          graphTitle(uiFamily, 14.0f, FontStyleBold, UnitPixel),
          graphStat(numberFamily, 19.0f, FontStyleBold, UnitPixel),
          scale(numberFamily, 10.5f, FontStyleRegular, UnitPixel),
          info(uiFamily, 13.0f, FontStyleRegular, UnitPixel),
          coreIndex(numberFamily, 11.0f, FontStyleRegular, UnitPixel),
          settingsTitle(uiFamily, 14.0f, FontStyleBold, UnitPixel),
          option(uiFamily, 13.0f, FontStyleRegular, UnitPixel),
          optionBold(uiFamily, 13.0f, FontStyleBold, UnitPixel),
          selfTitle(uiFamily, 14.0f, FontStyleRegular, UnitPixel),
          selfBrand(numberFamily, 17.0f, FontStyleBold, UnitPixel),
          selfVersion(uiFamily, 13.0f, FontStyleRegular, UnitPixel),
          small(uiFamily, 11.5f, FontStyleRegular, UnitPixel),
          note(uiFamily, 11.0f, FontStyleRegular, UnitPixel) {
        paint::RegisterFontMetrics(brand, *numberFamily);
        paint::RegisterFontMetrics(pageTitle, *uiFamily);
        paint::RegisterFontMetrics(status, *uiFamily);
        paint::RegisterFontMetrics(cardTitle, *uiFamily);
        paint::RegisterFontMetrics(gpuTitle, *uiFamily);
        paint::RegisterFontMetrics(netTitle, *uiFamily);
        paint::RegisterFontMetrics(model, *uiFamily);
        paint::RegisterFontMetrics(badge, *uiFamily);
        paint::RegisterFontMetrics(hero, *numberFamily);
        paint::RegisterFontMetrics(heroUnit, *numberFamily);
        paint::RegisterFontMetrics(gpuValue, *numberFamily);
        paint::RegisterFontMetrics(gpuUnit, *numberFamily);
        paint::RegisterFontMetrics(netValue, *numberFamily);
        paint::RegisterFontMetrics(netUnit, *numberFamily);
        paint::RegisterFontMetrics(temperature, *numberFamily);
        paint::RegisterFontMetrics(fieldLabel, *uiFamily);
        paint::RegisterFontMetrics(fieldValue, *numberFamily);
        paint::RegisterFontMetrics(fieldSuffix, *numberFamily);
        paint::RegisterFontMetrics(footer, *uiFamily);
        paint::RegisterFontMetrics(footerBold, *uiFamily);
        paint::RegisterFontMetrics(sectionTitle, *uiFamily);
        paint::RegisterFontMetrics(sectionTail, *uiFamily);
        paint::RegisterFontMetrics(graphTitle, *uiFamily);
        paint::RegisterFontMetrics(graphStat, *numberFamily);
        paint::RegisterFontMetrics(scale, *numberFamily);
        paint::RegisterFontMetrics(info, *uiFamily);
        paint::RegisterFontMetrics(coreIndex, *numberFamily);
        paint::RegisterFontMetrics(settingsTitle, *uiFamily);
        paint::RegisterFontMetrics(option, *uiFamily);
        paint::RegisterFontMetrics(optionBold, *uiFamily);
        paint::RegisterFontMetrics(selfTitle, *uiFamily);
        paint::RegisterFontMetrics(selfBrand, *numberFamily);
        paint::RegisterFontMetrics(selfVersion, *uiFamily);
        paint::RegisterFontMetrics(small, *uiFamily);
        paint::RegisterFontMetrics(note, *uiFamily);
    }

    const FontFamily* uiFamily;
    const FontFamily* numberFamily;
    Font brand;
    Font pageTitle;
    Font status;
    Font cardTitle;
    Font gpuTitle;
    Font netTitle;
    Font model;
    Font badge;
    Font hero;
    Font heroUnit;
    Font gpuValue;
    Font gpuUnit;
    Font netValue;
    Font netUnit;
    Font temperature;
    Font fieldLabel;
    Font fieldValue;
    Font fieldSuffix;
    Font footer;
    Font footerBold;
    Font sectionTitle;
    Font sectionTail;
    Font graphTitle;
    Font graphStat;
    Font scale;
    Font info;
    Font coreIndex;
    Font settingsTitle;
    Font option;
    Font optionBold;
    Font selfTitle;
    Font selfBrand;
    Font selfVersion;
    Font small;
    Font note;
};

struct RenderContext {
    Graphics& g;
    UiFonts& fonts;
    const Palette& p;
    const Snapshot& snap;
    const SampleHistory& history;
    const UiSettings& settings;
    bool paused = false;
    bool light = true;
    int detailGpu = 0;
    std::size_t gpuRowSlots = 1;
    std::vector<FlyoutHitTarget>& hits;
    double gapSeconds = 1.75;
    float networkScroll = 0.0f;
};

void AddHit(RenderContext& c, float left, float top, float right, float bottom, int command,
            int value = 0) {
    FlyoutHitTarget hit;
    hit.left = left;
    hit.top = top;
    hit.right = right;
    hit.bottom = bottom;
    hit.command = command;
    hit.value = value;
    c.hits.push_back(hit);
}

void DrawCard(RenderContext& c, float x, float y, float width, float height) {
    paint::FillRoundedRect(c.g, x + 0.5f, y + 0.5f, width - 1.0f, height - 1.0f, kCardRadius,
                           c.p.card);
    paint::DrawRoundedOutline(c.g, x + 0.5f, y + 0.5f, width - 1.0f, height - 1.0f, kCardRadius,
                              c.p.rule, 1.0f);
}

void DrawSeparator(Graphics& g, float x1, float y1, float x2, float y2, const Color& color) {
    Gdiplus::Pen pen(color, 1.0f);
    g.DrawLine(&pen, x1, y1, x2, y2);
}

std::wstring FormatFixed(double value, int decimals) {
    wchar_t buffer[64]{};
    if (decimals == 0) {
        StringCchPrintfW(buffer, _countof(buffer), L"%.0f", value);
    } else if (decimals == 2) {
        StringCchPrintfW(buffer, _countof(buffer), L"%.2f", value);
    } else {
        StringCchPrintfW(buffer, _countof(buffer), L"%.1f", value);
    }
    return buffer;
}

double MemoryPercentValue(const Snapshot& snapshot) {
    if (!snapshot.memory.valid || snapshot.memory.totalBytes == 0) {
        return 0.0;
    }
    return std::clamp(ComputeMemoryUsagePercent(snapshot.memory.totalBytes,
                                                snapshot.memory.availableBytes),
                      0.0, 100.0);
}

std::wstring FormatUsedMemoryLine(const Snapshot& snapshot) {
    if (!snapshot.memory.valid) {
        return L"采样中…";
    }
    const double used = static_cast<double>(snapshot.memory.usedBytes) / 1073741824.0;
    const double total = static_cast<double>(snapshot.memory.totalBytes) / 1073741824.0;
    wchar_t buffer[96]{};
    StringCchPrintfW(buffer, _countof(buffer), L"已用 %.1f / %.1f GB", used, total);
    return buffer;
}

void SplitNumberUnit(const std::wstring& text, std::wstring& number, std::wstring& unit) {
    const std::size_t space = text.rfind(L' ');
    if (space == std::wstring::npos) {
        number = text;
        unit.clear();
        return;
    }
    number = text.substr(0, space);
    unit = text.substr(space + 1);
}

std::wstring JoinStrings(const std::vector<std::wstring>& values, const wchar_t* separator) {
    std::wstring result;
    for (const std::wstring& value : values) {
        if (value.empty()) {
            continue;
        }
        if (!result.empty()) {
            result += separator;
        }
        result += value;
    }
    return result;
}

void DrawPercentGroup(RenderContext& c, float x, float baseline, const std::wstring& number,
                      bool showPercent, bool gpuStyle) {
    Font& numberFont = gpuStyle ? c.fonts.gpuValue : c.fonts.hero;
    Font& unitFont = gpuStyle ? c.fonts.gpuUnit : c.fonts.heroUnit;
    const Color numberColor = showPercent ? c.p.white : c.p.mid;
    paint::DrawTextAt(c.g, number, numberFont, numberColor, x, baseline);
    if (showPercent) {
        const float width = paint::MeasureText(c.g, number, numberFont);
        paint::DrawTextAt(c.g, L"%", unitFont, c.p.mid, x + width + 3.0f, baseline);
    }
}

void DrawTemperatureInline(RenderContext& c, const ThermalState& state, float iconCenterX,
                           float textX, float baseline) {
    if (!state.hasReading) {
        return;
    }
    const Color color = ThermalColor(c.p, state.band);
    paint::DrawIcon(c.g, paint::Icon::Temp, iconCenterX, baseline - 5.0f, 16.0f, color, 2.0f);
    wchar_t value[32]{};
    StringCchPrintfW(value, _countof(value), L"%.0f°C", state.celsius);
    paint::DrawTextAt(c.g, value, c.fonts.temperature, color, textX, baseline);
}

std::wstring ThermalDetailText(const ThermalState& state) {
    if (!state.hasReading) {
        return {};
    }
    wchar_t number[32]{};
    StringCchPrintfW(number, _countof(number), L"%.0f°C", state.celsius);
    return std::wstring(number) + L" · " + ThermalBandDescription(state.band);
}

std::wstring HzLabel(const UiSettings& settings) {
    const double hz = 1000.0 / static_cast<double>(settings.intervalMs);
    wchar_t buffer[32]{};
    if (std::fabs(hz - std::round(hz)) < 0.01) {
        StringCchPrintfW(buffer, _countof(buffer), L"%.0f Hz", hz);
    } else {
        StringCchPrintfW(buffer, _countof(buffer), L"%.1f Hz", hz);
    }
    return buffer;
}

std::wstring PageTitle(const FlyoutPage page, const Snapshot& snapshot, int detailGpu) {
    switch (page) {
        case FlyoutPage::Cpu:
            return L"CPU";
        case FlyoutPage::Memory:
            return L"内存";
        case FlyoutPage::Gpu: {
            if (detailGpu >= 0 && static_cast<std::size_t>(detailGpu) < snapshot.gpus.size()) {
                const GpuAdapterSample& gpu = snapshot.gpus[static_cast<std::size_t>(detailGpu)];
                return L"GPU " + std::to_wstring(detailGpu + 1) +
                       (IsIntegratedGpu(gpu) ? L" · 集成显卡" : L" · 独立显卡");
            }
            return L"GPU";
        }
        case FlyoutPage::Network:
            return L"网络";
        case FlyoutPage::Self:
            return L"自身开销";
        case FlyoutPage::Settings:
            return L"显示设置";
        case FlyoutPage::Main:
        default:
            return L"WindowsMonitor";
    }
}

void DrawHeader(RenderContext& c, FlyoutPage page) {
    Graphics& g = c.g;
    UiFonts& f = c.fonts;
    const Palette& p = c.p;
    if (page == FlyoutPage::Main) {
        paint::DrawLogo(g, 18.0f, 18.0f, 30.0f);
        paint::DrawTextAt(g, L"WindowsMonitor", f.brand, p.white, 61.0f, 37.0f);
    } else {
        AddHit(c, 12.0f, 12.0f, 48.0f, 48.0f, kHitBack);
        paint::DrawIcon(g, paint::Icon::Back, 30.0f, 30.0f, 21.0f, p.white);
        paint::DrawTextAt(g, PageTitle(page, c.snap, c.detailGpu), f.pageTitle, p.white, 56.0f,
                          37.0f);
    }

    SolidBrush statusDot(c.paused ? p.hot : p.live);
    g.FillEllipse(&statusDot, 297.5f, 26.5f, 7.0f, 7.0f);
    paint::DrawTextAt(g, c.paused ? L"暂停" : L"实时", f.status, p.mid, 312.0f, 34.5f);
    SolidBrush separatorDot(p.muted);
    g.FillEllipse(&separatorDot, 342.0f, 29.0f, 2.0f, 2.0f);
    paint::DrawTextAt(g, HzLabel(c.settings), f.status, p.mid, 351.0f, 34.5f);
    DrawSeparator(g, 399.0f, 22.0f, 399.0f, 38.0f, p.rule);

    AddHit(c, 407.0f, 13.0f, 441.0f, 47.0f, kHitPause);
    paint::DrawIcon(g, c.paused ? paint::Icon::Play : paint::Icon::Pause, 424.0f, 30.0f, 18.0f,
                    p.mid, c.paused ? 2.0f : 3.4f);

    AddHit(c, 453.0f, 13.0f, 495.0f, 47.0f, kHitSettingsToggle);
    paint::DrawIcon(g, page == FlyoutPage::Settings ? paint::Icon::Close : paint::Icon::Settings,
                    474.0f, 30.0f, 20.0f, p.mid);
}

void DrawTopCard(RenderContext& c, bool cpu, float ox, float oy) {
    Graphics& g = c.g;
    UiFonts& f = c.fonts;
    const Palette& p = c.p;
    const GraphicsState state = g.Save();
    g.TranslateTransform(ox, oy);

    DrawCard(c, 0.0f, 0.0f, 235.0f, kPrimaryHeight);
    AddHit(c, ox, oy, ox + 235.0f, oy + kPrimaryHeight, cpu ? kHitCpu : kHitMemory);

    const Color accent = cpu ? p.cpu : p.ram;
    paint::DrawIcon(g, cpu ? paint::Icon::Cpu : paint::Icon::Ram, 26.0f, 26.0f, 20.0f, accent);
    paint::DrawTextAt(g, cpu ? L"CPU" : L"内存", f.cardTitle, p.white, 44.0f, 31.0f);
    paint::DrawIcon(g, paint::Icon::ArrowRight, 213.0f, 26.0f, 14.0f, p.muted);

    if (cpu) {
        std::wstring number = L"—";
        bool showPercent = false;
        if (c.snap.cpu.valid) {
            number = FormatFixed(c.snap.cpu.percent, 1);
            showPercent = true;
        }
        DrawPercentGroup(c, 16.0f, 74.0f, number, showPercent, false);
        const ThermalState thermal = ResolveCpuThermal(c.snap);
        DrawTemperatureInline(c, thermal, 164.0f, 175.0f, 71.0f);
        const HardwareInfo& hardware = GetHardwareInfo();
        const std::wstring model =
            hardware.cpu.name.empty() ? L"CPU 型号不可用" : hardware.cpu.name;
        paint::DrawTextAt(g, paint::Ellipsize(g, model, f.model, 198.0f), f.model, p.mid, 17.0f,
                          97.0f);
    } else {
        std::wstring number = L"—";
        bool showPercent = false;
        if (c.snap.memory.valid && c.snap.memory.totalBytes > 0) {
            number = FormatFixed(MemoryPercentValue(c.snap), 1);
            showPercent = true;
        }
        DrawPercentGroup(c, 16.0f, 74.0f, number, showPercent, false);
        paint::DrawTextAt(g, FormatUsedMemoryLine(c.snap), f.model, p.mid, 17.0f, 97.0f);
    }

    const double range = static_cast<double>(c.settings.panelHistorySec);
    std::vector<HistoryReading> series;
    if (cpu) {
        series = c.history.Series(HistorySeries::Cpu, 0, range);
    } else {
        series = c.history.Series(HistorySeries::Memory, 0, range);
    }
    paint::DrawSparkline(g, series, RectF(17.0f, 105.0f, 200.0f, 54.0f), range, 100.0, accent,
                         p.muted, true, 1.9f, true, c.gapSeconds);
    g.Restore(state);
}

void DrawVramValue(RenderContext& c, const GpuAdapterSample& gpu, float x, float baseline) {
    UiFonts& f = c.fonts;
    const Palette& p = c.p;
    if (!c.snap.detailsSampled) {
        paint::DrawTextAt(c.g, L"—", f.fieldValue, p.mid, x, baseline);
        return;
    }
    if (!gpu.memoryValid) {
        paint::DrawTextAt(c.g, L"显存不可用", f.note, p.muted, x, baseline);
        return;
    }
    std::wstring usedText = FormatBytes(gpu.dedicatedUsageBytes, 1);
    std::wstring usedNumber;
    std::wstring usedUnit;
    SplitNumberUnit(usedText, usedNumber, usedUnit);
    paint::DrawTextAt(c.g, usedNumber, f.fieldValue, p.white, x, baseline);
    float cursor = x + paint::MeasureText(c.g, usedNumber, f.fieldValue);
    if (!usedUnit.empty()) {
        const std::wstring unitSuffix = L" " + usedUnit;
        paint::DrawTextAt(c.g, unitSuffix, f.fieldSuffix, p.mid, cursor, baseline);
        cursor += paint::MeasureText(c.g, unitSuffix, f.fieldSuffix);
    }
    if (gpu.dedicatedVideoMemoryBytes > 0) {
        const std::wstring totalSuffix =
            L" / " + FormatBytes(gpu.dedicatedVideoMemoryBytes, 1);
        paint::DrawTextAt(c.g, totalSuffix, f.fieldSuffix, p.mid, cursor, baseline);
    }
}

void DrawGpuCard(RenderContext& c, float top, double windowSeconds) {
    Graphics& g = c.g;
    UiFonts& f = c.fonts;
    const Palette& p = c.p;
    const std::size_t count = c.snap.gpus.size();
    const std::size_t rows = std::max(count, c.gpuRowSlots);
    DrawCard(c, kCardLeft, top, kCardWidth, static_cast<float>(rows) * kGpuRowHeight);

    if (count == 0) {
        for (std::size_t i = 0; i < rows; ++i) {
            const float rowTop = top + static_cast<float>(i) * kGpuRowHeight;
            const GraphicsState state = g.Save();
            g.TranslateTransform(kCardLeft, rowTop);
            if (i != 0) {
                DrawSeparator(g, 17.0f, 0.0f, 463.0f, 0.0f, p.rule);
            }
            paint::DrawIcon(g, paint::Icon::Gpu, 26.0f, 24.0f, 20.0f, p.gpu);
            paint::DrawTextAt(g, L"GPU " + std::to_wstring(i + 1), f.gpuTitle, p.white, 44.0f,
                              29.0f);
            paint::DrawTextAt(g, c.snap.detailsSampled ? L"不可用" : L"采样中…", f.model, p.mid,
                              144.0f, 28.5f);
            paint::DrawIcon(g, paint::Icon::ArrowRight, 458.0f, 24.0f, 14.0f, p.muted);
            paint::DrawTextAt(g, L"—", f.gpuValue, p.mid, 17.0f, 74.0f);
            g.Restore(state);
        }
        return;
    }

    for (std::size_t i = 0; i < count; ++i) {
        const GpuAdapterSample& gpu = c.snap.gpus[i];
        const float rowTop = top + static_cast<float>(i) * kGpuRowHeight;
        const GraphicsState state = g.Save();
        g.TranslateTransform(kCardLeft, rowTop);

        AddHit(c, kCardLeft, rowTop, kCardLeft + kCardWidth, rowTop + kGpuRowHeight, kHitGpu,
               static_cast<int>(i));
        if (i != 0) {
            DrawSeparator(g, 17.0f, 0.0f, 463.0f, 0.0f, p.rule);
        }

        paint::DrawIcon(g, paint::Icon::Gpu, 26.0f, 24.0f, 20.0f, p.gpu);
        paint::DrawTextAt(g, L"GPU " + std::to_wstring(i + 1), f.gpuTitle, p.white, 44.0f, 29.0f);

        const bool integrated = IsIntegratedGpu(gpu);
        paint::FillRoundedRect(g, 97.0f, 14.0f, 36.0f, 19.0f, 5.0f, WithAlpha(p.gpu, 28));
        paint::DrawTextAt(g, integrated ? L"核显" : L"独显", f.badge, p.gpu, 115.0f, 27.8f,
                          paint::HAlign::Center);
        paint::DrawTextAt(g, paint::Ellipsize(g, gpu.name, f.model, 292.0f), f.model, p.mid,
                          144.0f, 28.5f);
        paint::DrawIcon(g, paint::Icon::ArrowRight, 458.0f, 24.0f, 14.0f, p.muted);

        std::wstring number = L"—";
        bool showPercent = false;
        if (c.snap.detailsSampled && gpu.utilizationValid) {
            number = FormatFixed(gpu.utilizationPercent, 0);
            showPercent = true;
        }
        DrawPercentGroup(c, 17.0f, 74.0f, number, showPercent, true);
        const ThermalState thermal = ResolveGpuThermal(c.snap, i);
        DrawTemperatureInline(c, thermal, 101.0f, 112.0f, 71.0f);

        const std::uint64_t key = GpuHistoryKey(gpu.luidHigh, gpu.luidLow, i);
        const std::vector<HistoryReading> series =
            c.history.Series(HistorySeries::Gpu, key, windowSeconds);
        paint::DrawSparkline(g, series, RectF(175.0f, 39.0f, 133.0f, 37.0f), windowSeconds, 100.0,
                             p.gpu, p.muted, false, 1.55f, true, c.gapSeconds);
        DrawSeparator(g, 330.0f, 45.0f, 330.0f, 77.0f, p.rule);
        paint::DrawTextAt(g, L"显存", f.fieldLabel, p.muted, 350.0f, 54.0f);
        DrawVramValue(c, gpu, 350.0f, 75.0f);
        g.Restore(state);
    }
}

void DrawRateColumn(RenderContext& c, bool download, float x, float top) {
    Graphics& g = c.g;
    UiFonts& f = c.fonts;
    const Palette& p = c.p;
    const NetworkInterfaceSample* network = PrimaryNetwork(c.snap);
    const bool connected = network != nullptr && network->connected;
    const bool valid = connected && network->ratesValid;
    const Color ink = download ? p.down : p.up;
    paint::DrawIcon(g, download ? paint::Icon::Down : paint::Icon::Up, x + 7.0f, top + 54.0f,
                    15.0f, ink, 2.4f);
    paint::DrawTextAt(g, download ? L"下载" : L"上传", f.model, p.mid, x + 21.0f, top + 58.5f);
    std::wstring number = L"—";
    std::wstring unit;
    if (valid) {
        SplitNumberUnit(FormatByteRate(download ? network->receiveBytesPerSecond
                                                : network->transmitBytesPerSecond),
                        number, unit);
    }
    paint::DrawTextAt(g, number, f.netValue, p.white, x, top + 84.0f);
    if (!unit.empty()) {
        const float numberWidth = paint::MeasureText(g, number, f.netValue);
        paint::DrawTextAt(g, unit, f.netUnit, p.mid, x + numberWidth + 4.0f, top + 84.0f);
    }
    const std::vector<HistoryReading> series =
        c.history.Series(download ? HistorySeries::Download : HistorySeries::Upload, 0,
                         static_cast<double>(c.settings.panelHistorySec));
    const double maxValue = download ? kDownloadSparkMax : kUploadSparkMax;
    paint::DrawSparkline(g, series, RectF(x + 108.0f, top + 47.0f, 95.0f, 36.0f),
                         static_cast<double>(c.settings.panelHistorySec), maxValue, ink, p.muted,
                         false, 1.45f, false, c.gapSeconds);
}

void DrawNetworkCard(RenderContext& c, float top) {
    Graphics& g = c.g;
    UiFonts& f = c.fonts;
    const Palette& p = c.p;
    const GraphicsState state = g.Save();
    g.TranslateTransform(kCardLeft, top);
    DrawCard(c, 0.0f, 0.0f, kCardWidth, kNetworkHeight);
    AddHit(c, kCardLeft, top, kCardLeft + kCardWidth, top + kNetworkHeight, kHitNetwork);

    const NetworkInterfaceSample* network = PrimaryNetwork(c.snap);
    paint::DrawIcon(g, paint::Icon::Wifi, 26.0f, 23.0f, 20.0f, p.down, 2.2f);
    paint::DrawTextAt(g, L"网络", f.netTitle, p.white, 44.0f, 28.0f);
    std::wstring name = L"";
    if (network != nullptr) {
        name = network->name.empty() ? network->description : network->name;
    } else if (!c.snap.networkSampled) {
        name = L"采样中…";
    }
    if (!name.empty()) {
        paint::DrawTextAt(g, paint::Ellipsize(g, name, f.model, 260.0f), f.model, p.mid, 86.0f,
                          28.0f);
    }
    if (network != nullptr && !network->connected) {
        const float nameWidth = paint::MeasureText(g, paint::Ellipsize(g, name, f.model, 260.0f),
                                                   f.model);
        paint::FillRoundedRect(g, 86.0f + nameWidth + 7.0f, 14.0f, 52.0f, 18.0f, 9.0f,
                               WithAlpha(p.muted, 24));
        paint::DrawIcon(g, paint::Icon::BrokenLink, 86.0f + nameWidth + 17.0f, 23.0f, 12.0f,
                        p.muted);
        paint::DrawTextAt(g, L"已断开", f.badge, p.muted, 86.0f + nameWidth + 26.0f, 27.0f);
    }
    paint::DrawIcon(g, paint::Icon::ArrowRight, 458.0f, 23.0f, 14.0f, p.muted);

    // Rate columns: download starts at card-local X=17, upload at X=259.
    DrawRateColumn(c, true, 17.0f, 0.0f);
    DrawSeparator(g, 240.0f, 46.0f, 240.0f, 84.0f, p.rule);
    DrawRateColumn(c, false, 259.0f, 0.0f);
    DrawSeparator(g, 17.0f, 97.0f, 463.0f, 97.0f, p.rule);

    const bool connected = network != nullptr && network->connected;
    if (network == nullptr) {
        paint::DrawTextAt(g, c.snap.networkSampled ? L"不可用" : L"采样中…", f.model, p.muted,
                          17.0f, 120.0f);
    } else if (!connected) {
        paint::DrawTextAt(g, L"已断开", f.model, p.muted, 17.0f, 120.0f);
    } else {
        const std::wstring ipv4 = JoinStrings(network->ipv4Addresses, L" / ");
        const std::wstring ipv6 = JoinStrings(network->ipv6Addresses, L" / ");
        if (ipv4.empty() && ipv6.empty()) {
            paint::DrawTextAt(g, L"无 IP 地址", f.model, p.muted, 17.0f, 120.0f);
        } else {
            if (!ipv4.empty()) {
                paint::DrawTextAt(g, L"IPv4", f.note, p.muted, 17.0f, 120.0f);
                paint::DrawTextAt(g, paint::Ellipsize(g, ipv4, f.model, 184.0f), f.model, p.white,
                                  55.0f, 120.0f);
            }
            if (!ipv6.empty()) {
                paint::DrawTextAt(g, L"IPv6", f.note, p.muted, 259.0f, 120.0f);
                paint::DrawTextAt(g, paint::Ellipsize(g, ipv6, f.model, 166.0f), f.model, p.white,
                                  296.0f, 120.0f);
            }
        }
    }
    g.Restore(state);
}

void DrawFooter(RenderContext& c, float panelHeight) {
    Graphics& g = c.g;
    UiFonts& f = c.fonts;
    const Palette& p = c.p;
    const float top = panelHeight - 35.0f;
    AddHit(c, 14.0f, top, 309.0f, top + 32.0f, kHitSelf);
    paint::DrawIcon(g, paint::Icon::Pulse, 27.0f, top + 16.0f, 15.0f, p.muted);
    paint::DrawTextAt(g, L"自身开销", f.footer, p.muted, 43.0f, top + 20.0f);

    std::wstring selfCpu = L"—";
    if (c.snap.self.valid) {
        selfCpu = FormatFixed(c.snap.self.cpuPercent, 2) + L"%";
    }
    paint::DrawTextAt(g, L"CPU  " + selfCpu, f.footer, p.mid, 106.0f, top + 20.0f);
    SolidBrush separatorDot(p.muted);
    g.FillEllipse(&separatorDot, 181.0f - 1.1f, top + 16.0f - 1.1f, 2.2f, 2.2f);
    paint::DrawTextAt(g, L"内存  " + FormatBytes(c.snap.self.privateBytes, 1), f.footer, p.mid,
                      193.0f, top + 20.0f);
    paint::DrawIcon(g, paint::Icon::ArrowRight, 275.0f, top + 16.0f, 12.0f, p.muted);

    AddHit(c, 394.0f, top, 498.0f, top + 32.0f, kHitRange);
    paint::DrawIcon(g, paint::Icon::Clock, 433.0f, top + 16.0f, 14.0f, p.muted);
    paint::DrawTextAt(g, L"近 " + std::to_wstring(c.settings.panelHistorySec) + L" 秒", f.footer,
                      p.muted, 490.0f, top + 20.0f, paint::HAlign::Right);
}

struct InfoRow {
    std::wstring name;
    std::wstring value;
    Color color;
};

void DrawInfoRows(RenderContext& c, float y, const std::vector<InfoRow>& rows, float rowHeight) {
    if (rows.empty() || rowHeight <= 0.0f) {
        return;
    }
    Graphics& g = c.g;
    UiFonts& f = c.fonts;
    const Palette& p = c.p;
    DrawCard(c, 16.0f, y, 480.0f, static_cast<float>(rows.size()) * rowHeight);
    for (std::size_t i = 0; i < rows.size(); ++i) {
        const float rowY = y + static_cast<float>(i) * rowHeight;
        if (i != 0) {
            DrawSeparator(g, 34.0f, rowY, 478.0f, rowY, p.rule);
        }
        const float baseline = rowY + rowHeight / 2.0f + 4.8f;
        const std::wstring value = paint::Ellipsize(g, rows[i].value, f.info, 300.0f);
        const float valueWidth = paint::MeasureText(g, value, f.info);
        const float nameMax = std::max(30.0f, 444.0f - valueWidth - 16.0f);
        paint::DrawTextAt(g, paint::Ellipsize(g, rows[i].name, f.info, nameMax), f.info, p.mid,
                          34.0f, baseline);
        paint::DrawTextAt(g, value, f.info, rows[i].color, 478.0f, baseline, paint::HAlign::Right);
    }
}

void DrawSection(RenderContext& c, float y, const std::wstring& title, const std::wstring& tail) {
    paint::DrawTextAt(c.g, title, c.fonts.sectionTitle, c.p.mid, 19.0f, y);
    if (!tail.empty()) {
        paint::DrawTextAt(c.g, tail, c.fonts.sectionTail, c.p.muted, 492.0f, y,
                          paint::HAlign::Right);
    }
}

void DrawGraphCard(RenderContext& c, float y, float height, const std::wstring& label,
                   const std::wstring& stat, const Color& statColor,
                   const std::vector<HistoryReading>& series, double maxValue,
                   const std::wstring& maxLabel) {
    Graphics& g = c.g;
    UiFonts& f = c.fonts;
    const Palette& p = c.p;
    DrawCard(c, 16.0f, y, 480.0f, height);
    paint::DrawTextAt(g, label, f.graphTitle, p.white, 34.0f, y + 30.0f);
    paint::DrawTextAt(g, stat, f.graphStat, statColor, 478.0f, y + 31.0f, paint::HAlign::Right);
    paint::DrawTextAt(g, maxLabel, f.scale, p.muted, 34.0f, y + 55.0f);
    const double range = static_cast<double>(c.settings.panelHistorySec);
    paint::DrawSparkline(g, series, RectF(34.0f, y + 58.0f, 444.0f, height - 90.0f), range,
                         maxValue, statColor, p.muted, true, 2.0f, true, c.gapSeconds);
    paint::DrawTextAt(g, std::to_wstring(c.settings.panelHistorySec) + L" 秒前", f.note, p.muted,
                      34.0f, y + height - 13.0f);
    paint::DrawTextAt(g, c.paused ? L"暂停时" : L"现在", f.note, p.muted, 478.0f,
                      y + height - 13.0f, paint::HAlign::Right);
}

std::wstring PercentStat(bool valid, double value, int decimals) {
    if (!valid) {
        return L"—";
    }
    return FormatFixed(value, decimals) + L"%";
}

struct PrimaryRate {
    bool valid = false;
    double receive = 0.0;
    double transmit = 0.0;
};

PrimaryRate PrimaryNetworkRate(const Snapshot& snapshot) {
    PrimaryRate rate;
    const NetworkInterfaceSample* network = PrimaryNetwork(snapshot);
    if (network != nullptr && network->connected && network->ratesValid &&
        std::isfinite(network->receiveBytesPerSecond) &&
        std::isfinite(network->transmitBytesPerSecond)) {
        rate.valid = true;
        rate.receive = network->receiveBytesPerSecond;
        rate.transmit = network->transmitBytesPerSecond;
    }
    return rate;
}

void DrawCpuDetail(RenderContext& c) {
    Graphics& g = c.g;
    UiFonts& f = c.fonts;
    const Palette& p = c.p;
    const double range = static_cast<double>(c.settings.panelHistorySec);
    DrawGraphCard(c, 60.0f, 155.0f, L"CPU 占用率",
                  PercentStat(c.snap.cpu.valid, c.snap.cpu.percent, 1), p.cpu,
                  c.history.Series(HistorySeries::Cpu, 0, range), 100.0, L"100%");

    const HardwareInfo& hardware = GetHardwareInfo();
    std::wstring cpuName = hardware.cpu.name;
    if (cpuName.empty()) {
        cpuName = hardware.cpu.fullName;
    }
    if (cpuName.empty()) {
        cpuName = L"不可用";
    }
    const ThermalState thermal = ResolveCpuThermal(c.snap);
    std::vector<InfoRow> rows;
    rows.push_back({L"处理器", cpuName, p.white});
    if (thermal.hasReading) {
        std::wstring label = L"封装温度";
        if (!thermal.sensor.empty()) {
            label += L" · " + thermal.sensor;
        }
        rows.push_back({label, ThermalDetailText(thermal), ThermalColor(p, thermal.band)});
    } else {
        rows.push_back({L"封装温度", ThermalUnavailableReason(c.snap), p.muted});
    }
    DrawInfoRows(c, 225.0f, rows, 39.0f);

    const std::size_t totalCores = c.snap.cores.size();
    const int visible = static_cast<int>(std::min<std::size_t>(totalCores, kMaxVisibleCores));
    DrawSection(c, 337.0f,
                totalCores == 0 ? L"逻辑处理器"
                                : std::to_wstring(totalCores) + L" 个逻辑处理器",
                L"占用率  0 – 100%");
    DrawCard(c, 16.0f, 350.0f, 480.0f, 202.0f);
    if (visible == 0) {
        paint::DrawTextAt(g, c.snap.detailsSampled ? L"不可用" : L"采样中…", f.model, p.muted,
                          34.0f, 385.0f);
        return;
    }
    const int columns = visible > 32 ? 32 : std::min(16, visible);
    const int rowsCount = (visible + columns - 1) / columns;
    const float gap = 3.0f;
    const float cellWidth = (445.0f - (static_cast<float>(columns) - 1.0f) * gap) /
                            static_cast<float>(columns);
    const float top = 367.0f;
    const float barHeight = 58.0f;
    for (int i = 0; i < visible; ++i) {
        const int row = i / columns;
        const int col = i % columns;
        const float x = 33.0f + static_cast<float>(col) * (cellWidth + gap);
        const float y = top + static_cast<float>(row) * 91.0f;
        paint::FillRoundedRect(g, x, y, cellWidth, barHeight, 4.0f, p.rule);
        const double percent = std::clamp(c.snap.cores[static_cast<std::size_t>(i)], 0.0, 100.0);
        if (percent > 0.0) {
            // Preview uses value * 0.57 for the pixel height (100% => 57 DIP
            // of the 58 DIP track).
            const float clampedHeight =
                std::min(barHeight, static_cast<float>(percent) * 0.57f);
            const float height = std::max(1.0f, clampedHeight);
            paint::FillRoundedRect(g, x, y + barHeight - height, cellWidth, height,
                                   std::min(3.0f, height / 2.0f), p.cpu);
        }
        if (row < 2 || rowsCount <= 2) {
            paint::DrawTextAt(g, std::to_wstring(i), f.coreIndex, p.mid, x + cellWidth / 2.0f,
                              y + 75.0f, paint::HAlign::Center);
        }
    }
}

void DrawRamDetail(RenderContext& c) {
    Graphics& g = c.g;
    UiFonts& f = c.fonts;
    const Palette& p = c.p;
    const double range = static_cast<double>(c.settings.panelHistorySec);
    const bool valid = c.snap.memory.valid && c.snap.memory.totalBytes > 0;
    const double percent = MemoryPercentValue(c.snap);
    DrawGraphCard(c, 60.0f, 180.0f, L"内存占用率", PercentStat(valid, percent, 1), p.ram,
                  c.history.Series(HistorySeries::Memory, 0, range), 100.0, L"100%");
    DrawSection(c, 273.0f, L"物理内存",
                valid ? FormatBytes(c.snap.memory.totalBytes, 1) : L"—");
    DrawCard(c, 16.0f, 289.0f, 480.0f, 94.0f);
    paint::FillRoundedRect(g, 34.0f, 312.0f, 444.0f, 10.0f, 5.0f, p.rule);
    if (valid && percent > 0.0) {
        paint::FillRoundedRect(g, 34.0f, 312.0f, 444.0f * static_cast<float>(percent / 100.0),
                               10.0f, 5.0f, p.ram);
    }
    SolidBrush usedDot(p.ram);
    g.FillEllipse(&usedDot, 38.0f - 3.5f, 352.0f - 3.5f, 7.0f, 7.0f);
    SolidBrush freeDot(p.muted);
    g.FillEllipse(&freeDot, 298.0f - 3.5f, 352.0f - 3.5f, 7.0f, 7.0f);
    const double usedGb = static_cast<double>(c.snap.memory.usedBytes) / 1073741824.0;
    const double freeGb = static_cast<double>(c.snap.memory.availableBytes) / 1073741824.0;
    wchar_t usedText[96]{};
    wchar_t freeText[96]{};
    StringCchPrintfW(usedText, _countof(usedText), L"已用  %.1f GB", usedGb);
    StringCchPrintfW(freeText, _countof(freeText), L"可用  %.1f GB", freeGb);
    paint::DrawTextAt(g, valid ? usedText : L"已用  —", f.selfTitle, p.white, 50.0f, 357.0f);
    paint::DrawTextAt(g, valid ? freeText : L"可用  —", f.selfTitle, p.white, 311.0f, 357.0f);

    DrawSection(c, 419.0f, L"设备信息", L"");
    std::vector<InfoRow> rows;
    const HardwareInfo& hardware = GetHardwareInfo();
    if (!hardware.systemModel.empty()) {
        rows.push_back({L"设备型号", hardware.systemModel, p.white});
    }
    rows.push_back({L"总容量", valid ? FormatBytes(c.snap.memory.totalBytes, 1) : L"不可用",
                    valid ? p.white : p.muted});
    DrawInfoRows(c, 435.0f, rows, 51.0f);
}

void DrawGpuDetail(RenderContext& c) {
    Graphics& g = c.g;
    UiFonts& f = c.fonts;
    const Palette& p = c.p;
    const std::size_t index = static_cast<std::size_t>(std::max(0, c.detailGpu));
    if (index >= c.snap.gpus.size()) {
        paint::DrawTextAt(g, L"显卡不可用", f.graphTitle, p.muted, 34.0f, 100.0f);
        return;
    }
    const GpuAdapterSample& gpu = c.snap.gpus[index];
    const double range = static_cast<double>(c.settings.panelHistorySec);
    const bool utilizationValid = c.snap.detailsSampled && gpu.utilizationValid;
    DrawGraphCard(c, 60.0f, 168.0f, L"GPU 占用率",
                  PercentStat(utilizationValid, gpu.utilizationPercent, 0), p.gpu,
                  c.history.Series(HistorySeries::Gpu,
                                   GpuHistoryKey(gpu.luidHigh, gpu.luidLow, index), range),
                  100.0, L"100%");
    DrawSection(c, 262.0f, gpu.name.empty() ? L"显卡" : gpu.name, L"");

    std::vector<InfoRow> rows;
    if (gpu.memoryValid) {
        rows.push_back({L"专用显存",
                        FormatBytes(gpu.dedicatedUsageBytes, 1) + L" / " +
                            FormatBytes(gpu.dedicatedVideoMemoryBytes, 1),
                        p.white});
        rows.push_back({L"共享显存", FormatBytes(gpu.sharedUsageBytes, 1), p.white});
    } else {
        rows.push_back({L"专用显存", c.snap.detailsSampled ? L"不可用" : L"采样中…",
                        p.muted});
    }
    const ThermalState thermal = ResolveGpuThermal(c.snap, index);
    if (thermal.hasReading) {
        std::wstring label = L"核心温度";
        if (!thermal.sensor.empty()) {
            label += L" · " + thermal.sensor;
        }
        rows.push_back({label, ThermalDetailText(thermal), ThermalColor(p, thermal.band)});
    } else {
        rows.push_back({L"核心温度", ThermalUnavailableReason(c.snap), p.muted});
    }
    const std::wstring driver = !gpu.shortDriverVersion.empty()
                                    ? gpu.shortDriverVersion
                                    : gpu.driverVersion;
    rows.push_back({L"驱动版本", driver.empty() ? L"不可用" : driver,
                    driver.empty() ? p.muted : p.white});
    if (!gpu.shortDriverVersion.empty() && !gpu.driverVersion.empty()) {
        rows.push_back({L"Windows 驱动版本", gpu.driverVersion, p.white});
    }
    if (gpu.vendorId == 0x10DE || !gpu.cudaVersion.empty()) {
        rows.push_back({L"CUDA 版本", gpu.cudaVersion.empty() ? L"不可用" : gpu.cudaVersion,
                        gpu.cudaVersion.empty() ? p.muted : p.white});
    }

    const float preferred = IsIntegratedGpu(gpu) ? 54.0f : 45.0f;
    const float available = std::max(20.0f, 596.0f - 279.0f);
    const float rowHeight = std::min(preferred, available / static_cast<float>(rows.size()));
    DrawInfoRows(c, 279.0f, rows, rowHeight);
}

struct NetworkAddressRow {
    std::wstring label;
    std::wstring value;
    bool muted = false;
};

struct NetworkAdapterCard {
    std::wstring name;
    std::wstring description;
    std::wstring typeLabel;
    std::wstring status;
    bool connected = false;
    std::vector<NetworkAddressRow> addresses;
    float height = 0.0f;
};

std::vector<NetworkAdapterCard> BuildNetworkAdapterCards(const Snapshot& snapshot) {
    std::vector<NetworkAdapterCard> cards;
    cards.reserve(snapshot.networks.size());
    for (const NetworkInterfaceSample& network : snapshot.networks) {
        NetworkAdapterCard card;
        card.name = network.name.empty() ? network.description : network.name;
        if (card.name.empty()) {
            card.name = L"网络适配器";
        }
        if (!network.description.empty() && network.description != card.name) {
            card.description = network.description;
        }
        card.typeLabel = network.hardware ? L"物理网卡" : L"虚拟网卡";
        card.connected = network.connected;
        card.status = network.connected ? L"已连接" : L"已断开";
        if (network.connected) {
            const std::wstring ipv4 = JoinStrings(network.ipv4Addresses, L" / ");
            const std::wstring ipv6 = JoinStrings(network.ipv6Addresses, L" / ");
            if (!ipv4.empty()) {
                card.addresses.push_back({L"IPv4", ipv4, false});
            }
            if (!ipv6.empty()) {
                card.addresses.push_back({L"IPv6", ipv6, false});
            }
            if (card.addresses.empty()) {
                card.addresses.push_back({L"IP 地址", L"无 IP 地址", true});
            }
        } else {
            card.addresses.push_back({L"IP 地址", L"未连接", true});
        }
        card.height = kNetworkCardHeaderHeight +
                      static_cast<float>(card.addresses.size()) * kNetworkAddressRowHeight +
                      kNetworkCardBottomPadding;
        cards.push_back(std::move(card));
    }
    return cards;
}

float NetworkCardsBottom(const std::vector<NetworkAdapterCard>& cards) {
    if (cards.empty()) {
        return kNetworkListTop + 64.0f + kNetworkListBottomPadding;
    }
    float bottom = kNetworkListTop;
    for (const NetworkAdapterCard& card : cards) {
        bottom += card.height + kNetworkCardGap;
    }
    return bottom - kNetworkCardGap + kNetworkListBottomPadding;
}

float NetworkContentBottom(const Snapshot& snapshot) {
    return NetworkCardsBottom(BuildNetworkAdapterCards(snapshot));
}

void DrawNetworkDetail(RenderContext& c) {
    Graphics& g = c.g;
    UiFonts& f = c.fonts;
    const Palette& p = c.p;
    const std::vector<NetworkAdapterCard> cards = BuildNetworkAdapterCards(c.snap);
    const float contentBottom = NetworkCardsBottom(cards);
    const double range = static_cast<double>(c.settings.panelHistorySec);
    const PrimaryRate rate = PrimaryNetworkRate(c.snap);

    // The adapter list can be much taller than the 608 DIP detail panel. Keep
    // the header fixed and scroll the entire content area (graphs included).
    // GDI+ clipping handles shapes and the GDI text pass gets the matching
    // device clip from Paint (ClearType is emitted after the GDI+ bitmap).
    const GraphicsState viewportState = g.Save();
    g.SetClip(RectF(0.0f, kScrollViewportTop, kLogicalWidth, kDetailHeight - kScrollViewportTop),
              Gdiplus::CombineModeReplace);
    g.TranslateTransform(0.0f, -c.networkScroll);

    DrawGraphCard(c, 60.0f, 138.0f, L"下载",
                  rate.valid ? FormatByteRate(rate.receive) : L"—", p.down,
                  c.history.Series(HistorySeries::Download, 0, range), kDownloadSparkMax,
                  L"3 MB/s");
    DrawGraphCard(c, 208.0f, 138.0f, L"上传",
                  rate.valid ? FormatByteRate(rate.transmit) : L"—", p.up,
                  c.history.Series(HistorySeries::Upload, 0, range), kUploadSparkMax,
                  L"256 KB/s");
    int connectedCount = 0;
    for (const NetworkAdapterCard& card : cards) {
        connectedCount += card.connected ? 1 : 0;
    }
    const std::wstring sectionTail =
        cards.empty() ? std::wstring()
                      : L"已连接 " + std::to_wstring(connectedCount) + L" / " +
                            std::to_wstring(cards.size());
    DrawSection(c, 377.0f, L"网络适配器", sectionTail);

    float y = kNetworkListTop;
    if (cards.empty()) {
        DrawCard(c, 16.0f, y, 480.0f, 64.0f);
        paint::DrawTextAt(g, c.snap.networkSampled ? L"未检测到网络适配器" : L"采样中…",
                          f.info, p.muted, 34.0f, y + 38.0f);
    } else {
        for (std::size_t i = 0; i < cards.size(); ++i) {
            const NetworkAdapterCard& card = cards[i];
            DrawCard(c, 16.0f, y, 480.0f, card.height);

            const float badgeTop = y + 11.0f;
            paint::FillRoundedRect(g, 30.0f, badgeTop, 26.0f, 26.0f, 8.0f, p.soft);
            paint::DrawTextAt(g, std::to_wstring(i + 1), f.small, p.mid, 43.0f,
                              badgeTop + 17.5f, paint::HAlign::Center);

            const Color statusColor = card.connected ? p.live : p.muted;
            const float statusWidth = paint::MeasureText(g, card.status, f.small) + 20.0f;
            const float statusLeft = 482.0f - statusWidth;
            paint::FillRoundedRect(g, statusLeft, y + 10.0f, statusWidth, 22.0f, 11.0f,
                                   WithAlpha(statusColor, 24));
            paint::DrawTextAt(g, card.status, f.small, statusColor, 472.0f, y + 25.0f,
                              paint::HAlign::Right);

            const float nameMax = std::max(40.0f, statusLeft - 8.0f - 64.0f);
            paint::DrawTextAt(g, paint::Ellipsize(g, card.name, f.cardTitle, nameMax),
                              f.cardTitle, p.white, 64.0f, y + 28.0f);

            const float typeWidth = paint::MeasureText(g, card.typeLabel, f.small);
            if (!card.description.empty()) {
                const float descriptionMax =
                    std::max(40.0f, 482.0f - typeWidth - 12.0f - 64.0f);
                paint::DrawTextAt(g,
                                  paint::Ellipsize(g, card.description, f.small, descriptionMax),
                                  f.small, p.muted, 64.0f, y + 48.0f);
            }
            paint::DrawTextAt(g, card.typeLabel, f.small, p.mid, 482.0f, y + 48.0f,
                              paint::HAlign::Right);

            for (std::size_t r = 0; r < card.addresses.size(); ++r) {
                const float rowTop = y + kNetworkCardHeaderHeight +
                                     static_cast<float>(r) * kNetworkAddressRowHeight;
                DrawSeparator(g, 30.0f, rowTop, 482.0f, rowTop, p.rule);
                const float baseline =
                    rowTop + kNetworkAddressRowHeight / 2.0f + 4.8f;
                const NetworkAddressRow& row = card.addresses[r];
                const std::wstring value = paint::Ellipsize(g, row.value, f.info, 360.0f);
                const float valueWidth = paint::MeasureText(g, value, f.info);
                const float labelMax = std::max(40.0f, 452.0f - valueWidth - 16.0f);
                paint::DrawTextAt(g, paint::Ellipsize(g, row.label, f.info, labelMax), f.info,
                                  p.muted, 30.0f, baseline);
                paint::DrawTextAt(g, value, f.info, row.muted ? p.muted : p.white, 482.0f,
                                  baseline, paint::HAlign::Right);
            }
            y += card.height + kNetworkCardGap;
        }
        y -= kNetworkCardGap;
    }
    g.Restore(viewportState);

    const float maxScroll = std::max(0.0f, contentBottom - kDetailHeight);
    if (maxScroll > 0.0f) {
        const float trackTop = 64.0f;
        const float trackHeight = std::max(1.0f, kDetailHeight - 80.0f);
        const float viewportHeight = kDetailHeight - kScrollViewportTop;
        const float contentSpan = std::max(1.0f, contentBottom - kScrollViewportTop);
        const float thumbHeight =
            std::clamp(trackHeight * viewportHeight / contentSpan, 36.0f, trackHeight);
        const float thumbTop =
            trackTop + (trackHeight - thumbHeight) *
                           std::clamp(c.networkScroll / maxScroll, 0.0f, 1.0f);
        paint::FillRoundedRect(g, 501.0f, trackTop, 3.0f, trackHeight, 1.5f,
                               WithAlpha(p.muted, 48));
        paint::FillRoundedRect(g, 500.0f, thumbTop, 5.0f, thumbHeight, 2.5f,
                               WithAlpha(p.mid, 190));
    }
}
void DrawSelfDetail(RenderContext& c) {
    Graphics& g = c.g;
    UiFonts& f = c.fonts;
    const Palette& p = c.p;
    DrawCard(c, 16.0f, 60.0f, 480.0f, 90.0f);
    paint::DrawLogo(g, 34.0f, 88.0f, 30.0f);
    paint::DrawTextAt(g, L"WindowsMonitor", f.selfBrand, p.white, 82.0f, 101.0f);
    paint::DrawTextAt(g, L"v" + std::wstring(kVersion), f.selfVersion, p.mid, 82.0f, 124.0f);

    DrawSection(c, 185.0f, L"进程资源占用", L"");
    std::vector<InfoRow> resourceRows;
    resourceRows.push_back({L"CPU",
                            c.snap.self.valid ? FormatFixed(c.snap.self.cpuPercent, 2) + L"%"
                                              : L"—",
                            c.snap.self.valid ? p.white : p.muted});
    resourceRows.push_back({L"私有内存", FormatBytes(c.snap.self.privateBytes, 1), p.white});
    resourceRows.push_back({L"GDI 对象", std::to_wstring(c.snap.self.gdiObjects), p.white});
    resourceRows.push_back({L"USER 对象", std::to_wstring(c.snap.self.userObjects), p.white});
    DrawInfoRows(c, 202.0f, resourceRows, 49.0f);

    DrawSection(c, 436.0f, L"采样", L"");
    std::vector<InfoRow> samplingRows;
    samplingRows.push_back({L"刷新间隔",
                            c.settings.intervalMs == 1000 ? L"1 秒" : L"2 秒", p.white});
    samplingRows.push_back({L"状态", c.paused ? L"已暂停" : L"正在采样",
                            c.paused ? p.hot : p.live});
    DrawInfoRows(c, 451.0f, samplingRows, 46.0f);
}

void DrawSegmented(RenderContext& c, float y, const std::vector<std::wstring>& labels,
                   int selected, int command) {
    if (labels.empty()) {
        return;
    }
    Graphics& g = c.g;
    UiFonts& f = c.fonts;
    const Palette& p = c.p;
    const float width = 446.0f;
    const float optionWidth = width / static_cast<float>(labels.size());
    paint::FillRoundedRect(g, 33.0f, y, width, 36.0f, 8.0f, p.bg);
    paint::DrawRoundedOutline(g, 33.0f, y, width, 36.0f, 8.0f, p.rule);
    for (std::size_t i = 0; i < labels.size(); ++i) {
        const float x = 33.0f + static_cast<float>(i) * optionWidth;
        if (static_cast<int>(i) == selected) {
            paint::FillRoundedRect(g, x + 3.0f, y + 3.0f, optionWidth - 6.0f, 30.0f, 6.0f,
                                   p.soft);
            paint::DrawRoundedOutline(g, x + 3.0f, y + 3.0f, optionWidth - 6.0f, 30.0f, 6.0f,
                                      p.outline);
        }
        Font& font = static_cast<int>(i) == selected ? f.optionBold : f.option;
        const Color color = static_cast<int>(i) == selected ? p.accent : p.mid;
        paint::DrawTextAt(g, paint::Ellipsize(g, labels[i], font, optionWidth - 14.0f), font,
                          color, x + optionWidth / 2.0f, y + 23.0f, paint::HAlign::Center);
        AddHit(c, x, y, x + optionWidth, y + 36.0f, command, static_cast<int>(i));
    }
}

void DrawSettingsDetail(RenderContext& c) {
    Graphics& g = c.g;
    UiFonts& f = c.fonts;
    const Palette& p = c.p;
    DrawCard(c, 16.0f, 60.0f, 480.0f, 443.0f);

    const std::vector<std::wstring> themeLabels = {L"深色 · Dracula", L"浅色 · 蓝白"};
    const std::vector<std::wstring> modeLabels = {L"全部指标", L"仅网速", L"仅硬件"};
    std::vector<std::wstring> gpuLabels;
    if (c.snap.gpus.empty()) {
        gpuLabels.push_back(L"暂无显卡");
    } else {
        for (std::size_t i = 0; i < c.snap.gpus.size() && i < 4; ++i) {
            if (c.snap.gpus.size() <= 2) {
                gpuLabels.push_back(L"GPU " + std::to_wstring(i + 1) +
                                    (IsIntegratedGpu(c.snap.gpus[i]) ? L" · 核显" : L" · 独显"));
            } else {
                gpuLabels.push_back(L"GPU " + std::to_wstring(i + 1));
            }
        }
    }
    const int gpuCount = c.snap.gpus.empty() ? 1 : static_cast<int>(gpuLabels.size());
    const int gpuSelected = std::min(
        ResolveTaskbarGpuIndex(c.snap.gpus, c.settings.taskbarGpu),
        std::max(0, gpuCount - 1));
    const std::vector<std::wstring> intervalLabels = {L"1 秒", L"2 秒"};
    const std::vector<std::wstring> rangeLabels = {L"30 秒", L"60 秒"};

    const struct SettingRow {
        const wchar_t* title;
        const std::vector<std::wstring>* labels;
        int selected;
        int command;
    } rows[] = {
        {L"主题", &themeLabels, c.light ? 1 : 0, kHitOptionTheme},
        {L"任务栏显示", &modeLabels, c.settings.taskbarMode, kHitOptionTaskbarMode},
        {L"任务栏 GPU", &gpuLabels, gpuSelected, kHitOptionTaskbarGpu},
        {L"刷新间隔", &intervalLabels, c.settings.intervalMs == 2000 ? 1 : 0,
         kHitOptionInterval},
        {L"曲线时间范围", &rangeLabels, c.settings.panelHistorySec == 60 ? 1 : 0,
         kHitOptionHistory},
    };
    for (int i = 0; i < 5; ++i) {
        const float rowTop = 60.0f + static_cast<float>(i) * 85.0f;
        paint::DrawTextAt(g, rows[i].title, f.settingsTitle, p.white, 34.0f, rowTop + 29.0f);
        DrawSegmented(c, rowTop + 42.0f, *rows[i].labels, rows[i].selected, rows[i].command);
    }

    DrawCard(c, 16.0f, 515.0f, 480.0f, 68.0f);
    AddHit(c, 16.0f, 515.0f, 496.0f, 583.0f, kHitSelf);
    paint::DrawIcon(g, paint::Icon::Pulse, 45.0f, 549.0f, 19.0f, p.mid);
    paint::DrawTextAt(g, L"自身开销与版本", f.selfTitle, p.white, 68.0f, 554.0f);
    paint::DrawTextAt(g, L"v" + std::wstring(kVersion), f.selfVersion, p.mid, 448.0f, 554.0f,
                      paint::HAlign::Right);
    paint::DrawIcon(g, paint::Icon::ArrowRight, 471.0f, 549.0f, 14.0f, p.mid);
}

}  // namespace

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
                  const UiSettings& settings, bool lightTheme, const RECT& anchor,
                  bool anchorValid, bool openSettings) {
    if (!EnsureCreated()) {
        return;
    }
    snapshot_ = snapshot;
    paused_ = paused;
    history_ = &history;
    settings_ = settings;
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
                    const UiSettings& settings, bool lightTheme) {
    snapshot_ = snapshot;
    paused_ = paused;
    history_ = &history;
    settings_ = settings;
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
    return std::max(0.0f, NetworkContentBottom(snapshot_) - kDetailHeight);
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
    Graphics graphics(&bitmap);
    graphics.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
    graphics.SetTextRenderingHint(Gdiplus::TextRenderingHintAntiAliasGridFit);
    graphics.SetPageUnit(UnitPixel);
    const float scale = static_cast<float>(dpi_) / 96.0f;
    graphics.ScaleTransform(scale, scale);
    const float panelWidth = static_cast<float>(pixelWidth) / scale;
    const float panelHeight = static_cast<float>(pixelHeight) / scale;

    // The opaque flyout draws all text with native GDI ClearType. GDI+ text
    // aliasing looked thin and fuzzy at non-integer DPI scales. Text operations
    // are collected while shapes render, then flushed into the same off-screen
    // buffer before a single BitBlt to the window.
    paint::BeginGdiTextPass(textDc, scale);

    const Palette palette = MakePalette(lightTheme_);
    UiFonts fonts;
    hitTargets_.clear();

    // Fill the full client first so the outermost pixel row never retains
    // uninitialised/recycled bitmap memory. SetWindowRgn provides the rounded
    // window silhouette.
    graphics.Clear(palette.bg);
    paint::FillRoundedRect(graphics, 0.0f, 0.0f, panelWidth, panelHeight, kWindowRadius,
                           palette.bg);
    paint::DrawRoundedOutline(graphics, 0.5f, 0.5f, panelWidth - 1.0f, panelHeight - 1.0f,
                              kWindowRadius, palette.outline, 1.0f);

    static const SampleHistory kEmptyHistory;
    RenderContext context{graphics,
                          fonts,
                          palette,
                          snapshot_,
                          history_ != nullptr ? *history_ : kEmptyHistory,
                          settings_,
                          paused_,
                          lightTheme_,
                          detailGpu_,
                          gpuRowSlots_,
                          hitTargets_,
                          GapThresholdSeconds()};

    DrawHeader(context, page_);
    const bool clippedScrollView = page_ == FlyoutPage::Network;
    if (clippedScrollView) {
        networkScroll_ = std::clamp(networkScroll_, 0.0f, NetworkMaxScroll());
        context.networkScroll = networkScroll_;
        RECT textClip{0, static_cast<LONG>(std::lround(kScrollViewportTop * scale)), pixelWidth,
                      pixelHeight};
        paint::SetGdiTextClip(&textClip);
    }
    switch (page_) {
        case FlyoutPage::Main: {
            DrawTopCard(context, true, 16.0f, 60.0f);
            DrawTopCard(context, false, 261.0f, 60.0f);
            const float gpuTop = 242.0f;
            DrawGpuCard(context, gpuTop, static_cast<double>(settings_.panelHistorySec));
            const float rows = static_cast<float>(gpuRowSlots_);
            const float networkTop = gpuTop + rows * kGpuRowHeight + 10.0f;
            DrawNetworkCard(context, networkTop);
            DrawFooter(context, panelHeight);
            break;
        }
        case FlyoutPage::Cpu:
            DrawCpuDetail(context);
            break;
        case FlyoutPage::Memory:
            DrawRamDetail(context);
            break;
        case FlyoutPage::Gpu:
            DrawGpuDetail(context);
            break;
        case FlyoutPage::Network:
            DrawNetworkDetail(context);
            break;
        case FlyoutPage::Self:
            DrawSelfDetail(context);
            break;
        case FlyoutPage::Settings:
            DrawSettingsDetail(context);
            break;
    }
    if (clippedScrollView) {
        paint::SetGdiTextClip(nullptr);
    }

    if (hoverCommand_ != 0) {
        for (const FlyoutHitTarget& hit : hitTargets_) {
            if (hit.command == hoverCommand_ && hit.value == hoverValue_) {
                const float height = hit.bottom - hit.top;
                const float radius = height >= 44.0f ? 12.0f : 8.0f;
                paint::FillRoundedRect(graphics, hit.left, hit.top, hit.right - hit.left,
                                       hit.bottom - hit.top, radius, WithAlpha(palette.accent, 18));
                break;
            }
        }
    }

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
