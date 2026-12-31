#include "ui/flyout_render_internal.h"

#include "core/vnt_state.h"
#include "wm_version.h"

#include <strsafe.h>

#include <algorithm>
#include <string>
#include <vector>

namespace wm {
namespace {

constexpr float kDetailBottomPadding = 24.0f;
constexpr float kDetailFallbackHeight = 220.0f;

// CPU detail geometry (DIP).
constexpr float kCpuGraphTop = 60.0f;
constexpr float kCpuGraphHeight = 155.0f;
constexpr float kCpuInfoTop = 225.0f;
constexpr float kCpuInfoRowHeight = 39.0f;
constexpr float kCpuCoreSectionY = 337.0f;
constexpr float kCpuCoreCardTop = 350.0f;
constexpr float kCpuCoreCardWidth = 480.0f;
constexpr float kCpuCoreBarTopInset = 17.0f;
constexpr float kCpuCoreBarHeight = 58.0f;
constexpr float kCpuCoreRowPitch = 91.0f;
constexpr float kCpuCoreIndexBaseline = 75.0f;
constexpr float kCpuCoreBottomInset = 19.0f;
constexpr float kCpuCoreGridLeft = 33.0f;
constexpr float kCpuCoreGridWidth = 445.0f;
constexpr float kCpuCoreCellGap = 3.0f;

struct CpuCoreGridMetrics {
    int visible = 0;
    int columns = 0;
    int rows = 1;
    float cellWidth = 0.0f;
    float cardHeight = kCpuCoreBarTopInset + kCpuCoreIndexBaseline + kCpuCoreBottomInset;
};

CpuCoreGridMetrics MeasureCpuCoreGrid(const Snapshot& snapshot) {
    CpuCoreGridMetrics metrics;
    const int total = static_cast<int>(
        std::min<std::size_t>(snapshot.cores.size(), static_cast<std::size_t>(kMaxVisibleCores)));
    metrics.visible = total;
    if (total > 0) {
        metrics.columns = total > 32 ? 32 : std::min(16, total);
        metrics.rows = (total + metrics.columns - 1) / metrics.columns;
        metrics.cellWidth =
            (kCpuCoreGridWidth - (static_cast<float>(metrics.columns) - 1.0f) * kCpuCoreCellGap) /
            static_cast<float>(metrics.columns);
    }
    // The core card hugs its rows: one grid row is 91 DIP shorter than two.
    metrics.cardHeight = kCpuCoreBarTopInset +
                         static_cast<float>(metrics.rows - 1) * kCpuCoreRowPitch +
                         kCpuCoreIndexBaseline + kCpuCoreBottomInset;
    return metrics;
}

// Memory detail geometry (DIP).
constexpr float kRamGraphTop = 60.0f;
constexpr float kRamGraphHeight = 180.0f;
constexpr float kRamSectionY = 273.0f;
constexpr float kRamCardTop = 289.0f;
constexpr float kRamCardHeight = 94.0f;
constexpr float kRamDeviceSectionY = 419.0f;
constexpr float kRamInfoTop = 435.0f;
constexpr float kRamInfoRowHeight = 51.0f;

std::size_t RamDeviceRowCount(const HardwareInfo* hardware) {
    return (hardware != nullptr && !hardware->systemModel.empty()) ? 2 : 1;
}

// GPU detail geometry (DIP).
constexpr float kGpuGraphTop = 60.0f;
constexpr float kGpuGraphHeight = 168.0f;
constexpr float kGpuSectionY = 262.0f;
constexpr float kGpuInfoTop = 279.0f;
constexpr float kGpuRowHeightIntegrated = 54.0f;
constexpr float kGpuRowHeightDiscrete = 45.0f;

std::vector<InfoRow> BuildGpuDetailRows(const Snapshot& snap, const GpuAdapterSample& gpu,
                                        std::size_t index, const Palette& p) {
    std::vector<InfoRow> rows;
    if (gpu.memoryValid) {
        rows.push_back({L"专用显存",
                        FormatBytes(gpu.dedicatedUsageBytes, 1) + L" / " +
                            FormatBytes(gpu.dedicatedVideoMemoryBytes, 1),
                        p.white});
        rows.push_back({L"共享显存", FormatBytes(gpu.sharedUsageBytes, 1), p.white});
    } else {
        rows.push_back({L"专用显存", snap.detailsSampled ? L"不可用" : L"采样中…", p.muted});
    }
    const ThermalState thermal = ResolveGpuThermal(snap, index);
    if (thermal.hasReading) {
        std::wstring label = L"核心温度";
        if (!thermal.sensor.empty()) {
            label += L" · " + thermal.sensor;
        }
        rows.push_back({label, ThermalDetailText(thermal), ThermalColor(p, thermal.band)});
    } else {
        rows.push_back({L"核心温度", ThermalUnavailableReason(snap), p.muted});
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
    return rows;
}

float GpuDetailRowHeight(std::size_t rowCount, bool integrated, float panelHeight) {
    const float preferred = integrated ? kGpuRowHeightIntegrated : kGpuRowHeightDiscrete;
    if (rowCount == 0) {
        return preferred;
    }
    const float available = std::max(20.0f, panelHeight - kDetailBottomPadding - kGpuInfoTop);
    return std::min(preferred, available / static_cast<float>(rowCount));
}

float GpuDetailHeight(const Snapshot& snapshot, int detailGpu) {
    const std::size_t index = static_cast<std::size_t>(std::max(0, detailGpu));
    if (index >= snapshot.gpus.size()) {
        return kDetailFallbackHeight;
    }
    const GpuAdapterSample& gpu = snapshot.gpus[index];
    const Palette palette = MakePalette(false);
    const std::size_t rowCount = BuildGpuDetailRows(snapshot, gpu, index, palette).size();
    const float preferred =
        IsIntegratedGpu(gpu) ? kGpuRowHeightIntegrated : kGpuRowHeightDiscrete;
    const float desired =
        kGpuInfoTop + static_cast<float>(rowCount) * preferred + kDetailBottomPadding;
    return std::min(kDetailMaxHeight, desired);
}

// Self and settings geometry (DIP).
constexpr float kSelfInfoTop = 451.0f;
constexpr float kSelfInfoRowHeight = 46.0f;
constexpr int kSelfInfoRowCount = 2;

constexpr float kSettingsCardTop = 60.0f;
constexpr float kSettingsCardHeight = 443.0f;
constexpr float kSettingsRowsTop = 60.0f;
constexpr float kSettingsRowPitch = 85.0f;
constexpr int kSettingsRowCount = 5;
constexpr float kSettingsSelfCardTop = 515.0f;
constexpr float kSettingsSelfCardHeight = 68.0f;

float CpuDetailHeight(const Snapshot& snapshot) {
    return kCpuCoreCardTop + MeasureCpuCoreGrid(snapshot).cardHeight + kDetailBottomPadding;
}

float RamDetailHeight(const HardwareInfo* hardware) {
    return kRamInfoTop +
           static_cast<float>(RamDeviceRowCount(hardware)) * kRamInfoRowHeight +
           kDetailBottomPadding;
}

float SelfDetailHeight() {
    return kSelfInfoTop + static_cast<float>(kSelfInfoRowCount) * kSelfInfoRowHeight +
           kDetailBottomPadding;
}

float SettingsDetailHeight() {
    return kSettingsSelfCardTop + kSettingsSelfCardHeight + kDetailBottomPadding;
}

}  // namespace

void DrawCpuDetail(RenderContext& c) {
    Graphics& g = c.g;
    UiFonts& f = c.fonts;
    const Palette& p = c.p;
    const double range = static_cast<double>(c.settings.panelHistorySec);
    DrawGraphCard(c, kCardLeft, kCpuGraphTop, kCardWidth, kCpuGraphHeight, L"CPU 占用率",
                  PercentStat(c.snap.cpu.valid, c.snap.cpu.percent, 1), p.cpu,
                  c.history.Series(HistorySeries::Cpu, 0, range), 100.0, L"100%");

    std::wstring cpuName;
    if (c.hardware != nullptr) {
        cpuName = c.hardware->cpu.name;
        if (cpuName.empty()) {
            cpuName = c.hardware->cpu.fullName;
        }
    }
    if (cpuName.empty()) {
        cpuName = L"不可用";
    }
    const ThermalState thermal = ResolveCpuThermal(c.snap, c.hardware);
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
    DrawInfoRows(c, kCpuInfoTop, rows, kCpuInfoRowHeight);

    const std::size_t totalCores = c.snap.cores.size();
    const CpuCoreGridMetrics grid = MeasureCpuCoreGrid(c.snap);
    DrawSection(c, kCpuCoreSectionY,
                totalCores == 0 ? L"逻辑处理器"
                                : std::to_wstring(totalCores) + L" 个逻辑处理器",
                L"占用率  0 – 100%");
    DrawCard(c, kCardLeft, kCpuCoreCardTop, kCpuCoreCardWidth, grid.cardHeight);
    if (grid.visible == 0) {
        paint::DrawTextAt(g, c.snap.detailsSampled ? L"不可用" : L"采样中…", f.model, p.muted,
                          34.0f, kCpuCoreCardTop + 35.0f);
        return;
    }
    const float top = kCpuCoreCardTop + kCpuCoreBarTopInset;
    for (int i = 0; i < grid.visible; ++i) {
        const int row = i / grid.columns;
        const int col = i % grid.columns;
        const float x = kCpuCoreGridLeft +
                        static_cast<float>(col) * (grid.cellWidth + kCpuCoreCellGap);
        const float y = top + static_cast<float>(row) * kCpuCoreRowPitch;
        paint::FillRoundedRect(g, x, y, grid.cellWidth, kCpuCoreBarHeight, 4.0f, p.rule);
        const double percent = std::clamp(c.snap.cores[static_cast<std::size_t>(i)], 0.0, 100.0);
        if (percent > 0.0) {
            // Preview uses value * 0.57 for the pixel height (100% => 57 DIP
            // of the 58 DIP track).
            const float clampedHeight =
                std::min(kCpuCoreBarHeight, static_cast<float>(percent) * 0.57f);
            const float height = std::max(1.0f, clampedHeight);
            paint::FillRoundedRect(g, x, y + kCpuCoreBarHeight - height, grid.cellWidth, height,
                                   std::min(3.0f, height / 2.0f), p.cpu);
        }
        paint::DrawTextAt(g, std::to_wstring(i), f.coreIndex, p.mid,
                          x + grid.cellWidth / 2.0f, y + kCpuCoreIndexBaseline,
                          paint::HAlign::Center);
    }
}

void DrawRamDetail(RenderContext& c) {
    Graphics& g = c.g;
    UiFonts& f = c.fonts;
    const Palette& p = c.p;
    const double range = static_cast<double>(c.settings.panelHistorySec);
    const auto memoryPercent = MemoryUsagePercent(c.snap);
    const bool valid = memoryPercent.has_value();
    const double percent = memoryPercent.value_or(0.0);
    DrawGraphCard(c, kCardLeft, kRamGraphTop, kCardWidth, kRamGraphHeight, L"内存占用率",
                  PercentStat(valid, percent, 1), p.ram,
                  c.history.Series(HistorySeries::Memory, 0, range), 100.0, L"100%");
    DrawSection(c, kRamSectionY, L"物理内存",
                valid ? FormatBytes(c.snap.memory.totalBytes, 1) : L"—");
    DrawCard(c, kCardLeft, kRamCardTop, kCardWidth, kRamCardHeight);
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

    DrawSection(c, kRamDeviceSectionY, L"设备信息", L"");
    std::vector<InfoRow> rows;
    if (c.hardware != nullptr && !c.hardware->systemModel.empty()) {
        rows.push_back({L"设备型号", c.hardware->systemModel, p.white});
    }
    rows.push_back({L"总容量", valid ? FormatBytes(c.snap.memory.totalBytes, 1) : L"不可用",
                    valid ? p.white : p.muted});
    DrawInfoRows(c, kRamInfoTop, rows, kRamInfoRowHeight);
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
    DrawGraphCard(c, kCardLeft, kGpuGraphTop, kCardWidth, kGpuGraphHeight, L"GPU 占用率",
                  PercentStat(utilizationValid, gpu.utilizationPercent, 0), p.gpu,
                  c.history.Series(HistorySeries::Gpu,
                                   GpuHistoryKey(gpu.luidHigh, gpu.luidLow, index), range),
                  100.0, L"100%");
    DrawSection(c, kGpuSectionY, gpu.name.empty() ? L"显卡" : gpu.name, L"");

    const std::vector<InfoRow> rows = BuildGpuDetailRows(c.snap, gpu, index, p);
    const float rowHeight =
        GpuDetailRowHeight(rows.size(), IsIntegratedGpu(gpu), c.panelHeight);
    DrawInfoRows(c, kGpuInfoTop, rows, rowHeight);
}

struct NetworkAdapterCard {
    std::wstring name;
    std::wstring description;
    std::wstring typeLabel;
    std::wstring status;
    bool connected = false;
    std::wstring ipv4;
    std::wstring ipv6;
    std::wstring placeholder;
    InterfaceMetric ipv4Metric;
    InterfaceMetric ipv6Metric;
    std::wstring metricSummary;
    bool hasMetric = false;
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
            card.ipv4 = JoinStrings(network.ipv4Addresses, L" / ");
            card.ipv6 = JoinStrings(network.ipv6Addresses, L" / ");
            if (card.ipv4.empty() && card.ipv6.empty()) {
                card.placeholder = L"无 IP 地址";
            }
        } else {
            card.placeholder = L"未连接";
        }
        card.ipv4Metric = network.ipv4Metric;
        card.ipv6Metric = network.ipv6Metric;
        std::vector<std::wstring> metricParts;
        if (card.ipv4Metric.valid) {
            metricParts.push_back(L"IPv4 " + FormatInterfaceMetric(card.ipv4Metric));
        }
        if (card.ipv6Metric.valid) {
            metricParts.push_back(L"IPv6 " + FormatInterfaceMetric(card.ipv6Metric));
        }
        card.hasMetric = !metricParts.empty();
        card.metricSummary = card.hasMetric ? JoinStrings(metricParts, L" · ") : L"不可用";
        card.height = kNetworkCardHeaderHeight + kNetworkAddressRowHeight +
                      kNetworkMetricRowHeight + kNetworkCardBottomPadding;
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

void DrawNetworkAddressRow(RenderContext& c, const NetworkAdapterCard& card, float rowTop) {
    Graphics& g = c.g;
    UiFonts& f = c.fonts;
    const Palette& p = c.p;
    constexpr float kLeft = 30.0f;
    constexpr float kRight = 482.0f;
    constexpr float kLabelGap = 7.0f;
    constexpr float kColumnGap = 16.0f;
    DrawSeparator(g, kLeft, rowTop, kRight, rowTop, p.rule);
    const float baseline = rowTop + kNetworkAddressRowHeight / 2.0f + 4.8f;

    if (card.ipv4.empty() && card.ipv6.empty()) {
        const std::wstring placeholder = paint::Ellipsize(g, card.placeholder, f.info, 360.0f);
        paint::DrawTextAt(g, L"IP 地址", f.info, p.muted, kLeft, baseline);
        paint::DrawTextAt(g, placeholder, f.info, p.muted, kRight, baseline, paint::HAlign::Right);
        return;
    }

    // Both families share one row: IPv4 is anchored to the left edge and IPv6
    // to the right edge. IPv4 is capped first so long IPv6 addresses keep as
    // much room as possible; either value ellipsizes instead of colliding.
    const float innerWidth = kRight - kLeft;
    const float ipv4LabelWidth = paint::MeasureText(g, L"IPv4", f.info);
    const float ipv6LabelWidth = paint::MeasureText(g, L"IPv6", f.info);
    float leftEnd = kLeft;
    if (!card.ipv4.empty()) {
        const float leftValueMax =
            card.ipv6.empty()
                ? innerWidth - ipv4LabelWidth - kLabelGap
                : std::max(0.0f, (innerWidth - kColumnGap) * 0.40f - ipv4LabelWidth -
                                      kLabelGap);
        const std::wstring shown = paint::Ellipsize(g, card.ipv4, f.info, leftValueMax);
        paint::DrawTextAt(g, L"IPv4", f.info, p.muted, kLeft, baseline);
        paint::DrawTextAt(g, shown, f.info, p.white, kLeft + ipv4LabelWidth + kLabelGap,
                          baseline);
        leftEnd = kLeft + ipv4LabelWidth + kLabelGap + paint::MeasureText(g, shown, f.info);
    }
    if (!card.ipv6.empty()) {
        const float rightValueMax =
            card.ipv4.empty()
                ? innerWidth - ipv6LabelWidth - kLabelGap
                : std::max(0.0f, kRight - leftEnd - kColumnGap - ipv6LabelWidth - kLabelGap);
        const std::wstring shown = paint::Ellipsize(g, card.ipv6, f.info, rightValueMax);
        const float valueWidth = paint::MeasureText(g, shown, f.info);
        paint::DrawTextAt(g, L"IPv6", f.info, p.muted, kRight - valueWidth - kLabelGap, baseline,
                          paint::HAlign::Right);
        paint::DrawTextAt(g, shown, f.info, p.white, kRight, baseline, paint::HAlign::Right);
    }
}

void DrawNetworkMetricRow(RenderContext& c, const NetworkAdapterCard& card, std::size_t index,
                          float rowTop) {
    Graphics& g = c.g;
    UiFonts& f = c.fonts;
    const Palette& p = c.p;
    constexpr float kLeft = 30.0f;
    constexpr float kRight = 482.0f;
    constexpr float kButtonWidth = 44.0f;
    constexpr float kButtonHeight = 24.0f;
    constexpr float kButtonGap = 10.0f;
    constexpr float kLabelGap = 12.0f;
    DrawSeparator(g, kLeft, rowTop, kRight, rowTop, p.rule);
    const float baseline = rowTop + kNetworkMetricRowHeight / 2.0f + 4.2f;
    paint::DrawTextAt(g, L"接口跃点", f.small, p.muted, kLeft, baseline);

    const float valueLeft =
        kLeft + paint::MeasureText(g, L"接口跃点", f.small) + kLabelGap;
    const float valueRight = kRight - (card.hasMetric ? kButtonWidth + kButtonGap : 0.0f);
    const bool hasManual = (card.ipv4Metric.valid && !card.ipv4Metric.automatic) ||
                           (card.ipv6Metric.valid && !card.ipv6Metric.automatic);
    const Color valueColor = !card.hasMetric ? p.muted : (hasManual ? p.white : p.mid);
    paint::DrawTextAt(g,
                      paint::Ellipsize(g, card.metricSummary, f.small,
                                       std::max(0.0f, valueRight - valueLeft)),
                      f.small, valueColor, valueLeft, baseline);

    if (!card.hasMetric) {
        return;
    }
    const float buttonLeft = kRight - kButtonWidth;
    const float buttonTop =
        rowTop + (kNetworkMetricRowHeight - kButtonHeight) / 2.0f;
    paint::FillRoundedRect(g, buttonLeft, buttonTop, kButtonWidth, kButtonHeight, 12.0f,
                           WithAlpha(p.accent, 22));
    paint::DrawRoundedOutline(g, buttonLeft, buttonTop, kButtonWidth, kButtonHeight, 12.0f,
                              WithAlpha(p.accent, 90), 1.0f);
    paint::DrawTextAt(g, L"编辑", f.small, p.accent, buttonLeft + kButtonWidth / 2.0f,
                      buttonTop + 16.2f, paint::HAlign::Center);
    AddHit(c, buttonLeft, buttonTop, buttonLeft + kButtonWidth, buttonTop + kButtonHeight,
           kHitNetworkMetricEdit, static_cast<int>(index));
}

void DrawNetworkDetail(RenderContext& c) {
    Graphics& g = c.g;
    UiFonts& f = c.fonts;
    const Palette& p = c.p;
    const std::vector<NetworkAdapterCard> cards = BuildNetworkAdapterCards(c.snap);
    const float contentBottom = NetworkCardsBottom(cards);
    const double range = static_cast<double>(c.settings.panelHistorySec);
    const NetworkRateSummary rate = PrimaryNetworkRate(c.snap);

    // The adapter list can be taller than the panel's 608 DIP ceiling. Keep
    // the header fixed and scroll the entire content area (graphs included).
    // GDI+ clipping handles shapes and the GDI text pass gets the matching
    // device clip from Paint (ClearType is emitted after the GDI+ bitmap).
    const float panelHeight = c.panelHeight;
    const GraphicsState viewportState = g.Save();
    g.SetClip(RectF(0.0f, kScrollViewportTop, kLogicalWidth,
                    std::max(0.0f, panelHeight - kScrollViewportTop)),
              Gdiplus::CombineModeReplace);
    g.TranslateTransform(0.0f, -c.contentScroll);

    // Download and upload share one row above the adapter list.
    DrawGraphCard(c, kCardLeft, kNetworkGraphTop, kNetworkGraphWidth, kNetworkGraphHeight, L"下载",
                  rate.valid ? FormatByteRate(rate.receiveBytesPerSecond) : L"—", p.down,
                  c.history.Series(HistorySeries::Download, 0, range), kDownloadSparkMax,
                  L"3 MB/s");
    DrawGraphCard(c, kCardLeft + kNetworkGraphWidth + kNetworkGraphGap, kNetworkGraphTop,
                  kNetworkGraphWidth, kNetworkGraphHeight, L"上传",
                  rate.valid ? FormatByteRate(rate.transmitBytesPerSecond) : L"—", p.up,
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
    DrawSection(c, kNetworkListTop - 14.0f, L"网络适配器", sectionTail);

    float y = kNetworkListTop;
    if (cards.empty()) {
        DrawCard(c, 16.0f, y, 480.0f, 64.0f);
        paint::DrawTextAt(g, c.snap.networkSampled ? L"未检测到网络适配器" : L"采样中…",
                          f.info, p.muted, 34.0f, y + 38.0f);
    } else {
        for (std::size_t i = 0; i < cards.size(); ++i) {
            const NetworkAdapterCard& card = cards[i];
            DrawCard(c, 16.0f, y, 480.0f, card.height);

            const float badgeTop = y + 7.0f;
            paint::FillRoundedRect(g, 30.0f, badgeTop, 26.0f, 26.0f, 8.0f, p.soft);
            paint::DrawTextAt(g, std::to_wstring(i + 1), f.small, p.mid, 43.0f,
                              badgeTop + 17.5f, paint::HAlign::Center);

            const Color statusColor = card.connected ? p.live : p.muted;
            const float statusWidth = paint::MeasureText(g, card.status, f.small) + 20.0f;
            const float statusLeft = 482.0f - statusWidth;
            paint::FillRoundedRect(g, statusLeft, y + 6.0f, statusWidth, 22.0f, 11.0f,
                                   WithAlpha(statusColor, 24));
            paint::DrawTextAt(g, card.status, f.small, statusColor, 472.0f, y + 21.0f,
                              paint::HAlign::Right);

            const float nameMax = std::max(40.0f, statusLeft - 8.0f - 64.0f);
            paint::DrawTextAt(g, paint::Ellipsize(g, card.name, f.cardTitle, nameMax),
                              f.cardTitle, p.white, 64.0f, y + 24.0f);

            const float typeWidth = paint::MeasureText(g, card.typeLabel, f.small);
            if (!card.description.empty()) {
                const float descriptionMax =
                    std::max(40.0f, 482.0f - typeWidth - 12.0f - 64.0f);
                paint::DrawTextAt(g,
                                  paint::Ellipsize(g, card.description, f.small, descriptionMax),
                                  f.small, p.muted, 64.0f, y + 44.0f);
            }
            paint::DrawTextAt(g, card.typeLabel, f.small, p.mid, 482.0f, y + 44.0f,
                              paint::HAlign::Right);

            DrawNetworkAddressRow(c, card, y + kNetworkCardHeaderHeight);
            DrawNetworkMetricRow(c, card, i,
                                 y + kNetworkCardHeaderHeight + kNetworkAddressRowHeight);
            y += card.height + kNetworkCardGap;
        }
        y -= kNetworkCardGap;
    }
    g.Restore(viewportState);

    const float maxScroll = std::max(0.0f, contentBottom - panelHeight);
    if (maxScroll > 0.0f) {
        const float trackTop = 64.0f;
        const float trackHeight = std::max(1.0f, panelHeight - 80.0f);
        const float viewportHeight = panelHeight - kScrollViewportTop;
        const float contentSpan = std::max(1.0f, contentBottom - kScrollViewportTop);
        const float thumbHeight =
            std::clamp(trackHeight * viewportHeight / contentSpan, 36.0f, trackHeight);
        const float thumbTop =
            trackTop + (trackHeight - thumbHeight) *
                           std::clamp(c.contentScroll / maxScroll, 0.0f, 1.0f);
        paint::FillRoundedRect(g, 501.0f, trackTop, 3.0f, trackHeight, 1.5f,
                               WithAlpha(p.muted, 48));
        paint::FillRoundedRect(g, 500.0f, thumbTop, 5.0f, thumbHeight, 2.5f,
                               WithAlpha(p.mid, 190));
    }
}
namespace {

// VNT detail geometry (DIP).
constexpr float kVntSectionBaseline = 68.0f;
constexpr float kVntListTop = 82.0f;
constexpr float kVntProfileCardHeight = 116.0f;
constexpr float kVntProfileCardGap = 8.0f;
constexpr float kVntEmptyCardHeight = 88.0f;
constexpr float kVntNewButtonHeight = 44.0f;
constexpr float kVntDetailBottomPadding = 24.0f;

void DrawVntSmallButton(RenderContext& c, float left, float top, float width, float height,
                        const std::wstring& label, int command, int value, bool primary,
                        bool danger = false) {
    Graphics& g = c.g;
    UiFonts& f = c.fonts;
    const Palette& p = c.p;
    const Color ink = primary ? p.accent : (danger ? p.hot : p.mid);
    paint::FillRoundedRect(g, left, top, width, height, 9.0f,
                           primary ? WithAlpha(p.accent, 26)
                                   : (danger ? WithAlpha(p.hot, 18) : p.soft));
    paint::DrawRoundedOutline(g, left + 0.5f, top + 0.5f, width - 1.0f, height - 1.0f, 9.0f,
                              primary ? WithAlpha(p.accent, 120)
                                      : (danger ? WithAlpha(p.hot, 110) : p.rule),
                              1.0f);
    paint::DrawTextAt(g, label, f.small, ink, left + width / 2.0f, top + 18.8f,
                      paint::HAlign::Center);
    FlyoutHitTarget hit;
    hit.left = left;
    hit.top = top;
    hit.right = left + width;
    hit.bottom = top + height;
    hit.command = command;
    hit.value = value;
    c.hits.push_back(hit);
}

void DrawVntProfileCard(RenderContext& c, const VntEntry& entry, std::size_t index, float y) {
    Graphics& g = c.g;
    UiFonts& f = c.fonts;
    const Palette& p = c.p;
    DrawCard(c, kCardLeft, y, kCardWidth, kVntProfileCardHeight);
    const Color phaseColor = VntPhaseColor(p, entry.status.phase);
    SolidBrush dot(phaseColor);
    g.FillEllipse(&dot, 33.0f - 4.0f, y + 22.0f - 4.0f, 8.0f, 8.0f);

    const std::wstring badge = VntPhaseText(entry.status.phase);
    const float badgeWidth = paint::MeasureText(g, badge, f.small) + 20.0f;
    const float badgeLeft = 482.0f - badgeWidth;
    paint::FillRoundedRect(g, badgeLeft, y + 11.0f, badgeWidth, 22.0f, 11.0f,
                           WithAlpha(phaseColor, 24));
    paint::DrawTextAt(g, badge, f.small, phaseColor, 472.0f, y + 26.0f, paint::HAlign::Right);

    const std::wstring name = entry.profile.name.empty() ? entry.profile.id : entry.profile.name;
    const float nameMax = std::max(40.0f, badgeLeft - 12.0f - 50.0f);
    paint::DrawTextAt(g, paint::Ellipsize(g, name, f.cardTitle, nameMax), f.cardTitle, p.white,
                      50.0f, y + 27.0f);
    paint::DrawTextAt(g, paint::Ellipsize(g, FormatVntInfoLine(entry), f.model, 446.0f),
                      f.model, VntInfoColor(p, entry), 34.0f, y + 52.0f);

    const bool active = VntPhaseActive(entry.status.phase);
    constexpr float buttonTop = 74.0f;
    constexpr float buttonHeight = 28.0f;
    DrawVntSmallButton(c, 30.0f, y + buttonTop, 72.0f, buttonHeight, active ? L"停止" : L"连接",
                       active ? kHitVntDisconnect : kHitVntConnect, static_cast<int>(index), true);
    if (active || entry.status.configChanged) {
        DrawVntSmallButton(c, 110.0f, y + buttonTop, 56.0f, buttonHeight, L"重启",
                           kHitVntRestart, static_cast<int>(index), false);
    }
    DrawVntSmallButton(c, 430.0f, y + buttonTop, 52.0f, buttonHeight, L"删除", kHitVntDelete,
                       static_cast<int>(index), false, true);
    DrawVntSmallButton(c, 370.0f, y + buttonTop, 52.0f, buttonHeight, L"编辑", kHitVntEdit,
                       static_cast<int>(index), false);
}

}  // namespace

float VntDetailContentBottom(const VntSnapshot* vnt) {
    const std::size_t count = vnt != nullptr ? vnt->entries.size() : 0;
    float y = kVntListTop;
    if (count == 0) {
        y += kVntEmptyCardHeight + kVntProfileCardGap;
    } else {
        y += static_cast<float>(count) * (kVntProfileCardHeight + kVntProfileCardGap);
    }
    return y + kVntNewButtonHeight + kVntDetailBottomPadding;
}

void DrawVntDetail(RenderContext& c) {
    Graphics& g = c.g;
    UiFonts& f = c.fonts;
    const Palette& p = c.p;
    static const std::vector<VntEntry> kEmptyEntries;
    const std::vector<VntEntry>& entries = c.vnt != nullptr ? c.vnt->entries : kEmptyEntries;
    const float contentBottom = VntDetailContentBottom(c.vnt);
    const float panelHeight = c.panelHeight;

    const GraphicsState viewportState = g.Save();
    g.SetClip(RectF(0.0f, kScrollViewportTop, kLogicalWidth,
                    std::max(0.0f, panelHeight - kScrollViewportTop)),
              Gdiplus::CombineModeReplace);
    g.TranslateTransform(0.0f, -c.contentScroll);

    std::size_t online = 0;
    for (const VntEntry& entry : entries) {
        online += entry.status.phase == VntPhase::Online ? 1 : 0;
    }
    const std::wstring tail =
        entries.empty() ? std::wstring()
                        : L"在线 " + std::to_wstring(online) + L" / " +
                              std::to_wstring(entries.size());
    DrawSection(c, kVntSectionBaseline, L"组网配置", tail);

    float y = kVntListTop;
    if (entries.empty()) {
        DrawCard(c, kCardLeft, y, kCardWidth, kVntEmptyCardHeight);
        paint::DrawTextAt(g, L"暂无组网配置", f.cardTitle, p.white, 34.0f, y + 34.0f);
        const bool serviceError = c.vnt != nullptr && !c.vnt->serviceError.empty();
        const std::wstring hint =
            serviceError ? c.vnt->serviceError : L"新建配置后即可与其他设备组网";
        paint::DrawTextAt(g, paint::Ellipsize(g, hint, f.model, 444.0f), f.model,
                          serviceError ? p.hot : p.muted, 34.0f, y + 60.0f);
        y += kVntEmptyCardHeight + kVntProfileCardGap;
    } else {
        for (std::size_t i = 0; i < entries.size(); ++i) {
            DrawVntProfileCard(c, entries[i], i, y);
            y += kVntProfileCardHeight + kVntProfileCardGap;
        }
    }

    paint::FillRoundedRect(g, kCardLeft, y, kCardWidth, kVntNewButtonHeight, 12.0f,
                           WithAlpha(p.accent, 18));
    paint::DrawRoundedOutline(g, kCardLeft + 0.5f, y + 0.5f, kCardWidth - 1.0f,
                              kVntNewButtonHeight - 1.0f, 12.0f, WithAlpha(p.accent, 120), 1.0f);
    paint::DrawTextAt(g, L"+ 新建组网配置", f.optionBold, p.accent, kLogicalWidth / 2.0f,
                      y + 27.5f, paint::HAlign::Center);
    FlyoutHitTarget newHit;
    newHit.left = kCardLeft;
    newHit.top = y;
    newHit.right = kCardLeft + kCardWidth;
    newHit.bottom = y + kVntNewButtonHeight;
    newHit.command = kHitVntNew;
    c.hits.push_back(newHit);

    g.Restore(viewportState);

    const float maxScroll = std::max(0.0f, contentBottom - panelHeight);
    if (maxScroll > 0.0f) {
        const float trackTop = 64.0f;
        const float trackHeight = std::max(1.0f, panelHeight - 80.0f);
        const float viewportHeight = panelHeight - kScrollViewportTop;
        const float contentSpan = std::max(1.0f, contentBottom - kScrollViewportTop);
        const float thumbHeight =
            std::clamp(trackHeight * viewportHeight / contentSpan, 36.0f, trackHeight);
        const float thumbTop =
            trackTop + (trackHeight - thumbHeight) *
                           std::clamp(c.contentScroll / maxScroll, 0.0f, 1.0f);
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
    DrawInfoRows(c, kSelfInfoTop, samplingRows, kSelfInfoRowHeight);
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
    DrawCard(c, kCardLeft, kSettingsCardTop, kCardWidth, kSettingsCardHeight);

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
        {L"任务栏显示", &modeLabels, static_cast<int>(c.settings.taskbarMode),
         kHitOptionTaskbarMode},
        {L"任务栏 GPU", &gpuLabels, gpuSelected, kHitOptionTaskbarGpu},
        {L"刷新间隔", &intervalLabels, c.settings.intervalMs == 2000 ? 1 : 0,
         kHitOptionInterval},
        {L"曲线时间范围", &rangeLabels, c.settings.panelHistorySec == 60 ? 1 : 0,
         kHitOptionHistory},
    };
    for (int i = 0; i < kSettingsRowCount; ++i) {
        const float rowTop = kSettingsRowsTop + static_cast<float>(i) * kSettingsRowPitch;
        paint::DrawTextAt(g, rows[i].title, f.settingsTitle, p.white, 34.0f, rowTop + 29.0f);
        DrawSegmented(c, rowTop + 42.0f, *rows[i].labels, rows[i].selected, rows[i].command);
    }

    DrawCard(c, kCardLeft, kSettingsSelfCardTop, kCardWidth, kSettingsSelfCardHeight);
    AddHit(c, kCardLeft, kSettingsSelfCardTop, kCardLeft + kCardWidth,
           kSettingsSelfCardTop + kSettingsSelfCardHeight, kHitSelf);
    paint::DrawIcon(g, paint::Icon::Pulse, 45.0f, 549.0f, 19.0f, p.mid);
    paint::DrawTextAt(g, L"自身开销与版本", f.selfTitle, p.white, 68.0f, 554.0f);
    paint::DrawTextAt(g, L"v" + std::wstring(kVersion), f.selfVersion, p.mid, 448.0f, 554.0f,
                      paint::HAlign::Right);
    paint::DrawIcon(g, paint::Icon::ArrowRight, 471.0f, 549.0f, 14.0f, p.mid);
}
float FlyoutPanelHeight(const Snapshot& snapshot, const HardwareInfo* hardware,
                        const VntSnapshot* vnt, FlyoutPage page, int detailGpu,
                        std::size_t gpuRowSlots) {
    switch (page) {
        case FlyoutPage::Main: {
            const std::size_t rows = std::max<std::size_t>(1, gpuRowSlots);
            return kHeaderHeight + kPrimaryHeight + 10.0f +
                   static_cast<float>(rows) * kGpuRowHeight + 10.0f + kNetworkHeight +
                   kVntCardGap + VntMainCardHeight(vnt) + kFooterHeight;
        }
        case FlyoutPage::Cpu:
            return CpuDetailHeight(snapshot);
        case FlyoutPage::Memory:
            return RamDetailHeight(hardware);
        case FlyoutPage::Gpu:
            return GpuDetailHeight(snapshot, detailGpu);
        case FlyoutPage::Network:
            return std::min(kDetailMaxHeight, NetworkContentBottom(snapshot));
        case FlyoutPage::Vnt:
            return std::min(kDetailMaxHeight, VntDetailContentBottom(vnt));
        case FlyoutPage::Self:
            return SelfDetailHeight();
        case FlyoutPage::Settings:
            return SettingsDetailHeight();
    }
    return kDetailMaxHeight;
}

float NetworkMaximumScroll(const Snapshot& snapshot, float panelHeight) {
    return std::max(0.0f, NetworkContentBottom(snapshot) - panelHeight);
}

float VntMaximumScroll(const VntSnapshot* vnt, float panelHeight) {
    return std::max(0.0f, VntDetailContentBottom(vnt) - panelHeight);
}

}  // namespace wm
