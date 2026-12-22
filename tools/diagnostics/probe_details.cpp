#include "core/details.h"
#include "core/network.h"

#include <windows.h>

#include <cstdio>
#include <string>

namespace {

std::string ToUtf8(const std::wstring& text) {
    if (text.empty()) {
        return {};
    }
    const int size = WideCharToMultiByte(CP_UTF8, 0, text.c_str(), -1, nullptr, 0, nullptr,
                                         nullptr);
    if (size <= 1) {
        return {};
    }
    std::string result(static_cast<std::size_t>(size - 1), '\0');
    WideCharToMultiByte(CP_UTF8, 0, text.c_str(), -1, result.data(), size - 1, nullptr, nullptr);
    return result;
}

}  // namespace

int main() {
    SetConsoleOutputCP(CP_UTF8);
    wm::DetailsCollector collector;
    wm::NetworkCollector networkCollector;
    collector.Sample(true);  // establish baselines
    networkCollector.Sample(true);
    Sleep(1100);
    const wm::DetailsSample sample = collector.Sample(true);
    const wm::NetworkSample network = networkCollector.Sample(true);
    collector.Sample(false);
    networkCollector.Sample(false);

    std::printf("sampled=%d cores=%zu gpus=%zu\n", sample.sampled ? 1 : 0, sample.cores.size(),
                sample.gpus.size());
    std::printf("cores:");
    for (double value : sample.cores) {
        std::printf(" %.1f", value);
    }
    std::printf("\n");
    for (const wm::GpuAdapterSample& gpu : sample.gpus) {
        const std::string name = ToUtf8(gpu.name);
        const std::string driverVersion = ToUtf8(gpu.driverVersion);
        const std::string shortDriverVersion = ToUtf8(gpu.shortDriverVersion);
        const std::string cudaVersion = ToUtf8(gpu.cudaVersion);
        std::printf(
            "gpu: %s | luid=%08lx:%08lx | util=%s%.1f | memValid=%d | dedicated=%llu / %llu | "
            "shared=%llu | driver=%s | short=%s | cuda=%s\n",
            name.c_str(), static_cast<unsigned long>(gpu.luidHigh),
            static_cast<unsigned long>(gpu.luidLow), gpu.utilizationValid ? "" : "(invalid) ",
            gpu.utilizationPercent, gpu.memoryValid ? 1 : 0,
            static_cast<unsigned long long>(gpu.dedicatedUsageBytes),
            static_cast<unsigned long long>(gpu.dedicatedVideoMemoryBytes),
            static_cast<unsigned long long>(gpu.sharedUsageBytes), driverVersion.c_str(),
            shortDriverVersion.c_str(), cudaVersion.c_str());
    }
    std::printf("network sampled=%d interfaces=%zu\n", network.sampled ? 1 : 0,
                network.interfaces.size());
    for (const wm::NetworkInterfaceSample& interface : network.interfaces) {
        const std::string name = ToUtf8(interface.name);
        const std::string description = ToUtf8(interface.description);
        std::printf(
            "network: %s | desc=%s | luid=%llu | connected=%d | ratesValid=%d | "
            "rx=%.1f B/s | tx=%.1f B/s | ipv4=",
            name.c_str(), description.c_str(), static_cast<unsigned long long>(interface.luid),
            interface.connected ? 1 : 0, interface.ratesValid ? 1 : 0,
            interface.receiveBytesPerSecond, interface.transmitBytesPerSecond);
        for (std::size_t i = 0; i < interface.ipv4Addresses.size(); ++i) {
            std::printf("%s%s", i == 0 ? "" : ",", ToUtf8(interface.ipv4Addresses[i]).c_str());
        }
        std::printf(" | ipv6=");
        for (std::size_t i = 0; i < interface.ipv6Addresses.size(); ++i) {
            std::printf("%s%s", i == 0 ? "" : ",", ToUtf8(interface.ipv6Addresses[i]).c_str());
        }
        std::printf(" | metric4=%s | metric6=%s",
                    ToUtf8(wm::FormatInterfaceMetric(interface.ipv4Metric)).c_str(),
                    ToUtf8(wm::FormatInterfaceMetric(interface.ipv6Metric)).c_str());
        std::printf("\n");
    }
    return 0;
}
