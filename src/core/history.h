#pragma once

#include "core/metrics.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <optional>
#include <vector>

namespace wm {

enum class HistorySeries {
    Cpu,
    Memory,
    Gpu,
    Download,
    Upload,
};

// A stable per-adapter key for GPU history. A LUID is stable for the boot
// session; a zero LUID (seen on some virtual adapters) falls back to a marker
// plus the enumeration index so different adapters never share history.
inline std::uint64_t GpuHistoryKey(std::uint32_t luidHigh, std::uint32_t luidLow,
                                   std::size_t adapterIndex) {
    if (luidHigh == 0 && luidLow == 0) {
        return 0x8000000000000000ULL | static_cast<std::uint64_t>(adapterIndex & 0x7FFFFFFFULL);
    }
    return (static_cast<std::uint64_t>(luidHigh) << 32) | static_cast<std::uint64_t>(luidLow);
}

struct HistoryReading {
    // Age relative to the newest stored sample. 0 is the newest sample; older
    // readings have larger ages. The UI maps age to the horizontal axis.
    double ageSeconds = 0.0;
    std::optional<double> value;
};

struct HistorySample {
    double timeSeconds = 0.0;
    bool cpuValid = false;
    double cpuPercent = 0.0;
    bool memoryValid = false;
    double memoryPercent = 0.0;
    bool networkValid = false;
    double receiveBytesPerSecond = 0.0;
    double transmitBytesPerSecond = 0.0;

    struct GpuValue {
        std::uint64_t key = 0;
        bool valid = false;
        double utilizationPercent = 0.0;
    };
    std::vector<GpuValue> gpus;
};

class SampleHistory {
public:
    // Retention is one second longer than the largest UI window so points on
    // the left edge of a 60-second graph are still available.
    static constexpr double kRetentionSeconds = 61.0;
    static constexpr std::size_t kTaskbarBuckets = 15;
    static constexpr double kTaskbarWindowSeconds = 30.0;
    static constexpr double kTaskbarBucketSeconds = 2.0;

    // Records a timestamped, immutable snapshot. The QPC timestamp held in the
    // snapshot is converted to seconds using the machine's QPC frequency.
    void Append(const Snapshot& snapshot);
    // Deterministic variant used by tests and the preview harness. Time must
    // be monotonically non-decreasing for meaningful results.
    void AppendAt(double timeSeconds, const Snapshot& snapshot);
    void Clear();
    bool Empty() const { return samples_.empty(); }
    std::size_t Size() const { return samples_.size(); }
    double LatestTimeSeconds() const { return samples_.empty() ? 0.0 : samples_.back().timeSeconds; }

    // Returns readings for the window ending at the newest stored timestamp.
    // Missing or invalid values are represented by nullopt rather than zero.
    // Entries are ordered oldest first (largest age first).
    std::vector<HistoryReading> Series(HistorySeries series, std::uint64_t gpuKey,
                                       double windowSeconds) const;

    // The taskbar waveform: 14 buckets of two seconds each (peak per bucket)
    // followed by the newest value. The array is always 15 elements; an empty
    // optional means a real gap and must break the line instead of drawing 0.
    std::array<std::optional<double>, kTaskbarBuckets> TaskbarWave(
        HistorySeries series, std::uint64_t gpuKey) const;

private:
    double NowSeconds() const { return samples_.empty() ? 0.0 : samples_.back().timeSeconds; }
    void Prune();

    std::deque<HistorySample> samples_;
    double qpcFrequency_ = 0.0;
};

}  // namespace wm
