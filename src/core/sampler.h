#pragma once

#include "core/details.h"
#include "core/metrics.h"
#include "core/latest_value.h"
#include "core/network.h"

#include <windows.h>

#include <atomic>
#include <cstdint>
#include <thread>

namespace wm {

class Sampler {
public:
    static constexpr UINT kSnapshotMessage = WM_APP + 2;

    Sampler(HWND notifyWindow, UINT snapshotMessage = kSnapshotMessage);
    ~Sampler();

    Sampler(const Sampler&) = delete;
    Sampler& operator=(const Sampler&) = delete;

    void Start();
    void Stop();

    void SetUserPaused(bool paused);
    void SetSessionSuspended(bool suspended);
    void SetDetailsActive(bool active);
    void SetNetworkActive(bool active);

    Snapshot Latest() const;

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
    std::atomic_bool networkActive_{false};
    DetailsCollector details_;
    NetworkCollector network_;
    mutable LatestValue<Snapshot> buffer_;
};

}  // namespace wm
