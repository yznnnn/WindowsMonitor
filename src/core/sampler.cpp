#include "core/sampler.h"

#include <psapi.h>

#include <algorithm>
#include <chrono>
#include <cstring>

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
}

Sampler::~Sampler() {
    Stop();
    if (stopEvent_ != nullptr) {
        CloseHandle(stopEvent_);
        stopEvent_ = nullptr;
    }
}

void Sampler::Start() {
    if (thread_.joinable()) {
        return;
    }
    stopRequested_.store(false, std::memory_order_release);
    thread_ = std::thread(&Sampler::Run, this);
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
    userPaused_.store(paused, std::memory_order_release);
}

void Sampler::SetSessionSuspended(bool suspended) {
    sessionSuspended_.store(suspended, std::memory_order_release);
}

bool Sampler::IsActive() const {
    return !userPaused_.load(std::memory_order_acquire) &&
           !sessionSuspended_.load(std::memory_order_acquire) &&
           !stopRequested_.load(std::memory_order_acquire);
}

Snapshot Sampler::Latest() const {
    return buffer_.Read();
}

void Sampler::Run() {
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
    HANDLE timer = CreateWaitableTimerExW(nullptr, nullptr, 0, TIMER_ALL_ACCESS);
    State state;
    bool needReset = true;

    while (!stopRequested_.load(std::memory_order_acquire)) {
        if (!IsActive()) {
            needReset = true;
            if (stopEvent_ != nullptr) {
                WaitForSingleObject(stopEvent_, 250);
            } else {
                Sleep(250);
            }
            continue;
        }

        const Snapshot snapshot = TakeSample(state, needReset);
        needReset = false;
        buffer_.Write(snapshot);
        if (notifyWindow_ != nullptr) {
            PostMessageW(notifyWindow_, snapshotMessage_, 0, 0);
        }

        if (timer == nullptr) {
            Sleep(1000);
            continue;
        }

        LARGE_INTEGER due{};
        due.QuadPart = -10000000LL;  // 1 second, relative
        SetWaitableTimerEx(timer, &due, 1000, nullptr, nullptr, nullptr, 50);

        HANDLE handles[2] = {timer, stopEvent_};
        const DWORD count = stopEvent_ != nullptr ? 2 : 1;
        const DWORD result = WaitForMultipleObjects(count, handles, FALSE, INFINITE);
        if (result == WAIT_OBJECT_0 + 1 || stopRequested_.load(std::memory_order_acquire)) {
            break;
        }
    }

    if (timer != nullptr) {
        CloseHandle(timer);
    }
}

Snapshot Sampler::TakeSample(State& state, bool resetBaselines) {
    Snapshot snapshot;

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

    return snapshot;
}

}  // namespace wm
