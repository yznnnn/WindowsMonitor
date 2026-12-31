#pragma once

#include "core/details.h"
#include "core/metrics.h"
#include "core/latest_value.h"
#include "core/network.h"

#include <windows.h>

#include <atomic>
#include <cstdint>
#include <deque>
#include <mutex>
#include <thread>
#include <vector>

namespace wm {

class Sampler {
public:
    static constexpr UINT kSnapshotMessage = WM_APP + 2;

    Sampler(HWND notifyWindow, UINT snapshotMessage = kSnapshotMessage);
    ~Sampler();

    Sampler(const Sampler&) = delete;
    Sampler& operator=(const Sampler&) = delete;

    bool Start();
    void Stop();

    void SetUserPaused(bool paused);
    void SetSessionSuspended(bool suspended);
    void SetDetailsActive(bool active);
    void SetPerCoreActive(bool active);
    void SetNetworkActive(bool active);
    void SetNetworkMetadataActive(bool active);
    // Drops cached interface metric/address metadata on the sampler thread.
    void InvalidateNetworkCache();
    // Wait between samples. The change is applied immediately by restarting
    // the waitable timer; the timestamped history still measures real elapsed
    // time rather than counting samples.
    void SetIntervalMs(int intervalMs);
    int IntervalMs() const;

    Snapshot Latest() const;
    // Returns every snapshot produced since the previous call, oldest first.
    // The UI consumes this queue on each snapshot notification so a slow
    // message-pump turn cannot silently drop samples from the history graphs.
    std::vector<Snapshot> TakePending();

private:
    struct State {
        bool hasCpuBaseline = false;
        CpuTimes previousCpu;
        bool hasSelfBaseline = false;
        std::uint64_t previousSelfKernel = 0;
        std::uint64_t previousSelfUser = 0;
        std::uint64_t previousQpc = 0;
        bool detailsSampled = false;
        std::uint64_t sequence = 0;
    };

    void Run();
    Snapshot TakeSample(State& state, bool resetBaselines);
    bool IsActive() const;

    HWND notifyWindow_ = nullptr;
    UINT snapshotMessage_ = kSnapshotMessage;
    HANDLE stopEvent_ = nullptr;
    HANDLE wakeEvent_ = nullptr;
    std::thread thread_;
    std::atomic_bool stopRequested_{false};
    std::atomic_bool userPaused_{false};
    std::atomic_bool sessionSuspended_{false};
    std::atomic_bool detailsActive_{false};
    std::atomic_bool perCoreActive_{false};
    std::atomic_bool networkActive_{false};
    std::atomic_bool networkMetadataActive_{false};
    std::atomic_bool networkCacheDirty_{false};
    std::atomic<int> intervalMs_{1000};
    DetailsCollector details_;
    NetworkCollector network_;
    mutable LatestValue<Snapshot> buffer_;
    mutable std::mutex pendingMutex_;
    std::deque<Snapshot> pending_;
};

}  // namespace wm
