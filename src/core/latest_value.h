#pragma once

#include <mutex>

namespace wm {

// Stores the most recent snapshot. Sampling runs at 1 Hz and the snapshot is
// tiny, so a short critical section is cheaper (and much easier to verify)
// than a hand-written lock-free ring.
template <typename T>
class LatestValue {
public:
    void Write(const T& value) {
        std::lock_guard<std::mutex> lock(mutex_);
        value_ = value;
    }

    T Read() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return value_;
    }

private:
    mutable std::mutex mutex_;
    T value_{};
};

}  // namespace wm
