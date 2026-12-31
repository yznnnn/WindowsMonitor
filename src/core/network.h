#pragma once

#include "core/metrics.h"

#include <cstdint>
#include <unordered_map>
#include <vector>

namespace wm {

struct NetworkSample {
    bool sampled = false;
    std::vector<NetworkInterfaceSample> interfaces;
};

// Collects real-time receive/transmit rates for each Windows network adapter.
// GetAdaptersAddresses supplies the user-visible adapter list (so WFP/QoS
// filter interfaces are not counted as extra NICs); GetIfTable2 supplies the
// 64-bit octet counters for each adapter LUID.
class NetworkCollector {
public:
    NetworkCollector();

    NetworkCollector(const NetworkCollector&) = delete;
    NetworkCollector& operator=(const NetworkCollector&) = delete;

    // fullMetadata=false (taskbar-only sampling) skips GetIpInterfaceEntry and
    // address string construction and reuses the last full metadata snapshot.
    NetworkSample Sample(bool active, bool fullMetadata = true);
    void InvalidateMetadataCache() { metadataCache_.clear(); }

private:
    struct Baseline {
        std::uint64_t receiveOctets = 0;
        std::uint64_t transmitOctets = 0;
        std::uint64_t qpc = 0;
    };

    struct Metadata {
        std::vector<std::wstring> ipv4Addresses;
        std::vector<std::wstring> ipv6Addresses;
        InterfaceMetric ipv4Metric;
        InterfaceMetric ipv6Metric;
    };

    std::vector<unsigned char> addressBuffer_;
    std::unordered_map<std::uint64_t, Baseline> baselines_;
    std::unordered_map<std::uint64_t, Metadata> metadataCache_;
    double qpcFrequency_ = 1.0;
};

}  // namespace wm
