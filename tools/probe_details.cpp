#include "core/details.h"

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
    collector.Sample(true);  // establish baselines
    Sleep(1100);
    const wm::DetailsSample sample = collector.Sample(true);
    collector.Sample(false);

    std::printf("sampled=%d cores=%zu gpus=%zu\n", sample.sampled ? 1 : 0, sample.cores.size(),
                sample.gpus.size());
    std::printf("cores:");
    for (double value : sample.cores) {
        std::printf(" %.1f", value);
    }
    std::printf("\n");
    for (const wm::GpuAdapterSample& gpu : sample.gpus) {
        const std::string name = ToUtf8(gpu.name);
        std::printf(
            "gpu: %s | luid=%08lx:%08lx | util=%s%.1f | memValid=%d | dedicated=%llu / %llu | "
            "shared=%llu\n",
            name.c_str(), static_cast<unsigned long>(gpu.luidHigh),
            static_cast<unsigned long>(gpu.luidLow), gpu.utilizationValid ? "" : "(invalid) ",
            gpu.utilizationPercent, gpu.memoryValid ? 1 : 0,
            static_cast<unsigned long long>(gpu.dedicatedUsageBytes),
            static_cast<unsigned long long>(gpu.dedicatedVideoMemoryBytes),
            static_cast<unsigned long long>(gpu.sharedUsageBytes));
    }
    return 0;
}
