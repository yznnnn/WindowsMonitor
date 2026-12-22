#include "core/network_control.h"

#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <iphlpapi.h>
#include <netioapi.h>

namespace wm {
namespace {

struct InterfaceRow {
    MIB_IPINTERFACE_ROW row{};
    DWORD error = NO_ERROR;
    bool available = false;
};

InterfaceRow LoadInterfaceRow(std::uint64_t luid, ADDRESS_FAMILY family) noexcept {
    InterfaceRow result;
    result.row.Family = family;
    result.row.InterfaceLuid.Value = luid;
    result.error = GetIpInterfaceEntry(&result.row);
    result.available = result.error == NO_ERROR;
    return result;
}

InterfaceMetric MetricFromRow(const InterfaceRow& interfaceRow) {
    InterfaceMetric metric;
    if (!interfaceRow.available) {
        return metric;
    }
    metric.valid = true;
    metric.automatic = interfaceRow.row.UseAutomaticMetric != FALSE;
    metric.value = interfaceRow.row.Metric;
    return metric;
}

// SetIpInterfaceEntry expects a complete row obtained from
// GetIpInterfaceEntry; only the metric-related fields are changed here.
DWORD WriteMetric(const MIB_IPINTERFACE_ROW& original,
                  std::optional<std::uint32_t> metric) noexcept {
    MIB_IPINTERFACE_ROW row = original;
    if (metric.has_value()) {
        row.UseAutomaticMetric = FALSE;
        row.Metric = *metric;
    } else {
        row.UseAutomaticMetric = TRUE;
    }
    if (row.Family == AF_INET) {
        // IPv4 rejects a non-zero site prefix length on SetIpInterfaceEntry.
        row.SitePrefixLength = 0;
    }
    return SetIpInterfaceEntry(&row);
}

std::optional<std::uint32_t> OriginalSelection(const InterfaceRow& original) {
    if (original.row.UseAutomaticMetric != FALSE) {
        return std::nullopt;
    }
    return original.row.Metric;
}

}  // namespace

InterfaceMetricSet ReadInterfaceMetrics(std::uint64_t luid) noexcept {
    InterfaceMetricSet metrics;
    metrics.ipv4 = MetricFromRow(LoadInterfaceRow(luid, AF_INET));
    metrics.ipv6 = MetricFromRow(LoadInterfaceRow(luid, AF_INET6));
    return metrics;
}

InterfaceMetricChange ChangeInterfaceMetric(std::uint64_t luid,
                                            std::optional<std::uint32_t> metric) noexcept {
    InterfaceMetricChange result;
    if (luid == 0 ||
        (metric.has_value() && (*metric < kMinInterfaceMetric || *metric > kMaxInterfaceMetric))) {
        result.error = ERROR_INVALID_PARAMETER;
        return result;
    }

    const InterfaceRow ipv4 = LoadInterfaceRow(luid, AF_INET);
    const InterfaceRow ipv6 = LoadInterfaceRow(luid, AF_INET6);
    if (!ipv4.available && !ipv6.available) {
        result.error = ipv4.error != NO_ERROR ? ipv4.error : ipv6.error;
        if (result.error == NO_ERROR) {
            result.error = ERROR_NOT_FOUND;
        }
        return result;
    }

    bool changedIpv4 = false;
    bool changedIpv6 = false;
    DWORD error = NO_ERROR;
    if (ipv4.available) {
        error = WriteMetric(ipv4.row, metric);
        changedIpv4 = error == NO_ERROR;
    }
    if (error == NO_ERROR && ipv6.available) {
        error = WriteMetric(ipv6.row, metric);
        changedIpv6 = error == NO_ERROR;
    }

    if (error != NO_ERROR) {
        // Never leave half of a dual-stack adapter on the new policy. The
        // original error remains the reported failure even if rollback fails;
        // the caller re-reads both families to show the actual system state.
        if (changedIpv6) {
            WriteMetric(ipv6.row, OriginalSelection(ipv6));
        }
        if (changedIpv4) {
            WriteMetric(ipv4.row, OriginalSelection(ipv4));
        }
        result.error = error;
        result.metrics = ReadInterfaceMetrics(luid);
        return result;
    }

    result.ok = true;
    result.metrics = ReadInterfaceMetrics(luid);
    return result;
}

}  // namespace wm
