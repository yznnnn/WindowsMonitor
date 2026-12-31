#pragma once

#include "core/app_settings.h"
#include "core/history.h"
#include "core/metrics.h"
#include "ui/flyout.h"

#include <cstddef>
#include <vector>

namespace Gdiplus {
class Graphics;
}

namespace wm {

struct HardwareInfo;

constexpr float kLogicalWidth = 512.0f;
constexpr float kCardLeft = 16.0f;
constexpr float kCardWidth = 480.0f;
constexpr float kWindowRadius = 17.0f;
constexpr float kCardRadius = 12.0f;
constexpr float kHeaderHeight = 60.0f;
constexpr float kPrimaryHeight = 172.0f;
constexpr float kGpuRowHeight = 92.0f;
constexpr float kNetworkHeight = 134.0f;
constexpr float kFooterHeight = 38.0f;
constexpr float kDetailMaxHeight = 608.0f;
constexpr float kScrollViewportTop = 56.0f;
// The download and upload trend cards share one row, so the adapter list
// starts right below them instead of below two stacked cards.
constexpr float kNetworkGraphTop = 60.0f;
constexpr float kNetworkGraphHeight = 138.0f;
constexpr float kNetworkGraphGap = 10.0f;
constexpr float kNetworkGraphWidth = (kCardWidth - kNetworkGraphGap) / 2.0f;
constexpr float kNetworkListTop = 243.0f;
// Adapter cards: header, a shared IPv4/IPv6 address row, and an interface
// metric row with an inline edit action.
constexpr float kNetworkCardGap = 6.0f;
constexpr float kNetworkCardHeaderHeight = 52.0f;
constexpr float kNetworkAddressRowHeight = 28.0f;
constexpr float kNetworkMetricRowHeight = 30.0f;
constexpr float kNetworkCardBottomPadding = 6.0f;
constexpr float kNetworkListBottomPadding = 20.0f;
constexpr int kMaxVisibleCores = 64;
constexpr double kDownloadSparkMax = 3.0 * 1024.0 * 1024.0;
constexpr double kUploadSparkMax = 256.0 * 1024.0;

enum HitCommand : int {
    kHitNone = 0,
    kHitCpu = 1,
    kHitMemory = 2,
    kHitGpu = 3,
    kHitNetwork = 4,
    kHitSelf = 5,
    kHitRange = 6,
    kHitPause = 7,
    kHitSettingsToggle = 8,
    kHitBack = 9,
    kHitOptionTheme = 20,
    kHitOptionTaskbarMode = 21,
    kHitOptionTaskbarGpu = 22,
    kHitOptionInterval = 23,
    kHitOptionHistory = 24,
    kHitNetworkMetricEdit = 25,
    kHitMetricSave = 26,
    kHitMetricAuto = 27,
    kHitMetricCancel = 28,
};

// Everything Flyout's window/input code needs to hand to its renderer. The
// window state stays in Flyout; this is one paint's immutable input plus the
// hit regions produced by that paint.
struct FlyoutRenderInput {
    Gdiplus::Graphics& graphics;
    int pixelWidth = 0;
    int pixelHeight = 0;
    float scale = 1.0f;
    const Snapshot& snapshot;
    const SampleHistory& history;
    const UiSettings& settings;
    const HardwareInfo* hardware = nullptr;
    FlyoutPage page = FlyoutPage::Main;
    int detailGpu = 0;
    std::size_t gpuRowSlots = 1;
    bool paused = false;
    bool lightTheme = true;
    double gapSeconds = 1.75;
    float networkScroll = 0.0f;
    int hoverCommand = 0;
    int hoverValue = 0;
    const InterfaceMetricEditorState* metricEditor = nullptr;
};

// Draws the complete flyout into the already-scaled Graphics target, fills
// hit regions for this frame and preserves the single-flush ClearType pass.
void RenderFlyout(const FlyoutRenderInput& input, std::vector<FlyoutHitTarget>& hits);

// Logical height (DIP) the flyout window should use for a page. Detail pages
// shrink to their painted content up to kDetailMaxHeight; the main page keeps
// its GPU-row driven formula.
float FlyoutPanelHeight(const Snapshot& snapshot, const HardwareInfo* hardware, FlyoutPage page,
                        int detailGpu, std::size_t gpuRowSlots);

// Scroll range helper used by Flyout's input/scroll state. Uses the same page
// measurement as the renderer so scrolling and painted content cannot drift.
float NetworkMaximumScroll(const Snapshot& snapshot, float panelHeight);

}  // namespace wm
