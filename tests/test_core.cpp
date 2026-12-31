#include "core/metrics.h"
#include "core/latest_value.h"
#include "core/hardware_types.h"
#ifndef WM_TEST_MODEL_ONLY
#include "core/details.h"
#include "core/network.h"
#include "core/sampler.h"
#include "core/hardware_info.h"
#include "core/temperature_payload.h"
#include "core/secure_storage.h"
#include <windows.h>
#include <aclapi.h>
#include <sddl.h>
#endif
#include "core/history.h"
#include "core/sampling_policy.h"
#include "core/settings_update.h"
#include "core/thermal.h"
#include "core/tray_tooltip.h"
#include "core/app_settings.h"
#include "core/view_model.h"
#include "core/format.h"
#include "core/json.h"
#include "core/vnt_profile.h"
#include "core/vnt_state.h"
#ifndef WM_TEST_MODEL_ONLY
#include "core/network_control.h"
#include "ui/ui_actions.h"
#include "vnt/vnt_api.h"
#endif

#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <limits>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace {

int failures = 0;

void Expect(bool condition, const char* message) {
    if (!condition) {
        std::fprintf(stderr, "FAIL: %s\n", message);
        ++failures;
    }
}

bool NearlyEqual(double a, double b, double epsilon = 0.0001) {
    return std::fabs(a - b) <= epsilon;
}

#ifndef WM_TEST_MODEL_ONLY
std::string Utf8(const std::wstring& text) {
    if (text.empty()) {
        return {};
    }
    const int length = WideCharToMultiByte(CP_UTF8, 0, text.data(),
                                           static_cast<int>(text.size()), nullptr, 0, nullptr,
                                           nullptr);
    std::string result(static_cast<std::size_t>(length), '\0');
    WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), result.data(),
                        length, nullptr, nullptr);
    return result;
}
#endif

void TestCpuUsage() {
    const wm::CpuTimes previous{100, 200, 100};
    const wm::CpuTimes current{200, 400, 200};
    double usage = -1.0;
    Expect(wm::ComputeCpuUsage(previous, current, usage), "CPU usage should be computable");
    Expect(NearlyEqual(usage, 66.6666667), "CPU usage should account for idle inside kernel time");

    double zeroDeltaUsage = -1.0;
    Expect(!wm::ComputeCpuUsage(previous, previous, zeroDeltaUsage),
           "zero CPU delta should not be treated as a valid sample");

    const wm::CpuTimes wrapped{100, 200, 100};
    const wm::CpuTimes afterWrap{50, 150, 100};
    double wrappedUsage = 0.0;
    Expect(!wm::ComputeCpuUsage(wrapped, afterWrap, wrappedUsage),
           "counter wrap/regression should be rejected");

    // All time spent idle must produce zero usage; all time busy must produce 100%.
    double idleUsage = -1.0;
    Expect(wm::ComputeCpuUsage({0, 0, 0}, {100, 100, 0}, idleUsage),
           "idle-only sample should be valid");
    Expect(NearlyEqual(idleUsage, 0.0), "idle-only sample should be zero percent");

    double busyUsage = -1.0;
    Expect(wm::ComputeCpuUsage({0, 0, 0}, {0, 100, 0}, busyUsage),
           "busy-only sample should be valid");
    Expect(NearlyEqual(busyUsage, 100.0), "busy-only sample should be 100 percent");
}

void TestMemoryUsage() {
    Expect(NearlyEqual(wm::ComputeMemoryUsagePercent(1000, 250), 75.0),
           "memory usage should be total minus available");
    Expect(NearlyEqual(wm::ComputeMemoryUsagePercent(1000, 1000), 0.0),
           "all-available memory should be zero percent");
    Expect(NearlyEqual(wm::ComputeMemoryUsagePercent(0, 0), 0.0),
           "zero total memory should be guarded");
}

void TestSnapshotMemoryPercent() {
    wm::Snapshot snapshot;
    Expect(!wm::MemoryUsagePercent(snapshot).has_value(),
           "an invalid memory snapshot should not produce a percentage");

    snapshot.memory.valid = true;
    Expect(!wm::MemoryUsagePercent(snapshot).has_value(),
           "a validated snapshot without total memory should not produce a percentage");

    snapshot.memory.totalBytes = 1000;
    snapshot.memory.availableBytes = 250;
    const auto percent = wm::MemoryUsagePercent(snapshot);
    Expect(percent.has_value() && NearlyEqual(*percent, 75.0),
           "valid snapshot memory should use total minus available");

    snapshot.memory.availableBytes = 0;
    Expect(wm::MemoryUsagePercent(snapshot) == std::optional<double>(100.0),
           "fully used memory should report 100 percent");

    snapshot.memory.availableBytes = 2000;
    Expect(wm::MemoryUsagePercent(snapshot) == std::optional<double>(0.0),
           "snapshot memory percentage should clamp below zero");
}

void TestValueFormatting() {
    Expect(wm::FormatBytes(0) == L"0 B", "byte formatting should keep small values in bytes");
    Expect(wm::FormatBytes(1536, 1) == L"1.5 KB", "byte formatting should use binary units");
    Expect(wm::FormatBytes(1024ULL * 1024ULL) == L"1.0 MB",
           "byte formatting should select the matching unit");
    Expect(wm::FormatByteRate(1536.0) == L"1.5 KB/s",
           "rate formatting should append the per-second unit");
    Expect(wm::FormatByteRate(std::numeric_limits<double>::infinity()) == L"—",
           "an invalid rate should render as a missing value");
    Expect(wm::FormatFixed(1.2, 2) == L"1.20", "fixed formatting should honour its precision");

    std::wstring number;
    std::wstring unit;
    wm::SplitValueUnit(L"12.3 MB/s", number, unit);
    Expect(number == L"12.3" && unit == L"MB/s",
           "value/unit splitting should keep the last space as the separator");
    wm::SplitValueUnit(L"—", number, unit);
    Expect(number == L"—" && unit.empty(),
           "a value without a unit should be returned unchanged by the splitter");
}

void TestInterfaceMetricInput() {
    const wm::InterfaceMetricInput automatic = wm::ParseInterfaceMetricInput(L"35");
    Expect(automatic.valid && automatic.value == 35 &&
               automatic.error == wm::InterfaceMetricInputError::None,
           "a decimal interface metric should parse");
    const wm::InterfaceMetricInput spaced = wm::ParseInterfaceMetricInput(L" 120 ");
    Expect(spaced.valid && spaced.value == 120,
           "surrounding whitespace around an interface metric should be ignored");
    const wm::InterfaceMetricInput leadingZeros = wm::ParseInterfaceMetricInput(L"0007");
    Expect(leadingZeros.valid && leadingZeros.value == 7,
           "leading zeros in an interface metric should not change its value");
    Expect(wm::ParseInterfaceMetricInput(L"1").valid &&
               wm::ParseInterfaceMetricInput(L"9999").value == 9999,
           "the inclusive interface metric bounds should be accepted");

    Expect(wm::ParseInterfaceMetricInput(L"").error ==
               wm::InterfaceMetricInputError::Empty &&
               wm::ParseInterfaceMetricInput(L"   ").error ==
                   wm::InterfaceMetricInputError::Empty,
           "an empty interface metric should be rejected as empty");
    Expect(wm::ParseInterfaceMetricInput(L"12a").error ==
               wm::InterfaceMetricInputError::NotDigits &&
               wm::ParseInterfaceMetricInput(L"-1").error ==
                   wm::InterfaceMetricInputError::NotDigits &&
               wm::ParseInterfaceMetricInput(L"1.5").error ==
                   wm::InterfaceMetricInputError::NotDigits,
           "signs, decimals and non-digits should be rejected");
    Expect(wm::ParseInterfaceMetricInput(L"0").error ==
               wm::InterfaceMetricInputError::OutOfRange &&
               wm::ParseInterfaceMetricInput(L"10000").error ==
                   wm::InterfaceMetricInputError::OutOfRange &&
               wm::ParseInterfaceMetricInput(L"999999999999999999999999").error ==
                   wm::InterfaceMetricInputError::OutOfRange,
           "interface metrics outside 1..9999 or overflowing should be rejected");

    wm::InterfaceMetric metric;
    Expect(wm::FormatInterfaceMetric(metric) == L"不可用",
           "an unavailable interface metric should not be shown as a number");
    metric.valid = true;
    metric.automatic = true;
    metric.value = 35;
    Expect(wm::FormatInterfaceMetric(metric) == L"自动 35",
           "an automatic interface metric should show its effective value");
    metric.automatic = false;
    metric.value = 10;
    Expect(wm::FormatInterfaceMetric(metric) == L"手动 10",
           "a manual interface metric should show as manual");
}

void TestNetworkRate() {
    double receive = -1.0;
    double transmit = -1.0;
    Expect(wm::ComputeNetworkRate(1000, 2000, 3000, 6000, 2.0, receive, transmit),
           "network rate should be computable from counter deltas");
    Expect(NearlyEqual(receive, 1000.0), "network receive rate should use elapsed time");
    Expect(NearlyEqual(transmit, 2000.0), "network transmit rate should use elapsed time");

    Expect(wm::ComputeNetworkRate(100, 200, 100, 200, 1.0, receive, transmit),
           "zero byte delta should be a valid zero rate");
    Expect(NearlyEqual(receive, 0.0) && NearlyEqual(transmit, 0.0),
           "zero byte delta should produce zero rates");

    const std::uint64_t high = std::uint64_t{1} << 63;
    Expect(wm::ComputeNetworkRate(high, high, high + 2048, high + 4096, 2.0, receive, transmit),
           "64-bit counters above 2^63 should remain valid");
    Expect(NearlyEqual(receive, 1024.0) && NearlyEqual(transmit, 2048.0),
           "64-bit counter deltas should be computed without overflow");

    const double untouchedReceive = 123.0;
    const double untouchedTransmit = 456.0;
    receive = untouchedReceive;
    transmit = untouchedTransmit;
    Expect(!wm::ComputeNetworkRate(1000, 2000, 999, 2001, 1.0, receive, transmit),
           "a receive counter reset should invalidate the sample");
    Expect(!wm::ComputeNetworkRate(1000, 2000, 1001, 1999, 1.0, receive, transmit),
           "a transmit counter reset should invalidate the sample");
    Expect(!wm::ComputeNetworkRate(1000, 2000, 1001, 2001, 0.0, receive, transmit),
           "zero elapsed time should invalidate the sample");
    Expect(!wm::ComputeNetworkRate(1000, 2000, 1001, 2001,
                                   std::numeric_limits<double>::quiet_NaN(), receive, transmit),
           "NaN elapsed time should invalidate the sample");
    Expect(!wm::ComputeNetworkRate(1000, 2000, 1001, 2001,
                                   std::numeric_limits<double>::infinity(), receive, transmit),
           "infinite elapsed time should invalidate the sample");
    Expect(receive == untouchedReceive && transmit == untouchedTransmit,
           "an invalid network sample should not overwrite output rates");
}

void TestAggregateNetworkRates() {
    std::vector<wm::NetworkInterfaceSample> networks(4);
    networks[0].connected = true;
    networks[0].ratesValid = true;
    networks[0].receiveBytesPerSecond = 100.0;
    networks[0].transmitBytesPerSecond = 50.0;
    networks[1].connected = true;
    networks[1].ratesValid = true;
    networks[1].receiveBytesPerSecond = 200.0;
    networks[1].transmitBytesPerSecond = 75.0;
    networks[2].connected = false;
    networks[2].ratesValid = true;
    networks[2].receiveBytesPerSecond = 1000.0;
    networks[2].transmitBytesPerSecond = 1000.0;
    networks[3].connected = true;
    networks[3].ratesValid = false;
    networks[3].receiveBytesPerSecond = 500.0;
    networks[3].transmitBytesPerSecond = 500.0;

    const wm::NetworkRateSummary summary = wm::AggregateNetworkRates(networks);
    Expect(summary.valid, "connected adapters with valid rates should aggregate");
    Expect(NearlyEqual(summary.receiveBytesPerSecond, 300.0),
           "aggregate receive rate should sum valid connected adapters");
    Expect(NearlyEqual(summary.transmitBytesPerSecond, 125.0),
           "aggregate transmit rate should sum valid connected adapters");

    std::vector<wm::NetworkInterfaceSample> pending(2);
    pending[0].connected = true;
    pending[1].connected = false;
    pending[1].ratesValid = true;
    pending[1].receiveBytesPerSecond = 42.0;
    const wm::NetworkRateSummary unavailable = wm::AggregateNetworkRates(pending);
    Expect(!unavailable.valid, "no connected adapter with a valid rate should be unavailable");
    Expect(NearlyEqual(unavailable.receiveBytesPerSecond, 0.0) &&
               NearlyEqual(unavailable.transmitBytesPerSecond, 0.0),
           "unavailable aggregate should not expose stale or disconnected rates");

    Expect(!wm::AggregateNetworkRates({}).valid,
           "an empty adapter list should not produce a zero rate");
}

void TestAggregateNetworkRatesPrefersHardware() {
    std::vector<wm::NetworkInterfaceSample> networks(3);
    networks[0].connected = true;
    networks[0].ratesValid = true;
    networks[0].hardware = true;
    networks[0].receiveBytesPerSecond = 1000.0;
    networks[0].transmitBytesPerSecond = 100.0;
    // A tunnel mirrors the same bytes at the physical adapter underneath.
    networks[1].connected = true;
    networks[1].ratesValid = true;
    networks[1].receiveBytesPerSecond = 900.0;
    networks[1].transmitBytesPerSecond = 90.0;
    networks[2].connected = true;
    networks[2].ratesValid = true;
    networks[2].receiveBytesPerSecond = 50.0;
    networks[2].transmitBytesPerSecond = 5.0;

    const wm::NetworkRateSummary physical = wm::AggregateNetworkRates(networks);
    Expect(physical.valid, "a connected physical adapter should aggregate");
    Expect(NearlyEqual(physical.receiveBytesPerSecond, 1000.0),
           "aggregate should not double count tunnel traffic");
    Expect(NearlyEqual(physical.transmitBytesPerSecond, 100.0),
           "aggregate transmit should not double count tunnel traffic");

    // With no hardware adapter (for example a VM) the old all-adapter
    // behaviour remains.
    networks[0].hardware = false;
    const wm::NetworkRateSummary virtualOnly = wm::AggregateNetworkRates(networks);
    Expect(virtualOnly.valid, "virtual-only machines should still aggregate");
    Expect(NearlyEqual(virtualOnly.receiveBytesPerSecond, 1950.0),
           "virtual-only fallback should sum all valid connected adapters");
    Expect(NearlyEqual(virtualOnly.transmitBytesPerSecond, 195.0),
           "virtual-only fallback should sum transmit rates");
}

void TestNetworkDisplayPolicies() {
    wm::Snapshot snapshot;
    snapshot.networkSampled = true;
    wm::NetworkInterfaceSample physical;
    physical.connected = true;
    physical.hardware = true;
    physical.ratesValid = true;
    physical.receiveBytesPerSecond = 100.0;
    physical.transmitBytesPerSecond = 10.0;
    wm::NetworkInterfaceSample tunnel;
    tunnel.connected = true;
    tunnel.ratesValid = true;
    tunnel.receiveBytesPerSecond = 900.0;
    tunnel.transmitBytesPerSecond = 90.0;
    wm::NetworkInterfaceSample secondPhysical;
    secondPhysical.connected = true;
    secondPhysical.hardware = true;
    secondPhysical.ratesValid = true;
    secondPhysical.receiveBytesPerSecond = 50.0;
    secondPhysical.transmitBytesPerSecond = 5.0;
    snapshot.networks = {physical, tunnel, secondPhysical};

    const wm::NetworkRateSummary primary = wm::PrimaryNetworkRate(snapshot);
    Expect(primary.valid && NearlyEqual(primary.receiveBytesPerSecond, 100.0) &&
               NearlyEqual(primary.transmitBytesPerSecond, 10.0),
           "the home network card should use one selected adapter's rate");

    const wm::NetworkRateSummary taskbar = wm::TaskbarNetworkRate(snapshot);
    Expect(taskbar.valid && NearlyEqual(taskbar.receiveBytesPerSecond, 150.0) &&
               NearlyEqual(taskbar.transmitBytesPerSecond, 15.0),
           "the taskbar should sum valid physical adapters without double-counting a tunnel");

    snapshot.networkSampled = false;
    Expect(!wm::PrimaryNetworkRate(snapshot).valid &&
               !wm::TaskbarNetworkRate(snapshot).valid,
           "network display policies must keep an unsampled frame unavailable");
}

void TestSamplingPlan() {
    const wm::SamplingPlan hidden =
        wm::BuildSamplingPlan(false, false, wm::TaskbarMode::AllMetrics);
    Expect(!hidden.detailsActive && !hidden.perCoreActive && !hidden.networkActive &&
               !hidden.networkMetadataActive,
           "hidden UI should disable all expensive collectors");

    const wm::SamplingPlan all =
        wm::BuildSamplingPlan(false, true, wm::TaskbarMode::AllMetrics);
    Expect(all.detailsActive && !all.perCoreActive && all.networkActive &&
               !all.networkMetadataActive,
           "taskbar AllMetrics should sample GPU and network rates without per-core or metadata");

    const wm::SamplingPlan networkOnly =
        wm::BuildSamplingPlan(false, true, wm::TaskbarMode::NetworkOnly);
    Expect(!networkOnly.detailsActive && !networkOnly.perCoreActive &&
               networkOnly.networkActive && !networkOnly.networkMetadataActive,
           "network-only taskbar should avoid GPU and per-core sampling");

    const wm::SamplingPlan hardwareOnly =
        wm::BuildSamplingPlan(false, true, wm::TaskbarMode::HardwareOnly);
    Expect(hardwareOnly.detailsActive && !hardwareOnly.perCoreActive &&
               !hardwareOnly.networkActive && !hardwareOnly.networkMetadataActive,
           "hardware-only taskbar should avoid network and per-core sampling");

    const wm::SamplingPlan flyout =
        wm::BuildSamplingPlan(true, false, wm::TaskbarMode::HardwareOnly);
    Expect(flyout.detailsActive && flyout.perCoreActive && flyout.networkActive &&
               flyout.networkMetadataActive,
           "a visible flyout should enable all detail collectors");

    const wm::SamplingPlan flyoutNetworkOnly =
        wm::BuildSamplingPlan(true, true, wm::TaskbarMode::NetworkOnly);
    Expect(flyoutNetworkOnly.detailsActive && flyoutNetworkOnly.perCoreActive &&
               flyoutNetworkOnly.networkActive && flyoutNetworkOnly.networkMetadataActive,
           "a visible flyout should enable full details even in network-only taskbar mode");
}

void TestSettingsValidation() {
    wm::UiSettings settings;
    Expect(wm::TryApplyUiSetting(settings, wm::UiSettingField::SamplingInterval, 2000) &&
               settings.intervalMs == 2000,
           "a valid sampling interval should update through the shared entry point");
    Expect(!wm::TryApplyUiSetting(settings, wm::UiSettingField::SamplingInterval, 1500) &&
               settings.intervalMs == 2000,
           "an invalid sampling interval should leave the previous value untouched");

    Expect(wm::TryApplyUiSetting(settings, wm::UiSettingField::ThemePreference, 0) &&
               settings.themePreference == wm::ThemePreference::FollowSystem,
           "the legacy follow-system theme value should remain loadable");
    Expect(!wm::TryApplyUiSetting(settings, wm::UiSettingField::ThemePreference, 3) &&
               settings.themePreference == wm::ThemePreference::FollowSystem,
           "an invalid theme should be rejected without mutation");

    Expect(wm::TryApplyUiSetting(settings, wm::UiSettingField::TaskbarGpu, 64) &&
               settings.taskbarGpu == 64,
           "the taskbar GPU upper bound should be accepted");
    Expect(wm::TryApplyUiSetting(settings, wm::UiSettingField::TaskbarGpu, -1) &&
               settings.taskbarGpu == -1,
           "automatic taskbar GPU selection should be a valid setting");
    Expect(!wm::TryApplyUiSetting(settings, wm::UiSettingField::TaskbarGpu, 65) &&
               settings.taskbarGpu == -1,
           "an out-of-range taskbar GPU should not modify the setting");

    Expect(wm::TryApplyUiSetting(settings, wm::UiSettingField::HistoryWindow, 60) &&
               settings.panelHistorySec == 60,
           "a supported history window should update the setting");
    Expect(!wm::TryApplyUiSetting(settings, wm::UiSettingField::HistoryWindow, 45) &&
               settings.panelHistorySec == 60,
           "an unsupported history window should be rejected");
    Expect(!wm::TryApplyUiSetting(settings, wm::UiSettingField::TaskbarMode, 3),
           "an invalid taskbar mode should be rejected");
}

void TestTrayTooltip() {
    const wm::UiSettings settings;
    wm::Snapshot snapshot;
    Expect(wm::BuildTrayTooltip(snapshot, true, true, settings, nullptr) ==
               L"WindowsMonitor 已暂停 · 右键托盘图标恢复",
           "the paused tooltip should explain how to resume");
    Expect(wm::BuildTrayTooltip(snapshot, false, false, settings, nullptr) ==
               L"WindowsMonitor 正在采样…",
           "a missing first snapshot should show the sampling placeholder");

    snapshot.cpu.valid = true;
    snapshot.cpu.percent = 12.34;
    snapshot.memory.valid = true;
    snapshot.memory.totalBytes = 8ULL << 30;
    snapshot.memory.usedBytes = 4ULL << 30;
    snapshot.memory.availableBytes = 4ULL << 30;
    snapshot.self.valid = true;
    snapshot.self.cpuPercent = 0.5;
    snapshot.self.privateBytes = 1536;
    snapshot.temperatureEnabled = true;
    snapshot.temperatures.push_back({L"cpu", L"CPU", L"CPU Package", 70.0});
    snapshot.gpus.resize(1);
    snapshot.gpus[0].name = L"GPU";
    snapshot.gpus[0].temperatureLimitC = 85;
    snapshot.temperatures.push_back({L"gpu", L"GPU", L"GPU Core", 60.0});

    wm::HardwareInfo hardware;
    hardware.cpu.fullName = L"13th Gen Intel(R) Core(TM) i9-13900HX";
    const std::wstring tip = wm::BuildTrayTooltip(snapshot, false, true, settings, &hardware);
    Expect(tip.find(L"CPU 12.3%  ·  内存 4.0 / 8.0 GB") != std::wstring::npos,
           "the tooltip should format CPU and physical-memory usage");
    Expect(tip.find(L"\n自身 0.50%  ·  1.5 KB") != std::wstring::npos,
           "the tooltip should include the process overhead line");
    Expect(tip.find(L"\nCPU 70°C  ·  GPU 60°C") != std::wstring::npos,
           "the tooltip should use the resolved CPU and GPU temperature readings");
}

#ifndef WM_TEST_MODEL_ONLY
void TestSettingFieldMapping() {
    Expect(wm::ui::SettingFieldForAction(wm::ui::Action::SetTheme) ==
               wm::UiSettingField::ThemePreference,
           "the theme UI action should map to the theme field");
    Expect(wm::ui::SettingFieldForAction(wm::ui::Action::SetIntervalMs) ==
               wm::UiSettingField::SamplingInterval,
           "the interval UI action should map to the sampling field");
    Expect(!wm::ui::SettingFieldForAction(wm::ui::Action::TogglePause).has_value(),
           "pause is orchestration, not a persisted setting field");
}
#endif

void TestPrimaryNetworkSelection() {
    std::vector<wm::NetworkInterfaceSample> networks(3);
    networks[0].connected = true;
    networks[0].ratesValid = true;
    networks[0].hardware = true;
    networks[0].name = L"WLAN";
    networks[1].connected = true;
    networks[1].ratesValid = true;
    networks[1].hardware = false;
    networks[1].name = L"VPN";
    networks[2].connected = false;
    networks[2].ratesValid = false;
    networks[2].name = L"以太网";
    const wm::NetworkInterfaceSample* primary = wm::SelectPrimaryNetwork(networks);
    Expect(primary == &networks[0], "primary network should prefer a connected physical adapter");
    networks[0].ratesValid = false;
    primary = wm::SelectPrimaryNetwork(networks);
    Expect(primary == &networks[0],
           "a connected adapter should still win over a tunnel without a valid rate");
    Expect(wm::SelectPrimaryNetwork({}) == nullptr, "empty network list should have no primary");
}

void TestLatestValue() {
    wm::LatestValue<int> buffer;
    for (int i = 1; i <= 100; ++i) {
        buffer.Write(i);
    }
    Expect(buffer.Read() == 100, "latest-value buffer should publish the last written value");
    Expect(buffer.Read() == 100, "latest-value buffer should keep the latest value for repeated reads");

    wm::LatestValue<std::uint64_t> threaded;
    constexpr std::uint64_t kLast = 20000;
    std::atomic<bool> writerDone{false};
    std::thread writer([&] {
        for (std::uint64_t i = 1; i <= kLast; ++i) {
            threaded.Write(i);
        }
        writerDone.store(true, std::memory_order_release);
    });

    std::uint64_t lastSeen = 0;
    bool monotonic = true;
    while (!writerDone.load(std::memory_order_acquire) || lastSeen < kLast) {
        const std::uint64_t value = threaded.Read();
        if (value < lastSeen || value > kLast) {
            monotonic = false;
            break;
        }
        lastSeen = value;
    }
    writer.join();

    Expect(monotonic, "latest-value reader should only observe monotonic published values");
    Expect(lastSeen == kLast, "latest-value reader should eventually observe the final value");
}

#ifndef WM_TEST_MODEL_ONLY
void TestGpuLuidParsing() {
    std::uint32_t high = 123;
    std::uint32_t low = 456;
    Expect(wm::ParseGpuLuid(
               L"pid_1234_luid_0x00000000_0x00010FDA_phys_0_eng_0_engtype_3D", high, low),
           "GPU engine instance LUID should parse");
    Expect(high == 0 && low == 0x00010FDA, "GPU engine LUID should preserve the low part");

    Expect(wm::ParseGpuLuid(L"luid_0x00000000_0x0001131f_phys_0", high, low),
           "GPU adapter memory instance LUID should parse");
    Expect(high == 0 && low == 0x0001131F, "GPU adapter memory LUID should parse lowercase hex");

    Expect(!wm::ParseGpuLuid(L"pid_1_no_luid_here", high, low),
           "instance without a LUID should be rejected");
    Expect(!wm::ParseGpuLuid(L"luid_0x1234", high, low),
           "truncated LUID should be rejected");
}

void TestRemoteDisplayDetection() {
    Expect(wm::IsRemoteDisplayDeviceInstance(
               L"SWD\\REMOTEDISPLAYENUM\\RDPIDD_INDIRECTDISPLAY&SESSIONID_0001"),
           "the Microsoft Remote Display Adapter should be recognized");
    Expect(wm::IsRemoteDisplayDeviceInstance(L"swd\\remotedisplayenum\\session"),
           "the remote display instance prefix should be matched case-insensitively");
    Expect(!wm::IsRemoteDisplayDeviceInstance(
               L"PCI\\VEN_8086&DEV_A788&SUBSYS_3B5317AA&REV_04\\3&11583659&0&10"),
           "a physical display adapter should not be treated as a remote display");
    Expect(!wm::IsRemoteDisplayDeviceInstance(L""),
           "an empty instance ID should not be treated as a remote display");
}

void TestUnknownGpuLuidDetection() {
    std::vector<wm::GpuAdapterSample> adapters(2);
    adapters[0].luidLow = 0x00010ED2;
    adapters[1].luidLow = 0x428F93CB;
    const std::vector<std::uint64_t> ignored = {0x00000000000111E8ULL};

    Expect(!wm::IsUnknownGpuLuid(0, 0x00010ED2, adapters, ignored),
           "an enumerated adapter LUID should not be considered unknown");
    Expect(!wm::IsUnknownGpuLuid(0, 0x00000111E8, adapters, ignored),
           "an ignored software or remote adapter LUID should not trigger re-enumeration");
    Expect(wm::IsUnknownGpuLuid(0, 0xDEADBEEF, adapters, ignored),
           "a new LUID missing from the cached adapters should require re-enumeration");
}

void TestGpuVersionFormatting() {
    Expect(wm::NvidiaShortDriverVersion(L"32.0.15.6094") == L"560.94",
           "NVIDIA Windows driver version should convert to the public short version");
    Expect(wm::NvidiaShortDriverVersion(L"32.0.15.7680") == L"576.80",
           "NVIDIA short version should retain the two-digit minor component");
    Expect(wm::NvidiaShortDriverVersion(L"32.0.16.1088") == L"610.88",
           "NVIDIA short version should handle the newer Windows version prefix");
    Expect(wm::NvidiaShortDriverVersion(L"27.21.14.5671") == L"456.71",
           "legacy NVIDIA Windows driver versions should also be recognized");
    Expect(wm::NvidiaShortDriverVersion(L"31.0.101.5187").empty(),
           "non-NVIDIA Windows driver versions should not be misread as NVIDIA versions");
    Expect(wm::NvidiaShortDriverVersion(L"32.0.15").empty(),
           "incomplete driver versions should be rejected");
    Expect(wm::NvidiaShortDriverVersion(L"32.0.15.6094.1").empty(),
           "driver versions with trailing components should be rejected");

    Expect(wm::FormatCudaDriverVersion(12060) == L"12.6",
           "NVML CUDA version 12060 should format as 12.6");
    Expect(wm::FormatCudaDriverVersion(12090) == L"12.9",
           "NVML CUDA version 12090 should format as 12.9");
    Expect(wm::FormatCudaDriverVersion(13000) == L"13.0",
           "NVML CUDA version 13000 should keep its .0 minor component");
    Expect(wm::FormatCudaDriverVersion(0).empty(),
           "an unavailable CUDA version should not format as 0.0");
    Expect(wm::FormatCudaDriverVersion(-1).empty(),
           "a negative CUDA version should be rejected");
}
#endif

void TestThermalClassification() {
    const double gaps[] = {31.0, 30.0, 16.0, 15.0, 6.0, 5.0, 0.0, -1.0};
    const wm::ThermalBand expected[] = {
        wm::ThermalBand::Sufficient, wm::ThermalBand::Moderate, wm::ThermalBand::Moderate,
        wm::ThermalBand::NearLimit,  wm::ThermalBand::NearLimit, wm::ThermalBand::Critical,
        wm::ThermalBand::Critical,   wm::ThermalBand::Critical,
    };
    for (std::size_t i = 0; i < sizeof(gaps) / sizeof(gaps[0]); ++i) {
        wm::ThermalBand band = wm::ClassifyThermal(100.0 - gaps[i], 100.0);
        Expect(band == expected[i], "thermal boundary ties should fall into the hotter band");
    }
    Expect(wm::ClassifyThermal(82.0, 100.0) == wm::ThermalBand::Moderate,
           "82 C with a 100 C limit should be yellow");
    Expect(wm::ClassifyThermal(82.0, 87.0) == wm::ThermalBand::Critical,
           "82 C with an 87 C limit should be red");
    Expect(wm::ClassifyThermal(std::nullopt, 100.0) == wm::ThermalBand::NoReading,
           "a missing reading must not be classified as critical");
    Expect(wm::ClassifyThermal(46.0, std::nullopt) == wm::ThermalBand::NoLimit,
           "a missing limit must stay neutral");
    Expect(wm::ClassifyThermal(46.0, 0.0) == wm::ThermalBand::NoLimit,
           "a non-positive limit must not produce a colour band");
    Expect(wm::ClassifyThermal(std::nullopt, std::nullopt) == wm::ThermalBand::NoReading,
           "two missing inputs mean no reading");

    const std::optional<double> known =
        wm::CpuReferenceTemperatureC(L"13th Gen Intel(R) Core(TM) i9-13900HX");
    Expect(known.has_value() && NearlyEqual(*known, 100.0),
           "i9-13900HX has a 100 C reference limit");
    Expect(wm::CpuReferenceTemperatureC(L"intel core i9-13900hx").has_value(),
           "CPU model lookup should be case-insensitive");
    Expect(!wm::CpuReferenceTemperatureC(L"Intel Core i7-13700HX").has_value(),
           "unknown CPU models must not inherit another model's limit");
    Expect(!wm::CpuReferenceTemperatureC(L"").has_value(),
           "an empty CPU model must not produce a limit");
}

void TestResolvedThermalRules() {
    wm::Snapshot snapshot;
    snapshot.temperatureEnabled = true;
    snapshot.temperatureConnected = true;
    snapshot.temperatures.push_back({L"cpu", L"CPU", L"Core Average", 70.0});
    snapshot.temperatures.push_back({L"cpu", L"CPU", L"CPU Package", 65.0});

    wm::HardwareInfo hardware;
    hardware.cpu.fullName = L"13th Gen Intel(R) Core(TM) i9-13900HX";
    const wm::ThermalState cpu = wm::ResolveCpuThermal(snapshot, &hardware);
    Expect(cpu.hasReading && NearlyEqual(cpu.celsius, 65.0),
           "CPU thermal resolution should prefer the package sensor");
    Expect(cpu.sensor == L"CPU Package",
           "CPU thermal resolution should expose the selected sensor");
    Expect(cpu.limitC && NearlyEqual(*cpu.limitC, 100.0),
           "CPU thermal resolution should use the supplied inventory for its limit");

    const wm::ThermalState withoutInventory = wm::ResolveCpuThermal(snapshot, nullptr);
    Expect(withoutInventory.hasReading && NearlyEqual(withoutInventory.celsius, 65.0),
           "thermal resolution should work before the inventory is ready");
    Expect(!withoutInventory.limitC.has_value(),
           "a missing inventory must not invent a temperature limit");

    snapshot.gpus.resize(2);
    snapshot.gpus[0].name = L"Intel(R) UHD Graphics";
    snapshot.gpus[1].name = L"NVIDIA GeForce RTX 4060 Laptop GPU";
    snapshot.gpus[1].temperatureLimitC = 87;
    snapshot.temperatures.push_back({L"gpu", L"Intel(R) UHD Graphics", L"GPU Core", 45.0});
    snapshot.temperatures.push_back(
        {L"gpu", L"NVIDIA GeForce RTX 4060 Laptop GPU", L"GPU Hot Spot", 90.0});
    snapshot.temperatures.push_back(
        {L"gpu", L"NVIDIA GeForce RTX 4060 Laptop GPU", L"GPU Core", 60.0});

    const wm::ThermalState intel = wm::ResolveGpuThermal(snapshot, 0);
    Expect(intel.hasReading && NearlyEqual(intel.celsius, 45.0),
           "each GPU should match its own sensor by adapter name");
    const wm::ThermalState nvidia = wm::ResolveGpuThermal(snapshot, 1);
    Expect(nvidia.hasReading && NearlyEqual(nvidia.celsius, 60.0),
           "GPU thermal resolution should prefer core temperature over hot spot");
    Expect(nvidia.limitC && NearlyEqual(*nvidia.limitC, 87.0),
           "GPU thermal resolution should keep the adapter-specific limit");

    wm::Snapshot withoutAdapters = snapshot;
    withoutAdapters.gpus.clear();
    const wm::ThermalState unbound = wm::ResolveAnyGpuThermal(withoutAdapters);
    Expect(unbound.hasReading,
           "the tooltip fallback should retain a GPU temperature without adapter details");
    Expect(!unbound.limitC.has_value(),
           "an unbound GPU temperature must not borrow another adapter's limit");
}

wm::Snapshot MakeHistorySnapshot(int step) {
    wm::Snapshot snapshot;
    snapshot.cpu.valid = true;
    snapshot.cpu.percent = static_cast<double>(step);
    snapshot.memory.valid = true;
    snapshot.memory.totalBytes = 1000;
    snapshot.memory.availableBytes = 200;
    snapshot.memory.usedBytes = 800;
    snapshot.detailsSampled = true;
    snapshot.networkSampled = true;

    wm::GpuAdapterSample discrete;
    discrete.luidHigh = 0;
    discrete.luidLow = 1;
    discrete.utilizationValid = true;
    discrete.utilizationPercent = static_cast<double>(step) * 2.0;
    snapshot.gpus.push_back(discrete);
    wm::GpuAdapterSample integrated;
    integrated.luidHigh = 0;
    integrated.luidLow = 2;
    integrated.utilizationValid = true;
    integrated.utilizationPercent = static_cast<double>(step) * 3.0;
    snapshot.gpus.push_back(integrated);

    wm::NetworkInterfaceSample wifi;
    wifi.luid = 1;
    wifi.connected = true;
    wifi.hardware = true;
    wifi.ratesValid = true;
    wifi.receiveBytesPerSecond = static_cast<double>(step) * 100.0;
    wifi.transmitBytesPerSecond = static_cast<double>(step) * 10.0;
    snapshot.networks.push_back(wifi);
    wm::NetworkInterfaceSample tunnel;
    tunnel.luid = 2;
    tunnel.connected = true;
    tunnel.hardware = false;
    tunnel.ratesValid = true;
    tunnel.receiveBytesPerSecond = 999999.0;
    tunnel.transmitBytesPerSecond = 999999.0;
    snapshot.networks.push_back(tunnel);
    return snapshot;
}

void TestHistoryTimeWindows() {
    wm::SampleHistory history;
    for (int second = 0; second <= 70; ++second) {
        history.AppendAt(static_cast<double>(second), MakeHistorySnapshot(second));
    }

    const auto thirty = history.Series(wm::HistorySeries::Cpu, 0, 30.0);
    Expect(thirty.size() == 31, "a 30-second window at 1 Hz should retain ages 0..30");
    Expect(NearlyEqual(thirty.front().ageSeconds, 30.0) &&
               NearlyEqual(thirty.back().ageSeconds, 0.0),
           "series should be oldest first and use timestamp age, not sample count");
    Expect(thirty.front().value && NearlyEqual(*thirty.front().value, 40.0) &&
               thirty.back().value && NearlyEqual(*thirty.back().value, 70.0),
           "time window should select samples by timestamp");

    const auto sixty = history.Series(wm::HistorySeries::Cpu, 0, 60.0);
    Expect(!sixty.empty() && sixty.front().ageSeconds <= 60.0 + 1e-6,
           "a 60-second window should include the left-edge timestamp");
    Expect(sixty.size() <= 61, "history retention should not leak samples older than the window");
    Expect(history.Series(wm::HistorySeries::Cpu, 0, 30.0).size() == 31,
           "a larger time range must not alter the fixed 30-second taskbar window");

    // Memory validity is explicit: an invalid memory sample is a gap, not 0%.
    wm::SampleHistory sparse;
    wm::Snapshot first = MakeHistorySnapshot(1);
    first.memory.valid = false;
    sparse.AppendAt(0.0, first);
    auto memory = sparse.Series(wm::HistorySeries::Memory, 0, 30.0);
    Expect(memory.size() == 1 && !memory[0].value.has_value(),
           "invalid memory must stay a missing value instead of displaying zero");

    // A ten-minute jump after pause must empty the old window; a duplicate QPC
    // timestamp must not create a second sample or rewrite history.
    sparse.AppendAt(600.0, MakeHistorySnapshot(2));
    Expect(sparse.Series(wm::HistorySeries::Cpu, 0, 30.0).size() == 1,
           "samples older than the window should be excluded after a pause");
    const std::size_t before = sparse.Size();
    sparse.AppendAt(600.0, MakeHistorySnapshot(99));
    Expect(sparse.Size() == before, "a repeated timestamp should not append a repaint sample");
    Expect(*sparse.Series(wm::HistorySeries::Cpu, 0, 30.0).back().value == 2.0,
           "a duplicate timestamp should not rewrite the stored history value");

    // Network aggregate should prefer physical adapters and reject the tunnel
    // duplicate, exactly as the live aggregate does.
    const auto download = history.Series(wm::HistorySeries::Download, 0, 30.0);
    Expect(!download.empty() && download.back().value &&
               NearlyEqual(*download.back().value, 7000.0),
           "download history should follow the primary adapter's raw bytes per second");
    const auto upload = history.Series(wm::HistorySeries::Upload, 0, 30.0);
    Expect(!upload.empty() && upload.back().value && NearlyEqual(*upload.back().value, 700.0),
           "upload history should use the matching primary sample");

    wm::SampleHistory qpcHistory;
    wm::Snapshot timestamped = MakeHistorySnapshot(1);
    timestamped.qpc = 2'000'000'000ULL;
    qpcHistory.Append(timestamped, 1'000'000'000.0);
    Expect(NearlyEqual(qpcHistory.LatestTimeSeconds(), 2.0),
           "QPC snapshots should be converted with the caller-supplied frequency");
}

void TestHistoryGpuSeparation() {
    wm::SampleHistory history;
    wm::Snapshot first = MakeHistorySnapshot(1);
    first.gpus[0].utilizationPercent = 10.0;
    first.gpus[1].utilizationPercent = 20.0;
    history.AppendAt(0.0, first);
    wm::Snapshot second = MakeHistorySnapshot(2);
    second.gpus[0].utilizationValid = false;
    second.gpus[1].utilizationValid = true;
    second.gpus[1].utilizationPercent = 25.0;
    history.AppendAt(1.0, second);
    wm::Snapshot third = MakeHistorySnapshot(3);
    third.gpus[0].utilizationValid = true;
    third.gpus[0].utilizationPercent = 33.0;
    third.gpus[1].utilizationValid = false;
    history.AppendAt(2.0, third);

    const std::uint64_t keyA = wm::GpuHistoryKey(0, 1, 0);
    const std::uint64_t keyB = wm::GpuHistoryKey(0, 2, 1);
    const auto gpuA = history.Series(wm::HistorySeries::Gpu, keyA, 30.0);
    const auto gpuB = history.Series(wm::HistorySeries::Gpu, keyB, 30.0);
    Expect(gpuA.size() == 3 && gpuA[0].value && NearlyEqual(*gpuA[0].value, 10.0) &&
               !gpuA[1].value.has_value() && gpuA[2].value &&
               NearlyEqual(*gpuA[2].value, 33.0),
           "each GPU should own its valid and missing history entries");
    Expect(gpuB.size() == 3 && gpuB[0].value && NearlyEqual(*gpuB[0].value, 20.0) &&
               gpuB[1].value && NearlyEqual(*gpuB[1].value, 25.0) &&
               !gpuB[2].value.has_value(),
           "switching GPU should never inherit another adapter's samples");
    Expect(history.Series(wm::HistorySeries::Gpu, wm::GpuHistoryKey(0, 3, 2), 30.0)
                   .back()
                   .value == std::nullopt,
           "an absent adapter should produce a missing value");

    // A zero LUID must still produce distinct keys for separate adapters.
    Expect(wm::GpuHistoryKey(0, 0, 0) != wm::GpuHistoryKey(0, 0, 1),
           "zero-LUID adapters should not share history");
    Expect(wm::GpuHistoryKey(0, 0, 0) != wm::GpuHistoryKey(0, 1, 0),
           "fallback LUID keys should not collide with real LUIDs");
}

void TestTaskbarWaveform() {
    wm::SampleHistory history;
    for (int second = 1; second <= 30; ++second) {
        wm::Snapshot snapshot = MakeHistorySnapshot(second);
        snapshot.cpu.percent = static_cast<double>(second);
        if (second == 1) {
            snapshot.cpu.percent = 5.0;
        }
        if (second == 2) {
            snapshot.cpu.percent = 90.0;
        }
        history.AppendAt(static_cast<double>(second), snapshot);
    }
    const auto wave = history.TaskbarWave(wm::HistorySeries::Cpu, 0);
    Expect(wave.size() == 15, "taskbar waveform should always have 15 points");
    Expect(wave[0] && NearlyEqual(*wave[0], 5.0),
           "first two-second bucket should keep the peak value");
    Expect(wave[1] && NearlyEqual(*wave[1], 90.0),
           "peak, not the newest value, should represent earlier buckets");
    Expect(wave[13] && NearlyEqual(*wave[13], 27.0),
           "the fourteenth point should cover the preceding two-second bucket");
    Expect(wave[14] && NearlyEqual(*wave[14], 30.0),
           "the fifteenth point should be the latest value");

    wm::SampleHistory fresh;
    fresh.AppendAt(100.0, MakeHistorySnapshot(42));
    const auto start = fresh.TaskbarWave(wm::HistorySeries::Cpu, 0);
    int present = 0;
    for (std::size_t i = 0; i < start.size(); ++i) {
        if (start[i]) {
            ++present;
            Expect(i == 14, "a new sampler should only draw the rightmost point");
        }
    }
    Expect(present == 1 && start[14] && NearlyEqual(*start[14], 42.0),
           "a fresh waveform should start from the right end with the latest value");

    // Gaps: bucket with no valid sample stays empty; latest invalid is empty.
    wm::SampleHistory gaps;
    wm::Snapshot valid = MakeHistorySnapshot(20);
    valid.cpu.percent = 10.0;
    gaps.AppendAt(0.0, valid);
    wm::Snapshot invalid = MakeHistorySnapshot(21);
    invalid.cpu.valid = false;
    gaps.AppendAt(5.0, invalid);
    const auto gapWave = gaps.TaskbarWave(wm::HistorySeries::Cpu, 0);
    Expect(gapWave[14] == std::nullopt,
           "an invalid latest sample should leave the latest waveform point missing");
    int validPoints = 0;
    for (const auto& point : gapWave) {
        if (point.has_value()) {
            ++validPoints;
        }
    }
    Expect(validPoints == 1,
           "only the valid bucket should be drawn when the latest sample is missing");

    // Boundary equivalence: compare single-pass bucketing against the naive
    // per-bucket scan at exact floating-point interval boundaries.
    wm::SampleHistory boundaryHistory;
    const std::vector<double> edgeTimes = {
        70.0 - 2e-9, 70.0 - 1.1e-9, 70.0 - 1e-9, 70.0 - 5e-10, 70.0,
        71.999999999, 71.9999999995, 71.9999999999, 72.0 - 1e-9, 72.0,
        74.0 - 1e-9, 96.0 - 1e-9, 97.9999999995, 98.0, 100.0};
    std::vector<wm::Snapshot> edgeSnapshots;
    for (std::size_t i = 0; i < edgeTimes.size(); ++i) {
        wm::Snapshot snap = MakeHistorySnapshot(i + 1);
        snap.cpu.percent = static_cast<double>(5 + i * 4);
        boundaryHistory.AppendAt(edgeTimes[i], snap);
        edgeSnapshots.push_back(snap);
    }
    const double edgeNow = boundaryHistory.LatestTimeSeconds();
    const auto optimized = boundaryHistory.TaskbarWave(wm::HistorySeries::Cpu, 0);
    std::array<std::optional<double>, 15> reference{};
    const double bucketWindowStart = edgeNow - 30.0;
    for (std::size_t b = 0; b < 14; ++b) {
        const double bStart = bucketWindowStart + static_cast<double>(b) * 2.0;
        const double bEnd = bStart + 2.0;
        for (std::size_t i = 0; i < edgeTimes.size(); ++i) {
            if (edgeTimes[i] < bStart - 1e-9 || edgeTimes[i] >= bEnd - 1e-9) {
                continue;
            }
            if (!reference[b] || edgeSnapshots[i].cpu.percent > *reference[b]) {
                reference[b] = edgeSnapshots[i].cpu.percent;
            }
        }
    }
    reference[14] = edgeSnapshots.back().cpu.percent;
    for (std::size_t b = 0; b < 15; ++b) {
        Expect(reference[b].has_value() == optimized[b].has_value() &&
                   (!reference[b] || NearlyEqual(*reference[b], *optimized[b])),
               "single-pass waveform must match naive bucket scan at boundaries");
    }
}

#ifndef WM_TEST_MODEL_ONLY
void ResetTreeDaclForCleanup(const std::filesystem::path& root) {
    std::error_code ec;
    for (const auto& entry : std::filesystem::recursive_directory_iterator(
             root, std::filesystem::directory_options::skip_permission_denied, ec)) {
        std::error_code typeEc;
        if (entry.is_directory(typeEc) && !typeEc) {
            wm::secure::GrantCurrentUserDirectoryRepairRights(entry.path().wstring());
        } else {
            wm::secure::GrantCurrentUserFileRepairRights(entry.path().wstring());
        }
    }
    wm::secure::GrantCurrentUserDirectoryRepairRights(root.wstring());
}

void TestSamplerPauseAndResumeSleep() {
    wm::Sampler sampler(nullptr);
    sampler.SetIntervalMs(250);
    sampler.SetNetworkActive(true);
    Expect(sampler.Start(), "Sampler should start worker thread");
    std::this_thread::sleep_for(std::chrono::milliseconds(800));
    const std::uint64_t runningSeq = sampler.Latest().sequence;
    Expect(runningSeq >= 1, "running sampler should produce snapshots");

    sampler.SetUserPaused(true);
    std::this_thread::sleep_for(std::chrono::milliseconds(150));
    const std::uint64_t pausedSeq = sampler.Latest().sequence;
    std::this_thread::sleep_for(std::chrono::milliseconds(700));
    Expect(sampler.Latest().sequence == pausedSeq,
           "paused sampler must execute zero sampling iterations");

    sampler.SetUserPaused(false);
    std::this_thread::sleep_for(std::chrono::milliseconds(500));
    const wm::Snapshot resumed = sampler.Latest();
    Expect(resumed.sequence > pausedSeq, "unpausing should wake sampler immediately");
    Expect(!resumed.cpu.valid || (resumed.cpu.percent >= 0.0 && resumed.cpu.percent <= 100.0),
           "resumed CPU sample must not spike outside valid range");

    sampler.SetSessionSuspended(true);
    std::this_thread::sleep_for(std::chrono::milliseconds(150));
    const std::uint64_t lockedSeq = sampler.Latest().sequence;
    std::this_thread::sleep_for(std::chrono::milliseconds(600));
    Expect(sampler.Latest().sequence == lockedSeq,
           "session-locked sampler must execute zero sampling iterations");
    sampler.SetSessionSuspended(false);
    std::this_thread::sleep_for(std::chrono::milliseconds(500));
    const wm::Snapshot unlocked = sampler.Latest();
    Expect(unlocked.sequence > lockedSeq, "session unlock should resume sampling");
    sampler.Stop();
}

void TestDetailsAndLightNetworkSampling() {
    wm::DetailsCollector details;
    details.Sample(true, false);  // establish baselines
    std::this_thread::sleep_for(std::chrono::milliseconds(150));
    const wm::DetailsSample taskbarOnly = details.Sample(true, false);
    Expect(taskbarOnly.cores.empty(),
           "perCoreActive=false must not collect per-core counters");
    Expect(details.Sample(true, false).cores.empty(),
           "perCoreActive=false keeps per-core results empty");
    Expect(GetModuleHandleW(L"nvml.dll") == nullptr,
           "nvml.dll must not remain loaded after adapter sampling");

    details.Sample(true, true);
    std::this_thread::sleep_for(std::chrono::milliseconds(150));
    const wm::DetailsSample withCores = details.Sample(true, true);
    Expect(!withCores.cores.empty(),
           "perCoreActive=true should populate per-core CPU values");
    details.Sample(false, false);

    wm::NetworkCollector network;
    const wm::NetworkSample full = network.Sample(true, true);
    std::this_thread::sleep_for(std::chrono::milliseconds(150));
    const wm::NetworkSample light = network.Sample(true, false);
    Expect(light.sampled && light.interfaces.size() == full.interfaces.size(),
           "light network sampling should return the same adapters and valid sample flag");
    for (const wm::NetworkInterfaceSample& nic : light.interfaces) {
        for (const wm::NetworkInterfaceSample& fullNic : full.interfaces) {
            if (nic.luid == fullNic.luid) {
                Expect(nic.ipv4Metric.value == fullNic.ipv4Metric.value &&
                           nic.ipv4Metric.valid == fullNic.ipv4Metric.valid &&
                           nic.ipv4Addresses == fullNic.ipv4Addresses,
                       "light network sampling should reuse cached interface metrics and IPs");
            }
        }
    }
    network.Sample(false, false);
}

void TestSecureStorageAcl() {
    std::error_code ec;
    const std::filesystem::path root =
        std::filesystem::temp_directory_path(ec) /
        (L"wm-secure-test-" + std::to_wstring(GetCurrentProcessId()));
    std::filesystem::remove_all(root, ec);
    const std::wstring dir = (root / L"payload").wstring();

    std::wstring error;
    Expect(wm::secure::EnsureSecureDirectory(dir, &error),
           "EnsureSecureDirectory should create and secure a directory");
    Expect(wm::secure::VerifySecureDirectory(dir),
           "secured directory should pass protected DACL verification");
    Expect(!wm::secure::VerifySecureDirectory((root / L"missing").wstring()),
           "missing directory must not pass verification");

    // Simulate a tampered DACL that grants Everyone full write access.
    SetNamedSecurityInfoW(const_cast<LPWSTR>(dir.c_str()), SE_FILE_OBJECT,
                          DACL_SECURITY_INFORMATION, nullptr, nullptr, nullptr, nullptr);
    PSECURITY_DESCRIPTOR rawSd = nullptr;
    ConvertStringSecurityDescriptorToSecurityDescriptorW(
        L"D:(A;;FA;;;WD)", SDDL_REVISION_1, &rawSd, nullptr);
    PACL weakDacl = nullptr;
    BOOL present = FALSE;
    BOOL defaulted = FALSE;
    GetSecurityDescriptorDacl(rawSd, &present, &weakDacl, &defaulted);
    SetNamedSecurityInfoW(const_cast<LPWSTR>(dir.c_str()), SE_FILE_OBJECT,
                          DACL_SECURITY_INFORMATION, nullptr, nullptr, weakDacl, nullptr);
    LocalFree(rawSd);
    Expect(!wm::secure::VerifySecureDirectory(dir),
           "Everyone-writable DACL must fail verification");

    Expect(wm::secure::EnsureSecureDirectory(dir, &error),
           "EnsureSecureDirectory should repair a tampered DACL");
    Expect(wm::secure::VerifySecureDirectory(dir),
           "repaired directory should verify secure");

    const char sample[] = "font-or-payload-bytes";
    const std::wstring file = dir + L"\\cache.bin";
    Expect(wm::secure::GrantCurrentUserDirectoryRepairRights(dir),
           "repair rights should allow owner to stage files in hardened dir");
    Expect(wm::secure::WriteFileAtomically(file, sample, sizeof(sample)),
           "atomic write should create cache file");
    Expect(wm::secure::ApplyAdminOnlyDirectoryAcl(dir),
           "re-apply hardened directory ACL after staging file");
    Expect(wm::secure::FileMatchesBytes(file, sample, sizeof(sample)),
           "FileMatchesBytes should confirm identical bytes");
    const char other[] = "FONT-or-payload-bytes";  // same size, different content
    static_assert(sizeof(other) == sizeof(sample));
    Expect(!wm::secure::FileMatchesBytes(file, other, sizeof(other)),
           "same-size content mismatch must not match");
    Expect(wm::secure::ApplyAdminOnlyFileAcl(file), "file ACL hardening should succeed");
    Expect(wm::secure::FileMatchesBytes(file, sample, sizeof(sample)),
           "hardened file ACL must still permit read access");
    if (!wm::secure::IsCurrentProcessElevated()) {
        HANDLE writeHandle =
            CreateFileW(file.c_str(), GENERIC_WRITE, 0, nullptr, OPEN_EXISTING,
                        FILE_ATTRIBUTE_NORMAL, nullptr);
        const DWORD writeErr = GetLastError();
        if (writeHandle != INVALID_HANDLE_VALUE) {
            CloseHandle(writeHandle);
        }
        Expect(writeHandle == INVALID_HANDLE_VALUE && writeErr == ERROR_ACCESS_DENIED,
               "non-elevated process must be denied write access to hardened file");
    }

    ResetTreeDaclForCleanup(root);
    std::filesystem::remove_all(root, ec);
}
#endif

#ifdef WM_HAVE_EMBEDDED_SENSORHOST
void TestEmbeddedTemperaturePayload() {
    std::error_code ec;
    const std::filesystem::path tempRoot = std::filesystem::temp_directory_path(ec);
    Expect(!ec, "temporary directory should be available");
    if (ec) {
        return;
    }
    const std::filesystem::path root =
        tempRoot / (L"WindowsMonitor-payload-test-" + std::to_wstring(GetCurrentProcessId()));
    std::filesystem::remove_all(root, ec);
    ec.clear();

    std::wstring error;
    const std::wstring first = wm::EnsureTemperaturePayload(root.wstring(), &error);
    if (first.empty()) {
        std::fprintf(stderr, "payload extraction error: %s (root=%s)\n", Utf8(error).c_str(),
                     Utf8(root.wstring()).c_str());
    }
    Expect(!first.empty(), "embedded temperature payload should extract");
    Expect(error.empty(), "successful payload extraction should not set an error");
    if (!first.empty()) {
        const std::filesystem::path helper(first);
        const std::filesystem::path payloadDirectory = helper.parent_path();
        Expect(std::filesystem::exists(helper), "extracted helper executable should exist");
        const wchar_t* kPayloadFiles[] = {
            L"LibreHardwareMonitorLib.dll",
            L"HidSharp.dll",
            L"DiskInfoToolkit.dll",
            L"RAMSPDToolkit-NDD.dll",
            L"BlackSharp.Core.dll",
            L"System.Memory.dll",
            L"System.Buffers.dll",
            L"System.Numerics.Vectors.dll",
            L"System.Runtime.CompilerServices.Unsafe.dll",
            L"System.Security.AccessControl.dll",
            L"System.Security.Principal.Windows.dll",
            L"System.Threading.AccessControl.dll",
        };
        for (const wchar_t* name : kPayloadFiles) {
            if (!std::filesystem::exists(payloadDirectory / name)) {
                std::fprintf(stderr, "missing extracted payload file: %s\n", Utf8(name).c_str());
                Expect(false, "all embedded temperature payload files should exist");
            }
        }
        Expect(payloadDirectory.parent_path() == root,
               "payload should be extracted below the supplied runtime root");
        Expect(payloadDirectory.filename().wstring().size() == 64,
               "payload directory should be named by its SHA-256 digest");

        const std::uintmax_t helperSize = std::filesystem::file_size(helper, ec);
        Expect(!ec && helperSize > 0, "extracted helper should not be empty");

        std::wstring secondError;
        const std::wstring second = wm::EnsureTemperaturePayload(root.wstring(), &secondError);
        Expect(second == first && secondError.empty(),
               "a second call should reuse the verified payload");
        Expect(wm::secure::VerifySecureDirectory(payloadDirectory.wstring()) &&
                   wm::secure::VerifySecureDirectory(root.wstring()),
               "extracted payload and runtime root must have admin-only write DACL");

        if (!wm::secure::IsCurrentProcessElevated()) {
            HANDLE writeHandle =
                CreateFileW(helper.c_str(), GENERIC_WRITE, 0, nullptr, OPEN_EXISTING,
                            FILE_ATTRIBUTE_NORMAL, nullptr);
            const DWORD writeErr = GetLastError();
            if (writeHandle != INVALID_HANDLE_VALUE) {
                CloseHandle(writeHandle);
            }
            Expect(writeHandle == INVALID_HANDLE_VALUE && writeErr == ERROR_ACCESS_DENIED,
                   "medium-integrity user must not be able to overwrite payload executable");
        }

        // Replace the file with same-sized different bytes after temporarily
        // restoring owner write rights, verifying full byte comparison (not
        // size-only comparison) triggers repair.
        {
            const std::wstring sid = wm::secure::CurrentUserSidString();
            PSECURITY_DESCRIPTOR rawSd = nullptr;
            ConvertStringSecurityDescriptorToSecurityDescriptorW(
                (L"D:(A;;FA;;;SY)(A;;FA;;;BA)(A;;FA;;;" + sid + L")").c_str(), SDDL_REVISION_1,
                &rawSd, nullptr);
            PACL dacl = nullptr;
            BOOL present = FALSE;
            BOOL defaulted = FALSE;
            GetSecurityDescriptorDacl(rawSd, &present, &dacl, &defaulted);
            SetNamedSecurityInfoW(const_cast<LPWSTR>(helper.wstring().c_str()), SE_FILE_OBJECT,
                                  DACL_SECURITY_INFORMATION, nullptr, nullptr, dacl, nullptr);
            LocalFree(rawSd);
        }
        std::vector<unsigned char> originalBytes;
        {
            HANDLE readHandle = CreateFileW(helper.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                                            OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
            std::vector<unsigned char> buf(static_cast<std::size_t>(helperSize));
            DWORD read = 0;
            if (readHandle != INVALID_HANDLE_VALUE &&
                ReadFile(readHandle, buf.data(), static_cast<DWORD>(buf.size()), &read, nullptr) !=
                    FALSE &&
                read == buf.size()) {
                originalBytes = buf;
            }
            if (readHandle != INVALID_HANDLE_VALUE) {
                CloseHandle(readHandle);
            }
        }
        Expect(!originalBytes.empty(), "test should read original helper bytes");
        {
            HANDLE writeHandle = CreateFileW(helper.c_str(), GENERIC_WRITE, 0, nullptr,
                                             OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
            std::vector<unsigned char> tampered(originalBytes.size(), 0x41);
            DWORD written = 0;
            const BOOL ok = writeHandle != INVALID_HANDLE_VALUE &&
                            WriteFile(writeHandle, tampered.data(),
                                      static_cast<DWORD>(tampered.size()), &written, nullptr) !=
                                FALSE;
            if (writeHandle != INVALID_HANDLE_VALUE) {
                CloseHandle(writeHandle);
            }
            Expect(ok && written == originalBytes.size(),
                   "test should write same-sized tampered helper content");
        }
        Expect(wm::secure::FileMatchesBytes(helper.wstring(), originalBytes.data(),
                                           originalBytes.size()) == false,
               "tampered same-size helper must differ from original bytes");
        std::wstring thirdError;
        const std::wstring third = wm::EnsureTemperaturePayload(root.wstring(), &thirdError);
        Expect(third == first, "corrupted payload should be repaired at the same path");
        const std::uintmax_t repairedSize = std::filesystem::file_size(helper, ec);
        Expect(!ec && repairedSize == helperSize,
               "repaired helper should match the original payload size");
        Expect(!originalBytes.empty() &&
                   wm::secure::FileMatchesBytes(helper.wstring(), originalBytes.data(),
                                               originalBytes.size()),
               "repaired helper bytes must match original payload");

        // Tamper with directory DACL only and verify next call restores ACL.
        SetNamedSecurityInfoW(const_cast<LPWSTR>(payloadDirectory.wstring().c_str()),
                              SE_FILE_OBJECT, DACL_SECURITY_INFORMATION, nullptr, nullptr,
                              nullptr, nullptr);
        PSECURITY_DESCRIPTOR weakSd = nullptr;
        ConvertStringSecurityDescriptorToSecurityDescriptorW(
            L"D:(A;;FA;;;WD)", SDDL_REVISION_1, &weakSd, nullptr);
        PACL weakDacl = nullptr;
        BOOL present = FALSE;
        BOOL defaulted = FALSE;
        GetSecurityDescriptorDacl(weakSd, &present, &weakDacl, &defaulted);
        SetNamedSecurityInfoW(const_cast<LPWSTR>(payloadDirectory.wstring().c_str()),
                              SE_FILE_OBJECT, DACL_SECURITY_INFORMATION, nullptr, nullptr,
                              weakDacl, nullptr);
        LocalFree(weakSd);
        Expect(!wm::secure::VerifySecureDirectory(payloadDirectory.wstring()),
               "tampered payload directory DACL must fail verification");
        std::wstring fourthError;
        const std::wstring fourth = wm::EnsureTemperaturePayload(root.wstring(), &fourthError);
        Expect(fourth == first &&
                   wm::secure::VerifySecureDirectory(payloadDirectory.wstring()),
               "EnsureTemperaturePayload should repair tampered directory DACL");
    }

    ResetTreeDaclForCleanup(root);
    std::filesystem::remove_all(root, ec);
}
#endif

void TestTaskbarGpuDefaultAndSettingsDefaults() {
    std::vector<wm::GpuAdapterSample> gpus(2);
    gpus[0].name = L"Intel(R) UHD Graphics";
    gpus[0].vendorId = 0x8086;
    gpus[1].name = L"NVIDIA GeForce RTX 4060 Laptop GPU";
    gpus[1].vendorId = 0x10DE;

    Expect(wm::ResolveTaskbarGpuIndex(gpus, -1) == 1,
           "automatic taskbar GPU selection should prefer the discrete adapter");
    Expect(wm::ResolveTaskbarGpuIndex(gpus, 0) == 0,
           "an explicit integrated GPU selection should be respected");
    Expect(wm::ResolveTaskbarGpuIndex(gpus, 1) == 1,
           "an explicit discrete GPU selection should be respected");
    Expect(wm::ResolveTaskbarGpuIndex(gpus, 99) == 1,
           "an out-of-range saved GPU index should fall back to the discrete adapter");

    std::swap(gpus[0], gpus[1]);
    Expect(wm::ResolveTaskbarGpuIndex(gpus, -1) == 0,
           "automatic selection should not depend on the adapter enumeration order");

    std::vector<wm::GpuAdapterSample> integratedOnly(1);
    integratedOnly[0].name = L"Intel(R) UHD Graphics";
    integratedOnly[0].vendorId = 0x8086;
    Expect(wm::ResolveTaskbarGpuIndex(integratedOnly, -1) == 0,
           "automatic selection should fall back to the first integrated adapter");
    Expect(wm::ResolveTaskbarGpuIndex({}, -1) == 0,
           "an empty GPU list should resolve to zero");

    const wm::UiSettings defaults;
    Expect(defaults.themePreference == wm::ThemePreference::Dark,
           "the default panel theme should be the dark Dracula theme");
    Expect(defaults.taskbarGpu == -1,
           "the default taskbar GPU should be automatic (first discrete adapter)");
}

}  // namespace

void TestVntJson() {
    wm::JsonValue root;
    const std::string envelope =
        "{\"code\":0,\"msg\":\"success\",\"data\":{\"ip\":\"10.26.0.2\",\"rtt\":12,\"ok\":true,"
        "\"list\":[1,2.5,-3,\"\\u7ec4\\u7f51\"],\"esc\":\"a\\\"b\\\\c\\n\"}}";
    Expect(wm::ParseJson(envelope, root), "valid JSON envelope should parse");
    Expect(root.IsObject(), "JSON root should be an object");
    Expect(root.GetInt(L"code", -1) == 0, "JSON code should be 0");
    Expect(root.GetString(L"msg") == L"success", "JSON msg should decode");
    const wm::JsonValue* data = root.Find(L"data");
    Expect(data != nullptr && data->IsObject(), "JSON data should be an object");
    if (data != nullptr) {
        Expect(data->GetString(L"ip") == L"10.26.0.2", "JSON ip string should decode");
        Expect(data->GetInt(L"rtt") == 12, "JSON integer should decode");
        Expect(data->GetBool(L"ok", false), "JSON boolean should decode");
        const wm::JsonValue* list = data->Find(L"list");
        Expect(list != nullptr && list->IsArray() && list->Items().size() == 4,
               "JSON array should have four items");
        if (list != nullptr && list->Items().size() == 4) {
            Expect(list->Items()[2].AsInt() == -3, "negative JSON number should decode");
            Expect(list->Items()[3].AsString() == L"\u7ec4\u7f51",
                   "JSON \\u escapes should decode to the expected characters");
        }
        Expect(data->GetString(L"esc") == L"a\"b\\c\n", "JSON escapes should decode");
        Expect(data->GetString(L"missing", L"fallback") == L"fallback",
               "missing JSON key should return fallback");
    }

    wm::JsonValue malformed;
    Expect(!wm::ParseJson("{\"a\":1} trailing", malformed), "trailing JSON garbage should fail");
    Expect(!wm::ParseJson("{\"a\":}", malformed), "incomplete JSON value should fail");
    Expect(!wm::ParseJson("", malformed), "empty JSON should fail");

    const std::string encoded = wm::JsonToUtf8(
        wm::JsonValue::MakeString(L"\u7ec4\u7f51 \"x\"\\"));
    wm::JsonValue decoded;
    Expect(wm::ParseJson(encoded, decoded), "serialized JSON string should parse");
    Expect(decoded.AsString() == L"\u7ec4\u7f51 \"x\"\\",
           "UTF-8 JSON string should decode to the same text");
    Expect(wm::Utf8ToWide(wm::WideToUtf8(L"\u7ec4\u7f51\u6d4b\u8bd5")) == L"\u7ec4\u7f51\u6d4b\u8bd5",
           "UTF-8 conversion should round-trip CJK text");

    const std::string serialized = wm::JsonToUtf8(root, false);
    wm::JsonValue reparsed;
    Expect(wm::ParseJson(serialized, reparsed), "serialized JSON should parse again");
    Expect(reparsed.GetInt(L"code", -1) == 0, "serialized JSON should preserve numbers");
}

void TestVntProfile() {
    wm::VntProfile profile;
    profile.id = L"vnt-001.toml";
    profile.name = L"\u529e\u516c\u5ba4";
    profile.servers = {L"tcp://vnt2.rustvnt.com:29872"};
    profile.networkCode = L"930518274601";
    profile.password = L"pa\"ss\\1";
    profile.deviceName = L"desktop-a";
    profile.ip = L"10.10.0.2/24";
    profile.mtu = L"1380";
    profile.mode = wm::VntDeviceMode::Tun;
    profile.autoConnect = true;

    const wm::VntProfileValidation valid = wm::ValidateVntProfile(profile);
    Expect(valid.ok, "a complete VNT profile should validate");

    const std::string toml = wm::SerializeVntProfileToml(profile);
    const std::wstring tomlWide = wm::Utf8ToWide(toml);
    Expect(tomlWide.find(L"config_name = \"\u529e\u516c\u5ba4\"") != std::wstring::npos,
           "TOML should contain the display name");
    Expect(tomlWide.find(L"network_code = \"930518274601\"") != std::wstring::npos,
           "TOML should contain the network code");
    Expect(tomlWide.find(L"server = [\"tcp://vnt2.rustvnt.com:29872\"]") != std::wstring::npos,
           "TOML should contain the server array");
    Expect(tomlWide.find(L"device_mode = \"tun\"") != std::wstring::npos,
           "TOML should contain the device mode");
    Expect(tomlWide.find(L"password = \"pa\\\"ss\\\\1\"") != std::wstring::npos,
           "TOML should escape quotes and backslashes");
    Expect(tomlWide.find(L"mtu = 1380\n") != std::wstring::npos,
           "TOML mtu should be numeric");
    Expect(tomlWide.find(L"auto") == std::wstring::npos,
           "autoConnect is local metadata and must not leak into the vnt TOML");

    wm::VntProfile noMode;
    noMode.id = L"vnt-002.toml";
    noMode.name = L"relay";
    noMode.networkCode = L"123";
    noMode.ip = L"10.10.0.3";
    noMode.mode = wm::VntDeviceMode::No;
    Expect(wm::ValidateVntProfile(noMode).ok,
           "a fixed-IP profile without servers should validate");
    const std::wstring noToml = wm::Utf8ToWide(wm::SerializeVntProfileToml(noMode));
    Expect(noToml.find(L"device_mode = \"no\"") != std::wstring::npos,
           "No mode should serialize as device_mode = no");
    Expect(noToml.find(L"server = ") == std::wstring::npos,
           "empty server list should be omitted from TOML");

    wm::VntProfile bad = profile;
    bad.name = L"   ";
    Expect(!wm::ValidateVntProfile(bad).ok, "blank display name should be rejected");
    bad = profile;
    bad.networkCode.clear();
    Expect(!wm::ValidateVntProfile(bad).ok, "missing network code should be rejected");
    bad = profile;
    bad.servers.clear();
    bad.ip.clear();
    Expect(!wm::ValidateVntProfile(bad).ok,
           "a profile without servers and without a fixed IP should be rejected");
    bad = profile;
    bad.ip = L"10.10.0.999/24";
    Expect(!wm::ValidateVntProfile(bad).ok, "an invalid fixed IP should be rejected");
    bad = profile;
    bad.mtu = L"100";
    Expect(!wm::ValidateVntProfile(bad).ok, "an out-of-range MTU should be rejected");
    bad = profile;
    bad.id = L"../escape.toml";
    Expect(!wm::ValidateVntProfile(bad).ok, "a path-traversal profile id should be rejected");

    const std::vector<std::wstring> split =
        wm::SplitVntServers(L"  tcp://a:1 , udp://b:2;c:3 ");
    Expect(split.size() == 3 && split[0] == L"tcp://a:1" && split[1] == L"udp://b:2" &&
               split[2] == L"c:3",
           "server text should split on comma, semicolon and whitespace");
    Expect(wm::JoinVntServers(split) == L"tcp://a:1, udp://b:2, c:3",
           "servers should join with comma-space");

    std::vector<wm::VntProfile> profiles = {profile, noMode};
    const std::string json = wm::SerializeVntProfilesJson(profiles);
    std::vector<wm::VntProfile> loaded;
    Expect(wm::DeserializeVntProfilesJson(json, loaded), "profile JSON should deserialize");
    Expect(loaded.size() == 2, "profile JSON should keep both profiles");
    if (loaded.size() == 2) {
        Expect(loaded[0].id == profile.id && loaded[0].name == profile.name &&
                   loaded[0].password == profile.password &&
                   loaded[0].autoConnect == profile.autoConnect &&
                   loaded[0].servers == profile.servers,
               "profile JSON should round-trip every field");
        Expect(loaded[1].mode == wm::VntDeviceMode::No && !loaded[1].autoConnect,
               "No mode and autoConnect defaults should round-trip");
    }
    Expect(!wm::DeserializeVntProfilesJson("not json", loaded),
           "malformed profile JSON should fail cleanly");
}

void TestVntSnapshotMerge() {
    wm::VntProfile first;
    first.id = L"vnt-a.toml";
    first.name = L"A";
    wm::VntProfile second;
    second.id = L"vnt-b.toml";
    second.name = L"B";

    wm::VntClientSnapshot client;
    client.serviceRunning = true;
    wm::VntInstanceStatus statusB;
    statusB.id = L"vnt-b.toml";
    statusB.status.phase = wm::VntPhase::Online;
    statusB.status.virtualIp = L"10.26.0.2/24";
    statusB.status.rttMs = 12;
    client.instances.push_back(statusB);

    const wm::VntSnapshot snapshot = wm::BuildVntSnapshot({first, second}, client);
    Expect(snapshot.serviceRunning, "snapshot should expose the service state");
    Expect(snapshot.entries.size() == 2, "snapshot should keep profile order");
    if (snapshot.entries.size() == 2) {
        Expect(snapshot.entries[0].profile.id == L"vnt-a.toml" &&
                   snapshot.entries[0].status.phase == wm::VntPhase::Stopped,
               "profiles without runtime status should default to Stopped");
        Expect(snapshot.entries[1].status.phase == wm::VntPhase::Online &&
                   snapshot.entries[1].status.virtualIp == L"10.26.0.2/24" &&
                   snapshot.entries[1].status.rttMs == 12,
               "runtime status should merge onto the matching profile");
    }
    Expect(wm::VntPhaseActive(wm::VntPhase::Starting) &&
               wm::VntPhaseActive(wm::VntPhase::Online) &&
               wm::VntPhaseActive(wm::VntPhase::Offline) &&
               !wm::VntPhaseActive(wm::VntPhase::Stopped) &&
               !wm::VntPhaseActive(wm::VntPhase::Error),
           "only Starting/Online/Offline count as active phases");
}

#ifndef WM_TEST_MODEL_ONLY
void TestVntApiParsing() {
    // Captured from a real vnt2_web v2.0.13 /api/info response (no-mode smoke run).
    const std::string envelope =
        "{\"code\":0,\"msg\":\"success\",\"data\":{\"name\":\"wm-smoke\",\"version\":\"2.0.13\","
        "\"ip\":\"10.26.0.2\",\"prefix_len\":24,\"gateway\":\"10.26.0.1\","
        "\"device_id\":\"47e19668-cda9-4fb4-a1d3-ca7fc0586b88\",\"status\":\"running\","
        "\"current_config_name\":\"\u5192\u70df\u6d4b\u8bd5\","
        "\"current_config_file\":\"vnt-a.toml\",\"online_client_num\":3,"
        "\"offline_client_num\":1,\"direct_client_num\":2,"
        "\"server_info\":[{\"server\":\"tcp://vnt2.rustvnt.com:29872\",\"connected\":false,"
        "\"server_rtt\":99},{\"server\":\"tcp://backup:29872\",\"connected\":true,"
        "\"server_rtt\":18}],\"nat_type\":\"FullCone\",\"network_code\":\"889237417977\","
        "\"mtu\":1380,\"encrypt\":true,\"config_changed\":true}}";
    const wm::vnt::VntApiResult parsed = wm::vnt::ParseVntEnvelope(envelope);
    Expect(parsed.ok && parsed.code == 0, "successful envelope should be accepted");
    wm::vnt::VntInfo info;
    Expect(wm::vnt::ParseVntInfo(parsed.data, info), "info fixture should parse");
    Expect(info.name == L"wm-smoke" && info.ip == L"10.26.0.2" && info.prefixLen == 24,
           "info should expose name/ip/prefix");
    Expect(info.onlineClients == 3 && info.offlineClients == 1 && info.directClients == 2,
           "info should expose client counts");
    Expect(info.serverConnected && info.rttMs == 18,
           "info should use the connected server's RTT (ignoring offline servers)");
    Expect(info.currentConfigName == L"\u5192\u70df\u6d4b\u8bd5" &&
               info.currentConfigFile == L"vnt-a.toml",
           "info should decode UTF-8 config names");
    Expect(info.encrypted && info.configChanged, "info should expose encrypt/config_changed");
    Expect(info.natType == L"FullCone" && info.networkCode == L"889237417977",
           "info should expose NAT type and network code");

    const wm::vnt::VntApiResult businessError =
        wm::vnt::ParseVntEnvelope("{\"code\":-1,\"msg\":\"Invalid file name\",\"data\":null}");
    Expect(!businessError.ok && businessError.code == -1 &&
               businessError.message == L"Invalid file name",
           "business errors arrive as HTTP 200 envelopes with code -1");

    const wm::vnt::VntApiResult prettyDenied =
        wm::vnt::ParseVntEnvelope("{\n  \"code\": -1,\n  \"msg\": \"\u8bbf\u95ee\u4ee4\u724c\u65e0\u6548\",\n"
                                  "  \"data\": null\n}");
    Expect(!prettyDenied.ok && prettyDenied.message == L"\u8bbf\u95ee\u4ee4\u724c\u65e0\u6548",
           "pretty-printed 401 envelopes should parse");

    const wm::vnt::VntApiResult garbage = wm::vnt::ParseVntEnvelope("<html>bad gateway</html>");
    Expect(!garbage.ok, "non-JSON bodies should be reported as failures");

    std::vector<wm::vnt::VntInstanceSummary> instances;
    const wm::vnt::VntApiResult instanceEnvelope = wm::vnt::ParseVntEnvelope(
        "{\"code\":0,\"msg\":\"success\",\"data\":[{\"file_name\":\"vnt-a.toml\","
        "\"config_name\":\"\u7ec4\u7f51\u7532\",\"status\":\"running\"},"
        "{\"file_name\":\"vnt-b.toml\",\"config_name\":\"B\",\"status\":\"stopped\"}]}");
    Expect(instanceEnvelope.ok &&
               wm::vnt::ParseVntInstanceList(instanceEnvelope.data, instances) &&
               instances.size() == 2 && instances[0].fileName == L"vnt-a.toml" &&
               instances[0].configName == L"\u7ec4\u7f51\u7532" &&
               instances[0].status == L"running",
           "instance summaries should parse");

    std::vector<wm::vnt::VntConfigSummary> configs;
    const wm::vnt::VntApiResult configEnvelope = wm::vnt::ParseVntEnvelope(
        "{\"code\":0,\"msg\":\"success\",\"data\":[{\"file_name\":\"vnt-a.toml\","
        "\"config_name\":\"\u7ec4\u7f51\u7532\"}]}");
    Expect(configEnvelope.ok && wm::vnt::ParseVntConfigList(configEnvelope.data, configs) &&
               configs.size() == 1 && configs[0].configName == L"\u7ec4\u7f51\u7532",
           "config summaries should parse");

    std::vector<wm::vnt::VntLogLine> logs;
    const wm::vnt::VntApiResult logEnvelope = wm::vnt::ParseVntEnvelope(
        "{\"code\":0,\"msg\":\"success\",\"data\":[{\"level\":\"error\",\"message\":\""
        "\u542f\u52a8\u5931\u8d25\",\"time\":\"14:14:53\"}]}");
    Expect(logEnvelope.ok && wm::vnt::ParseVntLogList(logEnvelope.data, logs) &&
               logs.size() == 1 && logs[0].level == L"error" &&
               logs[0].message == L"\u542f\u52a8\u5931\u8d25" && logs[0].time == L"14:14:53",
           "log lines should parse");

    wm::vnt::VntInfo emptyInfo;
    Expect(!wm::vnt::ParseVntInfo(wm::JsonValue::MakeArray({}), emptyInfo),
           "non-object info payloads should be rejected");
    Expect(!wm::vnt::ParseVntConfigList(wm::JsonValue::MakeBool(true), configs),
           "non-array config payloads should be rejected");
}
#endif

int main() {
    TestCpuUsage();
    TestMemoryUsage();
    TestSnapshotMemoryPercent();
    TestValueFormatting();
    TestInterfaceMetricInput();
#ifndef WM_TEST_MODEL_ONLY
    {
        const wm::InterfaceMetricSet none = wm::ReadInterfaceMetrics(0);
        Expect(!none.ipv4.valid && !none.ipv6.valid,
               "an invalid adapter LUID should not fabricate interface metrics");
        const wm::InterfaceMetricChange invalidLuid = wm::ChangeInterfaceMetric(0, 10);
        Expect(!invalidLuid.ok && invalidLuid.error == ERROR_INVALID_PARAMETER,
               "changing the metric of an invalid adapter LUID should fail");
        const wm::InterfaceMetricChange invalidValue = wm::ChangeInterfaceMetric(1, 0);
        Expect(!invalidValue.ok && invalidValue.error == ERROR_INVALID_PARAMETER,
               "an out-of-range manual interface metric should fail validation");
    }
#endif
    TestNetworkRate();
    TestAggregateNetworkRates();
    TestAggregateNetworkRatesPrefersHardware();
    TestNetworkDisplayPolicies();
    TestSamplingPlan();
#ifndef WM_TEST_MODEL_ONLY
    TestSecureStorageAcl();
    TestDetailsAndLightNetworkSampling();
    TestSamplerPauseAndResumeSleep();
#endif
#ifndef WM_TEST_MODEL_ONLY
    TestVntApiParsing();
#endif
    TestSettingsValidation();
    TestTrayTooltip();
#ifndef WM_TEST_MODEL_ONLY
    TestSettingFieldMapping();
#endif
    TestPrimaryNetworkSelection();
    TestLatestValue();
#ifndef WM_TEST_MODEL_ONLY
    TestGpuLuidParsing();
    TestRemoteDisplayDetection();
    TestUnknownGpuLuidDetection();
    TestGpuVersionFormatting();
#endif
    TestVntJson();
    TestVntProfile();
    TestVntSnapshotMerge();
    TestThermalClassification();
    TestResolvedThermalRules();
    TestHistoryTimeWindows();
    TestHistoryGpuSeparation();
    TestTaskbarWaveform();
    TestTaskbarGpuDefaultAndSettingsDefaults();
#ifdef WM_HAVE_EMBEDDED_SENSORHOST
    TestEmbeddedTemperaturePayload();
#endif

    if (failures == 0) {
        std::puts("All core tests passed.");
        return 0;
    }
    std::fprintf(stderr, "%d test(s) failed.\n", failures);
    return 1;
}
