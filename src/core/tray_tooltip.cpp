#include "core/tray_tooltip.h"

#include "core/format.h"
#include "core/hardware_types.h"
#include "core/view_model.h"

#include <cstddef>

namespace wm {

std::wstring BuildTrayTooltip(const Snapshot& snapshot, bool paused, bool hasSnapshot,
                              const UiSettings& settings, const HardwareInfo* hardware) {
    if (paused) {
        return L"WindowsMonitor 已暂停 · 右键托盘图标恢复";
    }
    if (!hasSnapshot) {
        return L"WindowsMonitor 正在采样…";
    }

    constexpr double kGiB = 1073741824.0;
    const double usedGiB = static_cast<double>(snapshot.memory.usedBytes) / kGiB;
    const double totalGiB = static_cast<double>(snapshot.memory.totalBytes) / kGiB;
    const std::wstring memoryText =
        FormatFixed(usedGiB, 1) + L" / " + FormatFixed(totalGiB, 1) + L" GB";

    std::wstring tip;
    if (snapshot.cpu.valid && snapshot.memory.valid) {
        tip = L"CPU " + FormatFixed(snapshot.cpu.percent, 1) + L"%  ·  内存 " + memoryText;
    } else if (snapshot.memory.valid) {
        tip = L"CPU 采样中…  ·  内存 " + memoryText;
    } else {
        return L"WindowsMonitor 正在采样…";
    }

    if (snapshot.self.valid) {
        tip += L"\n自身 " + FormatFixed(snapshot.self.cpuPercent, 2) + L"%  ·  " +
               FormatBytes(snapshot.self.privateBytes);
    }

    if (snapshot.temperatureEnabled) {
        const ThermalState cpu = ResolveCpuThermal(snapshot, hardware);
        ThermalState gpu;
        if (snapshot.gpus.empty()) {
            // GPU details are disabled in some taskbar modes, but temperature
            // monitoring can still be on. The tooltip must not lose that value.
            gpu = ResolveAnyGpuThermal(snapshot);
        } else {
            const int gpuIndex = ResolveTaskbarGpuIndex(snapshot.gpus, settings.taskbarGpu);
            gpu = ResolveGpuThermal(snapshot, static_cast<std::size_t>(gpuIndex));
        }
        if (cpu.hasReading || gpu.hasReading) {
            tip += L"\n";
            if (cpu.hasReading && gpu.hasReading) {
                tip += L"CPU " + FormatFixed(cpu.celsius, 0) + L"°C  ·  GPU " +
                       FormatFixed(gpu.celsius, 0) + L"°C";
            } else if (cpu.hasReading) {
                tip += L"CPU " + FormatFixed(cpu.celsius, 0) + L"°C";
            } else {
                tip += L"GPU " + FormatFixed(gpu.celsius, 0) + L"°C";
            }
        }
    }
    return tip;
}

}  // namespace wm
