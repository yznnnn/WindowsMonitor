#include "vnt/vnt_client.h"

#include "core/vnt_profile.h"
#include "core/vnt_state.h"

#include <algorithm>
#include <chrono>
#include <cwctype>

namespace wm::vnt {
namespace {

constexpr ULONGLONG kPollIntervalMs = 1000;
constexpr ULONGLONG kIdleServiceTimeoutMs = 5 * 60 * 1000;

constexpr wchar_t kStatusStarting[] = L"starting";
constexpr wchar_t kStatusRunning[] = L"running";
constexpr wchar_t kStatusStopped[] = L"stopped";

bool SameStatus(const VntProfileStatus& a, const VntProfileStatus& b) {
    return a.phase == b.phase && a.detail == b.detail && a.virtualIp == b.virtualIp &&
           a.rttMs == b.rttMs && a.onlineClients == b.onlineClients &&
           a.directClients == b.directClients && a.encrypted == b.encrypted &&
           a.configChanged == b.configChanged;
}

bool SameSnapshot(const VntClientSnapshot& a, const VntClientSnapshot& b) {
    if (a.serviceRunning != b.serviceRunning || a.serviceStarting != b.serviceStarting ||
        a.serviceError != b.serviceError || a.instances.size() != b.instances.size()) {
        return false;
    }
    for (std::size_t i = 0; i < a.instances.size(); ++i) {
        if (a.instances[i].id != b.instances[i].id ||
            !SameStatus(a.instances[i].status, b.instances[i].status)) {
            return false;
        }
    }
    return true;
}

bool EqualsIgnoreCase(const std::wstring& a, const wchar_t* b) {
    const std::size_t length = std::char_traits<wchar_t>::length(b);
    if (a.size() != length) {
        return false;
    }
    for (std::size_t i = 0; i < length; ++i) {
        if (std::towlower(a[i]) != std::towlower(b[i])) {
            return false;
        }
    }
    return true;
}

}  // namespace

VntClient::VntClient(HWND notifyWindow, UINT notifyMessage)
    : notifyWindow_(notifyWindow), notifyMessage_(notifyMessage) {}

VntClient::~VntClient() {
    Stop();
}

void VntClient::Start() {
    if (thread_.joinable()) {
        return;
    }
    {
        std::lock_guard<std::mutex> lock(queueMutex_);
        stopRequested_ = false;
    }
    thread_ = std::thread(&VntClient::WorkerLoop, this);
}

void VntClient::Stop() {
    {
        std::lock_guard<std::mutex> lock(queueMutex_);
        stopRequested_ = true;
    }
    queueCv_.notify_all();
    if (thread_.joinable()) {
        thread_.join();
    }
}

VntClientSnapshot VntClient::Latest() const {
    std::lock_guard<std::mutex> lock(snapshotMutex_);
    return snapshot_;
}

void VntClient::Post(Command command) {
    {
        std::lock_guard<std::mutex> lock(queueMutex_);
        if (stopRequested_) {
            return;
        }
        commands_.push_back(std::move(command));
    }
    queueCv_.notify_all();
}

void VntClient::SetProfiles(std::vector<VntProfile> profiles) {
    Command command;
    command.type = CommandType::SyncProfiles;
    command.profiles = std::move(profiles);
    Post(std::move(command));
}

void VntClient::SetWatchActive(bool active) {
    Command command;
    command.type = CommandType::SetWatch;
    command.watch = active;
    Post(std::move(command));
}

void VntClient::RequestStart(VntProfile profile) {
    Command command;
    command.type = CommandType::Start;
    command.profile = std::move(profile);
    Post(std::move(command));
}

void VntClient::RequestStop(std::wstring id) {
    Command command;
    command.type = CommandType::Stop;
    command.id = std::move(id);
    Post(std::move(command));
}

void VntClient::RequestRestart(VntProfile profile) {
    Command command;
    command.type = CommandType::Restart;
    command.profile = std::move(profile);
    Post(std::move(command));
}

void VntClient::RequestDelete(std::wstring id) {
    Command command;
    command.type = CommandType::Delete;
    command.id = std::move(id);
    Post(std::move(command));
}

VntProfile* VntClient::FindProfile(const std::wstring& id) {
    for (VntProfile& profile : profiles_) {
        if (profile.id == id) {
            return &profile;
        }
    }
    return nullptr;
}

const VntProfile* VntClient::FindProfile(const std::wstring& id) const {
    for (const VntProfile& profile : profiles_) {
        if (profile.id == id) {
            return &profile;
        }
    }
    return nullptr;
}

VntProfileStatus& VntClient::StatusFor(const std::wstring& id) {
    for (VntInstanceStatus& entry : statuses_) {
        if (entry.id == id) {
            return entry.status;
        }
    }
    VntInstanceStatus entry;
    entry.id = id;
    statuses_.push_back(std::move(entry));
    return statuses_.back().status;
}

bool VntClient::CurrentTomlDiffers(const std::wstring& id, const VntProfile& profile) const {
    for (const auto& [startedId, toml] : startedToml_) {
        if (startedId == id) {
            return toml != SerializeVntProfileToml(profile);
        }
    }
    return false;
}

void VntClient::UpdateConfigChangedFlags() {
    for (VntInstanceStatus& entry : statuses_) {
        const VntProfile* profile = FindProfile(entry.id);
        if (profile == nullptr) {
            continue;
        }
        if (VntPhaseActive(entry.status.phase)) {
            entry.status.configChanged = CurrentTomlDiffers(entry.id, *profile);
        } else {
            entry.status.configChanged = false;
        }
    }
}

VntProfileStatus VntClient::BuildStatusFromInfo(const VntProfile& profile, const VntInfo& info) const {
    VntProfileStatus status;
    status.phase = info.serverConnected ? VntPhase::Online : VntPhase::Offline;
    if (!info.ip.empty()) {
        status.virtualIp = info.ip;
        if (info.prefixLen > 0) {
            status.virtualIp += L"/" + std::to_wstring(info.prefixLen);
        }
    }
    status.rttMs = info.rttMs;
    status.onlineClients = info.onlineClients;
    status.directClients = info.directClients;
    status.encrypted = info.encrypted;
    status.configChanged = info.configChanged || CurrentTomlDiffers(profile.id, profile);
    return status;
}

bool VntClient::EnsureService(std::wstring* error) {
    if (service_.IsRunning() && api_ != nullptr) {
        return true;
    }
    api_.reset();
    startedToml_.clear();

    std::wstring startError;
    if (!service_.Start(&startError)) {
        lastServiceError_ = startError.empty() ? L"无法启动 VNT 服务" : startError;
        if (error != nullptr) {
            *error = lastServiceError_;
        }
        return false;
    }
    api_ = std::make_unique<VntApi>(L"127.0.0.1", service_.port(), service_.token());
    VntApiResult ping = api_->Version();
    if (!ping.ok) {
        lastServiceError_ = ping.message.empty() ? L"VNT 服务握手失败" : ping.message;
        if (error != nullptr) {
            *error = lastServiceError_;
        }
        api_.reset();
        service_.Stop();
        return false;
    }

    // Keep vnt_config in sync with the local profile list: drop configs whose
    // profile was removed and push every saved profile.
    std::vector<VntConfigSummary> existing;
    if (api_->ConfigList(existing).ok) {
        for (const VntConfigSummary& config : existing) {
            if (FindProfile(config.fileName) == nullptr) {
                api_->Dismiss(config.fileName);
                api_->DeleteConfig(config.fileName);
            }
        }
    }
    for (const VntProfile& profile : profiles_) {
        api_->SaveConfig(profile.id, SerializeVntProfileToml(profile));
    }

    lastServiceError_.clear();
    idleSinceMs_ = 0;
    return true;
}

void VntClient::StopService() {
    api_.reset();
    service_.Stop();
    startedToml_.clear();
    idleSinceMs_ = 0;
}

void VntClient::HandleSyncProfiles(const std::vector<VntProfile>& profiles) {
    profiles_ = profiles;
    std::vector<VntInstanceStatus> next;
    next.reserve(profiles_.size());
    for (const VntProfile& profile : profiles_) {
        VntInstanceStatus entry;
        entry.id = profile.id;
        bool found = false;
        for (const VntInstanceStatus& existing : statuses_) {
            if (existing.id == profile.id) {
                entry.status = existing.status;
                found = true;
                break;
            }
        }
        if (!found) {
            entry.status = VntProfileStatus{};
        }
        next.push_back(std::move(entry));
    }
    statuses_ = std::move(next);
    UpdateConfigChangedFlags();
}

void VntClient::HandleWatch(bool active) {
    watchActive_ = active;
    if (!watchActive_) {
        return;
    }
    idleSinceMs_ = 0;
    if (profiles_.empty() || service_.IsRunning()) {
        return;
    }
    std::wstring error;
    EnsureService(&error);
}

void VntClient::HandleStart(const VntProfile& profile, bool restart) {
    if (profile.id.empty()) {
        return;
    }
    if (VntProfile* existing = FindProfile(profile.id)) {
        *existing = profile;
    } else {
        profiles_.push_back(profile);
    }
    // Keep statuses_ aligned with profiles_ if the profile arrived here first.
    bool hasStatus = false;
    for (const VntInstanceStatus& entry : statuses_) {
        if (entry.id == profile.id) {
            hasStatus = true;
            break;
        }
    }
    if (!hasStatus) {
        VntInstanceStatus entry;
        entry.id = profile.id;
        statuses_.push_back(std::move(entry));
    }

    VntProfileStatus& starting = StatusFor(profile.id);
    starting = VntProfileStatus{};
    starting.phase = VntPhase::Starting;
    startedToml_.erase(
        std::remove_if(startedToml_.begin(), startedToml_.end(),
                       [&](const auto& item) { return item.first == profile.id; }),
        startedToml_.end());
    Publish();

    std::wstring serviceError;
    if (!EnsureService(&serviceError)) {
        VntProfileStatus& status = StatusFor(profile.id);
        status = VntProfileStatus{};
        status.phase = VntPhase::Error;
        status.detail = serviceError.empty() ? L"无法启动 VNT 服务" : serviceError;
        return;
    }
    const VntProfile* current = FindProfile(profile.id);
    const VntProfile source = current != nullptr ? *current : profile;
    const std::string toml = SerializeVntProfileToml(source);
    VntApiResult saved = api_->SaveConfig(source.id, toml);
    if (!saved.ok) {
        VntProfileStatus& status = StatusFor(source.id);
        status = VntProfileStatus{};
        status.phase = VntPhase::Error;
        status.detail = saved.message.empty() ? L"保存组网配置失败" : saved.message;
        return;
    }
    VntApiResult action = restart ? api_->Restart(source.id) : api_->Start(source.id);
    if (!action.ok) {
        VntProfileStatus& status = StatusFor(source.id);
        status = VntProfileStatus{};
        status.phase = VntPhase::Error;
        status.detail = action.message.empty() ? L"启动组网失败" : action.message;
        return;
    }
    // From here on, a failure is reported asynchronously via status + logs.
    startedToml_.erase(
        std::remove_if(startedToml_.begin(), startedToml_.end(),
                       [&](const auto& item) { return item.first == source.id; }),
        startedToml_.end());
    startedToml_.emplace_back(source.id, toml);
    idleSinceMs_ = 0;
}

void VntClient::HandleStop(const std::wstring& id) {
    if (id.empty()) {
        return;
    }
    if (api_ != nullptr && service_.IsRunning()) {
        api_->Stop(id);
        api_->Dismiss(id);
    }
    VntProfileStatus& status = StatusFor(id);
    status = VntProfileStatus{};
    startedToml_.erase(
        std::remove_if(startedToml_.begin(), startedToml_.end(),
                       [&](const auto& item) { return item.first == id; }),
        startedToml_.end());
    idleSinceMs_ = 0;
}

void VntClient::HandleDelete(const std::wstring& id) {
    if (id.empty()) {
        return;
    }
    if (api_ != nullptr && service_.IsRunning()) {
        api_->Stop(id);
        api_->Dismiss(id);
        api_->DeleteConfig(id);
    }
    profiles_.erase(
        std::remove_if(profiles_.begin(), profiles_.end(),
                       [&](const VntProfile& profile) { return profile.id == id; }),
        profiles_.end());
    statuses_.erase(
        std::remove_if(statuses_.begin(), statuses_.end(),
                       [&](const VntInstanceStatus& entry) { return entry.id == id; }),
        statuses_.end());
    startedToml_.erase(
        std::remove_if(startedToml_.begin(), startedToml_.end(),
                       [&](const auto& item) { return item.first == id; }),
        startedToml_.end());
}

void VntClient::HandleCommand(const Command& command) {
    switch (command.type) {
        case CommandType::SyncProfiles:
            HandleSyncProfiles(command.profiles);
            break;
        case CommandType::SetWatch:
            HandleWatch(command.watch);
            break;
        case CommandType::Start:
            HandleStart(command.profile, false);
            break;
        case CommandType::Restart:
            HandleStart(command.profile, true);
            break;
        case CommandType::Stop:
            HandleStop(command.id);
            break;
        case CommandType::Delete:
            HandleDelete(command.id);
            break;
    }
}

void VntClient::Poll() {
    if (!service_.IsRunning()) {
        if (api_ != nullptr) {
            api_.reset();
            service_.Stop();
            startedToml_.clear();
            lastServiceError_ = L"VNT 服务已退出";
            for (VntInstanceStatus& entry : statuses_) {
                if (VntPhaseActive(entry.status.phase)) {
                    entry.status = VntProfileStatus{};
                    entry.status.phase = VntPhase::Error;
                    entry.status.detail = lastServiceError_;
                }
            }
        }
        return;
    }
    if (api_ == nullptr) {
        return;
    }
    const auto anyActiveNow = [&]() {
        for (const VntInstanceStatus& entry : statuses_) {
            if (VntPhaseActive(entry.status.phase)) {
                return true;
            }
        }
        return false;
    };
    if (!anyActiveNow() && !watchActive_) {
        // Nothing is connected and the VNT page is hidden: only the idle
        // timer runs, with no loopback HTTP polling.
        const ULONGLONG now = GetTickCount64();
        if (idleSinceMs_ == 0) {
            idleSinceMs_ = now;
        } else if (now - idleSinceMs_ >= kIdleServiceTimeoutMs) {
            // Reclaim the embedded service process; the next action starts it again.
            StopService();
            lastServiceError_.clear();
        }
        return;
    }
    idleSinceMs_ = 0;
    if (profiles_.empty()) {
        return;
    }

    std::vector<VntInstanceSummary> instances;
    const VntApiResult listed = api_->Instances(instances);
    if (!listed.ok) {
        return;
    }
    const auto findInstance = [&](const std::wstring& id) -> const VntInstanceSummary* {
        for (const VntInstanceSummary& instance : instances) {
            if (instance.fileName == id) {
                return &instance;
            }
        }
        return nullptr;
    };

    for (const VntProfile& profile : profiles_) {
        VntProfileStatus& status = StatusFor(profile.id);
        const VntInstanceSummary* instance = findInstance(profile.id);
        if (status.phase == VntPhase::Starting) {
            std::wstring startState;
            const VntApiResult result = api_->StartStatus(profile.id, startState);
            if (!result.ok) {
                continue;
            }
            if (EqualsIgnoreCase(startState, kStatusRunning)) {
                VntInfo info;
                if (api_->Info(profile.id, info).ok) {
                    status = BuildStatusFromInfo(profile, info);
                }
            } else if (EqualsIgnoreCase(startState, kStatusStopped)) {
                std::wstring detail = service_.LastInstanceFailure(profile.id);
                if (detail.empty()) {
                    std::vector<VntLogLine> logs;
                    if (api_->Logs(profile.id, logs).ok) {
                        for (auto it = logs.rbegin(); it != logs.rend(); ++it) {
                            if (EqualsIgnoreCase(it->level, L"error") && !it->message.empty()) {
                                detail = it->message;
                                break;
                            }
                        }
                    }
                }
                status = VntProfileStatus{};
                status.phase = VntPhase::Error;
                status.detail = detail.empty() ? L"启动失败" : detail;
                api_->Dismiss(profile.id);
                startedToml_.erase(
                    std::remove_if(startedToml_.begin(), startedToml_.end(),
                                   [&](const auto& item) { return item.first == profile.id; }),
                    startedToml_.end());
            }
            continue;
        }
        if (VntPhaseActive(status.phase)) {
            if (instance == nullptr || EqualsIgnoreCase(instance->status, kStatusStopped)) {
                status = VntProfileStatus{};
                startedToml_.erase(
                    std::remove_if(startedToml_.begin(), startedToml_.end(),
                                   [&](const auto& item) { return item.first == profile.id; }),
                    startedToml_.end());
            } else {
                VntInfo info;
                if (api_->Info(profile.id, info).ok) {
                    status = BuildStatusFromInfo(profile, info);
                }
            }
            continue;
        }
        // Stopped/Error profiles: reflect an instance started outside this UI.
        if (instance != nullptr && EqualsIgnoreCase(instance->status, kStatusRunning)) {
            VntInfo info;
            if (api_->Info(profile.id, info).ok) {
                status = BuildStatusFromInfo(profile, info);
            }
        }
    }

    if (!anyActiveNow() && !watchActive_) {
        idleSinceMs_ = GetTickCount64();
    }
}

void VntClient::Publish() {
    VntClientSnapshot next;
    next.serviceRunning = api_ != nullptr && service_.IsRunning();
    next.serviceStarting = false;
    next.serviceError = next.serviceRunning ? std::wstring() : lastServiceError_;
    next.instances = statuses_;
    bool changed = false;
    {
        std::lock_guard<std::mutex> lock(snapshotMutex_);
        if (!SameSnapshot(snapshot_, next)) {
            snapshot_ = next;
            changed = true;
        }
    }
    if (changed && notifyWindow_ != nullptr && IsWindow(notifyWindow_) != FALSE) {
        PostMessageW(notifyWindow_, notifyMessage_, 0, 0);
    }
}

void VntClient::WorkerLoop() {
    ULONGLONG nextPoll = 0;
    for (;;) {
        std::deque<Command> local;
        {
            std::unique_lock<std::mutex> lock(queueMutex_);
            const auto ready = [&] { return stopRequested_ || !commands_.empty(); };
            while (!ready()) {
                const ULONGLONG now = GetTickCount64();
                if (now >= nextPoll) {
                    break;
                }
                const DWORD waitMs =
                    static_cast<DWORD>(std::min<ULONGLONG>(nextPoll - now, 500));
                queueCv_.wait_for(lock, std::chrono::milliseconds(waitMs), ready);
            }
            if (stopRequested_) {
                break;
            }
            local.swap(commands_);
        }
        for (const Command& command : local) {
            HandleCommand(command);
        }
        if (stopRequested_) {
            break;
        }
        Poll();
        Publish();
        const bool serviceAlive = api_ != nullptr && service_.IsRunning();
        nextPoll = GetTickCount64() + (serviceAlive ? kPollIntervalMs : 60000);
    }
    StopService();
    lastServiceError_.clear();
    for (VntInstanceStatus& entry : statuses_) {
        entry.status = VntProfileStatus{};
    }
    Publish();
}

}  // namespace wm::vnt
