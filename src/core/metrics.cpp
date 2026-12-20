#include "core/metrics.h"

#include <algorithm>
#include <cmath>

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

bool ComputeNetworkRate(std::uint64_t previousReceive, std::uint64_t previousTransmit,
                        std::uint64_t currentReceive, std::uint64_t currentTransmit,
                        double elapsedSeconds, double& receiveBytesPerSecond,
                        double& transmitBytesPerSecond) {
    if (!(elapsedSeconds > 0.0) || !std::isfinite(elapsedSeconds)) {
        return false;
    }
    if (currentReceive < previousReceive || currentTransmit < previousTransmit) {
        return false;
    }

    const double receive = static_cast<double>(currentReceive - previousReceive) / elapsedSeconds;
    const double transmit =
        static_cast<double>(currentTransmit - previousTransmit) / elapsedSeconds;
    if (!std::isfinite(receive) || !std::isfinite(transmit)) {
        return false;
    }
    receiveBytesPerSecond = receive;
    transmitBytesPerSecond = transmit;
    return true;
}

NetworkRateSummary AggregateNetworkRates(const std::vector<NetworkInterfaceSample>& networks) {
    NetworkRateSummary all;
    NetworkRateSummary hardware;
    for (const NetworkInterfaceSample& network : networks) {
        if (!network.connected || !network.ratesValid ||
            !std::isfinite(network.receiveBytesPerSecond) ||
            !std::isfinite(network.transmitBytesPerSecond) ||
            network.receiveBytesPerSecond < 0.0 || network.transmitBytesPerSecond < 0.0) {
            continue;
        }
        all.valid = true;
        all.receiveBytesPerSecond += network.receiveBytesPerSecond;
        all.transmitBytesPerSecond += network.transmitBytesPerSecond;
        if (network.hardware) {
            hardware.valid = true;
            hardware.receiveBytesPerSecond += network.receiveBytesPerSecond;
            hardware.transmitBytesPerSecond += network.transmitBytesPerSecond;
        }
    }
    // Prefer physical adapters. VPN tunnels and virtual switches see traffic
    // that the physical adapter underneath also counts; summing both would
    // report the same bytes twice. Machines without a connected hardware
    // adapter (for example a VM) fall back to all connected adapters.
    return hardware.valid ? hardware : all;
}

const NetworkInterfaceSample* SelectPrimaryNetwork(
    const std::vector<NetworkInterfaceSample>& networks) {
    const NetworkInterfaceSample* best = nullptr;
    int bestScore = -1;
    for (const NetworkInterfaceSample& network : networks) {
        int score = 0;
        if (network.connected) {
            score += 2;
        }
        if (network.hardware) {
            score += 2;
        }
        if (network.ratesValid) {
            score += 1;
        }
        if (score > bestScore) {
            best = &network;
            bestScore = score;
        }
    }
    return best;
}

}  // namespace wm
