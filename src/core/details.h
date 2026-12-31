#pragma once

#include "core/metrics.h"

#include <windows.h>
#include <pdh.h>

#include <string_view>
#include <unordered_map>
#include <vector>

namespace wm {

struct RawCounterItem;

// Exposed for unit tests and diagnostics. Parses the LUID from a PDH GPU
// instance name such as luid_0x00000000_0x00010FDA_phys_0.
bool ParseGpuLuid(const wchar_t* instanceName, std::uint32_t& high, std::uint32_t& low);

// True for the Microsoft Remote Display Adapter device that a remote desktop
// session also exposes through DXGI. Its adapter description mirrors the
// underlying GPU, so it must be recognized by its PnP instance ID and skipped.
bool IsRemoteDisplayDeviceInstance(std::wstring_view instanceId);

// True when a PDH GPU instance LUID is neither one of the currently enumerated
// DXGI adapters nor a deliberately ignored adapter (software / remote display).
// That means the adapter list is stale, for example after a display driver
// update or device restart assigned new LUIDs while the query stayed open.
bool IsUnknownGpuLuid(std::uint32_t luidHigh, std::uint32_t luidLow,
                      const std::vector<GpuAdapterSample>& adapters,
                      const std::vector<std::uint64_t>& ignoredLuids);

// Converts an NVIDIA Windows display driver version such as 32.0.15.6094 to
// NVIDIA's public version (560.94). Returns an empty string for unrecognized
// or non-NVIDIA version formats.
std::wstring NvidiaShortDriverVersion(const std::wstring& windowsDriverVersion);

// Formats NVML's encoded CUDA driver version (12060) as "12.6".
std::wstring FormatCudaDriverVersion(int cudaDriverVersion);

// Collects the more expensive, on-demand metrics: GPU details and optional
// per-core CPU usage. It owns a PDH query that is opened only while a surface
// that needs GPU details (the flyout or a GPU-capable taskbar mode) is visible.
class DetailsCollector {
public:
    DetailsCollector();
    ~DetailsCollector();

    DetailsCollector(const DetailsCollector&) = delete;
    DetailsCollector& operator=(const DetailsCollector&) = delete;

    // The first call after activation establishes PDH baselines and returns
    // sampled=false. The next call returns the first usable values. Per-core CPU
    // counters are only attached to the PDH query when perCoreActive is true.
    DetailsSample Sample(bool active, bool perCoreActive = true);

private:
    bool Open(bool perCoreActive);
    void Close();
    void EnumerateAdapters();
    std::vector<double> ReadCoreSamples();
    std::vector<GpuAdapterSample> ReadGpuSamples();
    int FindAdapter(std::uint32_t luidHigh, std::uint32_t luidLow) const;

    struct EngineTotal {
        std::size_t adapterIndex = 0;
        double sum = 0.0;
    };

    PDH_HQUERY query_ = nullptr;
    PDH_HCOUNTER coreCounter_ = nullptr;
    PDH_HCOUNTER gpuEngineCounter_ = nullptr;
    PDH_HCOUNTER gpuDedicatedCounter_ = nullptr;
    PDH_HCOUNTER gpuSharedCounter_ = nullptr;
    bool coreOk_ = false;
    bool gpuEngineOk_ = false;
    bool gpuDedicatedOk_ = false;
    bool gpuSharedOk_ = false;
    bool comInitialized_ = false;
    std::vector<GpuAdapterSample> adapters_;
    std::vector<std::uint64_t> ignoredLuidKeys_;

    // Reused per-collector buffers to avoid per-second heap churn in PDH reads.
    std::vector<BYTE> counterBuffer_;
    std::vector<RawCounterItem> coreItems_;
    std::vector<RawCounterItem> engineItems_;
    std::vector<RawCounterItem> dedicatedItems_;
    std::vector<RawCounterItem> sharedItems_;
    std::unordered_map<std::uint64_t, EngineTotal> engineTotals_;
};

}  // namespace wm
