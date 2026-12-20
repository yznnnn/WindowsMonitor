#include "core/history.h"

#include <windows.h>

#include <algorithm>
#include <cmath>

namespace wm {
namespace {

double QueryFrequency() {
    LARGE_INTEGER value{};
    if (QueryPerformanceFrequency(&value) == FALSE || value.QuadPart <= 0) {
        return 0.0;
    }
    return static_cast<double>(value.QuadPart);
}

std::optional<double> ValueForSeries(const HistorySample& sample, HistorySeries series,
                                     std::uint64_t gpuKey) {
    switch (series) {
        case HistorySeries::Cpu:
            if (sample.cpuValid) {
                return sample.cpuPercent;
            }
            break;
        case HistorySeries::Memory:
            if (sample.memoryValid) {
                return sample.memoryPercent;
            }
            break;
        case HistorySeries::Download:
            if (sample.networkValid) {
                return sample.receiveBytesPerSecond;
            }
            break;
        case HistorySeries::Upload:
            if (sample.networkValid) {
                return sample.transmitBytesPerSecond;
            }
            break;
        case HistorySeries::Gpu:
            for (const HistorySample::GpuValue& gpu : sample.gpus) {
                if (gpu.key == gpuKey) {
                    if (gpu.valid) {
                        return gpu.utilizationPercent;
                    }
                    break;
                }
            }
            break;
    }
    return std::nullopt;
}

}  // namespace

void SampleHistory::Append(const Snapshot& snapshot) {
    if (qpcFrequency_ <= 0.0) {
        qpcFrequency_ = QueryFrequency();
    }
    const double seconds =
        qpcFrequency_ > 0.0 ? static_cast<double>(snapshot.qpc) / qpcFrequency_ : 0.0;
    AppendAt(seconds, snapshot);
}

void SampleHistory::AppendAt(double timeSeconds, const Snapshot& snapshot) {
    if (!std::isfinite(timeSeconds)) {
        return;
    }
    if (!samples_.empty() && timeSeconds <= samples_.back().timeSeconds) {
        // Never let a repaint, a duplicate notification or an out-of-order
        // sample rewrite history. Real samples always advance QPC time.
        return;
    }

    HistorySample sample;
    sample.timeSeconds = timeSeconds;
    sample.cpuValid = snapshot.cpu.valid && std::isfinite(snapshot.cpu.percent);
    sample.cpuPercent = sample.cpuValid ? std::clamp(snapshot.cpu.percent, 0.0, 100.0) : 0.0;
    if (snapshot.memory.valid && snapshot.memory.totalBytes > 0) {
        sample.memoryValid = true;
        sample.memoryPercent = std::clamp(
            ComputeMemoryUsagePercent(snapshot.memory.totalBytes, snapshot.memory.availableBytes),
            0.0, 100.0);
    }
    const NetworkInterfaceSample* network = SelectPrimaryNetwork(snapshot.networks);
    if (network != nullptr && network->connected && network->ratesValid &&
        std::isfinite(network->receiveBytesPerSecond) &&
        std::isfinite(network->transmitBytesPerSecond) &&
        network->receiveBytesPerSecond >= 0.0 && network->transmitBytesPerSecond >= 0.0) {
        sample.networkValid = true;
        sample.receiveBytesPerSecond = network->receiveBytesPerSecond;
        sample.transmitBytesPerSecond = network->transmitBytesPerSecond;
    }
    sample.gpus.reserve(snapshot.gpus.size());
    for (std::size_t i = 0; i < snapshot.gpus.size(); ++i) {
        const GpuAdapterSample& gpu = snapshot.gpus[i];
        HistorySample::GpuValue value;
        value.key = GpuHistoryKey(gpu.luidHigh, gpu.luidLow, i);
        value.valid = snapshot.detailsSampled && gpu.utilizationValid &&
                      std::isfinite(gpu.utilizationPercent);
        value.utilizationPercent =
            value.valid ? std::clamp(gpu.utilizationPercent, 0.0, 100.0) : 0.0;
        sample.gpus.push_back(value);
    }
    samples_.push_back(std::move(sample));
    Prune();
}

void SampleHistory::Clear() {
    samples_.clear();
}

void SampleHistory::Prune() {
    const double now = NowSeconds();
    while (!samples_.empty() && now - samples_.front().timeSeconds > kRetentionSeconds) {
        samples_.pop_front();
    }
    // A failsafe for absurd QPC jumps; the time window normally keeps this
    // far smaller than the cap.
    constexpr std::size_t kMaxSamples = 8192;
    while (samples_.size() > kMaxSamples) {
        samples_.pop_front();
    }
}

std::vector<HistoryReading> SampleHistory::Series(HistorySeries series, std::uint64_t gpuKey,
                                                  double windowSeconds) const {
    std::vector<HistoryReading> result;
    if (samples_.empty()) {
        return result;
    }
    const double now = NowSeconds();
    const double clampedWindow = std::max(1.0, windowSeconds);
    for (auto it = samples_.rbegin(); it != samples_.rend(); ++it) {
        const double age = now - it->timeSeconds;
        if (age > clampedWindow + 1e-9) {
            break;
        }
        if (age < -1e-9) {
            continue;
        }
        result.push_back(HistoryReading{std::max(0.0, age), ValueForSeries(*it, series, gpuKey)});
    }
    std::reverse(result.begin(), result.end());
    return result;
}

std::array<std::optional<double>, SampleHistory::kTaskbarBuckets> SampleHistory::TaskbarWave(
    HistorySeries series, std::uint64_t gpuKey) const {
    std::array<std::optional<double>, kTaskbarBuckets> wave{};
    if (samples_.empty()) {
        return wave;
    }
    const double now = NowSeconds();
    const double start = now - kTaskbarWindowSeconds;
    for (std::size_t bucket = 0; bucket + 1 < kTaskbarBuckets; ++bucket) {
        const double bucketStart = start + static_cast<double>(bucket) * kTaskbarBucketSeconds;
        const double bucketEnd = bucketStart + kTaskbarBucketSeconds;
        for (const HistorySample& sample : samples_) {
            if (sample.timeSeconds < bucketStart - 1e-9 ||
                sample.timeSeconds >= bucketEnd - 1e-9) {
                continue;
            }
            const std::optional<double> value = ValueForSeries(sample, series, gpuKey);
            if (!value) {
                continue;
            }
            if (!wave[bucket] || *value > *wave[bucket]) {
                wave[bucket] = value;
            }
        }
    }
    const HistorySample& latest = samples_.back();
    wave.back() = ValueForSeries(latest, series, gpuKey);
    return wave;
}

}  // namespace wm
