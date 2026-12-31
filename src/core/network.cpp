#include "core/network.h"
#include "core/network_control.h"

#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <iphlpapi.h>
#include <ipifcons.h>
#include <netioapi.h>

#include <algorithm>
#include <string>
#include <utility>

namespace wm {
namespace {

constexpr double kMinimumRateIntervalSeconds = 0.2;

void AddUniqueAddress(std::vector<std::wstring>& addresses, std::wstring address) {
    if (std::find(addresses.begin(), addresses.end(), address) == addresses.end()) {
        addresses.push_back(std::move(address));
    }
}

void CollectUnicastAddresses(const IP_ADAPTER_ADDRESSES* adapter, NetworkInterfaceSample& nic) {
    for (PIP_ADAPTER_UNICAST_ADDRESS unicast = adapter->FirstUnicastAddress;
         unicast != nullptr; unicast = unicast->Next) {
        if (unicast->Address.lpSockaddr == nullptr ||
            unicast->DadState != IpDadStatePreferred || unicast->ValidLifetime == 0) {
            continue;
        }

        const SOCKADDR* sockaddr = unicast->Address.lpSockaddr;
        wchar_t text[128]{};
        if (sockaddr->sa_family == AF_INET) {
            const auto* ipv4 = reinterpret_cast<const SOCKADDR_IN*>(sockaddr);
            if (InetNtopW(AF_INET, &ipv4->sin_addr, text, _countof(text)) == nullptr) {
                continue;
            }
            AddUniqueAddress(nic.ipv4Addresses, text);
        } else if (sockaddr->sa_family == AF_INET6) {
            const auto* ipv6 = reinterpret_cast<const SOCKADDR_IN6*>(sockaddr);
            if (InetNtopW(AF_INET6, &ipv6->sin6_addr, text, _countof(text)) == nullptr) {
                continue;
            }
            std::wstring address = text;
            if (ipv6->sin6_scope_id != 0) {
                address += L"%";
                address += std::to_wstring(ipv6->sin6_scope_id);
            }
            AddUniqueAddress(nic.ipv6Addresses, std::move(address));
        }
    }
}

bool QueryQpc(std::uint64_t& value) {
    LARGE_INTEGER counter{};
    if (!QueryPerformanceCounter(&counter)) {
        return false;
    }
    value = static_cast<std::uint64_t>(counter.QuadPart);
    return true;
}

struct MibTableHolder {
    PMIB_IF_TABLE2 table = nullptr;

    ~MibTableHolder() {
        if (table != nullptr) {
            FreeMibTable(table);
        }
    }
};

}  // namespace

NetworkCollector::NetworkCollector() {
    LARGE_INTEGER frequency{};
    if (QueryPerformanceFrequency(&frequency) && frequency.QuadPart > 0) {
        qpcFrequency_ = static_cast<double>(frequency.QuadPart);
    }
}

NetworkSample NetworkCollector::Sample(bool active, bool fullMetadata) {
    NetworkSample sample;
    if (!active) {
        baselines_.clear();
        metadataCache_.clear();
        return sample;
    }

    sample.sampled = true;

    const ULONG kAddressFlags =
        GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER |
        (fullMetadata ? 0UL : static_cast<ULONG>(GAA_FLAG_SKIP_UNICAST));
    PIP_ADAPTER_ADDRESSES adapters = nullptr;
    ULONG requiredSize = 16384;
    bool haveAdapters = false;
    for (int attempt = 0; attempt < 4; ++attempt) {
        if (addressBuffer_.size() < requiredSize) {
            addressBuffer_.resize(requiredSize);
        }
        ULONG bufferLength = static_cast<ULONG>(addressBuffer_.size());
        adapters = reinterpret_cast<PIP_ADAPTER_ADDRESSES>(addressBuffer_.data());
        const ULONG status =
            GetAdaptersAddresses(AF_UNSPEC, kAddressFlags, nullptr, adapters, &bufferLength);
        if (status == NO_ERROR) {
            haveAdapters = true;
            break;
        }
        if (status != ERROR_BUFFER_OVERFLOW || bufferLength <= addressBuffer_.size()) {
            return sample;
        }
        requiredSize = bufferLength;
    }
    if (!haveAdapters || adapters == nullptr) {
        return sample;
    }

    MibTableHolder table;
    if (GetIfTable2(&table.table) != NO_ERROR || table.table == nullptr) {
        return sample;
    }

    std::unordered_map<std::uint64_t, const MIB_IF_ROW2*> rows;
    rows.reserve(table.table->NumEntries);
    for (ULONG i = 0; i < table.table->NumEntries; ++i) {
        const MIB_IF_ROW2& row = table.table->Table[i];
        rows.emplace(row.InterfaceLuid.Value, &row);
    }

    std::uint64_t qpc = 0;
    const bool qpcOk = QueryQpc(qpc);
    if (!qpcOk) {
        baselines_.clear();
    }
    std::unordered_map<std::uint64_t, Baseline> nextBaselines;
    nextBaselines.reserve(baselines_.size() + 8);
    std::unordered_map<std::uint64_t, Metadata> nextMetadata;
    if (fullMetadata) {
        nextMetadata.reserve(metadataCache_.size() + 8);
    }

    sample.interfaces.reserve(rows.size());
    for (PIP_ADAPTER_ADDRESSES adapter = adapters; adapter != nullptr; adapter = adapter->Next) {
        if (adapter->IfType == IF_TYPE_SOFTWARE_LOOPBACK || adapter->Luid.Value == 0) {
            continue;
        }
        const auto rowIt = rows.find(adapter->Luid.Value);
        if (rowIt == rows.end() || rowIt->second == nullptr) {
            continue;
        }
        const MIB_IF_ROW2& row = *rowIt->second;
        if (row.InterfaceAndOperStatusFlags.FilterInterface) {
            continue;
        }

        const wchar_t* friendly =
            adapter->FriendlyName != nullptr ? adapter->FriendlyName : L"";
        const wchar_t* description =
            adapter->Description != nullptr ? adapter->Description : L"";

        NetworkInterfaceSample nic;
        nic.luid = adapter->Luid.Value;
        nic.name = friendly[0] != L'\0' ? friendly : description;
        nic.description = description[0] != L'\0' ? description : friendly;
        if (nic.name.empty()) {
            continue;
        }

        if (fullMetadata) {
            CollectUnicastAddresses(adapter, nic);
            const InterfaceMetricSet metrics = ReadInterfaceMetrics(nic.luid);
            nic.ipv4Metric = metrics.ipv4;
            nic.ipv6Metric = metrics.ipv6;
            nextMetadata[nic.luid] =
                Metadata{nic.ipv4Addresses, nic.ipv6Addresses, nic.ipv4Metric, nic.ipv6Metric};
        } else {
            // Lightweight taskbar path: reuse cached address/metric metadata
            // and only compute LUID, link status, hardware flag and octet deltas.
            const auto cached = metadataCache_.find(nic.luid);
            if (cached != metadataCache_.end()) {
                nic.ipv4Addresses = cached->second.ipv4Addresses;
                nic.ipv6Addresses = cached->second.ipv6Addresses;
                nic.ipv4Metric = cached->second.ipv4Metric;
                nic.ipv6Metric = cached->second.ipv6Metric;
            }
        }

        nic.connected = row.OperStatus == IfOperStatusUp &&
                        row.MediaConnectState == MediaConnectStateConnected;
        nic.hardware = row.InterfaceAndOperStatusFlags.HardwareInterface != 0;
        if (nic.connected && qpcOk) {
            const auto previous = baselines_.find(nic.luid);
            if (previous != baselines_.end() && qpc > previous->second.qpc) {
                const double elapsedSeconds =
                    static_cast<double>(qpc - previous->second.qpc) / qpcFrequency_;
                // A wake event can cause a catch-up sample immediately after a
                // regular one. Do not turn a millisecond-sized interval into a
                // noisy, huge rate; update the baseline and wait for the next
                // regular sample instead.
                if (elapsedSeconds >= kMinimumRateIntervalSeconds) {
                    nic.ratesValid = ComputeNetworkRate(
                        previous->second.receiveOctets, previous->second.transmitOctets,
                        row.InOctets, row.OutOctets, elapsedSeconds,
                        nic.receiveBytesPerSecond, nic.transmitBytesPerSecond);
                }
            }
            nextBaselines[nic.luid] = Baseline{row.InOctets, row.OutOctets, qpc};
        }
        sample.interfaces.push_back(std::move(nic));
    }

    if (qpcOk) {
        baselines_.swap(nextBaselines);
    }
    if (fullMetadata) {
        metadataCache_.swap(nextMetadata);
    }

    std::sort(sample.interfaces.begin(), sample.interfaces.end(),
              [](const NetworkInterfaceSample& a, const NetworkInterfaceSample& b) {
                  if (a.connected != b.connected) {
                      return a.connected;
                  }
                  return a.luid < b.luid;
              });
    return sample;
}

}  // namespace wm
