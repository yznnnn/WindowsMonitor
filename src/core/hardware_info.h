#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace wm {

// Static hardware inventory shared by the flyout's details and the CPU thermal
// limit lookup. It is collected once (WMI is never polled at the 1 Hz cadence).
struct CpuHardwareInfo {
    std::wstring name;      // short display name, e.g. "Intel Core i9-13900HX"
    std::wstring fullName;  // e.g. "13th Gen Intel Core i9-13900HX"
    std::wstring socket;
    std::wstring architecture;
    unsigned physicalCores = 0;
    unsigned logicalCores = 0;
    std::uint64_t l2CacheBytes = 0;
    std::uint64_t l3CacheBytes = 0;
    unsigned baseMhz = 0;
};

struct MemoryModuleInfo {
    std::wstring manufacturer;
    std::wstring partNumber;
    std::wstring type;
    std::wstring formFactor;
    std::wstring locator;
    std::uint64_t capacityBytes = 0;
    unsigned speed = 0;
    unsigned configuredSpeed = 0;
};

struct GpuHardwareInfo {
    std::wstring name;
    std::wstring driverVersion;
    std::wstring driverDate;
    std::wstring deviceId;  // "VEN:DEV", e.g. "10DE:28E0"
};

struct HardwareInfo {
    CpuHardwareInfo cpu;
    std::vector<MemoryModuleInfo> memoryModules;
    std::vector<GpuHardwareInfo> gpus;
    // Win32_ComputerSystem Model (or Manufacturer when Model is a placeholder).
    std::wstring systemModel;
};

// Publishes the one-shot background WMI inventory. App creates and owns the
// service; views receive the published read-only value as an input instead of
// querying it while painting. The worker shares its state with this object so
// shutdown never has to wait for a potentially blocked WMI provider.
class HardwareInventory {
public:
    HardwareInventory();
    ~HardwareInventory();

    HardwareInventory(const HardwareInventory&) = delete;
    HardwareInventory& operator=(const HardwareInventory&) = delete;

    // Starts the single collection worker. Returns false if it was already
    // started or if the worker thread could not be created.
    bool Start();

    // Never queries WMI and returns nullptr until the worker has published a
    // result. The returned pointer remains valid for this object's lifetime.
    const HardwareInfo* TryGet() const;

private:
    struct State;
    std::shared_ptr<State> state_;
    bool started_ = false;
};

}  // namespace wm
