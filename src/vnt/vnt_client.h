#pragma once

#include "core/vnt_types.h"
#include "vnt/vnt_api.h"
#include "vnt/vnt_service.h"

#include <windows.h>

#include <condition_variable>
#include <deque>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace wm::vnt {

// Background controller for the embedded vnt2_web service. The UI thread only
// posts non-blocking commands and reads immutable snapshots; every HTTP call,
// profile sync, process start/stop and state transition happens on its worker
// thread. Changes are announced with PostMessage(notifyWindow, notifyMessage).
class VntClient {
public:
    VntClient(HWND notifyWindow, UINT notifyMessage);
    ~VntClient();

    VntClient(const VntClient&) = delete;
    VntClient& operator=(const VntClient&) = delete;

    void Start();
    void Stop();

    // Commands (safe to call from the UI thread).
    void SetProfiles(std::vector<VntProfile> profiles);
    void SetWatchActive(bool active);
    void RequestStart(VntProfile profile);
    void RequestStop(std::wstring id);
    void RequestRestart(VntProfile profile);
    void RequestDelete(std::wstring id);

    VntClientSnapshot Latest() const;

private:
    enum class CommandType { SyncProfiles, SetWatch, Start, Restart, Stop, Delete };

    struct Command {
        CommandType type = CommandType::SyncProfiles;
        std::vector<VntProfile> profiles;
        VntProfile profile;
        std::wstring id;
        bool watch = false;
    };

    void Post(Command command);
    void WorkerLoop();
    void HandleCommand(const Command& command);
    void HandleSyncProfiles(const std::vector<VntProfile>& profiles);
    void HandleWatch(bool active);
    void HandleStart(const VntProfile& profile, bool restart);
    void HandleStop(const std::wstring& id);
    void HandleDelete(const std::wstring& id);
    bool EnsureService(std::wstring* error);
    void StopService();
    void Poll();
    void UpdateConfigChangedFlags();

    VntProfile* FindProfile(const std::wstring& id);
    const VntProfile* FindProfile(const std::wstring& id) const;
    VntProfileStatus& StatusFor(const std::wstring& id);
    VntProfileStatus BuildStatusFromInfo(const VntProfile& profile, const VntInfo& info) const;
    bool CurrentTomlDiffers(const std::wstring& id, const VntProfile& profile) const;

    void Publish();

    HWND notifyWindow_ = nullptr;
    UINT notifyMessage_ = 0;

    VntService service_;
    std::unique_ptr<VntApi> api_;

    // Worker-thread state only.
    std::vector<VntProfile> profiles_;
    std::vector<VntInstanceStatus> statuses_;
    std::vector<std::pair<std::wstring, std::string>> startedToml_;
    std::wstring lastServiceError_;
    bool watchActive_ = false;
    ULONGLONG idleSinceMs_ = 0;

    std::mutex queueMutex_;
    std::condition_variable queueCv_;
    std::deque<Command> commands_;
    bool stopRequested_ = false;

    std::thread thread_;
    mutable std::mutex snapshotMutex_;
    VntClientSnapshot snapshot_;
};

}  // namespace wm::vnt
