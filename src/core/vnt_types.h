#pragma once

#include <string>
#include <vector>

namespace wm {

// ---------------------------------------------------------------------------
// VNT connection profiles and runtime status. These are plain data types shared
// by the model, the VNT client library, App and the flyout renderer.
// ---------------------------------------------------------------------------

enum class VntDeviceMode {
    Tun = 0,  // Virtual TUN adapter (default; requires the elevated process).
    No = 1,   // No adapter; relay / port-mapping only.
};

// Persisted user configuration for one virtual network. `id` doubles as the
// config file name inside vnt2_web's vnt_config directory.
struct VntProfile {
    std::wstring id;
    std::wstring name;
    std::vector<std::wstring> servers;
    std::wstring networkCode;
    std::wstring password;
    std::wstring deviceName;
    std::wstring ip;
    std::wstring mtu;
    VntDeviceMode mode = VntDeviceMode::Tun;
    bool autoConnect = false;
};

enum class VntPhase {
    Stopped,   // Not running (never started or stopped by the user).
    Starting,  // Start requested; waiting for vnt2_web to reach running or fail.
    Online,    // Running with at least one connected server.
    Offline,   // Running but not connected to any server yet.
    Error,     // Start failed or the VNT service exited unexpectedly.
};

// Runtime status of one profile as published by VntClient.
struct VntProfileStatus {
    VntPhase phase = VntPhase::Stopped;
    std::wstring detail;
    std::wstring virtualIp;
    int rttMs = -1;
    int onlineClients = 0;
    int directClients = 0;
    bool encrypted = false;
    // True when the saved profile differs from the configuration the running
    // instance was started with; a restart is required to apply it.
    bool configChanged = false;
};

// Raw snapshot published by VntClient (statuses keyed by profile id).
struct VntInstanceStatus {
    std::wstring id;
    VntProfileStatus status;
};

struct VntClientSnapshot {
    bool serviceRunning = false;
    bool serviceStarting = false;
    std::wstring serviceError;
    std::vector<VntInstanceStatus> instances;
};

// Render-ready snapshot held by App: saved profiles merged with runtime status.
struct VntEntry {
    VntProfile profile;
    VntProfileStatus status;
};

struct VntSnapshot {
    bool serviceRunning = false;
    bool serviceStarting = false;
    std::wstring serviceError;
    std::vector<VntEntry> entries;
};

}  // namespace wm
