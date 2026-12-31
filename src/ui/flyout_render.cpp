#include "ui/flyout_render_internal.h"

#include "core/vnt_state.h"

#include <strsafe.h>

#include <algorithm>
#include <cmath>
#include <string>
#include <utility>
#include <vector>

namespace wm {
void AddHit(RenderContext& c, float left, float top, float right, float bottom, int command,
            int value) {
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
        case FlyoutPage::Vnt:
            return L"组网";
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
        const ThermalState thermal = ResolveCpuThermal(c.snap, c.hardware);
        DrawTemperatureInline(c, thermal, 164.0f, 175.0f, 71.0f);
        const std::wstring model = c.hardware != nullptr && !c.hardware->cpu.name.empty()
                                       ? c.hardware->cpu.name
                                       : L"CPU 型号不可用";
        paint::DrawTextAt(g, paint::Ellipsize(g, model, f.model, 198.0f), f.model, p.mid, 17.0f,
                          97.0f);
    } else {
        std::wstring number = L"—";
        bool showPercent = false;
        if (const auto memoryPercent = MemoryUsagePercent(c.snap)) {
            number = FormatFixed(*memoryPercent, 1);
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
    SplitValueUnit(usedText, usedNumber, usedUnit);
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
        SplitValueUnit(FormatByteRate(download ? network->receiveBytesPerSecond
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

void DrawGraphCard(RenderContext& c, float x, float y, float width, float height,
                   const std::wstring& label, const std::wstring& stat, const Color& statColor,
                   const std::vector<HistoryReading>& series, double maxValue,
                   const std::wstring& maxLabel) {
    Graphics& g = c.g;
    UiFonts& f = c.fonts;
    const Palette& p = c.p;
    // 18 DIP inset keeps the full-width detail cards pixel-identical to the
    // original layout; compact cards reuse the same rhythm in half the width.
    const float left = x + 18.0f;
    const float right = x + width - 18.0f;
    DrawCard(c, x, y, width, height);
    paint::DrawTextAt(g, label, f.graphTitle, p.white, left, y + 30.0f);
    const float labelWidth = paint::MeasureText(g, label, f.graphTitle);
    const float statMax = std::max(0.0f, right - left - labelWidth - 8.0f);
    paint::DrawTextAt(g, paint::Ellipsize(g, stat, f.graphStat, statMax), f.graphStat, statColor,
                      right, y + 31.0f, paint::HAlign::Right);
    paint::DrawTextAt(g, maxLabel, f.scale, p.muted, left, y + 55.0f);
    const double range = static_cast<double>(c.settings.panelHistorySec);
    paint::DrawSparkline(g, series, RectF(left, y + 58.0f, std::max(1.0f, width - 36.0f),
                                          height - 90.0f),
                         range, maxValue, statColor, p.muted, true, 2.0f, true, c.gapSeconds);
    paint::DrawTextAt(g, std::to_wstring(c.settings.panelHistorySec) + L" 秒前", f.note, p.muted,
                      left, y + height - 13.0f);
    paint::DrawTextAt(g, c.paused ? L"暂停时" : L"现在", f.note, p.muted, right,
                      y + height - 13.0f, paint::HAlign::Right);
}

std::wstring PercentStat(bool valid, double value, int decimals) {
    if (!valid) {
        return L"—";
    }
    return FormatFixed(value, decimals) + L"%";
}

void DrawInterfaceMetricEditor(Graphics& graphics, UiFonts& fonts, const Palette& p,
                               const InterfaceMetricEditorState& editor,
                               std::vector<FlyoutHitTarget>& hits, float panelHeight) {
    constexpr float kLeft = 40.0f;
    constexpr float kWidth = 432.0f;
    constexpr float kHeight = 224.0f;
    const float kTop = std::max(kHeaderHeight + 16.0f, (panelHeight - kHeight) / 2.0f);
    const float kInnerLeft = kLeft + 24.0f;
    const float kInnerWidth = kWidth - 48.0f;
    const float kButtonTop = kTop + 166.0f;
    constexpr float kButtonHeight = 36.0f;

    // The scrim makes it clear that the underlying network page is inactive
    // while the in-flyout editor owns the keyboard.
    SolidBrush scrim(Color(132, 0, 0, 0));
    graphics.FillRectangle(&scrim, -2.0f, -2.0f, kLogicalWidth + 4.0f, panelHeight + 4.0f);
    paint::FillRoundedRect(graphics, kLeft, kTop, kWidth, kHeight, 14.0f, p.card);
    paint::DrawRoundedOutline(graphics, kLeft + 0.5f, kTop + 0.5f, kWidth - 1.0f,
                              kHeight - 1.0f, 14.0f, p.outline, 1.0f);

    paint::DrawTextAt(graphics, L"设置接口跃点", fonts.graphTitle, p.white, kInnerLeft,
                      kTop + 34.0f);
    std::wstring current = editor.adapterName.empty() ? L"网络适配器" : editor.adapterName;
    current += L"  ·  当前 IPv4 " + FormatInterfaceMetric(editor.ipv4) + L" / IPv6 " +
               FormatInterfaceMetric(editor.ipv6);
    paint::DrawTextAt(graphics,
                      paint::Ellipsize(graphics, current, fonts.model, kInnerWidth), fonts.model,
                      p.mid, kInnerLeft, kTop + 56.0f);
    paint::DrawTextAt(graphics, L"1–9999，越小越优先 · 同时更新可用的 IPv4 / IPv6",
                      fonts.small, p.muted, kInnerLeft, kTop + 79.0f);

    const float kInputTop = kTop + 90.0f;
    constexpr float kInputHeight = 42.0f;
    paint::FillRoundedRect(graphics, kInnerLeft, kInputTop, kInnerWidth, kInputHeight, 8.0f,
                           p.bg);
    paint::DrawRoundedOutline(graphics, kInnerLeft + 0.5f, kInputTop + 0.5f, kInnerWidth - 1.0f,
                              kInputHeight - 1.0f, 8.0f, WithAlpha(p.accent, 170), 1.2f);
    const float kInputTextLeft = kInnerLeft + 14.0f;
    const float inputBaseline = kInputTop + 28.0f;
    if (editor.input.empty()) {
        paint::DrawTextAt(graphics, L"输入跃点数", fonts.info, p.muted, kInputTextLeft,
                          inputBaseline);
    } else {
        paint::DrawTextAt(graphics, editor.input, fonts.fieldValue, p.white, kInputTextLeft,
                          inputBaseline);
        const float cursorX =
            kInputTextLeft + paint::MeasureText(graphics, editor.input, fonts.fieldValue) + 2.0f;
        paint::FillRoundedRect(graphics, cursorX, kInputTop + 11.0f, 1.6f, 20.0f, 0.8f, p.accent);
    }

    if (!editor.error.empty()) {
        paint::DrawTextAt(graphics,
                          paint::Ellipsize(graphics, editor.error, fonts.small, kInnerWidth),
                          fonts.small, p.hot, kInnerLeft, kTop + 151.0f);
    }

    auto addButton = [&hits, kButtonTop](float left, float width, int command) {
        FlyoutHitTarget hit;
        hit.left = left;
        hit.top = kButtonTop;
        hit.right = left + width;
        hit.bottom = kButtonTop + kButtonHeight;
        hit.command = command;
        hits.push_back(hit);
    };

    paint::FillRoundedRect(graphics, kInnerLeft, kButtonTop, 126.0f, kButtonHeight, 9.0f,
                           p.soft);
    paint::DrawRoundedOutline(graphics, kInnerLeft + 0.5f, kButtonTop + 0.5f, 125.0f,
                              kButtonHeight - 1.0f, 9.0f, p.rule, 1.0f);
    paint::DrawTextAt(graphics, L"恢复自动", fonts.option, p.mid, kInnerLeft + 63.0f,
                      kButtonTop + 23.0f, paint::HAlign::Center);
    addButton(kInnerLeft, 126.0f, kHitMetricAuto);

    paint::FillRoundedRect(graphics, 266.0f, kButtonTop, 78.0f, kButtonHeight, 9.0f, p.soft);
    paint::DrawRoundedOutline(graphics, 266.5f, kButtonTop + 0.5f, 77.0f, kButtonHeight - 1.0f,
                              9.0f, p.rule, 1.0f);
    paint::DrawTextAt(graphics, L"取消", fonts.option, p.mid, 305.0f, kButtonTop + 23.0f,
                      paint::HAlign::Center);
    addButton(266.0f, 78.0f, kHitMetricCancel);

    paint::FillRoundedRect(graphics, 354.0f, kButtonTop, 94.0f, kButtonHeight, 9.0f,
                           WithAlpha(p.accent, 42));
    paint::DrawRoundedOutline(graphics, 354.5f, kButtonTop + 0.5f, 93.0f, kButtonHeight - 1.0f,
                              9.0f, p.accent, 1.0f);
    paint::DrawTextAt(graphics, L"保存", fonts.optionBold, p.accent, 401.0f,
                      kButtonTop + 23.0f, paint::HAlign::Center);
    addButton(354.0f, 94.0f, kHitMetricSave);
}

void RenderFlyout(const FlyoutRenderInput& input, std::vector<FlyoutHitTarget>& hits) {
    Graphics& graphics = input.graphics;
    const Palette palette = MakePalette(input.lightTheme);
    UiFonts fonts;
    hits.clear();

    const float panelWidth = static_cast<float>(input.pixelWidth) / input.scale;
    const float panelHeight = static_cast<float>(input.pixelHeight) / input.scale;

    // Fill the full client first so the outermost pixel row never retains
    // uninitialised/recycled bitmap memory. SetWindowRgn provides the rounded
    // window silhouette.
    graphics.Clear(palette.bg);
    paint::FillRoundedRect(graphics, 0.0f, 0.0f, panelWidth, panelHeight, kWindowRadius,
                           palette.bg);
    paint::DrawRoundedOutline(graphics, 0.5f, 0.5f, panelWidth - 1.0f, panelHeight - 1.0f,
                              kWindowRadius, palette.outline, 1.0f);

    RenderContext context{graphics,
                          fonts,
                          palette,
                          input.snapshot,
                          input.history,
                          input.settings,
                          input.hardware,
                          input.vnt,
                          input.paused,
                          input.lightTheme,
                          input.detailGpu,
                          input.gpuRowSlots,
                          hits,
                          input.gapSeconds,
                          input.contentScroll,
                          panelHeight,
                          input.vntEditor};

    DrawHeader(context, input.page);
    const bool clippedScrollView =
        input.page == FlyoutPage::Network || input.page == FlyoutPage::Vnt;
    if (clippedScrollView) {
        RECT textClip{0, static_cast<LONG>(std::lround(kScrollViewportTop * input.scale)),
                      input.pixelWidth, input.pixelHeight};
        paint::SetGdiTextClip(&textClip);
    }
    switch (input.page) {
        case FlyoutPage::Main: {
            DrawTopCard(context, true, 16.0f, 60.0f);
            DrawTopCard(context, false, 261.0f, 60.0f);
            const float gpuTop = 242.0f;
            DrawGpuCard(context, gpuTop, static_cast<double>(input.settings.panelHistorySec));
            const float rows = static_cast<float>(input.gpuRowSlots);
            const float networkTop = gpuTop + rows * kGpuRowHeight + 10.0f;
            DrawNetworkCard(context, networkTop);
            const float vntTop = networkTop + kNetworkHeight + kVntCardGap;
            DrawVntCard(context, vntTop);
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
        case FlyoutPage::Vnt:
            DrawVntDetail(context);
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

    if (input.page == FlyoutPage::Network && input.metricEditor != nullptr &&
        input.metricEditor->active) {
        // Only the editor buttons remain interactive while the editor is open.
        // The underlying page's ClearType text is still queued in the native
        // GDI pass, which flushes after the GDI+ bitmap; drop it before painting
        // the opaque overlay or it would show through the editor.
        paint::ClearGdiTextPass();
        hits.clear();
        DrawInterfaceMetricEditor(graphics, fonts, palette, *input.metricEditor, hits,
                                  panelHeight);
    }
    if (input.page == FlyoutPage::Vnt && input.vntEditor != nullptr && input.vntEditor->active) {
        paint::ClearGdiTextPass();
        hits.clear();
        DrawVntProfileEditor(graphics, fonts, palette, *input.vntEditor, hits, panelHeight);
    }

    if (input.hoverCommand != 0) {
        for (const FlyoutHitTarget& hit : hits) {
            if (hit.command == input.hoverCommand && hit.value == input.hoverValue) {
                const float height = hit.bottom - hit.top;
                const float radius = height >= 44.0f ? 12.0f : 8.0f;
                paint::FillRoundedRect(graphics, hit.left, hit.top, hit.right - hit.left,
                                       hit.bottom - hit.top, radius, WithAlpha(palette.accent, 18));
                break;
            }
        }
    }
}

const wchar_t* VntPhaseText(VntPhase phase) {
    switch (phase) {
        case VntPhase::Starting:
            return L"连接中…";
        case VntPhase::Online:
            return L"在线";
        case VntPhase::Offline:
            return L"离线";
        case VntPhase::Error:
            return L"错误";
        case VntPhase::Stopped:
        default:
            return L"已停止";
    }
}

Color VntPhaseColor(const Palette& p, VntPhase phase) {
    switch (phase) {
        case VntPhase::Starting:
            return p.accent;
        case VntPhase::Online:
            return p.live;
        case VntPhase::Offline:
        case VntPhase::Error:
            return p.hot;
        case VntPhase::Stopped:
        default:
            return p.muted;
    }
}

std::wstring FormatVntInfoLine(const VntEntry& entry) {
    const VntProfile& profile = entry.profile;
    const VntProfileStatus& status = entry.status;
    const auto append = [](std::wstring& text, const std::wstring& part) {
        if (part.empty()) {
            return;
        }
        if (!text.empty()) {
            text += L" · ";
        }
        text += part;
    };
    switch (status.phase) {
        case VntPhase::Error:
            return status.detail.empty() ? L"启动失败" : status.detail;
        case VntPhase::Starting:
            return L"正在启动…";
        case VntPhase::Online:
        case VntPhase::Offline: {
            std::wstring text;
            if (!status.virtualIp.empty()) {
                append(text, L"虚拟 IP " + status.virtualIp);
            }
            if (status.phase == VntPhase::Online) {
                if (status.onlineClients > 0) {
                    append(text, L"节点 " + std::to_wstring(status.onlineClients));
                }
                if (status.rttMs >= 0) {
                    append(text, L"RTT " + std::to_wstring(status.rttMs) + L" ms");
                }
            } else {
                append(text, L"尚未连接服务端");
            }
            if (status.encrypted) {
                append(text, L"端到端加密");
            }
            if (status.configChanged) {
                append(text, L"已修改，重启后生效");
            }
            if (text.empty()) {
                text = L"运行中";
            }
            return text;
        }
        case VntPhase::Stopped:
        default:
            if (profile.autoConnect) {
                return L"启动时自动连接";
            }
            if (!profile.servers.empty()) {
                return profile.servers.front();
            }
            return L"未连接";
    }
}

Color VntInfoColor(const Palette& p, const VntEntry& entry) {
    switch (entry.status.phase) {
        case VntPhase::Error:
            return p.hot;
        case VntPhase::Starting:
            return p.mid;
        case VntPhase::Online:
            return entry.status.configChanged ? p.accent : p.muted;
        case VntPhase::Offline:
            return p.mid;
        case VntPhase::Stopped:
        default:
            return p.muted;
    }
}

float VntMainCardHeight(const VntSnapshot* vnt) {
    const std::size_t count = vnt != nullptr ? vnt->entries.size() : 0;
    const std::size_t rows = std::min<std::size_t>(count, static_cast<std::size_t>(kMaxMainVntRows));
    float height = kVntCardHeaderHeight;
    if (rows == 0) {
        height += kVntCardEmptyRowHeight;
    } else {
        height += static_cast<float>(rows) * kVntCardRowHeight;
        if (count > rows) {
            height += kVntCardMoreRowHeight;
        }
    }
    return height;
}

void DrawVntCard(RenderContext& c, float top) {
    Graphics& g = c.g;
    UiFonts& f = c.fonts;
    const Palette& p = c.p;
    const float height = VntMainCardHeight(c.vnt);
    const GraphicsState state = g.Save();
    g.TranslateTransform(kCardLeft, top);
    DrawCard(c, 0.0f, 0.0f, kCardWidth, height);
    AddHit(c, kCardLeft, top, kCardLeft + kCardWidth, top + kVntCardHeaderHeight, kHitVntManage);
    paint::DrawIcon(g, paint::Icon::Layers, 26.0f, 22.0f, 20.0f, p.accent);
    paint::DrawTextAt(g, L"组网", f.netTitle, p.white, 44.0f, 27.4f);
    paint::DrawTextAt(g, L"管理", f.model, p.mid, 442.0f, 27.0f, paint::HAlign::Right);
    paint::DrawIcon(g, paint::Icon::ArrowRight, 456.0f, 22.0f, 14.0f, p.muted);

    static const std::vector<VntEntry> kEmptyEntries;
    const std::vector<VntEntry>& entries = c.vnt != nullptr ? c.vnt->entries : kEmptyEntries;
    const std::size_t count = entries.size();
    const std::size_t rows =
        std::min<std::size_t>(count, static_cast<std::size_t>(kMaxMainVntRows));
    float y = kVntCardHeaderHeight;
    if (rows == 0) {
        paint::DrawTextAt(g, L"暂无组网配置", f.model, p.muted, 44.0f, y + 26.0f);
        paint::DrawTextAt(g, L"新建", f.small, p.accent, 442.0f, y + 25.0f,
                          paint::HAlign::Right);
        paint::DrawIcon(g, paint::Icon::ArrowRight, 456.0f, y + 20.0f, 13.0f, p.muted);
        AddHit(c, kCardLeft, top + y, kCardLeft + kCardWidth, top + y + kVntCardEmptyRowHeight,
               kHitVntManage);
        g.Restore(state);
        return;
    }

    for (std::size_t i = 0; i < rows; ++i) {
        const VntEntry& entry = entries[i];
        if (i != 0) {
            DrawSeparator(g, 17.0f, y, 463.0f, y, p.rule);
        }
        SolidBrush dot(VntPhaseColor(p, entry.status.phase));
        g.FillEllipse(&dot, 26.0f - 3.5f, y + 19.0f - 3.5f, 7.0f, 7.0f);
        const std::wstring name =
            entry.profile.name.empty() ? entry.profile.id : entry.profile.name;
        paint::DrawTextAt(g, paint::Ellipsize(g, name, f.gpuTitle, 250.0f), f.gpuTitle, p.white,
                          40.0f, y + 18.5f);
        paint::DrawTextAt(g, paint::Ellipsize(g, FormatVntInfoLine(entry), f.small, 340.0f),
                          f.small, VntInfoColor(p, entry), 40.0f, y + 36.0f);

        const bool active = VntPhaseActive(entry.status.phase);
        constexpr float kButtonWidth = 58.0f;
        constexpr float kButtonHeight = 26.0f;
        const float bx = 463.0f - kButtonWidth;
        const float by = y + (kVntCardRowHeight - kButtonHeight) / 2.0f;
        paint::FillRoundedRect(g, bx, by, kButtonWidth, kButtonHeight, 13.0f,
                               active ? p.soft : WithAlpha(p.accent, 26));
        paint::DrawRoundedOutline(g, bx + 0.5f, by + 0.5f, kButtonWidth - 1.0f,
                                  kButtonHeight - 1.0f, 12.5f,
                                  active ? p.rule : WithAlpha(p.accent, 120), 1.0f);
        paint::DrawTextAt(g, active ? L"停止" : L"连接", f.footerBold, active ? p.mid : p.accent,
                          bx + kButtonWidth / 2.0f, by + 17.4f, paint::HAlign::Center);
        AddHit(c, kCardLeft + bx, top + by, kCardLeft + bx + kButtonWidth,
               top + by + kButtonHeight, active ? kHitVntDisconnect : kHitVntConnect,
               static_cast<int>(i));
        AddHit(c, kCardLeft, top + y, kCardLeft + kCardWidth, top + y + kVntCardRowHeight,
               kHitVntManage);
        y += kVntCardRowHeight;
    }
    if (count > rows) {
        paint::DrawTextAt(g, L"查看全部 " + std::to_wstring(count) + L" 个", f.small, p.mid, 40.0f,
                          y + 20.0f);
        paint::DrawIcon(g, paint::Icon::ArrowRight, 456.0f, y + 15.0f, 13.0f, p.muted);
        AddHit(c, kCardLeft, top + y, kCardLeft + kCardWidth, top + y + kVntCardMoreRowHeight,
               kHitVntManage);
    }
    g.Restore(state);
}

namespace {

std::wstring MaskVntPassword(const std::wstring& value) {
    return std::wstring(value.size(), L'*');
}

}  // namespace

void DrawVntProfileEditor(Graphics& graphics, UiFonts& fonts, const Palette& p,
                          const VntProfileEditorState& editor,
                          std::vector<FlyoutHitTarget>& hits, float panelHeight) {
    constexpr float kLeft = 40.0f;
    constexpr float kWidth = 432.0f;
    constexpr float kHeight = 432.0f;
    const float kTop = std::max(kHeaderHeight + 8.0f, (panelHeight - kHeight) / 2.0f);
    const float kInnerLeft = kLeft + 20.0f;
    const float kInnerWidth = kWidth - 40.0f;
    const float kInnerRight = kInnerLeft + kInnerWidth;
    const float kRowsTop = kTop + 46.0f;
    constexpr float kRowPitch = 54.0f;

    SolidBrush scrim(Color(132, 0, 0, 0));
    graphics.FillRectangle(&scrim, -2.0f, -2.0f, kLogicalWidth + 4.0f, panelHeight + 4.0f);
    paint::FillRoundedRect(graphics, kLeft, kTop, kWidth, kHeight, 14.0f, p.card);
    paint::DrawRoundedOutline(graphics, kLeft + 0.5f, kTop + 0.5f, kWidth - 1.0f,
                              kHeight - 1.0f, 14.0f, p.outline, 1.0f);
    paint::DrawTextAt(graphics, editor.isNew ? L"新建组网" : L"编辑组网", fonts.graphTitle, p.white,
                      kInnerLeft, kTop + 30.0f);

    const auto addHit = [&](float left, float top, float right, float bottom, int command,
                            int value) {
        FlyoutHitTarget hit;
        hit.left = left;
        hit.top = top;
        hit.right = right;
        hit.bottom = bottom;
        hit.command = command;
        hit.value = value;
        hits.push_back(hit);
    };

    struct FieldLayout {
        VntEditField field;
        const wchar_t* label;
        const wchar_t* placeholder;
        float x;
        float y;
        float width;
    };
    const float half = (kInnerWidth - 10.0f) / 2.0f;
    const float rightX = kInnerLeft + half + 10.0f;
    const FieldLayout layouts[] = {
        {VntEditField::Name, L"显示名称", L"办公网络", kInnerLeft, kRowsTop, kInnerWidth},
        {VntEditField::Servers, L"服务端", L"tcp://vnt2.rustvnt.com:29872", kInnerLeft,
         kRowsTop + kRowPitch, kInnerWidth},
        {VntEditField::NetworkCode, L"组网编号", L"例如 123456", kInnerLeft,
         kRowsTop + 2.0f * kRowPitch, half},
        {VntEditField::Password, L"组网口令", L"可选", rightX, kRowsTop + 2.0f * kRowPitch, half},
        {VntEditField::DeviceName, L"设备名称", L"可选，默认本机名称", kInnerLeft,
         kRowsTop + 3.0f * kRowPitch, half},
        {VntEditField::Ip, L"固定虚拟 IP", L"可选，如 10.10.0.2/24", rightX,
         kRowsTop + 3.0f * kRowPitch, half},
        {VntEditField::Mtu, L"MTU 可选", L"576-1500", kInnerLeft,
         kRowsTop + 4.0f * kRowPitch, 96.0f},
    };

    for (const FieldLayout& layout : layouts) {
        const int index = static_cast<int>(layout.field);
        const bool focused = editor.focus == index;
        paint::DrawTextAt(graphics, layout.label, fonts.note, p.muted, layout.x,
                          layout.y + 11.0f);
        const float inputTop = layout.y + 16.0f;
        constexpr float kInputHeight = 32.0f;
        paint::FillRoundedRect(graphics, layout.x, inputTop, layout.width, kInputHeight, 8.0f,
                               p.bg);
        paint::DrawRoundedOutline(graphics, layout.x + 0.5f, inputTop + 0.5f,
                                  layout.width - 1.0f, kInputHeight - 1.0f, 8.0f,
                                  focused ? WithAlpha(p.accent, 180) : p.rule,
                                  focused ? 1.2f : 1.0f);
        const std::wstring& raw =
            editor.fields[static_cast<std::size_t>(index)];
        const std::wstring display =
            layout.field == VntEditField::Password ? MaskVntPassword(raw) : raw;
        const float textLeft = layout.x + 10.0f;
        const float baseline = inputTop + 21.0f;
        const float textMax = std::max(4.0f, layout.width - 20.0f);
        if (display.empty()) {
            paint::DrawTextAt(graphics,
                              paint::Ellipsize(graphics, layout.placeholder, fonts.model, textMax),
                              fonts.model, p.muted, textLeft, baseline);
            if (focused) {
                paint::FillRoundedRect(graphics, textLeft, inputTop + 8.0f, 1.6f, 16.0f, 0.8f,
                                       p.accent);
            }
        } else {
            const std::wstring shown = paint::Ellipsize(graphics, display, fonts.info, textMax);
            paint::DrawTextAt(graphics, shown, fonts.info, p.white, textLeft, baseline);
            if (focused) {
                const float width = paint::MeasureText(graphics, shown, fonts.info);
                if (width <= textMax - 2.0f) {
                    paint::FillRoundedRect(graphics, textLeft + width + 2.0f, inputTop + 8.0f,
                                           1.6f, 16.0f, 0.8f, p.accent);
                }
            }
        }
        addHit(layout.x, layout.y + 12.0f, layout.x + layout.width, layout.y + 54.0f,
               kHitVntEditorField, index);
    }

    // Device mode segmented control on the same row as MTU.
    {
        const float y = kRowsTop + 4.0f * kRowPitch;
        paint::DrawTextAt(graphics, L"设备模式", fonts.note, p.muted, rightX, y + 11.0f);
        const float top = y + 16.0f;
        constexpr float kHeightSeg = 32.0f;
        paint::FillRoundedRect(graphics, rightX, top, half, kHeightSeg, 8.0f, p.bg);
        paint::DrawRoundedOutline(graphics, rightX + 0.5f, top + 0.5f, half - 1.0f,
                                  kHeightSeg - 1.0f, 8.0f, p.rule, 1.0f);
        const std::wstring labels[2] = {L"虚拟网卡", L"无网卡"};
        const int selected = editor.mode == VntDeviceMode::No ? 1 : 0;
        const float optionWidth = half / 2.0f;
        for (int i = 0; i < 2; ++i) {
            const float x = rightX + static_cast<float>(i) * optionWidth;
            if (i == selected) {
                paint::FillRoundedRect(graphics, x + 3.0f, top + 3.0f, optionWidth - 6.0f,
                                       kHeightSeg - 6.0f, 6.0f, p.soft);
                paint::DrawRoundedOutline(graphics, x + 3.0f, top + 3.0f, optionWidth - 6.0f,
                                          kHeightSeg - 6.0f, 6.0f, p.outline, 1.0f);
            }
            Font& font = i == selected ? fonts.optionBold : fonts.option;
            paint::DrawTextAt(graphics, labels[i], font, i == selected ? p.accent : p.mid,
                              x + optionWidth / 2.0f, top + 21.0f, paint::HAlign::Center);
            addHit(x, top, x + optionWidth, top + kHeightSeg, kHitVntEditorMode, i);
        }
    }

    // Auto-connect toggle.
    const float autoTop = kRowsTop + 5.0f * kRowPitch;
    paint::DrawTextAt(graphics, L"启动时自动连接", fonts.model, p.mid, kInnerLeft,
                      autoTop + 19.0f);
    {
        constexpr float kWidthSeg = 120.0f;
        constexpr float kHeightSeg = 28.0f;
        const float x = kInnerRight - kWidthSeg;
        const float top = autoTop + 1.0f;
        paint::FillRoundedRect(graphics, x, top, kWidthSeg, kHeightSeg, 8.0f, p.bg);
        paint::DrawRoundedOutline(graphics, x + 0.5f, top + 0.5f, kWidthSeg - 1.0f,
                                  kHeightSeg - 1.0f, 8.0f, p.rule, 1.0f);
        const std::wstring labels[2] = {L"开", L"关"};
        const int selected = editor.autoConnect ? 0 : 1;
        const float optionWidth = kWidthSeg / 2.0f;
        for (int i = 0; i < 2; ++i) {
            const float ox = x + static_cast<float>(i) * optionWidth;
            if (i == selected) {
                paint::FillRoundedRect(graphics, ox + 3.0f, top + 3.0f, optionWidth - 6.0f,
                                       kHeightSeg - 6.0f, 6.0f, p.soft);
                paint::DrawRoundedOutline(graphics, ox + 3.0f, top + 3.0f, optionWidth - 6.0f,
                                          kHeightSeg - 6.0f, 6.0f, p.outline, 1.0f);
            }
            paint::DrawTextAt(graphics, labels[i], i == selected ? fonts.optionBold : fonts.option,
                              i == selected ? p.accent : p.mid, ox + optionWidth / 2.0f,
                              top + 19.0f, paint::HAlign::Center);
            addHit(ox, top, ox + optionWidth, top + kHeightSeg, kHitVntEditorAuto, i);
        }
    }

    if (!editor.error.empty()) {
        paint::DrawTextAt(graphics,
                          paint::Ellipsize(graphics, editor.error, fonts.small, kInnerWidth),
                          fonts.small, p.hot, kInnerLeft, kTop + 362.0f);
    }

    constexpr float kButtonHeight = 34.0f;
    constexpr float kButtonWidth = 96.0f;
    const float buttonsTop = kTop + 374.0f;
    const float saveLeft = kInnerRight - kButtonWidth;
    const float cancelLeft = saveLeft - 10.0f - kButtonWidth;
    paint::FillRoundedRect(graphics, cancelLeft, buttonsTop, kButtonWidth, kButtonHeight, 9.0f,
                           p.soft);
    paint::DrawRoundedOutline(graphics, cancelLeft + 0.5f, buttonsTop + 0.5f, kButtonWidth - 1.0f,
                              kButtonHeight - 1.0f, 9.0f, p.rule, 1.0f);
    paint::DrawTextAt(graphics, L"取消", fonts.option, p.mid, cancelLeft + kButtonWidth / 2.0f,
                      buttonsTop + 22.0f, paint::HAlign::Center);
    addHit(cancelLeft, buttonsTop, cancelLeft + kButtonWidth, buttonsTop + kButtonHeight,
           kHitVntEditorCancel, 0);

    paint::FillRoundedRect(graphics, saveLeft, buttonsTop, kButtonWidth, kButtonHeight, 9.0f,
                           WithAlpha(p.accent, 42));
    paint::DrawRoundedOutline(graphics, saveLeft + 0.5f, buttonsTop + 0.5f, kButtonWidth - 1.0f,
                              kButtonHeight - 1.0f, 9.0f, p.accent, 1.0f);
    paint::DrawTextAt(graphics, L"保存", fonts.optionBold, p.accent,
                      saveLeft + kButtonWidth / 2.0f, buttonsTop + 22.0f, paint::HAlign::Center);
    addHit(saveLeft, buttonsTop, saveLeft + kButtonWidth, buttonsTop + kButtonHeight,
           kHitVntEditorSave, 0);
}

}  // namespace wm
