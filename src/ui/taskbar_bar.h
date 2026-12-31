#pragma once

#include "core/app_settings.h"
#include "core/history.h"
#include "core/metrics.h"

#include <windows.h>

#include <array>
#include <optional>
#include <string>
#include <vector>

namespace wm {

struct HardwareInfo;

// Transparent D2 pulse readout attached to every Windows taskbar. One layered
// child window is kept per Shell_TrayWnd / Shell_SecondaryTrayWnd. The view is
// a pure projection of the shared snapshot + timestamped history: painting
// never appends samples or queries hardware.
class TaskbarBar {
public:
    static constexpr int kAllLogicalWidth = 306;
    static constexpr int kNetworkLogicalWidth = 92;
    static constexpr int kHardwareLogicalWidth = 204;
    static constexpr int kLogicalHeight = 44;

    TaskbarBar(HINSTANCE instance, HWND owner, UINT clickMessage, UINT menuMessage);
    ~TaskbarBar();

    TaskbarBar(const TaskbarBar&) = delete;
    TaskbarBar& operator=(const TaskbarBar&) = delete;

    void Update(const Snapshot& snapshot, bool paused, const SampleHistory& history,
                const UiSettings& settings, const HardwareInfo* hardware, bool lightTheme);
    void Refresh(bool forceSync = false);
    void Hide();
    bool IsVisible() const;

    static int ModeLogicalWidth(TaskbarMode taskbarMode);

private:
    struct RenderState {
        int width = 0;
        int height = 0;
        UINT dpi = 96;
        bool horizontal = true;
        bool lightTheme = true;
        bool layeredAlpha = true;
        int taskbarMode = 0;
        int taskbarGpu = 0;
        bool cpuValid = false;
        int cpuRounded = 0;
        bool memoryValid = false;
        int memoryRounded = 0;
        bool gpuPresent = false;
        bool gpuValid = false;
        int gpuRounded = 0;
        bool cpuTempValid = false;
        int cpuTempRounded = 0;
        int cpuBand = 0;
        bool gpuTempValid = false;
        int gpuTempRounded = 0;
        int gpuBand = 0;
        std::wstring netUpNumber;
        std::wstring netUpUnit;
        std::wstring netDownNumber;
        std::wstring netDownUnit;
        std::array<std::optional<double>, SampleHistory::kTaskbarBuckets> cpuWave{};
        std::array<std::optional<double>, SampleHistory::kTaskbarBuckets> gpuWave{};

        bool operator==(const RenderState&) const = default;
    };

    struct Bar {
        HWND host = nullptr;
        HWND window = nullptr;
        UINT dpi = 96;
        RECT bounds{};
        bool horizontal = true;
        bool layeredAlpha = true;
        bool hasRenderState = false;
        RenderState renderState{};
    };

    static constexpr wchar_t kClassName[] = L"WindowsMonitor.TaskbarBar";

    static LRESULT CALLBACK WindowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam);
    LRESULT HandleMessage(HWND window, UINT message, WPARAM wParam, LPARAM lParam);

    bool EnsureClassRegistered();
    void SyncBars(bool forceSync);
    void LayoutAndPaint(Bar& bar);
    static RenderState BuildRenderState(int width, int height, bool horizontal, UINT dpi,
                                        bool lightTheme, bool layeredAlpha,
                                        const Snapshot& snapshot, const SampleHistory& history,
                                        const UiSettings& settings, const HardwareInfo* hardware);
    void PaintBar(HWND window, HDC targetDc);
    Bar* FindBar(HWND window);

    HINSTANCE instance_ = nullptr;
    HWND owner_ = nullptr;
    UINT clickMessage_ = 0;
    UINT menuMessage_ = 0;
    Snapshot snapshot_{};
    UiSettings settings_{};
    const SampleHistory* history_ = nullptr;
    const HardwareInfo* hardware_ = nullptr;
    bool paused_ = false;
    bool lightTheme_ = true;
    bool classRegistered_ = false;
    ULONGLONG lastEnumTickMs_ = 0;
    std::vector<Bar> bars_;
};

}  // namespace wm
