#include "core/vnt_state.h"

namespace wm {

bool VntPhaseActive(VntPhase phase) {
    return phase == VntPhase::Starting || phase == VntPhase::Online || phase == VntPhase::Offline;
}

VntSnapshot BuildVntSnapshot(const std::vector<VntProfile>& profiles,
                             const VntClientSnapshot& client) {
    VntSnapshot snapshot;
    snapshot.serviceRunning = client.serviceRunning;
    snapshot.serviceStarting = client.serviceStarting;
    snapshot.serviceError = client.serviceError;
    snapshot.entries.reserve(profiles.size());
    for (const VntProfile& profile : profiles) {
        VntEntry entry;
        entry.profile = profile;
        for (const VntInstanceStatus& instance : client.instances) {
            if (instance.id == profile.id) {
                entry.status = instance.status;
                break;
            }
        }
        snapshot.entries.push_back(std::move(entry));
    }
    return snapshot;
}

}  // namespace wm
