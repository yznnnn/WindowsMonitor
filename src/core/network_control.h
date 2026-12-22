#pragma once

#include "core/interface_metric.h"

#include <cstdint>
#include <optional>

namespace wm {

struct InterfaceMetricSet {
    InterfaceMetric ipv4;
    InterfaceMetric ipv6;
};

struct InterfaceMetricChange {
    bool ok = false;
    // Win32 error code; zero on success.
    std::uint32_t error = 0;
    InterfaceMetricSet metrics;
};

// Reads the current IPv4 and IPv6 interface metrics for an adapter LUID.
// Missing/unavailable address families are reported through valid == false.
InterfaceMetricSet ReadInterfaceMetrics(std::uint64_t luid) noexcept;

// Changes the interface metric for every available address family on the
// adapter. A value returns the families to automatic metrics; a number sets a
// manual metric. The change is rolled back if one family cannot be updated.
InterfaceMetricChange ChangeInterfaceMetric(std::uint64_t luid,
                                            std::optional<std::uint32_t> metric) noexcept;

}  // namespace wm
