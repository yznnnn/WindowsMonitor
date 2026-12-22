#pragma once

#include "core/app_settings.h"
#include "core/history.h"
#include "core/metrics.h"

#include <windows.h>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace wm {

struct HardwareInfo;

enum class FlyoutPage {
    Main,
    Cpu,
    Memory,
    Gpu,
    Network,
    Self,
    Settings,
};

// Logical (DIP) hit rectangle with a command consumed by Flyout::HandleClick.
struct FlyoutHitTarget {
    float left = 0.0f;
    float top = 0.0f;
    float right = 0.0f;
    float bottom = 0.0f;
    int command = 0;
    int value = 0;
};

// In-flyout editor for an adapter's IPv4/IPv6 interface metric. The window
// keeps the text and error state so the renderer stays a pure projection of
// this snapshot-like input.
struct InterfaceMetricEditorState {
    bool active = false;
    std::uint64_t luid = 0;
    std::wstring adapterName;
    std::wstring input;
    std::wstring error;
    InterfaceMetric ipv4;
    InterfaceMetric ipv6;
};

class Flyout {
public:
    explicit Flyout(HINSTANCE instance, HWND owner = nullptr);
    ~Flyout();

    Flyout(const Flyout&) = delete;
    Flyout& operator=(const Flyout&) = delete;

    bool EnsureCreated();
    void Show(const Snapshot& snapshot, bool paused, const SampleHistory& history,
              const UiSettings& settings, const HardwareInfo* hardware, bool lightTheme,
              const RECT& anchor, bool anchorValid);
    void Hide();
    void Update(const Snapshot& snapshot, bool paused, const SampleHistory& history,
                const UiSettings& settings, const HardwareInfo* hardware, bool lightTheme);
    bool IsVisible() const;

private:
    static constexpr wchar_t kClassName[] = L"WindowsMonitor.Flyout";

    static LRESULT CALLBACK WindowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam);
    LRESULT HandleMessage(UINT message, WPARAM wParam, LPARAM lParam);

    void Paint(HDC dc);
    void UpdateRegion();
    void ApplyLayout(bool reposition);
    int ComputeLogicalHeight() const;
    void PositionForAnchor(const RECT& anchor, bool anchorValid);
    void ResetHover();
    void HandleMouseMove(int x, int y);
    void HandleMouseLeave();
    void HandleClick(int x, int y);
    int HitTestLogical(float lx, float ly) const;
    float NetworkMaxScroll() const;
    void ClampNetworkScroll();
    void ScrollNetwork(float delta);
    void Navigate(FlyoutPage page, int gpuIndex = -1);
    void GoBack();
    void PostAction(int action, int value = 0);
    void OpenInterfaceMetricEditor(std::size_t networkIndex);
    void CancelInterfaceMetricEditor();
    void SubmitInterfaceMetricEditor();
    void RestoreAutomaticInterfaceMetric();
    void SendInterfaceMetricRequest(std::optional<std::uint32_t> metric);
    double GapThresholdSeconds() const;

    HINSTANCE instance_ = nullptr;
    HWND owner_ = nullptr;
    HWND window_ = nullptr;
    UINT dpi_ = 96;
    Snapshot snapshot_{};
    const SampleHistory* history_ = nullptr;
    UiSettings settings_{};
    const HardwareInfo* hardware_ = nullptr;
    bool lightTheme_ = true;
    bool paused_ = false;
    FlyoutPage page_ = FlyoutPage::Main;
    std::vector<FlyoutPage> backStack_;
    int detailGpu_ = 0;
    // Keeps the two GPU rows from collapsing for the single baseline sample
    // after resume while the on-demand GPU collector warms up again.
    std::size_t gpuRowSlots_ = 1;
    RECT anchor_{};
    bool anchorValid_ = false;
    std::vector<FlyoutHitTarget> hitTargets_;
    int hoverCommand_ = 0;
    int hoverValue_ = 0;
    bool trackingMouse_ = false;
    float networkScroll_ = 0.0f;
    InterfaceMetricEditorState metricEditor_;
};

}  // namespace wm
