#pragma once

#include "core/hardware_types.h"

#include <memory>

namespace wm {

// Publishes the one-shot background WMI inventory. App creates and owns the
// service; views receive the published read-only value as an input instead of
// querying it while painting. The worker shares its state with this object so
// shutdown never has to wait for a potentially blocked WMI provider.
class HardwareInventory {
public:
    HardwareInventory();
    ~HardwareInventory();

    HardwareInventory(const HardwareInventory&) = delete;
    HardwareInventory& operator=(const HardwareInventory&) = delete;

    // Starts the single collection worker. Returns false if it was already
    // started or if the worker thread could not be created.
    bool Start();

    // Never queries WMI and returns nullptr until the worker has published a
    // result. Returns a shared snapshot pointer so the caller owns lifetime
    // independently of the inventory state lock.
    std::shared_ptr<const HardwareInfo> TryGet() const;

private:
    struct State;
    std::shared_ptr<State> state_;
    bool started_ = false;
};

}  // namespace wm
