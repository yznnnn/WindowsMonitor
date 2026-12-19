#pragma once

#include <cstdint>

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

struct Snapshot {
    CpuSample cpu;
    MemorySample memory;
    SelfSample self;
};

// Both functions return false when the input cannot produce a meaningful rate.
bool ComputeCpuUsage(const CpuTimes& previous, const CpuTimes& current, double& percent);
double ComputeMemoryUsagePercent(std::uint64_t totalBytes, std::uint64_t availableBytes);

}  // namespace wm
