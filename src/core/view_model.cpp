#include "core/view_model.h"

#include "core/hardware_info.h"

#include <algorithm>
#include <cmath>
#include <cwctype>

namespace wm {
namespace {

std::wstring NormalizedKey(std::wstring text) {
    std::wstring result;
    for (const wchar_t ch : text) {
        if (std::iswalnum(static_cast<wint_t>(ch)) != 0) {
            result.push_back(static_cast<wchar_t>(std::towlower(static_cast<wint_t>(ch))));
        }
    }
    return result;
}

bool HardwareNamesMatch(const std::wstring& first, const std::wstring& second) {
    const std::wstring a = NormalizedKey(first);
    const std::wstring b = NormalizedKey(second);
    if (a.empty() || b.empty()) {
        return false;
    }
    return a == b || a.find(b) != std::wstring::npos || b.find(a) != std::wstring::npos;
}

bool ContainsIgnoreCase(const std::wstring& text, const wchar_t* needle) {
    return NormalizedKey(text).find(NormalizedKey(needle)) != std::wstring::npos;
}

const TemperatureReading* SelectGpuReading(const Snapshot& snapshot,
                                           const std::wstring* adapterName) {
    const TemperatureReading* selected = nullptr;
    for (const TemperatureReading& reading : snapshot.temperatures) {
        if (_wcsicmp(reading.category.c_str(), L"gpu") != 0) {
            continue;
        }
        if (adapterName != nullptr && !HardwareNamesMatch(reading.hardware, *adapterName)) {
            continue;
        }
        if (selected == nullptr) {
            selected = &reading;
        }
        if (ContainsIgnoreCase(reading.sensor, L"core") &&
            !ContainsIgnoreCase(reading.sensor, L"hot")) {
            return &reading;
        }
    }
    return selected;
}

}  // namespace

std::optional<double> MemoryUsagePercent(const Snapshot& snapshot) {
    if (!snapshot.memory.valid || snapshot.memory.totalBytes == 0) {
        return std::nullopt;
    }
    const double percent = ComputeMemoryUsagePercent(snapshot.memory.totalBytes,
                                                     snapshot.memory.availableBytes);
    if (!std::isfinite(percent)) {
        return std::nullopt;
    }
    return std::clamp(percent, 0.0, 100.0);
}

ThermalState ResolveCpuThermal(const Snapshot& snapshot, const HardwareInfo* hardware) {
    ThermalState state;
    const TemperatureReading* selected = nullptr;
    for (const TemperatureReading& reading : snapshot.temperatures) {
        if (_wcsicmp(reading.category.c_str(), L"cpu") != 0) {
            continue;
        }
        if (selected == nullptr) {
            selected = &reading;
        }
        if (ContainsIgnoreCase(reading.sensor, L"package")) {
            selected = &reading;
            break;
        }
    }
    if (selected != nullptr && std::isfinite(selected->celsius)) {
        state.hasReading = true;
        state.celsius = selected->celsius;
        state.sensor = selected->sensor;
    }

    if (hardware != nullptr) {
        state.limitC = CpuReferenceTemperatureC(hardware->cpu.fullName);
        if (!state.limitC) {
            state.limitC = CpuReferenceTemperatureC(hardware->cpu.name);
        }
    }
    state.band = ClassifyThermal(state.hasReading ? std::optional<double>(state.celsius) : std::nullopt,
                                 state.limitC);
    return state;
}

ThermalState ResolveGpuThermal(const Snapshot& snapshot, std::size_t gpuIndex) {
    ThermalState state;
    if (gpuIndex >= snapshot.gpus.size()) {
        return state;
    }
    const GpuAdapterSample& gpu = snapshot.gpus[gpuIndex];
    const TemperatureReading* selected = SelectGpuReading(snapshot, &gpu.name);
    if (selected != nullptr && std::isfinite(selected->celsius)) {
        state.hasReading = true;
        state.celsius = selected->celsius;
        state.sensor = selected->sensor;
    }
    if (gpu.temperatureLimitC > 0) {
        state.limitC = static_cast<double>(gpu.temperatureLimitC);
    }
    state.band = ClassifyThermal(state.hasReading ? std::optional<double>(state.celsius) : std::nullopt,
                                 state.limitC);
    return state;
}

ThermalState ResolveAnyGpuThermal(const Snapshot& snapshot) {
    ThermalState state;
    const TemperatureReading* selected = SelectGpuReading(snapshot, nullptr);
    if (selected != nullptr && std::isfinite(selected->celsius)) {
        state.hasReading = true;
        state.celsius = selected->celsius;
        state.sensor = selected->sensor;
    }
    state.band = ClassifyThermal(state.hasReading ? std::optional<double>(state.celsius) : std::nullopt,
                                 state.limitC);
    return state;
}

std::wstring ThermalUnavailableReason(const Snapshot& snapshot) {
    if (!snapshot.temperatureEnabled) {
        return L"温度监控未启用";
    }
    if (!snapshot.temperatureConnected) {
        return snapshot.temperatureStatus.empty() ? L"温度辅助进程未连接" : snapshot.temperatureStatus;
    }
    if (!snapshot.temperatureStatus.empty() && snapshot.temperatures.empty()) {
        return snapshot.temperatureStatus;
    }
    return L"暂无读数";
}

const NetworkInterfaceSample* PrimaryNetwork(const Snapshot& snapshot) {
    return SelectPrimaryNetwork(snapshot.networks);
}

NetworkRateSummary PrimaryNetworkRate(const Snapshot& snapshot) {
    NetworkRateSummary rate;
    const NetworkInterfaceSample* network = PrimaryNetwork(snapshot);
    if (!snapshot.networkSampled || network == nullptr || !network->connected ||
        !network->ratesValid || !std::isfinite(network->receiveBytesPerSecond) ||
        !std::isfinite(network->transmitBytesPerSecond) ||
        network->receiveBytesPerSecond < 0.0 || network->transmitBytesPerSecond < 0.0) {
        return rate;
    }
    rate.valid = true;
    rate.receiveBytesPerSecond = network->receiveBytesPerSecond;
    rate.transmitBytesPerSecond = network->transmitBytesPerSecond;
    return rate;
}

NetworkRateSummary TaskbarNetworkRate(const Snapshot& snapshot) {
    if (!snapshot.networkSampled) {
        return {};
    }
    return AggregateNetworkRates(snapshot.networks);
}

bool IsIntegratedGpu(const GpuAdapterSample& gpu) {
    if (gpu.vendorId == 0x8086) {
        return true;
    }
    const std::wstring key = NormalizedKey(gpu.name);
    return key.find(L"uhdgraphics") != std::wstring::npos ||
           key.find(L"irisgraphics") != std::wstring::npos ||
           key.find(L"irisxe") != std::wstring::npos ||
           key.find(L"amdradeongraphics") != std::wstring::npos ||
           key.find(L"radeonvega") != std::wstring::npos;
}

int ResolveTaskbarGpuIndex(const std::vector<GpuAdapterSample>& gpus, int requestedIndex) {
    if (gpus.empty()) {
        return 0;
    }
    if (requestedIndex >= 0 && static_cast<std::size_t>(requestedIndex) < gpus.size()) {
        return requestedIndex;
    }
    for (std::size_t i = 0; i < gpus.size(); ++i) {
        if (!IsIntegratedGpu(gpus[i])) {
            return static_cast<int>(i);
        }
    }
    return 0;
}

}  // namespace wm
