#include "core/sampler.h"

#include <psapi.h>

#include <algorithm>
#include <chrono>
#include <cstring>
#include <system_error>

namespace wm {
namespace {

std::uint64_t FileTimeToUint64(const FILETIME& ft) {
    return (static_cast<std::uint64_t>(ft.dwHighDateTime) << 32) | ft.dwLowDateTime;
}

std::uint64_t QueryQpc() {
    LARGE_INTEGER value{};
    QueryPerformanceCounter(&value);
    return static_cast<std::uint64_t>(value.QuadPart);
}

double QpcFrequency() {
    LARGE_INTEGER value{};
    QueryPerformanceFrequency(&value);
    return value.QuadPart > 0 ? static_cast<double>(value.QuadPart) : 1.0;
}

}  // namespace

Sampler::Sampler(HWND notifyWindow, UINT snapshotMessage)
    : notifyWindow_(notifyWindow), snapshotMessage_(snapshotMessage) {
    stopEvent_ = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    wakeEvent_ = CreateEventW(nullptr, FALSE, FALSE, nullptr);
}

Sampler::~Sampler() {
    Stop();
    if (stopEvent_ != nullptr) {
        CloseHandle(stopEvent_);
        stopEvent_ = nullptr;
    }
    if (wakeEvent_ != nullptr) {
        CloseHandle(wakeEvent_);
        wakeEvent_ = nullptr;
    }
}

bool Sampler::Start() {
    if (thread_.joinable()) {
        return true;
    }
    stopRequested_.store(false, std::memory_order_release);
    try {
        thread_ = std::thread(&Sampler::Run, this);
    } catch (const std::system_error&) {
        return false;
    }
    return true;
}

void Sampler::Stop() {
    stopRequested_.store(true, std::memory_order_release);
    if (stopEvent_ != nullptr) {
        SetEvent(stopEvent_);
    }
    if (thread_.joinable()) {
        thread_.join();
    }
}

void Sampler::SetUserPaused(bool paused) {
    const bool previous = userPaused_.exchange(paused, std::memory_order_acq_rel);
    if (previous != paused && wakeEvent_ != nullptr) {
        SetEvent(wakeEvent_);
    }
}

void Sampler::SetSessionSuspended(bool suspended) {
    const bool previous = sessionSuspended_.exchange(suspended, std::memory_order_acq_rel);
    if (previous != suspended && wakeEvent_ != nullptr) {
        SetEvent(wakeEvent_);
    }
}

void Sampler::SetDetailsActive(bool active) {
    const bool previous = detailsActive_.exchange(active, std::memory_order_acq_rel);
    if (previous != active && wakeEvent_ != nullptr) {
        SetEvent(wakeEvent_);
    }
}

void Sampler::SetPerCoreActive(bool active) {
    const bool previous = perCoreActive_.exchange(active, std::memory_order_acq_rel);
    if (previous != active && wakeEvent_ != nullptr) {
        SetEvent(wakeEvent_);
    }
}

void Sampler::SetNetworkActive(bool active) {
    const bool previous = networkActive_.exchange(active, std::memory_order_acq_rel);
    if (previous != active && wakeEvent_ != nullptr) {
        SetEvent(wakeEvent_);
    }
}

void Sampler::SetNetworkMetadataActive(bool active) {
    const bool previous = networkMetadataActive_.exchange(active, std::memory_order_acq_rel);
    if (previous != active && wakeEvent_ != nullptr) {
        SetEvent(wakeEvent_);
    }
}

void Sampler::InvalidateNetworkCache() {
    networkCacheDirty_.store(true, std::memory_order_release);
    if (wakeEvent_ != nullptr) {
        SetEvent(wakeEvent_);
    }
}

void Sampler::SetIntervalMs(int intervalMs) {
    const int clamped = std::clamp(intervalMs, 250, 60000);
    const int previous = intervalMs_.exchange(clamped, std::memory_order_acq_rel);
    if (previous != clamped && wakeEvent_ != nullptr) {
        SetEvent(wakeEvent_);
    }
}

int Sampler::IntervalMs() const {
    return intervalMs_.load(std::memory_order_acquire);
}

bool Sampler::IsActive() const {
    return !userPaused_.load(std::memory_order_acquire) &&
           !sessionSuspended_.load(std::memory_order_acquire) &&
           !stopRequested_.load(std::memory_order_acquire);
}

Snapshot Sampler::Latest() const {
    return buffer_.Read();
}

std::vector<Snapshot> Sampler::TakePending() {
    std::lock_guard<std::mutex> lock(pendingMutex_);
    std::vector<Snapshot> result;
    result.reserve(pending_.size());
    for (const Snapshot& snapshot : pending_) {
        result.push_back(snapshot);
    }
    pending_.clear();
    return result;
}

void Sampler::Run() {
    HANDLE timer = nullptr;
    try {
        SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
        timer = CreateWaitableTimerExW(nullptr, nullptr, 0, TIMER_ALL_ACCESS);
        State state;
        bool needReset = true;
        bool inactiveCleaned = false;

        while (!stopRequested_.load(std::memory_order_acquire)) {
            if (!IsActive()) {
                needReset = true;
                state.detailsSampled = false;
                if (!inactiveCleaned) {
                    try {
                        details_.Sample(false);
                        network_.Sample(false);
                    } catch (...) {
                    }
                    inactiveCleaned = true;
                }
                // Sleep without polling until Stop or any state-changing wake
                // event (resume, session unlock, interval/details change).
                if (stopEvent_ != nullptr && wakeEvent_ != nullptr) {
                    HANDLE inactiveWaits[2] = {stopEvent_, wakeEvent_};
                    const DWORD wait =
                        WaitForMultipleObjects(2, inactiveWaits, FALSE, INFINITE);
                    if (wait == WAIT_OBJECT_0) {
                        break;
                    }
                } else if (stopEvent_ != nullptr) {
                    if (WaitForSingleObject(stopEvent_, INFINITE) == WAIT_OBJECT_0) {
                        break;
                    }
                } else {
                    WaitForSingleObject(wakeEvent_, INFINITE);
                }
                continue;
            }
            inactiveCleaned = false;

            const int intervalMs =
                std::clamp(intervalMs_.load(std::memory_order_acquire), 250, 60000);
            try {
                Snapshot snapshot = TakeSample(state, needReset);
                needReset = false;
                buffer_.Write(snapshot);
                {
                    // Bounded backlog: a UI that never pumps cannot grow memory
                    // without limit. Normal operation keeps at most a handful.
                    constexpr std::size_t kMaxPending = 600;
                    std::lock_guard<std::mutex> lock(pendingMutex_);
                    if (pending_.size() >= kMaxPending) {
                        pending_.pop_front();
                    }
                    pending_.push_back(snapshot);
                }
                if (notifyWindow_ != nullptr) {
                    PostMessageW(notifyWindow_, snapshotMessage_, 0, 0);
                }
            } catch (...) {
                // A single failing sample (allocation failure, PDH/driver
                // exception) must never terminate the process or spike the
                // next delta. Keep previous snapshot and re-baseline.
                needReset = true;
                state.detailsSampled = false;
            }

            if (timer == nullptr) {
                Sleep(static_cast<DWORD>(intervalMs));
                continue;
            }

            LARGE_INTEGER due{};
            due.QuadPart = -static_cast<LONGLONG>(intervalMs) * 10000LL;  // relative
            SetWaitableTimerEx(timer, &due, intervalMs, nullptr, nullptr, nullptr, 50);

            HANDLE waitHandles[3];
            DWORD waitCount = 0;
            waitHandles[waitCount++] = timer;
            if (stopEvent_ != nullptr) {
                waitHandles[waitCount++] = stopEvent_;
            }
            if (wakeEvent_ != nullptr) {
                waitHandles[waitCount++] = wakeEvent_;
            }
            const DWORD result = WaitForMultipleObjects(waitCount, waitHandles, FALSE, INFINITE);
            if (result >= WAIT_OBJECT_0 && result < WAIT_OBJECT_0 + waitCount) {
                const HANDLE signaled = waitHandles[result - WAIT_OBJECT_0];
                if (signaled == stopEvent_ || stopRequested_.load(std::memory_order_acquire)) {
                    break;
                }
            } else if (result == WAIT_FAILED) {
                Sleep(static_cast<DWORD>(intervalMs));
            }
        }

        if (timer != nullptr) {
            CloseHandle(timer);
        }
        // Close the PDH query and uninitialize COM on the thread that opened it.
        try {
            details_.Sample(false);
            network_.Sample(false);
        } catch (...) {
        }
    } catch (...) {
        if (timer != nullptr) {
            CloseHandle(timer);
        }
        try {
            details_.Sample(false);
            network_.Sample(false);
        } catch (...) {
        }
    }
}

Snapshot Sampler::TakeSample(State& state, bool resetBaselines) {
    Snapshot snapshot;
    snapshot.sequence = ++state.sequence;

    if (resetBaselines) {
        state.hasCpuBaseline = false;
        state.hasSelfBaseline = false;
    }

    // CPU total: cumulative times, so two samples are required.
    FILETIME idle{};
    FILETIME kernel{};
    FILETIME user{};
    if (GetSystemTimes(&idle, &kernel, &user)) {
        const CpuTimes current{FileTimeToUint64(idle), FileTimeToUint64(kernel),
                               FileTimeToUint64(user)};
        if (state.hasCpuBaseline) {
            double usage = 0.0;
            if (ComputeCpuUsage(state.previousCpu, current, usage)) {
                snapshot.cpu.valid = true;
                snapshot.cpu.percent = usage;
            }
        }
        state.previousCpu = current;
        state.hasCpuBaseline = true;
    }

    MEMORYSTATUSEX memory{};
    memory.dwLength = sizeof(memory);
    if (GlobalMemoryStatusEx(&memory)) {
        snapshot.memory.valid = true;
        snapshot.memory.totalBytes = memory.ullTotalPhys;
        snapshot.memory.availableBytes = memory.ullAvailPhys;
        snapshot.memory.usedBytes =
            memory.ullTotalPhys > memory.ullAvailPhys ? memory.ullTotalPhys - memory.ullAvailPhys : 0;
    }

    PERFORMANCE_INFORMATION performance{};
    performance.cb = sizeof(performance);
    if (GetPerformanceInfo(&performance, sizeof(performance))) {
        snapshot.memory.commitValid = true;
        snapshot.memory.commitTotalBytes =
            static_cast<std::uint64_t>(performance.CommitTotal) * performance.PageSize;
        snapshot.memory.commitLimitBytes =
            static_cast<std::uint64_t>(performance.CommitLimit) * performance.PageSize;
    }

    // Self-monitoring: process CPU time delta and memory footprint.
    FILETIME creation{};
    FILETIME exit{};
    FILETIME selfKernel{};
    FILETIME selfUser{};
    const std::uint64_t qpc = QueryQpc();
    snapshot.qpc = qpc;
    if (GetProcessTimes(GetCurrentProcess(), &creation, &exit, &selfKernel, &selfUser)) {
        const std::uint64_t kernelTicks = FileTimeToUint64(selfKernel);
        const std::uint64_t userTicks = FileTimeToUint64(selfUser);
        if (state.hasSelfBaseline && qpc > state.previousQpc) {
            const std::uint64_t cpuDelta =
                (kernelTicks - state.previousSelfKernel) + (userTicks - state.previousSelfUser);
            const double elapsedSeconds =
                static_cast<double>(qpc - state.previousQpc) / QpcFrequency();
            if (elapsedSeconds > 0.0) {
                snapshot.self.valid = true;
                snapshot.self.cpuPercent =
                    static_cast<double>(cpuDelta) / 1.0e7 / elapsedSeconds * 100.0;
            }
        }
        state.previousSelfKernel = kernelTicks;
        state.previousSelfUser = userTicks;
        state.previousQpc = qpc;
        state.hasSelfBaseline = true;
    }

    PROCESS_MEMORY_COUNTERS_EX processMemory{};
    processMemory.cb = sizeof(processMemory);
    if (GetProcessMemoryInfo(GetCurrentProcess(),
                             reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&processMemory),
                             sizeof(processMemory))) {
        snapshot.self.workingSetBytes = processMemory.WorkingSetSize;
        snapshot.self.privateBytes = processMemory.PrivateUsage;
    }
    snapshot.self.gdiObjects = GetGuiResources(GetCurrentProcess(), GR_GDIOBJECTS);
    snapshot.self.userObjects = GetGuiResources(GetCurrentProcess(), GR_USEROBJECTS);

    const bool detailsActive = detailsActive_.load(std::memory_order_acquire);
    snapshot.detailsActive = detailsActive;
    if (detailsActive) {
        const bool perCore = perCoreActive_.load(std::memory_order_acquire);
        DetailsSample details = details_.Sample(true, perCore);
        if (details.sampled) {
            if (perCore) {
                snapshot.cores = std::move(details.cores);
            }
            snapshot.gpus = std::move(details.gpus);
            state.detailsSampled = true;
        }
        snapshot.detailsSampled = state.detailsSampled;
    } else {
        details_.Sample(false);
        state.detailsSampled = false;
        snapshot.detailsSampled = false;
    }

    if (networkActive_.load(std::memory_order_acquire)) {
        if (networkCacheDirty_.exchange(false, std::memory_order_acq_rel)) {
            network_.InvalidateMetadataCache();
        }
        NetworkSample network =
            network_.Sample(true, networkMetadataActive_.load(std::memory_order_acquire));
        snapshot.networks = std::move(network.interfaces);
        snapshot.networkSampled = network.sampled;
    } else {
        network_.Sample(false);
        snapshot.networkSampled = false;
    }

    return snapshot;
}

}  // namespace wm
