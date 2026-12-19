#include "core/metrics.h"

#include <algorithm>

namespace wm {

bool ComputeCpuUsage(const CpuTimes& previous, const CpuTimes& current, double& percent) {
    if (current.idle < previous.idle || current.kernel < previous.kernel ||
        current.user < previous.user) {
        return false;
    }

    const std::uint64_t idleDelta = current.idle - previous.idle;
    const std::uint64_t kernelDelta = current.kernel - previous.kernel;
    const std::uint64_t userDelta = current.user - previous.user;
    const std::uint64_t total = kernelDelta + userDelta;
    if (total == 0) {
        return false;
    }

    // GetSystemTimes counts idle time inside kernel time.
    const double usage = (1.0 - static_cast<double>(idleDelta) / static_cast<double>(total)) * 100.0;
    percent = std::clamp(usage, 0.0, 100.0);
    return true;
}

double ComputeMemoryUsagePercent(std::uint64_t totalBytes, std::uint64_t availableBytes) {
    if (totalBytes == 0 || availableBytes >= totalBytes) {
        return 0.0;
    }
    return static_cast<double>(totalBytes - availableBytes) / static_cast<double>(totalBytes) * 100.0;
}

}  // namespace wm
