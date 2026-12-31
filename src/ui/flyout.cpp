#include "ui/flyout.h"

#include "core/vnt_profile.h"
#include "ui/flyout_render.h"
#include "ui/ui_actions.h"
#include "ui/ui_paint.h"
#include "platform/win32_utils.h"

#include <objidl.h>
#include <gdiplus.h>
#include <windowsx.h>

#include <algorithm>
#include <cmath>
#include <string>
#include <utility>
#include <vector>

namespace wm {
namespace {

std::wstring FormatSystemError(DWORD code) {
    LPWSTR buffer = nullptr;
    const DWORD length = FormatMessageW(
        FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM |
            FORMAT_MESSAGE_IGNORE_INSERTS,
        nullptr, code, 0, reinterpret_cast<LPWSTR>(&buffer), 0, nullptr);
    if (length == 0 || buffer == nullptr) {
        return L"错误 " + std::to_wstring(code);
    }
    std::wstring message(buffer, length);
    LocalFree(buffer);
    while (!message.empty() &&
           (message.back() == L'\r' || message.back() == L'\n' || message.back() == L' ')) {
        message.pop_back();
    }
    return message + L"（错误 " + std::to_wstring(code) + L"）";
}

std::wstring MetricInputErrorText(InterfaceMetricInputError error) {
    switch (error) {
        case InterfaceMetricInputError::Empty:
            return L"请输入跃点数。";
        case InterfaceMetricInputError::NotDigits:
            return L"只能输入数字（1–9999）。";
        case InterfaceMetricInputError::OutOfRange:
            return L"请输入 1–9999 之间的整数。";
        case InterfaceMetricInputError::None:
        default:
            return {};
    }
}

}  // namespace

Flyout::Flyout(HINSTANCE instance, HWND owner) : instance_(instance), owner_(owner) {}

Flyout::~Flyout() {
    if (window_ != nullptr) {
        DestroyWindow(window_);
        window_ = nullptr;
    }
}

bool Flyout::EnsureCreated() {
    if (window_ != nullptr) {
        return true;
    }
    WNDCLASSEXW windowClass{};
    windowClass.cbSize = sizeof(windowClass);
    windowClass.style = CS_HREDRAW | CS_VREDRAW;
    windowClass.lpfnWndProc = &Flyout::WindowProc;
    windowClass.hInstance = instance_;
    windowClass.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    windowClass.lpszClassName = kClassName;
    if (RegisterClassExW(&windowClass) == 0 && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
        return false;
    }
    window_ = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_TOPMOST, kClassName, L"WindowsMonitor",
                              WS_POPUP, 0, 0, 1, 1, nullptr, nullptr, instance_, this);
    if (window_ == nullptr) {
        return false;
    }
    dpi_ = GetWindowDpi(window_);
    return true;
}

bool Flyout::IsVisible() const {
    return window_ != nullptr && IsWindowVisible(window_) != FALSE;
}

double Flyout::GapThresholdSeconds() const {
    const double interval = static_cast<double>(std::max(250, settings_.intervalMs)) / 1000.0;
    // Tolerate one delayed or missed tick under transient CPU load instead of
    // slicing the sparkline; real pauses (pause/lock/sleep) last far longer.
    return std::max(2.5, interval * 2.5);
}

int Flyout::ComputeLogicalHeight() const {
    float height = FlyoutPanelHeight(snapshot_, hardware_, vnt_, page_, detailGpu_, gpuRowSlots_);
    if (page_ == FlyoutPage::Vnt && vntEditor_.active) {
        height = std::max(height, kDetailMaxHeight);
    }
    return static_cast<int>(std::lround(height));
}

void Flyout::ApplyLayout(bool reposition) {
    if (window_ == nullptr) {
        return;
    }
    const int logicalHeight = ComputeLogicalHeight();
    const int width = ScaleForDpi(static_cast<int>(kLogicalWidth), dpi_);
    const int height = ScaleForDpi(logicalHeight, dpi_);
    RECT current{};
    GetWindowRect(window_, &current);
    if (current.right - current.left == width && current.bottom - current.top == height) {
        return;
    }
    ResetHover();
    SetWindowPos(window_, nullptr, 0, 0, width, height,
                 SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    UpdateRegion();
    if (reposition && IsWindowVisible(window_) != FALSE) {
        PositionForAnchor(anchor_, anchorValid_);
    }
}

void Flyout::Show(const Snapshot& snapshot, bool paused, const SampleHistory& history,
                  const UiSettings& settings, const HardwareInfo* hardware, const VntSnapshot* vnt,
                  bool lightTheme, const RECT& anchor, bool anchorValid) {
    if (!EnsureCreated()) {
        return;
    }
    snapshot_ = snapshot;
    paused_ = paused;
    history_ = &history;
    settings_ = settings;
    hardware_ = hardware;
    vnt_ = vnt;
    lightTheme_ = lightTheme;
    anchor_ = anchor;
    anchorValid_ = anchorValid;
    page_ = FlyoutPage::Main;
    backStack_.clear();
    detailGpu_ = 0;
    contentScroll_ = 0.0f;
    metricEditor_ = {};
    vntEditor_ = {};
    gpuRowSlots_ = std::max<std::size_t>(1, snapshot.gpus.size());
    ResetHover();

    dpi_ = GetWindowDpi(window_);
    ApplyLayout(false);
    PositionForAnchor(anchor_, anchorValid_);
    const UINT actualDpi = GetWindowDpi(window_);
    if (actualDpi != dpi_) {
        dpi_ = actualDpi;
        ApplyLayout(false);
        PositionForAnchor(anchor_, anchorValid_);
    }
    ShowWindow(window_, SW_SHOWNORMAL);
    SetForegroundWindow(window_);
    UpdateVntWatch();
    InvalidateRect(window_, nullptr, FALSE);
    UpdateWindow(window_);
}

void Flyout::Hide() {
    ResetHover();
    trackingMouse_ = false;
    metricEditor_ = {};
    vntEditor_ = {};
    if (window_ != nullptr && IsWindowVisible(window_) != FALSE) {
        ShowWindow(window_, SW_HIDE);
        UpdateVntWatch();
        PostAction(static_cast<int>(ui::Action::FlyoutHidden), 0);
    }
}

void Flyout::Update(const Snapshot& snapshot, bool paused, const SampleHistory& history,
                    const UiSettings& settings, const HardwareInfo* hardware, const VntSnapshot* vnt,
                    bool lightTheme) {
    snapshot_ = snapshot;
    paused_ = paused;
    history_ = &history;
    settings_ = settings;
    hardware_ = hardware;
    vnt_ = vnt;
    lightTheme_ = lightTheme;
    if (!snapshot.gpus.empty()) {
        gpuRowSlots_ = snapshot.gpus.size();
    } else if (snapshot.detailsSampled) {
        gpuRowSlots_ = 1;
    }
    ClampContentScroll();
    if (window_ != nullptr) {
        const bool visible = IsWindowVisible(window_) != FALSE;
        ApplyLayout(visible);
        if (visible) {
            InvalidateRect(window_, nullptr, FALSE);
        }
    }
}

void Flyout::UpdateVntWatch() {
    const bool visible = window_ != nullptr && IsWindowVisible(window_) != FALSE;
    const bool wantWatch = visible && page_ == FlyoutPage::Vnt;
    if (wantWatch != vntWatchPosted_) {
        vntWatchPosted_ = wantWatch;
        PostAction(static_cast<int>(ui::Action::VntWatch), wantWatch ? 1 : 0);
    }
}

void Flyout::PostAction(int action, int value) {
    if (owner_ != nullptr) {
        PostMessageW(owner_, ui::kFlyoutActionMessage, static_cast<WPARAM>(action),
                     static_cast<LPARAM>(value));
    }
}

void Flyout::ResetHover() {
    const bool hadHover = hoverCommand_ != 0;
    hoverCommand_ = 0;
    hoverValue_ = 0;
    if (hadHover && window_ != nullptr) {
        InvalidateRect(window_, nullptr, FALSE);
    }
}

int Flyout::HitTestLogical(float lx, float ly) const {
    for (std::size_t i = 0; i < hitTargets_.size(); ++i) {
        const FlyoutHitTarget& hit = hitTargets_[i];
        if (lx >= hit.left && lx < hit.right && ly >= hit.top && ly < hit.bottom) {
            return static_cast<int>(i);
        }
    }
    return -1;
}

void Flyout::HandleMouseMove(int x, int y) {
    if (window_ == nullptr) {
        return;
    }
    if (!trackingMouse_) {
        TRACKMOUSEEVENT event{};
        event.cbSize = sizeof(event);
        event.dwFlags = TME_LEAVE;
        event.hwndTrack = window_;
        if (TrackMouseEvent(&event) != FALSE) {
            trackingMouse_ = true;
        }
    }
    const float scale = static_cast<float>(dpi_) / 96.0f;
    const int index = HitTestLogical(static_cast<float>(x) / scale, static_cast<float>(y) / scale);
    int command = 0;
    int value = 0;
    if (index >= 0) {
        command = hitTargets_[static_cast<std::size_t>(index)].command;
        value = hitTargets_[static_cast<std::size_t>(index)].value;
    }
    if (command != hoverCommand_ || value != hoverValue_) {
        hoverCommand_ = command;
        hoverValue_ = value;
        InvalidateRect(window_, nullptr, FALSE);
    }
}

void Flyout::HandleMouseLeave() {
    trackingMouse_ = false;
    ResetHover();
}

void Flyout::Navigate(FlyoutPage page, int gpuIndex) {
    if (page == FlyoutPage::Main) {
        GoBack();
        return;
    }
    if (page == FlyoutPage::Gpu && gpuIndex >= 0) {
        detailGpu_ = gpuIndex;
    }
    metricEditor_ = {};
    vntEditor_ = {};
    if (page != page_) {
        backStack_.push_back(page_);
        page_ = page;
        contentScroll_ = 0.0f;
    }
    ResetHover();
    const bool visible = IsWindowVisible(window_) != FALSE;
    ApplyLayout(visible);
    UpdateVntWatch();
    InvalidateRect(window_, nullptr, FALSE);
    if (visible) {
        UpdateWindow(window_);
    }
}

void Flyout::GoBack() {
    metricEditor_ = {};
    vntEditor_ = {};
    if (page_ == FlyoutPage::Main) {
        Hide();
        return;
    }
    if (!backStack_.empty()) {
        page_ = backStack_.back();
        backStack_.pop_back();
    } else {
        page_ = FlyoutPage::Main;
    }
    contentScroll_ = 0.0f;
    ResetHover();
    const bool visible = IsWindowVisible(window_) != FALSE;
    ApplyLayout(visible);
    UpdateVntWatch();
    InvalidateRect(window_, nullptr, FALSE);
    if (visible) {
        UpdateWindow(window_);
    }
}

bool Flyout::PageScrolls() const {
    return page_ == FlyoutPage::Network || page_ == FlyoutPage::Vnt;
}

float Flyout::ContentMaxScroll() const {
    if (page_ == FlyoutPage::Network) {
        return NetworkMaximumScroll(snapshot_, static_cast<float>(ComputeLogicalHeight()));
    }
    if (page_ == FlyoutPage::Vnt) {
        return VntMaximumScroll(vnt_, static_cast<float>(ComputeLogicalHeight()));
    }
    return 0.0f;
}

void Flyout::ClampContentScroll() {
    if (!PageScrolls()) {
        contentScroll_ = 0.0f;
        return;
    }
    contentScroll_ = std::clamp(contentScroll_, 0.0f, ContentMaxScroll());
}

void Flyout::ScrollContent(float delta) {
    if (!PageScrolls()) {
        return;
    }
    const float next = std::clamp(contentScroll_ + delta, 0.0f, ContentMaxScroll());
    if (next == contentScroll_) {
        return;
    }
    contentScroll_ = next;
    if (window_ != nullptr) {
        InvalidateRect(window_, nullptr, FALSE);
    }
}

void Flyout::HandleClick(int x, int y) {
    const float scale = static_cast<float>(dpi_) / 96.0f;
    const int index = HitTestLogical(static_cast<float>(x) / scale, static_cast<float>(y) / scale);
    if (index < 0) {
        return;
    }
    const FlyoutHitTarget hit = hitTargets_[static_cast<std::size_t>(index)];
    if (metricEditor_.active &&
        (hit.command != kHitMetricSave && hit.command != kHitMetricAuto &&
         hit.command != kHitMetricCancel)) {
        return;
    }
    if (vntEditor_.active &&
        (hit.command != kHitVntEditorField && hit.command != kHitVntEditorMode &&
         hit.command != kHitVntEditorAuto && hit.command != kHitVntEditorSave &&
         hit.command != kHitVntEditorCancel)) {
        return;
    }
    switch (hit.command) {
        case kHitNetworkMetricEdit:
            if (hit.value >= 0) {
                OpenInterfaceMetricEditor(static_cast<std::size_t>(hit.value));
            }
            break;
        case kHitMetricSave:
            SubmitInterfaceMetricEditor();
            break;
        case kHitMetricAuto:
            RestoreAutomaticInterfaceMetric();
            break;
        case kHitMetricCancel:
            CancelInterfaceMetricEditor();
            break;
        case kHitCpu:
            Navigate(FlyoutPage::Cpu);
            break;
        case kHitMemory:
            Navigate(FlyoutPage::Memory);
            break;
        case kHitGpu:
            Navigate(FlyoutPage::Gpu, hit.value);
            break;
        case kHitNetwork:
            Navigate(FlyoutPage::Network);
            break;
        case kHitVntManage:
            if (page_ != FlyoutPage::Vnt) {
                Navigate(FlyoutPage::Vnt);
            }
            break;
        case kHitVntConnect:
            PostAction(static_cast<int>(ui::Action::VntConnect), hit.value);
            break;
        case kHitVntDisconnect:
            PostAction(static_cast<int>(ui::Action::VntDisconnect), hit.value);
            break;
        case kHitVntRestart:
            PostAction(static_cast<int>(ui::Action::VntRestart), hit.value);
            break;
        case kHitVntDelete:
            PostAction(static_cast<int>(ui::Action::VntDelete), hit.value);
            break;
        case kHitVntNew:
            OpenNewVntProfileEditor();
            break;
        case kHitVntEdit:
            if (hit.value >= 0) {
                OpenVntProfileEditor(static_cast<std::size_t>(hit.value));
            }
            break;
        case kHitVntEditorField:
            if (hit.value >= 0 && hit.value < kVntEditorFieldCount) {
                vntEditor_.focus = hit.value;
                vntEditor_.error.clear();
                if (window_ != nullptr) {
                    InvalidateRect(window_, nullptr, FALSE);
                }
            }
            break;
        case kHitVntEditorMode:
            vntEditor_.mode = hit.value == 0 ? VntDeviceMode::Tun : VntDeviceMode::No;
            vntEditor_.error.clear();
            if (window_ != nullptr) {
                InvalidateRect(window_, nullptr, FALSE);
            }
            break;
        case kHitVntEditorAuto:
            vntEditor_.autoConnect = hit.value == 0;
            vntEditor_.error.clear();
            if (window_ != nullptr) {
                InvalidateRect(window_, nullptr, FALSE);
            }
            break;
        case kHitVntEditorSave:
            SubmitVntProfileEditor();
            break;
        case kHitVntEditorCancel:
            CancelVntProfileEditor();
            break;
        case kHitSelf:
            Navigate(FlyoutPage::Self);
            break;
        case kHitRange:
            PostAction(static_cast<int>(ui::Action::SetHistorySec),
                       settings_.panelHistorySec == 60 ? 30 : 60);
            break;
        case kHitPause:
            PostAction(static_cast<int>(ui::Action::TogglePause));
            break;
        case kHitSettingsToggle:
            if (page_ == FlyoutPage::Settings) {
                GoBack();
            } else {
                Navigate(FlyoutPage::Settings);
            }
            break;
        case kHitBack:
            GoBack();
            break;
        case kHitOptionTheme:
            PostAction(static_cast<int>(ui::Action::SetTheme), hit.value == 1 ? 1 : 2);
            break;
        case kHitOptionTaskbarMode:
            PostAction(static_cast<int>(ui::Action::SetTaskbarMode), hit.value);
            break;
        case kHitOptionTaskbarGpu:
            PostAction(static_cast<int>(ui::Action::SetTaskbarGpu), hit.value);
            break;
        case kHitOptionInterval:
            PostAction(static_cast<int>(ui::Action::SetIntervalMs),
                       hit.value == 1 ? 2000 : 1000);
            break;
        case kHitOptionHistory:
            PostAction(static_cast<int>(ui::Action::SetHistorySec),
                       hit.value == 0 ? 30 : 60);
            break;
        default:
            break;
    }
}

void Flyout::OpenInterfaceMetricEditor(std::size_t networkIndex) {
    if (networkIndex >= snapshot_.networks.size()) {
        return;
    }
    const NetworkInterfaceSample& network = snapshot_.networks[networkIndex];
    if (!network.ipv4Metric.valid && !network.ipv6Metric.valid) {
        return;
    }
    metricEditor_ = {};
    metricEditor_.active = true;
    metricEditor_.luid = network.luid;
    metricEditor_.adapterName =
        !network.name.empty() ? network.name : network.description;
    metricEditor_.ipv4 = network.ipv4Metric;
    metricEditor_.ipv6 = network.ipv6Metric;
    ResetHover();
    if (window_ != nullptr) {
        InvalidateRect(window_, nullptr, FALSE);
        if (IsWindowVisible(window_) != FALSE) {
            // Refresh hit targets immediately. Until the overlay gets its first
            // paint, the old page's buttons must not receive a following click.
            UpdateWindow(window_);
        }
    }
}

void Flyout::CancelInterfaceMetricEditor() {
    if (!metricEditor_.active) {
        return;
    }
    metricEditor_ = {};
    ResetHover();
    if (window_ != nullptr) {
        InvalidateRect(window_, nullptr, FALSE);
    }
}

void Flyout::SubmitInterfaceMetricEditor() {
    if (!metricEditor_.active) {
        return;
    }
    const InterfaceMetricInput parsed = ParseInterfaceMetricInput(metricEditor_.input);
    if (!parsed.valid) {
        metricEditor_.error = MetricInputErrorText(parsed.error);
        if (window_ != nullptr) {
            InvalidateRect(window_, nullptr, FALSE);
        }
        return;
    }
    SendInterfaceMetricRequest(parsed.value);
}

void Flyout::RestoreAutomaticInterfaceMetric() {
    if (!metricEditor_.active) {
        return;
    }
    SendInterfaceMetricRequest(std::nullopt);
}

void Flyout::SendInterfaceMetricRequest(std::optional<std::uint32_t> metric) {
    if (!metricEditor_.active) {
        return;
    }
    if (owner_ == nullptr) {
        metricEditor_.error = L"无法应用：主窗口不可用。";
        if (window_ != nullptr) {
            InvalidateRect(window_, nullptr, FALSE);
        }
        return;
    }
    ui::NetworkMetricRequest request;
    request.luid = metricEditor_.luid;
    request.metric = metric;
    const LRESULT result =
        SendMessageW(owner_, ui::kNetworkMetricMessage, 0, reinterpret_cast<LPARAM>(&request));
    if (result == 0) {
        CancelInterfaceMetricEditor();
        return;
    }
    metricEditor_.error =
        (metric.has_value() ? L"修改失败：" : L"恢复自动失败：") +
        FormatSystemError(static_cast<DWORD>(result));
    if (window_ != nullptr) {
        InvalidateRect(window_, nullptr, FALSE);
    }
}

void Flyout::OpenNewVntProfileEditor() {
    vntEditor_ = {};
    vntEditor_.active = true;
    vntEditor_.isNew = true;
    vntEditor_.fields[static_cast<std::size_t>(VntEditField::Servers)] =
        L"tcp://vnt2.rustvnt.com:29872";
    vntEditor_.mode = VntDeviceMode::Tun;
    vntEditor_.focus = 0;
    ResetHover();
    ApplyLayout(true);
    if (window_ != nullptr) {
        InvalidateRect(window_, nullptr, FALSE);
        if (IsWindowVisible(window_) != FALSE) {
            UpdateWindow(window_);
        }
    }
}

void Flyout::OpenVntProfileEditor(std::size_t entryIndex) {
    if (vnt_ == nullptr || entryIndex >= vnt_->entries.size()) {
        return;
    }
    const VntProfile& profile = vnt_->entries[entryIndex].profile;
    vntEditor_ = {};
    vntEditor_.active = true;
    vntEditor_.isNew = false;
    vntEditor_.id = profile.id;
    vntEditor_.mode = profile.mode;
    vntEditor_.autoConnect = profile.autoConnect;
    vntEditor_.focus = 0;
    vntEditor_.fields[static_cast<std::size_t>(VntEditField::Name)] = profile.name;
    vntEditor_.fields[static_cast<std::size_t>(VntEditField::Servers)] =
        JoinVntServers(profile.servers);
    vntEditor_.fields[static_cast<std::size_t>(VntEditField::NetworkCode)] = profile.networkCode;
    vntEditor_.fields[static_cast<std::size_t>(VntEditField::Password)] = profile.password;
    vntEditor_.fields[static_cast<std::size_t>(VntEditField::DeviceName)] = profile.deviceName;
    vntEditor_.fields[static_cast<std::size_t>(VntEditField::Ip)] = profile.ip;
    vntEditor_.fields[static_cast<std::size_t>(VntEditField::Mtu)] = profile.mtu;
    ResetHover();
    ApplyLayout(true);
    if (window_ != nullptr) {
        InvalidateRect(window_, nullptr, FALSE);
        if (IsWindowVisible(window_) != FALSE) {
            UpdateWindow(window_);
        }
    }
}

void Flyout::CancelVntProfileEditor() {
    if (!vntEditor_.active) {
        return;
    }
    CloseVntProfileEditor();
}

void Flyout::CloseVntProfileEditor() {
    vntEditor_ = {};
    ResetHover();
    ApplyLayout(true);
    if (window_ != nullptr) {
        InvalidateRect(window_, nullptr, FALSE);
        if (IsWindowVisible(window_) != FALSE) {
            UpdateWindow(window_);
        }
    }
}

void Flyout::SubmitVntProfileEditor() {
    if (!vntEditor_.active) {
        return;
    }
    VntProfile profile;
    profile.id = vntEditor_.id;
    profile.name = TrimVntText(
        vntEditor_.fields[static_cast<std::size_t>(VntEditField::Name)]);
    profile.servers = SplitVntServers(
        vntEditor_.fields[static_cast<std::size_t>(VntEditField::Servers)]);
    profile.networkCode = TrimVntText(
        vntEditor_.fields[static_cast<std::size_t>(VntEditField::NetworkCode)]);
    profile.password = TrimVntText(
        vntEditor_.fields[static_cast<std::size_t>(VntEditField::Password)]);
    profile.deviceName = TrimVntText(
        vntEditor_.fields[static_cast<std::size_t>(VntEditField::DeviceName)]);
    profile.ip = TrimVntText(vntEditor_.fields[static_cast<std::size_t>(VntEditField::Ip)]);
    profile.mtu = TrimVntText(vntEditor_.fields[static_cast<std::size_t>(VntEditField::Mtu)]);
    profile.mode = vntEditor_.mode;
    profile.autoConnect = vntEditor_.autoConnect;
    SendVntProfileRequest(profile);
}

void Flyout::SendVntProfileRequest(const VntProfile& profile) {
    if (!vntEditor_.active) {
        return;
    }
    if (owner_ == nullptr) {
        vntEditor_.error = L"无法保存：主窗口不可用。";
        if (window_ != nullptr) {
            InvalidateRect(window_, nullptr, FALSE);
        }
        return;
    }
    ui::VntProfileRequest request;
    request.profile = profile;
    request.ok = false;
    SendMessageW(owner_, ui::kVntProfileMessage, 0, reinterpret_cast<LPARAM>(&request));
    if (request.ok) {
        CloseVntProfileEditor();
        return;
    }
    vntEditor_.error = request.error.empty() ? L"保存失败" : request.error;
    if (window_ != nullptr) {
        InvalidateRect(window_, nullptr, FALSE);
    }
}

void Flyout::MoveVntEditorFocus(int delta) {
    if (!vntEditor_.active) {
        return;
    }
    const int count = kVntEditorFieldCount;
    vntEditor_.focus = ((vntEditor_.focus + delta) % count + count) % count;
    vntEditor_.error.clear();
    if (window_ != nullptr) {
        InvalidateRect(window_, nullptr, FALSE);
    }
}

void Flyout::HandleVntEditorChar(wchar_t character) {
    if (!vntEditor_.active) {
        return;
    }
    if (character < 0x20 || character == 0x7F) {
        return;
    }
    const int focus = vntEditor_.focus;
    if (focus < 0 || focus >= kVntEditorFieldCount) {
        return;
    }
    std::wstring& value = vntEditor_.fields[static_cast<std::size_t>(focus)];
    std::size_t maxLength = 64;
    switch (static_cast<VntEditField>(focus)) {
        case VntEditField::Name:
            maxLength = 40;
            break;
        case VntEditField::Servers:
            maxLength = 200;
            break;
        case VntEditField::NetworkCode:
            maxLength = 64;
            if (character == L' ' || character == L'\t') {
                return;
            }
            break;
        case VntEditField::Password:
            maxLength = 64;
            break;
        case VntEditField::DeviceName:
            maxLength = 64;
            break;
        case VntEditField::Ip:
            maxLength = 24;
            if (!((character >= L'0' && character <= L'9') || character == L'.' ||
                  character == L'/')) {
                return;
            }
            break;
        case VntEditField::Mtu:
            maxLength = 4;
            if (character < L'0' || character > L'9') {
                return;
            }
            break;
        case VntEditField::Count:
            return;
    }
    if (value.size() >= maxLength) {
        return;
    }
    value.push_back(character);
    vntEditor_.error.clear();
    if (window_ != nullptr) {
        InvalidateRect(window_, nullptr, FALSE);
    }
}

void Flyout::PositionForAnchor(const RECT& anchor, bool anchorValid) {
    if (window_ == nullptr) {
        return;
    }
    RECT windowRect{};
    GetWindowRect(window_, &windowRect);
    const int width = windowRect.right - windowRect.left;
    const int height = windowRect.bottom - windowRect.top;

    POINT reference{};
    if (anchorValid) {
        reference.x = anchor.left + (anchor.right - anchor.left) / 2;
        reference.y = anchor.top + (anchor.bottom - anchor.top) / 2;
    } else {
        reference.x = anchor.left;
        reference.y = anchor.top;
    }
    const HMONITOR monitor = MonitorFromPoint(reference, MONITOR_DEFAULTTONEAREST);
    MONITORINFO monitorInfo{};
    monitorInfo.cbSize = sizeof(monitorInfo);
    if (!GetMonitorInfoW(monitor, &monitorInfo)) {
        return;
    }
    const RECT& work = monitorInfo.rcWork;

    int x = 0;
    int y = 0;
    if (anchorValid) {
        x = anchor.right - width + ScaleForDpi(8, dpi_);
        y = anchor.top - height - ScaleForDpi(8, dpi_);
        if (y < work.top) {
            y = anchor.bottom + ScaleForDpi(8, dpi_);
        }
    } else {
        x = anchor.left - width + ScaleForDpi(16, dpi_);
        y = anchor.top - height - ScaleForDpi(16, dpi_);
        if (y < work.top) {
            y = anchor.top + ScaleForDpi(16, dpi_);
        }
    }
    const int maxX = std::max<int>(work.left, work.right - width);
    const int maxY = std::max<int>(work.top, work.bottom - height);
    x = std::clamp(x, static_cast<int>(work.left), maxX);
    y = std::clamp(y, static_cast<int>(work.top), maxY);
    SetWindowPos(window_, HWND_TOPMOST, x, y, 0, 0,
                 SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
}

void Flyout::UpdateRegion() {
    if (window_ == nullptr) {
        return;
    }
    RECT rect{};
    GetWindowRect(window_, &rect);
    const int width = rect.right - rect.left;
    const int height = rect.bottom - rect.top;
    if (width <= 0 || height <= 0) {
        return;
    }
    const int corner = ScaleForDpi(static_cast<int>(kWindowRadius * 2.0f), dpi_);
    HRGN region = CreateRoundRectRgn(0, 0, width + 1, height + 1, corner, corner);
    if (region != nullptr) {
        if (!SetWindowRgn(window_, region, TRUE)) {
            DeleteObject(region);
        }
    }
}

LRESULT CALLBACK Flyout::WindowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    Flyout* flyout = reinterpret_cast<Flyout*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (message == WM_NCCREATE) {
        const auto* create = reinterpret_cast<const CREATESTRUCTW*>(lParam);
        flyout = static_cast<Flyout*>(create->lpCreateParams);
        SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(flyout));
        flyout->window_ = window;
    }
    if (flyout == nullptr) {
        return DefWindowProcW(window, message, wParam, lParam);
    }
    return flyout->HandleMessage(message, wParam, lParam);
}

LRESULT Flyout::HandleMessage(UINT message, WPARAM wParam, LPARAM lParam) {
    switch (message) {
        case WM_ACTIVATE:
            if (LOWORD(wParam) == WA_INACTIVE) {
                Hide();
            }
            return 0;

        case WM_ERASEBKGND:
            return 1;

        case WM_PAINT: {
            PAINTSTRUCT paint{};
            HDC dc = BeginPaint(window_, &paint);
            if (dc != nullptr) {
                Paint(dc);
                EndPaint(window_, &paint);
            }
            return 0;
        }

        case WM_PRINT:
        case WM_PRINTCLIENT: {
            // Allows PrintWindow / accessibility capture tools to render the
            // vector panel even when another topmost window covers it.
            HDC dc = reinterpret_cast<HDC>(wParam);
            if (dc != nullptr) {
                Paint(dc);
                return 0;
            }
            break;
        }

        case WM_SIZE:
            UpdateRegion();
            InvalidateRect(window_, nullptr, FALSE);
            return 0;

        case WM_DPICHANGED:
            dpi_ = HIWORD(wParam);
            ApplyLayout(true);
            InvalidateRect(window_, nullptr, FALSE);
            return 0;

        case WM_MOUSEMOVE:
            HandleMouseMove(GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam));
            return 0;

        case WM_MOUSELEAVE:
            HandleMouseLeave();
            return 0;

        case WM_MOUSEWHEEL: {
            if (metricEditor_.active || vntEditor_.active) {
                return 0;
            }
            if (PageScrolls()) {
                const int delta = GET_WHEEL_DELTA_WPARAM(wParam);
                if (delta != 0) {
                    ScrollContent(-static_cast<float>(delta) /
                                  static_cast<float>(WHEEL_DELTA) * 96.0f);
                }
                return 0;
            }
            break;
        }

        case WM_LBUTTONUP:
            HandleClick(GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam));
            return 0;

        case WM_SETCURSOR:
            if (LOWORD(lParam) == HTCLIENT && hoverCommand_ != 0) {
                SetCursor(LoadCursorW(nullptr, IDC_HAND));
                return TRUE;
            }
            break;

        case WM_KEYDOWN:
            if (vntEditor_.active) {
                if (wParam == VK_ESCAPE) {
                    CancelVntProfileEditor();
                } else if (wParam == VK_RETURN) {
                    SubmitVntProfileEditor();
                } else if (wParam == VK_BACK) {
                    const int focus = vntEditor_.focus;
                    if (focus >= 0 && focus < kVntEditorFieldCount &&
                        !vntEditor_.fields[static_cast<std::size_t>(focus)].empty()) {
                        vntEditor_.fields[static_cast<std::size_t>(focus)].pop_back();
                        vntEditor_.error.clear();
                        if (window_ != nullptr) {
                            InvalidateRect(window_, nullptr, FALSE);
                        }
                    }
                } else if (wParam == VK_TAB) {
                    MoveVntEditorFocus((GetKeyState(VK_SHIFT) & 0x8000) != 0 ? -1 : 1);
                } else if (wParam == VK_DOWN) {
                    MoveVntEditorFocus(1);
                } else if (wParam == VK_UP) {
                    MoveVntEditorFocus(-1);
                }
                return 0;
            }
            if (metricEditor_.active) {
                if (wParam == VK_ESCAPE) {
                    CancelInterfaceMetricEditor();
                } else if (wParam == VK_RETURN) {
                    SubmitInterfaceMetricEditor();
                } else if (wParam == VK_BACK) {
                    if (!metricEditor_.input.empty()) {
                        metricEditor_.input.pop_back();
                        metricEditor_.error.clear();
                        if (window_ != nullptr) {
                            InvalidateRect(window_, nullptr, FALSE);
                        }
                    }
                }
                // TranslateMessage has already queued WM_CHAR for printable
                // keys; suppressing further default handling prevents the
                // page shortcuts and space-to-pause from firing.
                return 0;
            }
            if (PageScrolls()) {
                if (wParam == VK_NEXT) {
                    ScrollContent(440.0f);
                    return 0;
                }
                if (wParam == VK_PRIOR) {
                    ScrollContent(-440.0f);
                    return 0;
                }
                if (wParam == VK_DOWN) {
                    ScrollContent(48.0f);
                    return 0;
                }
                if (wParam == VK_UP) {
                    ScrollContent(-48.0f);
                    return 0;
                }
                if (wParam == VK_HOME) {
                    ScrollContent(-1000000.0f);
                    return 0;
                }
                if (wParam == VK_END) {
                    ScrollContent(1000000.0f);
                    return 0;
                }
            }
            if (wParam == VK_ESCAPE) {
                if (page_ == FlyoutPage::Main) {
                    Hide();
                } else {
                    GoBack();
                }
                return 0;
            }
            if (wParam == VK_SPACE) {
                PostAction(static_cast<int>(ui::Action::TogglePause));
                return 0;
            }
            break;

        case WM_CHAR:
            if (vntEditor_.active) {
                HandleVntEditorChar(static_cast<wchar_t>(wParam));
                return 0;
            }
            if (metricEditor_.active) {
                const wchar_t ch = static_cast<wchar_t>(wParam);
                if (ch >= L'0' && ch <= L'9') {
                    // Allow more than four digits so an accidental "10000"
                    // is rejected by validation instead of silently becoming
                    // another valid metric halfway through typing.
                    if (metricEditor_.input.size() < 9) {
                        metricEditor_.input.push_back(ch);
                    }
                    metricEditor_.error.clear();
                    if (window_ != nullptr) {
                        InvalidateRect(window_, nullptr, FALSE);
                    }
                }
                return 0;
            }
            break;

        case WM_CLOSE:
            Hide();
            return 0;

        case WM_DESTROY:
            return 0;

        case WM_NCDESTROY: {
            const LRESULT result = DefWindowProcW(window_, message, wParam, lParam);
            window_ = nullptr;
            return result;
        }

        default:
            break;
    }
    return DefWindowProcW(window_, message, wParam, lParam);
}

void Flyout::Paint(HDC dc) {
    RECT client{};
    GetClientRect(window_, &client);
    const int pixelWidth = client.right - client.left;
    const int pixelHeight = client.bottom - client.top;
    if (pixelWidth <= 0 || pixelHeight <= 0) {
        return;
    }

    // Compose shapes and ClearType text off-screen, then present once. Drawing
    // ClearType straight onto the window after the GDI+ image produced two
    // separate surface updates per paint and was visible as a ~1 Hz flash.
    HDC backDc = CreateCompatibleDC(dc);
    HBITMAP backBitmap =
        backDc != nullptr ? CreateCompatibleBitmap(dc, pixelWidth, pixelHeight) : nullptr;
    HGDIOBJ previousBackBitmap = nullptr;
    if (backBitmap != nullptr) {
        previousBackBitmap = SelectObject(backDc, backBitmap);
    } else {
        if (backDc != nullptr) {
            DeleteDC(backDc);
            backDc = nullptr;
        }
    }
    HDC textDc = backDc != nullptr ? backDc : dc;

    Gdiplus::Bitmap bitmap(pixelWidth, pixelHeight, PixelFormat32bppPARGB);
    const float scale = static_cast<float>(dpi_) / 96.0f;

    // The opaque flyout draws all text with native GDI ClearType. GDI+ text
    // aliasing looked thin and fuzzy at non-integer DPI scales. Text operations
    // are collected while shapes render, then flushed into the same off-screen
    // buffer before a single BitBlt to the window.
    paint::BeginGdiTextPass(textDc, scale);
    struct TextPassGuard {
        ~TextPassGuard() { paint::CancelGdiTextPass(); }
    } textPassGuard;

    {
        // GDI+ requires its Graphics object to be flushed and destroyed before
        // the bitmap is drawn as a source into backDc below.
        Gdiplus::Graphics graphics(&bitmap);
        graphics.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
        graphics.SetTextRenderingHint(Gdiplus::TextRenderingHintAntiAliasGridFit);
        graphics.SetPageUnit(Gdiplus::UnitPixel);
        graphics.ScaleTransform(scale, scale);

        if (PageScrolls()) {
            const float panelHeight = static_cast<float>(pixelHeight) / scale;
            const float maxScroll =
                page_ == FlyoutPage::Vnt
                    ? VntMaximumScroll(vnt_, panelHeight)
                    : NetworkMaximumScroll(snapshot_, panelHeight);
            contentScroll_ = std::clamp(contentScroll_, 0.0f, maxScroll);
        }
        static const SampleHistory kEmptyHistory;
        const FlyoutRenderInput input{graphics,
                                      pixelWidth,
                                      pixelHeight,
                                      scale,
                                      snapshot_,
                                      history_ != nullptr ? *history_ : kEmptyHistory,
                                      settings_,
                                      hardware_,
                                      vnt_,
                                      page_,
                                      detailGpu_,
                                      gpuRowSlots_,
                                      paused_,
                                      lightTheme_,
                                      GapThresholdSeconds(),
                                      contentScroll_,
                                      hoverCommand_,
                                      hoverValue_,
                                      &metricEditor_,
                                      &vntEditor_};
        RenderFlyout(input, hitTargets_);
        graphics.Flush();
    }

    if (backBitmap != nullptr) {
        {
            Gdiplus::Graphics target(backDc);
            target.DrawImage(&bitmap, 0, 0);
            target.Flush();
        }
        paint::FlushGdiTextPass();
        BitBlt(dc, 0, 0, pixelWidth, pixelHeight, backDc, 0, 0, SRCCOPY);
        SelectObject(backDc, previousBackBitmap);
        DeleteObject(backBitmap);
        DeleteDC(backDc);
    } else {
        // Allocation fallback: still functional, but may expose the intermediate
        // frame. The desktop normally has enough GDI bitmap memory for one panel.
        {
            Gdiplus::Graphics target(dc);
            target.DrawImage(&bitmap, 0, 0);
            target.Flush();
        }
        paint::FlushGdiTextPass();
    }
}

}  // namespace wm
