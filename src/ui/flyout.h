#pragma once

#include "core/app_settings.h"
#include "core/history.h"
#include "core/metrics.h"
#include "core/vnt_types.h"

#include <windows.h>

#include <array>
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
    Vnt,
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

// Text fields of the VNT profile editor in display order.
enum class VntEditField : int {
    Name = 0,
    Servers,
    NetworkCode,
    Password,
    DeviceName,
    Ip,
    Mtu,
    Count,
};

constexpr int kVntEditorFieldCount = static_cast<int>(VntEditField::Count);

// In-flyout VNT profile editor (new / edit). Like the metric editor the window
// owns the transient text state; App validates and persists on submit.
struct VntProfileEditorState {
    bool active = false;
    bool isNew = true;
    std::wstring id;
    VntDeviceMode mode = VntDeviceMode::Tun;
    bool autoConnect = false;
    std::array<std::wstring, static_cast<std::size_t>(kVntEditorFieldCount)> fields;
    int focus = 0;
    std::wstring error;
};

class Flyout {
public:
    explicit Flyout(HINSTANCE instance, HWND owner = nullptr);
    ~Flyout();

    Flyout(const Flyout&) = delete;
    Flyout& operator=(const Flyout&) = delete;

    bool EnsureCreated();
    void Show(const Snapshot& snapshot, bool paused, const SampleHistory& history,
              const UiSettings& settings, const HardwareInfo* hardware, const VntSnapshot* vnt,
              bool lightTheme, const RECT& anchor, bool anchorValid);
    void Hide();
    void Update(const Snapshot& snapshot, bool paused, const SampleHistory& history,
                const UiSettings& settings, const HardwareInfo* hardware, const VntSnapshot* vnt,
                bool lightTheme);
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
    bool PageScrolls() const;
    float ContentMaxScroll() const;
    void ClampContentScroll();
    void ScrollContent(float delta);
    void Navigate(FlyoutPage page, int gpuIndex = -1);
    void GoBack();
    void UpdateVntWatch();
    void PostAction(int action, int value = 0);
    void OpenInterfaceMetricEditor(std::size_t networkIndex);
    void CancelInterfaceMetricEditor();
    void SubmitInterfaceMetricEditor();
    void RestoreAutomaticInterfaceMetric();
    void SendInterfaceMetricRequest(std::optional<std::uint32_t> metric);
    void OpenNewVntProfileEditor();
    void OpenVntProfileEditor(std::size_t entryIndex);
    void CancelVntProfileEditor();
    void CloseVntProfileEditor();
    void SubmitVntProfileEditor();
    void SendVntProfileRequest(const VntProfile& profile);
    void HandleVntEditorChar(wchar_t character);
    void MoveVntEditorFocus(int delta);
    double GapThresholdSeconds() const;

    HINSTANCE instance_ = nullptr;
    HWND owner_ = nullptr;
    HWND window_ = nullptr;
    UINT dpi_ = 96;
    Snapshot snapshot_{};
    const SampleHistory* history_ = nullptr;
    UiSettings settings_{};
    const HardwareInfo* hardware_ = nullptr;
    const VntSnapshot* vnt_ = nullptr;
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
    float contentScroll_ = 0.0f;
    bool vntWatchPosted_ = false;
    InterfaceMetricEditorState metricEditor_;
    VntProfileEditorState vntEditor_;
};

}  // namespace wm
