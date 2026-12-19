#pragma once

#include "core/metrics.h"

#include <windows.h>
#include <pdh.h>

#include <vector>

namespace wm {

// Exposed for unit tests and diagnostics. Parses the LUID from a PDH GPU
// instance name such as luid_0x00000000_0x00010FDA_phys_0.
bool ParseGpuLuid(const wchar_t* instanceName, std::uint32_t& high, std::uint32_t& low);

// Collects the more expensive, on-demand metrics: per-core CPU and GPU.
// It owns a PDH query that is opened only while the details view or mini bar
// is visible.
class DetailsCollector {
public:
    DetailsCollector() = default;
    ~DetailsCollector();

    DetailsCollector(const DetailsCollector&) = delete;
    DetailsCollector& operator=(const DetailsCollector&) = delete;

    // The first call after activation establishes PDH baselines and returns
    // sampled=false. The next call returns the first usable values.
    DetailsSample Sample(bool active);

private:
    bool Open();
    void Close();
    void EnumerateAdapters();
    std::vector<double> ReadCoreSamples();
    std::vector<GpuAdapterSample> ReadGpuSamples();
    int FindAdapter(std::uint32_t luidHigh, std::uint32_t luidLow) const;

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
};

}  // namespace wm
