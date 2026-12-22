#pragma once

#include "core/interface_metric.h"

#include <cstdint>
#include <string>
#include <vector>

namespace wm {

struct CpuTimes {
    std::uint64_t idle = 0;
    std::uint64_t kernel = 0;
    std::uint64_t user = 0;
};

struct CpuSample {
    bool valid = false;
    double percent = 0.0;
};

struct MemorySample {
    bool valid = false;
    std::uint64_t totalBytes = 0;
    std::uint64_t availableBytes = 0;
    std::uint64_t usedBytes = 0;
    bool commitValid = false;
    std::uint64_t commitTotalBytes = 0;
    std::uint64_t commitLimitBytes = 0;
};

struct SelfSample {
    bool valid = false;
    double cpuPercent = 0.0;
    std::uint64_t workingSetBytes = 0;
    std::uint64_t privateBytes = 0;
    std::uint32_t gdiObjects = 0;
    std::uint32_t userObjects = 0;
};

struct GpuAdapterSample {
    bool utilizationValid = false;
    bool memoryValid = false;
    std::wstring name;
    // Empty when Windows does not expose a driver version for this adapter.
    std::wstring driverVersion;
    // NVIDIA's public driver version, for example "560.94". Empty for other
    // vendors and when the version cannot be determined.
    std::wstring shortDriverVersion;
    // The maximum CUDA version supported by the NVIDIA driver, for example
    // "12.6". Empty for other vendors and when NVML is unavailable.
    std::wstring cudaVersion;
    std::uint32_t vendorId = 0;
    std::uint32_t deviceId = 0;
    std::uint32_t subsystemId = 0;
    std::uint32_t luidHigh = 0;
    std::uint32_t luidLow = 0;
    double utilizationPercent = 0.0;
    std::uint64_t dedicatedUsageBytes = 0;
    std::uint64_t sharedUsageBytes = 0;
    std::uint64_t dedicatedVideoMemoryBytes = 0;
    // Optional per-GPU detail, collected on demand with the rest of the
    // expensive GPU metrics. Nothing here is required for the main gauges.
    std::wstring pciBusId;
    bool hasClockInfo = false;
    unsigned graphicsClockMhz = 0;
    unsigned memoryClockMhz = 0;
    bool hasPowerInfo = false;
    unsigned powerMilliwatts = 0;
    // Reference limit for the GPU core temperature. Populated from NVML's
    // slowdown threshold for NVIDIA adapters; zero means no trustworthy limit
    // is available (the UI then keeps the reading neutral rather than
    // inventing a universal value).
    int temperatureLimitC = 0;
};

struct NetworkInterfaceSample {
    std::uint64_t luid = 0;
    std::wstring name;
    std::wstring description;
    std::vector<std::wstring> ipv4Addresses;
    std::vector<std::wstring> ipv6Addresses;
    bool connected = false;
    // True for a physical NIC. Tunnel and virtual-switch adapters carry
    // traffic that is also seen by the physical adapter underneath them.
    bool hardware = false;
    // Interface metrics are independent for IPv4 and IPv6. Invalid means the
    // address family is not available on this adapter.
    InterfaceMetric ipv4Metric;
    InterfaceMetric ipv6Metric;
    bool ratesValid = false;
    double receiveBytesPerSecond = 0.0;
    double transmitBytesPerSecond = 0.0;
};

struct NetworkRateSummary {
    bool valid = false;
    double receiveBytesPerSecond = 0.0;
    double transmitBytesPerSecond = 0.0;
};

struct DetailsSample {
    bool sampled = false;
    std::vector<double> cores;
    std::vector<GpuAdapterSample> gpus;
};

struct TemperatureReading {
    std::wstring category;  // "cpu" or "gpu"
    std::wstring hardware;
    std::wstring sensor;
    double celsius = 0.0;
};

struct Snapshot {
    // Monotonic per-sampler sample number and the QueryPerformanceCounter
    // timestamp at which this snapshot was taken. The UI ignores both; they
    // let the calibration tools detect new samples and align them with
    // external measurements without relying on wall-clock time.
    std::uint64_t sequence = 0;
    std::uint64_t qpc = 0;
    CpuSample cpu;
    MemorySample memory;
    SelfSample self;
    std::vector<double> cores;
    std::vector<GpuAdapterSample> gpus;
    std::vector<NetworkInterfaceSample> networks;
    bool networkSampled = false;
    bool detailsActive = false;
    bool detailsSampled = false;
    bool temperatureEnabled = false;
    bool temperatureConnected = false;
    bool temperatureElevated = false;
    std::wstring temperatureStatus;
    std::vector<TemperatureReading> temperatures;
};

// Both functions return false when the input cannot produce a meaningful rate.
bool ComputeCpuUsage(const CpuTimes& previous, const CpuTimes& current, double& percent);
double ComputeMemoryUsagePercent(std::uint64_t totalBytes, std::uint64_t availableBytes);
bool ComputeNetworkRate(std::uint64_t previousReceive, std::uint64_t previousTransmit,
                        std::uint64_t currentReceive, std::uint64_t currentTransmit,
                        double elapsedSeconds, double& receiveBytesPerSecond,
                        double& transmitBytesPerSecond);
// Sums the rates of connected adapters that have a valid sample. This is the
// whole-machine speed shown in the taskbar; disconnected adapters and adapters
// still waiting for a baseline are excluded.
NetworkRateSummary AggregateNetworkRates(const std::vector<NetworkInterfaceSample>& networks);

// Picks the adapter used by the home network card and its trend lines. The
// address, status, rate and history all come from this same adapter. Prefers
// connected physical adapters with a valid rate, then connected adapters,
// then falls back to the first entry (which may be disconnected).
const NetworkInterfaceSample* SelectPrimaryNetwork(
    const std::vector<NetworkInterfaceSample>& networks);

}  // namespace wm
