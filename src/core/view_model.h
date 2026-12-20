#pragma once

#include "core/metrics.h"
#include "core/thermal.h"

#include <cstddef>
#include <optional>
#include <string>
#include <vector>

namespace wm {

struct HardwareInfo;

// Returns the used physical-memory percentage clamped to 0..100, or nullopt
// when the snapshot has no usable memory sample. Shared by the panel,
// taskbar, mini bar and history sampling so "valid" means the same thing in
// every view.
std::optional<double> MemoryUsagePercent(const Snapshot& snapshot);

// Display-side resolution of a sensor reading and the matching, device-specific
// reference limit. No limit is invented when the source does not provide one.
struct ThermalState {
    bool hasReading = false;
    double celsius = 0.0;
    std::optional<double> limitC;
    ThermalBand band = ThermalBand::NoReading;
    std::wstring sensor;
};

// The hardware inventory is an explicit input so this projection stays
// deterministic. Pass nullptr when the background inventory is not ready.
ThermalState ResolveCpuThermal(const Snapshot& snapshot, const HardwareInfo* hardware);
ThermalState ResolveGpuThermal(const Snapshot& snapshot, std::size_t gpuIndex);
// Best-effort reading for surfaces that need a GPU temperature while adapter
// details are not being sampled (for example the tray tooltip). It keeps the
// core-sensor preference but has no adapter identity, so no limit is invented.
ThermalState ResolveAnyGpuThermal(const Snapshot& snapshot);

// Human-readable explanation for a missing reading, used only in detail views.
std::wstring ThermalUnavailableReason(const Snapshot& snapshot);

// The adapter shown by the main network card. Prefers a connected physical
// adapter with a valid rate, then a connected adapter, then the first entry.
const NetworkInterfaceSample* PrimaryNetwork(const Snapshot& snapshot);

// The validated download/upload pair for the main network card and its history.
NetworkRateSummary PrimaryNetworkRate(const Snapshot& snapshot);

// The validated whole-machine rate shown by the taskbar. Physical adapters win
// over tunnels/virtual switches so mirrored traffic is not counted twice.
NetworkRateSummary TaskbarNetworkRate(const Snapshot& snapshot);

// True for integrated graphics, false for discrete. Used only for the
// "独显"/"核显" badge; no capability is inferred beyond the adapter identity.
bool IsIntegratedGpu(const GpuAdapterSample& gpu);

// Resolves the GPU shown by the taskbar. A valid explicit index is respected;
// otherwise (-1, the default) the first discrete GPU wins and an integrated
// adapter is used only when no discrete one exists.
int ResolveTaskbarGpuIndex(const std::vector<GpuAdapterSample>& gpus, int requestedIndex);

}  // namespace wm
