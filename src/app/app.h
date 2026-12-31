#pragma once

#include "core/app_settings.h"
#include "core/history.h"
#include "core/metrics.h"
#include "core/vnt_types.h"

#include <windows.h>

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace wm {

namespace ui {
struct NetworkMetricRequest;
struct VntProfileRequest;
}

namespace vnt {
class VntClient;
}

class Flyout;
struct AutostartCacheState;
class HardwareInventory;
class Sampler;
class TaskbarBar;
class TemperatureClient;
class TrayIcon;
struct HardwareInfo;

class App {
public:
    explicit App(HINSTANCE instance);
    ~App();

    App(const App&) = delete;
    App& operator=(const App&) = delete;

    int Run();

private:
    static constexpr wchar_t kHiddenClassName[] = L"WindowsMonitor.HiddenWindow";
    static constexpr UINT kTrayMessage = WM_APP + 1;
    static constexpr UINT kShowMessage = WM_APP + 3;
    static constexpr UINT kTaskbarBarClickMessage = WM_APP + 6;
    static constexpr UINT kAutostartQueryDoneMessage = WM_APP + 11;
    static constexpr UINT kAutostartOpDoneMessage = WM_APP + 12;
    static constexpr UINT kVntStateMessage = WM_APP + 15;
    static constexpr UINT kTrayIconId = 1;
    static constexpr UINT_PTR kHardwareReadyTimerId = 1;
    static constexpr UINT_PTR kTemperatureWatchdogTimerId = 2;

    static LRESULT CALLBACK HiddenWindowProc(HWND window, UINT message, WPARAM wParam,
                                             LPARAM lParam);
    LRESULT HandleMessage(UINT message, WPARAM wParam, LPARAM lParam);

    bool Initialize();
    void Cleanup();
    void OnSnapshot();
    void UpdateTray(bool forceIcon);
    void UpdateTrayIcon(bool force);
    void ShowFlyout(const RECT* anchorOverride = nullptr);
    void ShowContextMenu();
    void HandleMenuCommand(UINT command);
    void SetPaused(bool paused);
    void SetTaskbarBarEnabled(bool enabled);
    void UpdateBarsAndDetails();
    void SetTemperatureEnabled(bool enabled);
    void RestartTemperature(bool elevate);
    void RefreshTemperatureState();
    void RefreshThemeFromSystem(bool force);
    void HandleUiAction(int action, int value);
    LRESULT HandleNetworkMetricRequest(const ui::NetworkMetricRequest& request);
    void RefreshFlyout();
    void RefreshVntState();
    void HandleVntProfileRequest(ui::VntProfileRequest& request);
    void HandleVntConnect(int index, bool restart);
    void HandleVntDisconnect(int index);
    void HandleVntDelete(int index);
    std::wstring NextVntProfileId() const;
    void StartAutostartStatusQuery();
    void LaunchAutostartChange(bool target, std::uint64_t generation);
    void EnsureTemperatureWatchdog();
    void TickTemperatureWatchdog();
    void ResetTemperatureRetryState();
    const HardwareInfo* CurrentHardwareInfo() const;
    RECT GetTrayAnchor(bool& anchorValid) const;
    std::wstring MakeTooltip() const;

    HINSTANCE instance_ = nullptr;
    HWND window_ = nullptr;
    HANDLE mutex_ = nullptr;
    UINT taskbarCreatedMessage_ = 0;
    bool wtsRegistered_ = false;

    // Declared before the views so their borrowed pointers remain valid for
    // the entire lifetime of those views.
    std::unique_ptr<HardwareInventory> hardwareInfo_;
    std::unique_ptr<Sampler> sampler_;
    std::unique_ptr<TrayIcon> tray_;
    std::unique_ptr<Flyout> flyout_;
    std::unique_ptr<TaskbarBar> taskbarBar_;
    std::unique_ptr<TemperatureClient> temperature_;
    std::unique_ptr<vnt::VntClient> vntClient_;
    std::vector<VntProfile> vntProfiles_;
    VntSnapshot vntSnapshot_;

    ULONG_PTR gdiplusToken_ = 0;
    bool gdiplusStarted_ = false;

    Snapshot latest_{};
    SampleHistory history_;
    UiSettings uiSettings_{};
    bool lightPanelTheme_ = true;
    bool lightTaskbarTheme_ = true;
    bool trayIconInitialized_ = false;
    bool trayIconLight_ = true;
    bool hasSnapshot_ = false;
    bool paused_ = false;
    bool taskbarBarEnabled_ = true;
    bool temperatureEnabled_ = false;
    std::shared_ptr<AutostartCacheState> autostartState_;
    bool autostartKnown_ = false;
    bool autostartEnabled_ = false;
    std::uint64_t autostartOpGeneration_ = 0;

    int temperatureRetryAttempts_ = 0;
    int temperatureStableSeconds_ = 0;
    ULONGLONG temperatureNextRetryTickMs_ = 0;
    bool temperatureWatchdogActive_ = false;
    bool temperatureLastElevate_ = false;

    mutable std::shared_ptr<const HardwareInfo> hardwareSnapshot_;
};

}  // namespace wm
