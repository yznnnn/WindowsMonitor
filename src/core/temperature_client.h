#pragma once

#include "core/metrics.h"

#include <windows.h>

#include <atomic>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace wm {

struct TemperatureState {
    bool connected = false;
    bool elevated = false;
    std::wstring status;
    std::vector<TemperatureReading> readings;
};

// Optional client for WindowsMonitor.SensorHost.exe. The main executable runs
// elevated (requireAdministrator); the helper lives in a separate process to
// isolate the LibreHardwareMonitor / .NET driver surface from the UI process.
// In non-elevated contexts (such as wm_temp_probe) elevate=true starts the
// helper through UAC via ShellExecuteEx.
class TemperatureClient {
public:
    TemperatureClient() = default;
    ~TemperatureClient();

    TemperatureClient(const TemperatureClient&) = delete;
    TemperatureClient& operator=(const TemperatureClient&) = delete;

    // Starts the helper. elevate=true requests UAC through ShellExecuteEx.
    // Returns false only if the helper could not be launched.
    bool Start(bool elevate);
    void Stop();
    bool IsRunning() const;
    TemperatureState Latest() const;

private:
    void ReaderLoop();
    void ProcessLine(const std::string& line);

    HANDLE pipe_ = nullptr;
    HANDLE stopEvent_ = nullptr;
    HANDLE job_ = nullptr;
    DWORD childPid_ = 0;
    std::thread thread_;
    std::atomic_bool running_{false};
    std::atomic_bool stopRequested_{false};
    mutable std::mutex stateMutex_;
    TemperatureState state_;
    std::vector<TemperatureReading> pending_;
};

}  // namespace wm
