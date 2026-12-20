#pragma once

#include "core/metrics.h"
#include "core/thermal.h"

#include <cstddef>
#include <optional>
#include <string>

namespace wm {

// Display-side resolution of a sensor reading and the matching, device-specific
// reference limit. No limit is invented when the source does not provide one.
struct ThermalState {
    bool hasReading = false;
    double celsius = 0.0;
    std::optional<double> limitC;
    ThermalBand band = ThermalBand::NoReading;
    std::wstring sensor;
};

ThermalState ResolveCpuThermal(const Snapshot& snapshot);
ThermalState ResolveGpuThermal(const Snapshot& snapshot, std::size_t gpuIndex);

// Human-readable explanation for a missing reading, used only in detail views.
std::wstring ThermalUnavailableReason(const Snapshot& snapshot);

// The adapter shown by the main network card. Prefers a connected physical
// adapter with a valid rate, then a connected adapter, then the first entry.
const NetworkInterfaceSample* PrimaryNetwork(const Snapshot& snapshot);

// True for integrated graphics, false for discrete. Used only for the
// "独显"/"核显" badge; no capability is inferred beyond the adapter identity.
bool IsIntegratedGpu(const GpuAdapterSample& gpu);

}  // namespace wm
