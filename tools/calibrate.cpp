// wm_calibrate - repeatable calibration harness for WindowsMonitor.
//
// The harness drives the same wm::Sampler the tray application uses and
// records JSON Lines: one object per sample, "phase" events describing the
// controlled workload (with the expected value where one exists) and "meta"
// facts about the machine. The raw files can be inspected or re-analysed with
// tools/calibration/analyze.py.
//
// Commands:
//   record  capture raw sampler snapshots for N seconds
//   cpu     controlled CPU load: known busy time, duty cycles, per-core sweep
//   memory  controlled physical-memory allocation (VirtualAlloc + touch)
//   gpu     controlled D3D11 compute load and VRAM allocation
//
// The harness only generates load itself. It never changes the tray
// application's behaviour.

#include "core/sampler.h"

#include <windows.h>
#include <mmsystem.h>
#include <psapi.h>

#include <d3d11.h>
#include <dxgi.h>
#include <d3dcompiler.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <thread>
#include <vector>

namespace {

using u64 = std::uint64_t;

// ---------------------------------------------------------------------------
// Clock and text helpers
// ---------------------------------------------------------------------------

u64 QpcNow() {
    LARGE_INTEGER value{};
    QueryPerformanceCounter(&value);
    return static_cast<u64>(value.QuadPart);
}

u64 QpcFrequency() {
    static const u64 frequency = [] {
        LARGE_INTEGER value{};
        QueryPerformanceFrequency(&value);
        return value.QuadPart > 0 ? static_cast<u64>(value.QuadPart) : 1ULL;
    }();
    return frequency;
}

u64 SecondsToTicks(double seconds) {
    if (!(seconds > 0.0)) {
        return 0;
    }
    return static_cast<u64>(seconds * static_cast<double>(QpcFrequency()));
}

double TicksToSeconds(u64 ticks) {
    return static_cast<double>(ticks) / static_cast<double>(QpcFrequency());
}

std::string Utf8(const std::wstring& text) {
    if (text.empty()) {
        return {};
    }
    const int size = WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()),
                                         nullptr, 0, nullptr, nullptr);
    if (size <= 0) {
        return {};
    }
    std::string result(static_cast<std::size_t>(size), '\0');
    WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), result.data(),
                        size, nullptr, nullptr);
    return result;
}

std::string JsonString(const std::string& text) {
    std::string out;
    out.reserve(text.size() + 2);
    out.push_back('"');
    for (const unsigned char c : text) {
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (c < 0x20) {
                    char buffer[8];
                    std::snprintf(buffer, sizeof(buffer), "\\u%04x", static_cast<unsigned>(c));
                    out += buffer;
                } else {
                    out.push_back(static_cast<char>(c));
                }
        }
    }
    out.push_back('"');
    return out;
}

std::string JsonString(const std::wstring& text) {
    return JsonString(Utf8(text));
}

const char* JsonBool(bool value) {
    return value ? "true" : "false";
}

std::string JsonNumber(double value) {
    if (!std::isfinite(value)) {
        return "null";
    }
    char buffer[64];
    std::snprintf(buffer, sizeof(buffer), "%.9g", value);
    return buffer;
}

std::string RegistryString(HKEY root, const wchar_t* subkey, const wchar_t* valueName) {
    wchar_t buffer[512]{};
    DWORD size = sizeof(buffer);
    if (RegGetValueW(root, subkey, valueName, RRF_RT_REG_SZ, nullptr, buffer, &size) ==
        ERROR_SUCCESS) {
        return Utf8(buffer);
    }
    return {};
}

std::string CpuBrand() {
    return RegistryString(HKEY_LOCAL_MACHINE,
                          L"HARDWARE\\DESCRIPTION\\System\\CentralProcessor\\0",
                          L"ProcessorNameString");
}

// ---------------------------------------------------------------------------
// Command line
// ---------------------------------------------------------------------------

struct Options {
    std::string command;
    std::string out = "wm-calibration.jsonl";
    std::string phase = "record";
    double seconds = 0.0;
    double baseline = 0.0;
    double sweep = 0.0;
    double hold = 0.0;
    double periodSeconds = 0.1;
    bool details = true;
    bool network = true;
    bool skipSweep = false;
    // timeBeginPeriod(1) raises the system-wide timer frequency and adds
    // measurable interrupt overhead on busy CPUs, so the harness leaves the
    // system timer alone unless the caller explicitly asks for finer duty
    // cycle granularity (the expected value always comes from the measured
    // thread CPU time, not from the nominal duty).
    bool timerPeriod = false;
    std::vector<unsigned> memoryMiB{512, 1024, 2048};
    std::string adapter = "NVIDIA";
    unsigned vramMiB = 256;
};

void PrintUsage() {
    std::printf(
        "wm_calibrate - calibration harness for WindowsMonitor\n"
        "\n"
        "Usage:\n"
        "  wm_calibrate record  --out FILE [--seconds N] [--details 0|1] [--network 0|1]\n"
        "                       [--phase NAME]\n"
        "  wm_calibrate cpu     --out FILE [--seconds N] [--baseline N] [--sweep N]\n"
        "                       [--skip-sweep] [--timer-period]\n"
        "  wm_calibrate memory  --out FILE [--sizes 512,1024,2048] [--hold N]\n"
        "                       [--baseline N]\n"
        "  wm_calibrate gpu     --out FILE [--adapter SUBSTRING] [--seconds N]\n"
        "                       [--baseline N] [--vram-mib N]\n"
        "\n"
        "All durations are seconds. Output is JSON Lines with one record per\n"
        "sampler snapshot, plus phase metadata used by analyze.py.\n");
}

bool ParseOptions(int argc, char** argv, Options& options) {
    if (argc < 2) {
        return false;
    }
    options.command = argv[1];

    for (int i = 2; i < argc; ++i) {
        const std::string argument = argv[i];
        auto value = [&](const char* name) -> const char* {
            if (i + 1 >= argc) {
                std::fprintf(stderr, "wm_calibrate: %s needs a value\n", name);
                return nullptr;
            }
            return argv[++i];
        };

        if (argument == "--help" || argument == "-h") {
            options.command = "help";
            return true;
        } else if (argument == "--out") {
            const char* v = value("--out");
            if (v == nullptr) return false;
            options.out = v;
        } else if (argument == "--phase") {
            const char* v = value("--phase");
            if (v == nullptr) return false;
            options.phase = v;
        } else if (argument == "--seconds") {
            const char* v = value("--seconds");
            if (v == nullptr) return false;
            options.seconds = std::strtod(v, nullptr);
        } else if (argument == "--baseline") {
            const char* v = value("--baseline");
            if (v == nullptr) return false;
            options.baseline = std::strtod(v, nullptr);
        } else if (argument == "--sweep") {
            const char* v = value("--sweep");
            if (v == nullptr) return false;
            options.sweep = std::strtod(v, nullptr);
        } else if (argument == "--hold") {
            const char* v = value("--hold");
            if (v == nullptr) return false;
            options.hold = std::strtod(v, nullptr);
        } else if (argument == "--period") {
            const char* v = value("--period");
            if (v == nullptr) return false;
            options.periodSeconds = std::strtod(v, nullptr);
        } else if (argument == "--details") {
            const char* v = value("--details");
            if (v == nullptr) return false;
            options.details = std::strtol(v, nullptr, 10) != 0;
        } else if (argument == "--network") {
            const char* v = value("--network");
            if (v == nullptr) return false;
            options.network = std::strtol(v, nullptr, 10) != 0;
        } else if (argument == "--skip-sweep") {
            options.skipSweep = true;
        } else if (argument == "--timer-period") {
            options.timerPeriod = true;
        } else if (argument == "--sizes") {
            const char* v = value("--sizes");
            if (v == nullptr) return false;
            options.memoryMiB.clear();
            const char* cursor = v;
            while (*cursor != '\0') {
                char* end = nullptr;
                const unsigned long mib = std::strtoul(cursor, &end, 10);
                if (end == cursor) break;
                if (mib > 0 && mib < 65536) options.memoryMiB.push_back(static_cast<unsigned>(mib));
                cursor = *end == ',' ? end + 1 : end;
            }
        } else if (argument == "--adapter") {
            const char* v = value("--adapter");
            if (v == nullptr) return false;
            options.adapter = v;
        } else if (argument == "--vram-mib") {
            const char* v = value("--vram-mib");
            if (v == nullptr) return false;
            options.vramMiB = static_cast<unsigned>(std::strtoul(v, nullptr, 10));
        } else {
            std::fprintf(stderr, "wm_calibrate: unknown option %s (try --help)\n",
                         argument.c_str());
            return false;
        }
    }
    return true;
}

// ---------------------------------------------------------------------------
// Recorder: wraps the production Sampler and writes JSON Lines
// ---------------------------------------------------------------------------

class Recorder {
public:
    Recorder(std::string path, bool details, bool network)
        : path_(std::move(path)), details_(details), network_(network) {}

    ~Recorder() { Finish(); }

    Recorder(const Recorder&) = delete;
    Recorder& operator=(const Recorder&) = delete;

    bool Start() {
        file_ = std::fopen(path_.c_str(), "wb");
        if (file_ == nullptr) {
            std::fprintf(stderr, "wm_calibrate: cannot open %s for writing\n", path_.c_str());
            return false;
        }
        sampler_.SetDetailsActive(details_);
        sampler_.SetNetworkActive(network_);
        sampler_.Start();
        started_ = true;
        return true;
    }

    void Finish() {
        if (started_) {
            sampler_.Stop();
            started_ = false;
        }
        if (file_ != nullptr) {
            std::fclose(file_);
            file_ = nullptr;
        }
    }

    void SetPhase(const std::string& phase) { phase_ = phase; }

    void WriteLine(const std::string& line) {
        if (file_ == nullptr) {
            return;
        }
        std::fwrite(line.data(), 1, line.size(), file_);
        std::fputc('\n', file_);
        std::fflush(file_);
    }

    // Writes every snapshot whose sequence number has not been seen yet.
    // Poll frequently: the sampler publishes at 1 Hz.
    void Poll() {
        if (!started_ || file_ == nullptr) {
            return;
        }
        const wm::Snapshot snapshot = sampler_.Latest();
        if (snapshot.sequence == lastSequence_) {
            return;
        }
        lastSequence_ = snapshot.sequence;
        WriteSample(snapshot);
    }

    u64 SampleCount() const { return sampleCount_; }
    const std::string& Path() const { return path_; }

private:
    void WriteSample(const wm::Snapshot& s);

    wm::Sampler sampler_{nullptr, 0};
    std::string path_;
    bool details_ = true;
    bool network_ = true;
    std::FILE* file_ = nullptr;
    u64 lastSequence_ = 0;
    std::string phase_ = "record";
    u64 sampleCount_ = 0;
    bool started_ = false;
};

void Recorder::WriteSample(const wm::Snapshot& s) {
    ++sampleCount_;
    std::string line;
    line.reserve(4096);
    line += "{\"type\":\"sample\",\"seq\":";
    line += std::to_string(s.sequence);
    line += ",\"qpc\":";
    line += std::to_string(s.qpc);
    line += ",\"phase\":";
    line += JsonString(phase_);

    line += ",\"cpuValid\":";
    line += JsonBool(s.cpu.valid);
    line += ",\"cpu\":";
    line += JsonNumber(s.cpu.percent);

    line += ",\"memValid\":";
    line += JsonBool(s.memory.valid);
    line += ",\"memTotal\":";
    line += std::to_string(s.memory.totalBytes);
    line += ",\"memAvailable\":";
    line += std::to_string(s.memory.availableBytes);
    line += ",\"memUsed\":";
    line += std::to_string(s.memory.usedBytes);
    line += ",\"memCommitValid\":";
    line += JsonBool(s.memory.commitValid);
    line += ",\"memCommitTotal\":";
    line += std::to_string(s.memory.commitTotalBytes);
    line += ",\"memCommitLimit\":";
    line += std::to_string(s.memory.commitLimitBytes);

    line += ",\"selfValid\":";
    line += JsonBool(s.self.valid);
    line += ",\"selfCpu\":";
    line += JsonNumber(s.self.cpuPercent);
    line += ",\"selfWorkingSet\":";
    line += std::to_string(s.self.workingSetBytes);
    line += ",\"selfPrivate\":";
    line += std::to_string(s.self.privateBytes);
    line += ",\"gdiObjects\":";
    line += std::to_string(s.self.gdiObjects);
    line += ",\"userObjects\":";
    line += std::to_string(s.self.userObjects);

    line += ",\"cores\":[";
    for (std::size_t i = 0; i < s.cores.size(); ++i) {
        if (i != 0) line.push_back(',');
        line += JsonNumber(s.cores[i]);
    }
    line += "]";

    line += ",\"gpus\":[";
    for (std::size_t i = 0; i < s.gpus.size(); ++i) {
        const wm::GpuAdapterSample& gpu = s.gpus[i];
        if (i != 0) line.push_back(',');
        line += "{\"name\":";
        line += JsonString(gpu.name);
        line += ",\"driverVersion\":";
        line += JsonString(gpu.driverVersion);
        line += ",\"driverVersionShort\":";
        line += JsonString(gpu.shortDriverVersion);
        line += ",\"cudaVersion\":";
        line += JsonString(gpu.cudaVersion);
        line += ",\"luidHigh\":";
        line += std::to_string(gpu.luidHigh);
        line += ",\"luidLow\":";
        line += std::to_string(gpu.luidLow);
        line += ",\"utilValid\":";
        line += JsonBool(gpu.utilizationValid);
        line += ",\"util\":";
        line += JsonNumber(gpu.utilizationPercent);
        line += ",\"memoryValid\":";
        line += JsonBool(gpu.memoryValid);
        line += ",\"dedicated\":";
        line += std::to_string(gpu.dedicatedUsageBytes);
        line += ",\"shared\":";
        line += std::to_string(gpu.sharedUsageBytes);
        line += ",\"total\":";
        line += std::to_string(gpu.dedicatedVideoMemoryBytes);
        line += "}";
    }
    line += "]";

    line += ",\"networks\":[";
    for (std::size_t i = 0; i < s.networks.size(); ++i) {
        const wm::NetworkInterfaceSample& nic = s.networks[i];
        if (i != 0) line.push_back(',');
        line += "{\"luid\":";
        line += std::to_string(nic.luid);
        line += ",\"name\":";
        line += JsonString(nic.name);
        line += ",\"description\":";
        line += JsonString(nic.description);
        line += ",\"connected\":";
        line += JsonBool(nic.connected);
        line += ",\"hardware\":";
        line += JsonBool(nic.hardware);
        line += ",\"ratesValid\":";
        line += JsonBool(nic.ratesValid);
        line += ",\"rx\":";
        line += JsonNumber(nic.receiveBytesPerSecond);
        line += ",\"tx\":";
        line += JsonNumber(nic.transmitBytesPerSecond);
        line += ",\"ipv4\":[";
        for (std::size_t j = 0; j < nic.ipv4Addresses.size(); ++j) {
            if (j != 0) line.push_back(',');
            line += JsonString(nic.ipv4Addresses[j]);
        }
        line += "],\"ipv6\":[";
        for (std::size_t j = 0; j < nic.ipv6Addresses.size(); ++j) {
            if (j != 0) line.push_back(',');
            line += JsonString(nic.ipv6Addresses[j]);
        }
        line += "]}";
    }
    line += "]";

    line += ",\"networkSampled\":";
    line += JsonBool(s.networkSampled);
    line += ",\"detailsActive\":";
    line += JsonBool(s.detailsActive);
    line += ",\"detailsSampled\":";
    line += JsonBool(s.detailsSampled);
    line += "}";
    WriteLine(line);
}

std::string MakeMeta(const std::string& command, const Options& options) {
    MEMORYSTATUSEX memory{};
    memory.dwLength = sizeof(memory);
    GlobalMemoryStatusEx(&memory);

    FILETIME now{};
    GetSystemTimePreciseAsFileTime(&now);
    const u64 fileTime =
        (static_cast<u64>(now.dwHighDateTime) << 32) | static_cast<u64>(now.dwLowDateTime);
    const u64 unixMs = fileTime / 10000ULL - 11644473600000ULL;

    std::string out;
    out += "{\"type\":\"meta\"";
    out += ",\"tool\":\"wm_calibrate\"";
    out += ",\"command\":" + JsonString(command);
    out += ",\"qpcFrequency\":" + std::to_string(QpcFrequency());
    out += ",\"wallClockUnixMs\":" + std::to_string(unixMs);
    out += ",\"logicalProcessors\":" +
           std::to_string(GetActiveProcessorCount(ALL_PROCESSOR_GROUPS));
    out += ",\"processorGroups\":" + std::to_string(GetActiveProcessorGroupCount());
    out += ",\"cpuBrand\":" + JsonString(CpuBrand());
    out += ",\"windowsProduct\":" +
           JsonString(RegistryString(HKEY_LOCAL_MACHINE,
                                     L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion",
                                     L"ProductName"));
    out += ",\"windowsBuild\":" +
           JsonString(RegistryString(HKEY_LOCAL_MACHINE,
                                     L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion",
                                     L"CurrentBuild"));
    out += ",\"totalPhysicalBytes\":" + std::to_string(memory.ullTotalPhys);
    out += ",\"availablePhysicalBytes\":" + std::to_string(memory.ullAvailPhys);
    out += ",\"memoryLoadPercent\":" + std::to_string(memory.dwMemoryLoad);
    out += ",\"details\":" + std::string(JsonBool(options.details));
    out += ",\"network\":" + std::string(JsonBool(options.network));
    out += "}";
    return out;
}

std::string PhaseEvent(const char* kind, const std::string& name, u64 startQpc, u64 endQpc) {
    std::string out = "{\"type\":\"phase\",\"kind\":";
    out += JsonString(std::string(kind));
    out += ",\"name\":";
    out += JsonString(name);
    out += ",\"startQpc\":";
    out += std::to_string(startQpc);
    out += ",\"endQpc\":";
    out += std::to_string(endQpc);
    out += "}";
    return out;
}

// Runs the sampler without extra load for `seconds`, then writes an idle
// phase marker. The marker lets the analysis select exactly the samples whose
// interval lies inside this window.
void RunIdlePhase(Recorder& rec, const std::string& name, double seconds) {
    rec.SetPhase(name);
    const u64 start = QpcNow();
    const u64 end = start + SecondsToTicks(seconds);
    while (QpcNow() < end) {
        rec.Poll();
        Sleep(10);
    }
    const u64 finish = QpcNow();
    rec.WriteLine(PhaseEvent("idle", name, start, finish));
}

// ---------------------------------------------------------------------------
// CPU calibration
// ---------------------------------------------------------------------------

struct CpuLocation {
    WORD group = 0;
    BYTE index = 0;
};

std::vector<CpuLocation> EnumerateCpuLocations() {
    std::vector<CpuLocation> locations;
    const WORD groups = GetActiveProcessorGroupCount();
    for (WORD g = 0; g < groups; ++g) {
        const DWORD count = GetActiveProcessorCount(g);
        for (DWORD i = 0; i < count && i < 64; ++i) {
            locations.push_back(CpuLocation{g, static_cast<BYTE>(i)});
        }
    }
    return locations;
}

struct LoadContext {
    HANDLE startEvent = nullptr;
    std::atomic<int> readyCount{0};
    std::atomic<int> affinityFailures{0};
};

struct LoadWorker {
    std::thread thread;
    std::atomic<bool> stop{false};
    GROUP_AFFINITY affinity{};
    double duty = 1.0;
    double periodSeconds = 0.1;
    LoadContext* context = nullptr;
    double cpuStartSeconds = 0.0;
    double cpuEndSeconds = 0.0;
};

volatile std::uint64_t g_workerSink = 0;

double CurrentThreadCpuSeconds();

void LoadWorkerMain(LoadWorker* worker) {
    if (!SetThreadGroupAffinity(GetCurrentThread(), &worker->affinity, nullptr)) {
        worker->context->affinityFailures.fetch_add(1, std::memory_order_relaxed);
    }
    worker->cpuStartSeconds = CurrentThreadCpuSeconds();
    worker->context->readyCount.fetch_add(1, std::memory_order_release);
    WaitForSingleObject(worker->context->startEvent, INFINITE);

    const u64 frequency = QpcFrequency();
    std::uint64_t state = 0x9e3779b97f4a7c15ULL;
    auto churn = [&state]() {
        for (int i = 0; i < 64; ++i) {
            state = state * 6364136223846793005ULL + 1442695040888963407ULL;
        }
    };

    if (worker->duty >= 1.0) {
        while (!worker->stop.load(std::memory_order_relaxed)) {
            churn();
        }
    } else {
        const u64 periodTicks =
            static_cast<u64>(worker->periodSeconds * static_cast<double>(frequency));
        const u64 busyTicks =
            static_cast<u64>(static_cast<double>(periodTicks) * worker->duty);
        while (!worker->stop.load(std::memory_order_relaxed)) {
            const u64 started = QpcNow();
            while (QpcNow() - started < busyTicks) {
                churn();
                if (worker->stop.load(std::memory_order_relaxed)) {
                    break;
                }
            }
            const u64 elapsed = QpcNow() - started;
            if (elapsed < periodTicks) {
                const u64 remainingMs = (periodTicks - elapsed) * 1000ULL / frequency;
                if (remainingMs > 0) {
                    Sleep(static_cast<DWORD>(remainingMs));
                } else {
                    SwitchToThread();
                }
            }
        }
    }
    worker->cpuEndSeconds = CurrentThreadCpuSeconds();
    g_workerSink = state;
}

double CurrentThreadCpuSeconds() {
    FILETIME creation{};
    FILETIME exit{};
    FILETIME kernel{};
    FILETIME user{};
    if (!GetThreadTimes(GetCurrentThread(), &creation, &exit, &kernel, &user)) {
        return 0.0;
    }
    auto toU64 = [](const FILETIME& ft) -> u64 {
        return (static_cast<u64>(ft.dwHighDateTime) << 32) | static_cast<u64>(ft.dwLowDateTime);
    };
    return static_cast<double>(toU64(kernel) + toU64(user)) / 1.0e7;
}

struct CpuPhaseOutcome {
    bool ok = false;
    int workers = 0;
    int affinityFailures = 0;
    u64 startQpc = 0;
    u64 endQpc = 0;
    double wallSeconds = 0.0;
    double workerCpuSeconds = 0.0;
};

CpuPhaseOutcome RunCpuLoadPhase(Recorder& rec, const std::vector<CpuLocation>& locations,
                                const std::vector<int>& cores, double duty, double seconds,
                                double periodSeconds) {
    CpuPhaseOutcome outcome;

    LoadContext context;
    context.startEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (context.startEvent == nullptr) {
        return outcome;
    }

    std::vector<std::unique_ptr<LoadWorker>> workers;
    workers.reserve(cores.size());
    for (const int core : cores) {
        if (core < 0 || core >= static_cast<int>(locations.size())) {
            continue;
        }
        auto worker = std::make_unique<LoadWorker>();
        worker->affinity.Group = locations[static_cast<std::size_t>(core)].group;
        worker->affinity.Mask =
            static_cast<KAFFINITY>(1) << locations[static_cast<std::size_t>(core)].index;
        worker->duty = duty;
        worker->periodSeconds = periodSeconds;
        worker->context = &context;
        worker->thread = std::thread(LoadWorkerMain, worker.get());
        workers.push_back(std::move(worker));
    }
    if (workers.empty()) {
        CloseHandle(context.startEvent);
        return outcome;
    }

    while (context.readyCount.load(std::memory_order_acquire) <
           static_cast<int>(workers.size())) {
        rec.Poll();
        Sleep(1);
    }

    const u64 start = QpcNow();
    SetEvent(context.startEvent);
    const u64 plannedEnd = start + SecondsToTicks(seconds);
    for (;;) {
        rec.Poll();
        if (QpcNow() >= plannedEnd) {
            break;
        }
        Sleep(10);
    }
    const u64 finish = QpcNow();
    for (auto& worker : workers) {
        worker->stop.store(true, std::memory_order_relaxed);
    }

    for (auto& worker : workers) {
        worker->thread.join();
    }
    CloseHandle(context.startEvent);

    double cpuSeconds = 0.0;
    for (const auto& worker : workers) {
        cpuSeconds += std::max(0.0, worker->cpuEndSeconds - worker->cpuStartSeconds);
    }
    outcome.affinityFailures = context.affinityFailures.load(std::memory_order_relaxed);
    outcome.ok = outcome.affinityFailures == 0;
    outcome.workers = static_cast<int>(workers.size());
    outcome.startQpc = start;
    outcome.endQpc = finish;
    outcome.wallSeconds = TicksToSeconds(finish - start);
    outcome.workerCpuSeconds = cpuSeconds;
    return outcome;
}

int RunCpu(const Options& options) {
    const double baseline = options.baseline > 0.0 ? options.baseline : 8.0;
    const double seconds = options.seconds > 0.0 ? options.seconds : 10.0;
    const double sweep = options.sweep > 0.0 ? options.sweep : 3.0;
    const double period = options.periodSeconds > 0.0 ? options.periodSeconds : 0.1;

    const std::vector<CpuLocation> locations = EnumerateCpuLocations();
    const int nLogical = static_cast<int>(locations.size());
    if (nLogical <= 0) {
        std::fprintf(stderr, "wm_calibrate: could not enumerate logical processors\n");
        return 1;
    }

    Recorder rec(options.out, /*details=*/true, /*network=*/false);
    if (!rec.Start()) {
        return 1;
    }
    rec.WriteLine(MakeMeta("cpu", options));
    rec.WriteLine("{\"type\":\"cpuTopology\",\"logicalProcessors\":" +
                  std::to_string(nLogical) +
                  ",\"periodSeconds\":" + JsonNumber(period) + "}");

    RunIdlePhase(rec, "baseline-before", baseline);

    auto runLevel = [&](const std::string& name, const std::vector<int>& cores, double duty,
                        double duration) {
        rec.SetPhase(name);
        const CpuPhaseOutcome outcome =
            RunCpuLoadPhase(rec, locations, cores, duty, duration, period);
        const double wall = std::max(outcome.wallSeconds, 1.0e-9);
        const double expectedIncrement = outcome.workerCpuSeconds / wall / nLogical * 100.0;
        const double singleCorePercent = outcome.workerCpuSeconds / wall * 100.0;
        const double nominalIncrement =
            static_cast<double>(cores.size()) * duty / nLogical * 100.0;

        std::string event = "{\"type\":\"phase\",\"kind\":\"cpu\",\"name\":";
        event += JsonString(name);
        event += ",\"startQpc\":" + std::to_string(outcome.startQpc);
        event += ",\"endQpc\":" + std::to_string(outcome.endQpc);
        event += ",\"wallSeconds\":" + JsonNumber(outcome.wallSeconds);
        event += ",\"workerCpuSeconds\":" + JsonNumber(outcome.workerCpuSeconds);
        event += ",\"expectedIncrement\":" + JsonNumber(expectedIncrement);
        event += ",\"singleCorePercent\":" + JsonNumber(singleCorePercent);
        event += ",\"nominalIncrement\":" + JsonNumber(nominalIncrement);
        event += ",\"workers\":" + std::to_string(outcome.workers);
        event += ",\"duty\":" + JsonNumber(duty);
        event += ",\"periodSeconds\":" + JsonNumber(period);
        event += ",\"affinityFailures\":" + std::to_string(outcome.affinityFailures);
        event += ",\"cores\":[";
        for (std::size_t i = 0; i < cores.size(); ++i) {
            if (i != 0) event.push_back(',');
            event += std::to_string(cores[i]);
        }
        event += "]}";
        rec.WriteLine(event);

        std::printf("phase %-18s workers=%2d cpu=%8.3fs wall=%8.3fs expected=%8.3f%% (nominal %8.3f%%)\n",
                    name.c_str(), outcome.workers, outcome.workerCpuSeconds, outcome.wallSeconds,
                    expectedIncrement, nominalIncrement);
        std::fflush(stdout);
        return outcome;
    };

    runLevel("cpu-8x100", {0, 1, 2, 3, 4, 5, 6, 7}, 1.0, seconds);
    runLevel("cpu-8x50", {0, 1, 2, 3, 4, 5, 6, 7}, 0.5, seconds);
    runLevel("cpu-8x25", {0, 1, 2, 3, 4, 5, 6, 7}, 0.25, seconds);
    runLevel("cpu-1x100", {0}, 1.0, seconds);
    runLevel("cpu-1x50", {0}, 0.5, seconds);
    runLevel("cpu-1x25", {0}, 0.25, seconds);
    runLevel("cpu-1core-50", {0}, 0.5, std::min(seconds, 6.0));

    RunIdlePhase(rec, "baseline-after", baseline);

    if (!options.skipSweep) {
        for (int core = 0; core < nLogical; ++core) {
            const std::string name = "cpu-sweep-" + std::to_string(core);
            rec.SetPhase(name);
            const CpuPhaseOutcome outcome =
                RunCpuLoadPhase(rec, locations, {core}, 1.0, sweep, period);
            const double wall = std::max(outcome.wallSeconds, 1.0e-9);
            std::string event = "{\"type\":\"phase\",\"kind\":\"cpu\",\"name\":";
            event += JsonString(name);
            event += ",\"sweep\":true";
            event += ",\"core\":" + std::to_string(core);
            event += ",\"startQpc\":" + std::to_string(outcome.startQpc);
            event += ",\"endQpc\":" + std::to_string(outcome.endQpc);
            event += ",\"wallSeconds\":" + JsonNumber(outcome.wallSeconds);
            event += ",\"workerCpuSeconds\":" + JsonNumber(outcome.workerCpuSeconds);
            event += ",\"expectedCorePercent\":" +
                     JsonNumber(outcome.workerCpuSeconds / wall * 100.0);
            event += ",\"workers\":" + std::to_string(outcome.workers);
            event += ",\"affinityFailures\":" + std::to_string(outcome.affinityFailures);
            event += ",\"cores\":[" + std::to_string(core) + "]}";
            rec.WriteLine(event);
            std::printf("sweep core %2d/%d: thread cpu=%.3fs wall=%.3fs (%.1f%% of one core)\n",
                        core + 1, nLogical, outcome.workerCpuSeconds, outcome.wallSeconds,
                        outcome.workerCpuSeconds / wall * 100.0);
            std::fflush(stdout);
        }
    }

    rec.Finish();
    std::printf("wm_calibrate: wrote %llu samples to %s\n",
                static_cast<unsigned long long>(rec.SampleCount()), options.out.c_str());
    return 0;
}

// ---------------------------------------------------------------------------
// Memory calibration
// ---------------------------------------------------------------------------

int RunMemory(const Options& options) {
    const double baseline = options.baseline > 0.0 ? options.baseline : 6.0;
    const double hold = options.hold > 0.0 ? options.hold : 8.0;

    Recorder rec(options.out, /*details=*/false, /*network=*/false);
    if (!rec.Start()) {
        return 1;
    }
    rec.WriteLine(MakeMeta("memory", options));

    RunIdlePhase(rec, "baseline-before", baseline);

    for (const unsigned mib : options.memoryMiB) {
        const std::size_t bytes = static_cast<std::size_t>(mib) * 1024ULL * 1024ULL;
        void* block = VirtualAlloc(nullptr, bytes, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
        if (block == nullptr) {
            std::fprintf(stderr, "wm_calibrate: VirtualAlloc(%u MiB) failed (error %lu)\n", mib,
                         GetLastError());
            continue;
        }

        // Touch one byte in every 4 KiB page so the allocation becomes
        // resident in physical memory before the measurement window starts.
        const u64 touchStart = QpcNow();
        auto* pages = static_cast<volatile unsigned char*>(block);
        for (std::size_t offset = 0; offset < bytes; offset += 4096) {
            pages[offset] = static_cast<unsigned char>((offset >> 12) & 0xFF);
        }
        const u64 touchEnd = QpcNow();

        const std::string name = "mem-" + std::to_string(mib) + "MiB";
        rec.SetPhase(name);
        const u64 start = QpcNow();
        const u64 end = start + SecondsToTicks(hold);
        while (QpcNow() < end) {
            rec.Poll();
            Sleep(15);
        }
        const u64 finish = QpcNow();

        std::string event = "{\"type\":\"phase\",\"kind\":\"memory-alloc\",\"name\":";
        event += JsonString(name);
        event += ",\"startQpc\":" + std::to_string(start);
        event += ",\"endQpc\":" + std::to_string(finish);
        event += ",\"allocatedBytes\":" + std::to_string(bytes);
        event += ",\"touchedBytes\":" + std::to_string(bytes);
        event += ",\"touchSeconds\":" + JsonNumber(TicksToSeconds(touchEnd - touchStart));
        event += "}";
        rec.WriteLine(event);

        VirtualFree(block, 0, MEM_RELEASE);

        const std::string freedName = "mem-freed-" + std::to_string(mib) + "MiB";
        rec.SetPhase(freedName);
        const u64 freeStart = QpcNow();
        const u64 freeEnd = freeStart + SecondsToTicks(3.0);
        while (QpcNow() < freeEnd) {
            rec.Poll();
            Sleep(15);
        }
        const u64 freeFinish = QpcNow();
        std::string freedEvent = "{\"type\":\"phase\",\"kind\":\"memory-freed\",\"name\":";
        freedEvent += JsonString(freedName);
        freedEvent += ",\"startQpc\":" + std::to_string(freeStart);
        freedEvent += ",\"endQpc\":" + std::to_string(freeFinish);
        freedEvent += ",\"freedBytes\":" + std::to_string(bytes);
        freedEvent += "}";
        rec.WriteLine(freedEvent);

        std::printf("memory %u MiB: touched in %.3fs, held %.1fs\n", mib,
                    TicksToSeconds(touchEnd - touchStart), hold);
        std::fflush(stdout);
    }

    RunIdlePhase(rec, "baseline-after", baseline);
    rec.Finish();
    std::printf("wm_calibrate: wrote %llu samples to %s\n",
                static_cast<unsigned long long>(rec.SampleCount()), options.out.c_str());
    return 0;
}

// ---------------------------------------------------------------------------
// GPU calibration (D3D11 compute load + VRAM allocation)
// ---------------------------------------------------------------------------

std::wstring LowerAscii(std::wstring text) {
    for (wchar_t& c : text) {
        if (c >= L'A' && c <= L'Z') {
            c = static_cast<wchar_t>(c + (L'a' - L'A'));
        }
    }
    return text;
}

const char kGpuShaderSource[] = R"(
cbuffer Params : register(b0)
{
    uint g_iterations;
};
RWStructuredBuffer<uint> g_out : register(u0);

[numthreads(256, 1, 1)]
void CSMain(uint3 id : SV_DispatchThreadID)
{
    uint x = id.x * 747796405u + 2891336453u;
    for (uint i = 0; i < g_iterations; ++i)
    {
        x ^= x >> 16;
        x *= 0x7feb352du;
        x ^= x >> 15;
        x *= 0x846ca68bu;
        x ^= x >> 16;
    }
    g_out[id.x] = x;
}
)";

struct GpuDevice {
    ID3D11Device* device = nullptr;
    ID3D11DeviceContext* context = nullptr;
    ID3D11ComputeShader* shader = nullptr;
    ID3D11Buffer* output = nullptr;
    ID3D11UnorderedAccessView* uav = nullptr;
    ID3D11Buffer* params = nullptr;
    ID3D11Query* query = nullptr;
    std::wstring adapterName;
    UINT blocks = 512;
    UINT threadsPerBlock = 256;
    UINT iterations = 4096;

    void Release() {
        if (context != nullptr) {
            context->ClearState();
            context->Flush();
        }
        if (query != nullptr) query->Release();
        if (params != nullptr) params->Release();
        if (uav != nullptr) uav->Release();
        if (output != nullptr) output->Release();
        if (shader != nullptr) shader->Release();
        if (context != nullptr) context->Release();
        if (device != nullptr) device->Release();
        query = nullptr;
        params = nullptr;
        uav = nullptr;
        output = nullptr;
        shader = nullptr;
        context = nullptr;
        device = nullptr;
    }

    bool Init(const std::string& adapterSubstring, std::string& error) {
        IDXGIFactory1* factory = nullptr;
        HRESULT hr = CreateDXGIFactory1(__uuidof(IDXGIFactory1),
                                         reinterpret_cast<void**>(&factory));
        if (FAILED(hr) || factory == nullptr) {
            error = "CreateDXGIFactory1 failed";
            return false;
        }

        std::vector<IDXGIAdapter1*> adapters;
        for (UINT i = 0;; ++i) {
            IDXGIAdapter1* adapter = nullptr;
            hr = factory->EnumAdapters1(i, &adapter);
            if (hr == DXGI_ERROR_NOT_FOUND) break;
            if (FAILED(hr)) break;
            DXGI_ADAPTER_DESC1 desc{};
            adapter->GetDesc1(&desc);
            std::printf("adapter %u: %s | dedicated %llu MiB\n", i,
                        Utf8(desc.Description).c_str(),
                        static_cast<unsigned long long>(desc.DedicatedVideoMemory / (1024 * 1024)));
            adapters.push_back(adapter);
        }

        const std::wstring wanted = LowerAscii(
            std::wstring(adapterSubstring.begin(), adapterSubstring.end()));
        std::size_t chosen = adapters.size();
        for (std::size_t i = 0; i < adapters.size(); ++i) {
            DXGI_ADAPTER_DESC1 desc{};
            adapters[i]->GetDesc1(&desc);
            if (!wanted.empty() && LowerAscii(desc.Description).find(wanted) != std::wstring::npos) {
                chosen = i;
                break;
            }
        }
        if (chosen == adapters.size()) {
            // Fall back to the adapter with the largest dedicated memory.
            unsigned long long best = 0;
            for (std::size_t i = 0; i < adapters.size(); ++i) {
                DXGI_ADAPTER_DESC1 desc{};
                adapters[i]->GetDesc1(&desc);
                if (desc.DedicatedVideoMemory > best) {
                    best = desc.DedicatedVideoMemory;
                    chosen = i;
                }
            }
        }
        if (chosen == adapters.size()) {
            error = "no DXGI adapter found";
            for (IDXGIAdapter1* adapter : adapters) adapter->Release();
            factory->Release();
            return false;
        }

        DXGI_ADAPTER_DESC1 chosenDesc{};
        adapters[chosen]->GetDesc1(&chosenDesc);
        adapterName = chosenDesc.Description;
        hr = D3D11CreateDevice(adapters[chosen], D3D_DRIVER_TYPE_UNKNOWN, nullptr, 0, nullptr, 0,
                               D3D11_SDK_VERSION, &device, nullptr, &context);
        for (IDXGIAdapter1* adapter : adapters) adapter->Release();
        factory->Release();
        if (FAILED(hr) || device == nullptr || context == nullptr) {
            error = "D3D11CreateDevice failed (hr=" + std::to_string(static_cast<long>(hr)) + ")";
            return false;
        }

        ID3DBlob* blob = nullptr;
        ID3DBlob* errors = nullptr;
        hr = D3DCompile(kGpuShaderSource, sizeof(kGpuShaderSource) - 1, "wm_calibrate_cs",
                        nullptr, nullptr, "CSMain", "cs_5_0", 0, 0, &blob, &errors);
        if (FAILED(hr) || blob == nullptr) {
            if (errors != nullptr) {
                error.assign(static_cast<const char*>(errors->GetBufferPointer()),
                             errors->GetBufferSize());
                errors->Release();
            } else {
                error = "D3DCompile failed";
            }
            if (blob != nullptr) blob->Release();
            return false;
        }
        hr = device->CreateComputeShader(blob->GetBufferPointer(), blob->GetBufferSize(), nullptr,
                                         &shader);
        blob->Release();
        if (errors != nullptr) errors->Release();
        if (FAILED(hr)) {
            error = "CreateComputeShader failed";
            return false;
        }

        const UINT elements = blocks * threadsPerBlock;
        D3D11_BUFFER_DESC bufferDesc{};
        bufferDesc.ByteWidth = elements * sizeof(std::uint32_t);
        bufferDesc.Usage = D3D11_USAGE_DEFAULT;
        bufferDesc.BindFlags = D3D11_BIND_UNORDERED_ACCESS;
        bufferDesc.MiscFlags = D3D11_RESOURCE_MISC_BUFFER_STRUCTURED;
        bufferDesc.StructureByteStride = sizeof(std::uint32_t);
        hr = device->CreateBuffer(&bufferDesc, nullptr, &output);
        if (FAILED(hr)) {
            error = "CreateBuffer(output) failed";
            return false;
        }

        D3D11_UNORDERED_ACCESS_VIEW_DESC uavDesc{};
        uavDesc.Format = DXGI_FORMAT_UNKNOWN;
        uavDesc.ViewDimension = D3D11_UAV_DIMENSION_BUFFER;
        uavDesc.Buffer.FirstElement = 0;
        uavDesc.Buffer.NumElements = elements;
        uavDesc.Buffer.Flags = 0;
        hr = device->CreateUnorderedAccessView(output, &uavDesc, &uav);
        if (FAILED(hr)) {
            error = "CreateUnorderedAccessView failed";
            return false;
        }

        D3D11_BUFFER_DESC paramsDesc{};
        paramsDesc.ByteWidth = 16;
        paramsDesc.Usage = D3D11_USAGE_DEFAULT;
        paramsDesc.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
        hr = device->CreateBuffer(&paramsDesc, nullptr, &params);
        if (FAILED(hr)) {
            error = "CreateBuffer(params) failed";
            return false;
        }
        struct ParamsData {
            UINT iterations;
            UINT pad[3];
        } data{iterations, {0, 0, 0}};
        context->UpdateSubresource(params, 0, nullptr, &data, 0, 0);

        D3D11_QUERY_DESC queryDesc{};
        queryDesc.Query = D3D11_QUERY_EVENT;
        hr = device->CreateQuery(&queryDesc, &query);
        if (FAILED(hr)) {
            error = "CreateQuery failed";
            return false;
        }

        context->CSSetShader(shader, nullptr, 0);
        ID3D11Buffer* constantBuffers[] = {params};
        context->CSSetConstantBuffers(0, 1, constantBuffers);
        ID3D11UnorderedAccessView* views[] = {uav};
        context->CSSetUnorderedAccessViews(0, 1, views, nullptr);
        return true;
    }

    bool SubmitAndWait() {
        context->Dispatch(blocks, 1, 1);
        context->End(query);
        for (;;) {
            const HRESULT hr = context->GetData(query, nullptr, 0, 0);
            if (hr == S_OK) return true;
            if (FAILED(hr)) return false;
            Sleep(0);
        }
    }

    // Allocates a structured buffer of `mib` MiB and clears it so the
    // allocation is actually backed by GPU memory.
    bool AllocateVram(unsigned mib, ID3D11Buffer** outBuffer, ID3D11UnorderedAccessView** outView,
                       std::string& error) {
        D3D11_BUFFER_DESC desc{};
        desc.ByteWidth = mib * 1024u * 1024u;
        desc.Usage = D3D11_USAGE_DEFAULT;
        desc.BindFlags = D3D11_BIND_UNORDERED_ACCESS;
        desc.MiscFlags = D3D11_RESOURCE_MISC_BUFFER_STRUCTURED;
        desc.StructureByteStride = sizeof(std::uint32_t);
        HRESULT hr = device->CreateBuffer(&desc, nullptr, outBuffer);
        if (FAILED(hr)) {
            error = "CreateBuffer(vram) failed (hr=" + std::to_string(static_cast<long>(hr)) + ")";
            return false;
        }
        D3D11_UNORDERED_ACCESS_VIEW_DESC viewDesc{};
        viewDesc.Format = DXGI_FORMAT_UNKNOWN;
        viewDesc.ViewDimension = D3D11_UAV_DIMENSION_BUFFER;
        viewDesc.Buffer.FirstElement = 0;
        viewDesc.Buffer.NumElements = desc.ByteWidth / sizeof(std::uint32_t);
        hr = device->CreateUnorderedAccessView(*outBuffer, &viewDesc, outView);
        if (FAILED(hr)) {
            (*outBuffer)->Release();
            *outBuffer = nullptr;
            error = "CreateUnorderedAccessView(vram) failed";
            return false;
        }
        const UINT zeros[4] = {0, 0, 0, 0};
        context->ClearUnorderedAccessViewUint(*outView, zeros);
        context->Flush();
        return true;
    }
};

int RunGpu(const Options& options) {
    const double baseline = options.baseline > 0.0 ? options.baseline : 6.0;
    const double seconds = options.seconds > 0.0 ? options.seconds : 12.0;

    GpuDevice gpu;
    std::string error;
    if (!gpu.Init(options.adapter, error)) {
        std::fprintf(stderr, "wm_calibrate: GPU initialization failed: %s\n", error.c_str());
        return 1;
    }
    std::printf("using adapter: %s (blocks=%u threads=%u iterations=%u)\n",
                Utf8(gpu.adapterName).c_str(), gpu.blocks, gpu.threadsPerBlock, gpu.iterations);

    Recorder rec(options.out, /*details=*/true, /*network=*/false);
    if (!rec.Start()) {
        gpu.Release();
        return 1;
    }
    rec.WriteLine(MakeMeta("gpu", options));
    rec.WriteLine("{\"type\":\"gpuConfig\",\"adapter\":" + JsonString(gpu.adapterName) +
                  ",\"blocks\":" + std::to_string(gpu.blocks) +
                  ",\"threadsPerBlock\":" + std::to_string(gpu.threadsPerBlock) +
                  ",\"iterations\":" + std::to_string(gpu.iterations) + "}");

    RunIdlePhase(rec, "baseline-before", baseline);

    auto runLoad = [&](const std::string& name, double duty) {
        rec.SetPhase(name);
        const u64 start = QpcNow();
        const u64 end = start + SecondsToTicks(seconds);
        const u64 windowTicks = SecondsToTicks(0.5);
        u64 dispatches = 0;
        while (true) {
            const u64 now = QpcNow();
            if (now >= end) break;
            bool on = true;
            if (duty < 0.999) {
                on = (((now - start) / windowTicks) % 2) == 0;
            }
            if (on) {
                if (!gpu.SubmitAndWait()) {
                    std::fprintf(stderr, "wm_calibrate: Dispatch failed\n");
                    break;
                }
                ++dispatches;
            } else {
                Sleep(10);
            }
            rec.Poll();
        }
        const u64 finish = QpcNow();
        std::string event = "{\"type\":\"phase\",\"kind\":\"gpu-load\",\"name\":";
        event += JsonString(name);
        event += ",\"startQpc\":" + std::to_string(start);
        event += ",\"endQpc\":" + std::to_string(finish);
        event += ",\"duty\":" + JsonNumber(duty);
        event += ",\"dispatches\":" + std::to_string(dispatches);
        event += ",\"iterations\":" + std::to_string(gpu.iterations);
        event += ",\"blocks\":" + std::to_string(gpu.blocks);
        event += ",\"threadsPerBlock\":" + std::to_string(gpu.threadsPerBlock);
        event += "}";
        rec.WriteLine(event);
        std::printf("phase %-16s duty=%.2f dispatches=%llu\n", name.c_str(), duty,
                    static_cast<unsigned long long>(dispatches));
        std::fflush(stdout);
    };

    runLoad("gpu-load-100", 1.0);
    RunIdlePhase(rec, "gpu-idle-1", 4.0);
    runLoad("gpu-load-50", 0.5);
    RunIdlePhase(rec, "gpu-idle-2", 4.0);

    if (options.vramMiB > 0) {
        ID3D11Buffer* vram = nullptr;
        ID3D11UnorderedAccessView* vramView = nullptr;
        if (!gpu.AllocateVram(options.vramMiB, &vram, &vramView, error)) {
            std::fprintf(stderr, "wm_calibrate: VRAM allocation failed: %s\n", error.c_str());
        } else {
            const std::string name = "gpu-vram-" + std::to_string(options.vramMiB) + "MiB";
            rec.SetPhase(name);
            const u64 start = QpcNow();
            const u64 end = start + SecondsToTicks(6.0);
            while (QpcNow() < end) {
                rec.Poll();
                Sleep(15);
            }
            const u64 finish = QpcNow();
            std::string event = "{\"type\":\"phase\",\"kind\":\"gpu-vram\",\"name\":";
            event += JsonString(name);
            event += ",\"startQpc\":" + std::to_string(start);
            event += ",\"endQpc\":" + std::to_string(finish);
            event += ",\"bytes\":" + std::to_string(static_cast<u64>(options.vramMiB) * 1024ULL * 1024ULL);
            event += "}";
            rec.WriteLine(event);
            vramView->Release();
            vram->Release();
            RunIdlePhase(rec, "gpu-vram-released", 4.0);
        }
    }

    RunIdlePhase(rec, "baseline-after", baseline);

    rec.Finish();
    gpu.Release();
    std::printf("wm_calibrate: wrote %llu samples to %s\n",
                static_cast<unsigned long long>(rec.SampleCount()), options.out.c_str());
    return 0;
}

// ---------------------------------------------------------------------------
// record
// ---------------------------------------------------------------------------

int RunRecord(const Options& options) {
    const double seconds = options.seconds > 0.0 ? options.seconds : 30.0;

    Recorder rec(options.out, options.details, options.network);
    if (!rec.Start()) {
        return 1;
    }
    rec.WriteLine(MakeMeta("record", options));
    rec.SetPhase(options.phase);
    const u64 start = QpcNow();
    const u64 end = start + SecondsToTicks(seconds);
    while (QpcNow() < end) {
        rec.Poll();
        Sleep(20);
    }
    rec.Poll();
    const u64 finish = QpcNow();
    rec.WriteLine(PhaseEvent("record", options.phase, start, finish));
    rec.Finish();
    std::printf("wm_calibrate: wrote %llu samples to %s\n",
                static_cast<unsigned long long>(rec.SampleCount()), options.out.c_str());
    return 0;
}

}  // namespace

int main(int argc, char** argv) {
    SetConsoleOutputCP(CP_UTF8);

    Options options;
    if (!ParseOptions(argc, argv, options)) {
        PrintUsage();
        return 2;
    }
    if (options.command == "help") {
        PrintUsage();
        return 0;
    }

    if (options.timerPeriod) {
        timeBeginPeriod(1);
    }
    int result = 2;
    if (options.command == "record") {
        result = RunRecord(options);
    } else if (options.command == "cpu") {
        result = RunCpu(options);
    } else if (options.command == "memory") {
        result = RunMemory(options);
    } else if (options.command == "gpu") {
        result = RunGpu(options);
    } else {
        std::fprintf(stderr, "wm_calibrate: unknown command %s\n", options.command.c_str());
        PrintUsage();
    }
    if (options.timerPeriod) {
        timeEndPeriod(1);
    }
    return result;
}
