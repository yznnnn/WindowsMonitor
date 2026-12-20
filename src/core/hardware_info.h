#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace wm {

// Static hardware inventory used only by the flyout's hover details.  It is
// collected once (WMI is never polled at the 1 Hz sampling cadence).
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

const HardwareInfo& GetHardwareInfo();
// Non-blocking variant: returns nullptr until the background inventory has
// finished. The taskbar uses it so a cold WMI query never stalls its paint.
const HardwareInfo* TryGetHardwareInfo();
void WarmHardwareInfo();
void WarmHardwareInfoInBackground();

}  // namespace wm
