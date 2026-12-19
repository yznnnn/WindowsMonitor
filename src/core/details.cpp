#include "core/details.h"

#include <dxgi.h>
#include <objbase.h>
#include <pdhmsg.h>

#include <algorithm>
#include <cwchar>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace wm {
namespace {

constexpr wchar_t kCoreCounterPath[] = L"\\Processor Information(*)\\% Processor Time";
constexpr wchar_t kGpuEngineCounterPath[] = L"\\GPU Engine(*)\\Utilization Percentage";
constexpr wchar_t kGpuDedicatedCounterPath[] = L"\\GPU Adapter Memory(*)\\Dedicated Usage";
constexpr wchar_t kGpuSharedCounterPath[] = L"\\GPU Adapter Memory(*)\\Shared Usage";

struct RawCounterItem {
    std::wstring name;
    double doubleValue = 0.0;
    long long largeValue = 0;
    bool valid = true;
};

bool IsValidCounterStatus(PDH_STATUS status) {
    return status == PDH_CSTATUS_VALID_DATA || status == PDH_CSTATUS_NEW_DATA;
}

std::vector<RawCounterItem> ReadCounterArray(PDH_HCOUNTER counter, DWORD format,
                                              bool includeInvalid = false) {
    std::vector<RawCounterItem> result;
    if (counter == nullptr) {
        return result;
    }

    DWORD bufferSize = 0;
    DWORD itemCount = 0;
    PDH_STATUS status = PdhGetFormattedCounterArrayW(counter, format, &bufferSize, &itemCount,
                                                      nullptr);
    if (status != static_cast<PDH_STATUS>(PDH_MORE_DATA) || bufferSize == 0) {
        return result;
    }

    std::vector<BYTE> buffer(bufferSize);
    auto* items = reinterpret_cast<PDH_FMT_COUNTERVALUE_ITEM_W*>(buffer.data());
    status = PdhGetFormattedCounterArrayW(counter, format, &bufferSize, &itemCount, items);
    if (status != ERROR_SUCCESS) {
        return result;
    }

    result.reserve(itemCount);
    for (DWORD i = 0; i < itemCount; ++i) {
        const PDH_FMT_COUNTERVALUE_ITEM_W& item = items[i];
        const bool valid = IsValidCounterStatus(item.FmtValue.CStatus);
        if (!valid && !includeInvalid) {
            continue;
        }
        RawCounterItem raw;
        raw.name = item.szName != nullptr ? item.szName : L"";
        raw.valid = valid;
        if (valid) {
            if ((format & PDH_FMT_LARGE) != 0) {
                raw.largeValue = item.FmtValue.largeValue;
            } else {
                raw.doubleValue = item.FmtValue.doubleValue;
            }
        }
        result.push_back(std::move(raw));
    }
    return result;
}

bool ParseLuid(const wchar_t* instanceName, std::uint32_t& high, std::uint32_t& low) {
    const wchar_t* position = wcsstr(instanceName, L"luid_0x");
    if (position == nullptr) {
        return false;
    }
    position += 7;  // skip "luid_0x"

    wchar_t* end = nullptr;
    const unsigned long parsedHigh = wcstoul(position, &end, 16);
    if (end == position || wcsncmp(end, L"_0x", 3) != 0) {
        return false;
    }
    position = end + 3;
    const unsigned long parsedLow = wcstoul(position, &end, 16);
    if (end == position) {
        return false;
    }

    high = static_cast<std::uint32_t>(parsedHigh);
    low = static_cast<std::uint32_t>(parsedLow);
    return true;
}

struct EngineTotal {
    std::size_t adapterIndex = 0;
    double sum = 0.0;
};

}  // namespace

bool ParseGpuLuid(const wchar_t* instanceName, std::uint32_t& high, std::uint32_t& low) {
    return ParseLuid(instanceName, high, low);
}

DetailsCollector::~DetailsCollector() {
    Close();
}

bool DetailsCollector::Open() {
    if (query_ != nullptr) {
        return true;
    }

    const HRESULT comResult = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    comInitialized_ = SUCCEEDED(comResult);

    if (PdhOpenQueryW(nullptr, 0, &query_) != ERROR_SUCCESS) {
        query_ = nullptr;
        if (comInitialized_) {
            CoUninitialize();
            comInitialized_ = false;
        }
        return false;
    }

    coreOk_ = PdhAddEnglishCounterW(query_, kCoreCounterPath, 0, &coreCounter_) == ERROR_SUCCESS;
    gpuEngineOk_ = PdhAddEnglishCounterW(query_, kGpuEngineCounterPath, 0, &gpuEngineCounter_) ==
                   ERROR_SUCCESS;
    gpuDedicatedOk_ = PdhAddEnglishCounterW(query_, kGpuDedicatedCounterPath, 0,
                                            &gpuDedicatedCounter_) == ERROR_SUCCESS;
    gpuSharedOk_ = PdhAddEnglishCounterW(query_, kGpuSharedCounterPath, 0, &gpuSharedCounter_) ==
                   ERROR_SUCCESS;

    if (!coreOk_ && !gpuEngineOk_ && !gpuDedicatedOk_ && !gpuSharedOk_) {
        Close();
        return false;
    }

    if (gpuEngineOk_ || gpuDedicatedOk_ || gpuSharedOk_) {
        EnumerateAdapters();
    }

    if (PdhCollectQueryData(query_) != ERROR_SUCCESS) {
        Close();
        return false;
    }
    return true;
}

void DetailsCollector::Close() {
    if (query_ != nullptr) {
        PdhCloseQuery(query_);
        query_ = nullptr;
    }
    coreCounter_ = nullptr;
    gpuEngineCounter_ = nullptr;
    gpuDedicatedCounter_ = nullptr;
    gpuSharedCounter_ = nullptr;
    coreOk_ = false;
    gpuEngineOk_ = false;
    gpuDedicatedOk_ = false;
    gpuSharedOk_ = false;
    adapters_.clear();

    if (comInitialized_) {
        CoUninitialize();
        comInitialized_ = false;
    }
}

void DetailsCollector::EnumerateAdapters() {
    adapters_.clear();

    IDXGIFactory1* factory = nullptr;
    if (FAILED(CreateDXGIFactory1(__uuidof(IDXGIFactory1),
                                  reinterpret_cast<void**>(&factory))) ||
        factory == nullptr) {
        return;
    }

    for (UINT index = 0;; ++index) {
        IDXGIAdapter1* adapter = nullptr;
        const HRESULT result = factory->EnumAdapters1(index, &adapter);
        if (result == DXGI_ERROR_NOT_FOUND) {
            break;
        }
        if (FAILED(result) || adapter == nullptr) {
            break;
        }

        DXGI_ADAPTER_DESC1 description{};
        if (SUCCEEDED(adapter->GetDesc1(&description)) &&
            (description.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) == 0) {
            GpuAdapterSample sample;
            sample.name = description.Description;
            sample.luidHigh = static_cast<std::uint32_t>(description.AdapterLuid.HighPart);
            sample.luidLow = description.AdapterLuid.LowPart;
            sample.dedicatedVideoMemoryBytes = description.DedicatedVideoMemory;
            adapters_.push_back(std::move(sample));
        }
        adapter->Release();
    }

    factory->Release();
}

int DetailsCollector::FindAdapter(std::uint32_t luidHigh, std::uint32_t luidLow) const {
    for (std::size_t i = 0; i < adapters_.size(); ++i) {
        if (adapters_[i].luidHigh == luidHigh && adapters_[i].luidLow == luidLow) {
            return static_cast<int>(i);
        }
    }
    return -1;
}

std::vector<double> DetailsCollector::ReadCoreSamples() {
    std::vector<double> cores;
    if (!coreOk_) {
        return cores;
    }

    struct CoreValue {
        unsigned long group = 0;
        unsigned long index = 0;
        double percent = 0.0;
    };
    std::vector<CoreValue> values;

    const std::vector<RawCounterItem> items =
        ReadCounterArray(coreCounter_, PDH_FMT_DOUBLE, true);
    values.reserve(items.size());
    for (const RawCounterItem& item : items) {
        std::wstring lower = item.name;
        if (!lower.empty()) {
            CharLowerBuffW(lower.data(), static_cast<DWORD>(lower.size()));
        }
        if (lower.find(L"_total") != std::wstring::npos) {
            continue;
        }

        const wchar_t* name = item.name.c_str();
        const wchar_t* comma = wcschr(name, L',');
        wchar_t* end = nullptr;
        unsigned long group = 0;
        unsigned long index = 0;
        if (comma != nullptr) {
            group = wcstoul(name, &end, 10);
            if (end == name) {
                continue;
            }
            index = wcstoul(comma + 1, &end, 10);
            if (end == comma + 1) {
                continue;
            }
        } else {
            index = wcstoul(name, &end, 10);
            if (end == name) {
                continue;
            }
        }
        values.push_back(
            {group, index, item.valid ? std::clamp(item.doubleValue, 0.0, 100.0) : 0.0});
    }

    std::sort(values.begin(), values.end(), [](const CoreValue& a, const CoreValue& b) {
        if (a.group != b.group) {
            return a.group < b.group;
        }
        return a.index < b.index;
    });
    cores.reserve(values.size());
    for (const CoreValue& value : values) {
        cores.push_back(value.percent);
    }
    return cores;
}

std::vector<GpuAdapterSample> DetailsCollector::ReadGpuSamples() {
    std::vector<GpuAdapterSample> result = adapters_;

    if (gpuEngineOk_) {
        std::unordered_map<std::wstring, EngineTotal> totals;
        const std::vector<RawCounterItem> items =
            ReadCounterArray(gpuEngineCounter_, PDH_FMT_DOUBLE | PDH_FMT_NOCAP100);
        for (const RawCounterItem& item : items) {
            std::uint32_t high = 0;
            std::uint32_t low = 0;
            if (!ParseLuid(item.name.c_str(), high, low)) {
                continue;
            }
            const int adapterIndex = FindAdapter(high, low);
            if (adapterIndex < 0) {
                continue;
            }
            const wchar_t* keyStart = wcsstr(item.name.c_str(), L"luid_0x");
            if (keyStart == nullptr) {
                continue;
            }
            EngineTotal& total = totals[std::wstring(keyStart)];
            total.adapterIndex = static_cast<std::size_t>(adapterIndex);
            total.sum += std::max(0.0, item.doubleValue);
        }

        for (const auto& entry : totals) {
            const EngineTotal& total = entry.second;
            if (total.adapterIndex >= result.size()) {
                continue;
            }
            GpuAdapterSample& adapter = result[total.adapterIndex];
            const double usage = std::clamp(total.sum, 0.0, 100.0);
            if (!adapter.utilizationValid || usage > adapter.utilizationPercent) {
                adapter.utilizationValid = true;
                adapter.utilizationPercent = usage;
            }
        }
    }

    auto accumulateMemory = [&](PDH_HCOUNTER counter, bool dedicated) {
        const std::vector<RawCounterItem> items = ReadCounterArray(counter, PDH_FMT_LARGE);
        for (const RawCounterItem& item : items) {
            std::uint32_t high = 0;
            std::uint32_t low = 0;
            if (!ParseLuid(item.name.c_str(), high, low)) {
                continue;
            }
            const int adapterIndex = FindAdapter(high, low);
            if (adapterIndex < 0) {
                continue;
            }
            GpuAdapterSample& adapter = result[static_cast<std::size_t>(adapterIndex)];
            const std::uint64_t bytes =
                item.largeValue > 0 ? static_cast<std::uint64_t>(item.largeValue) : 0;
            if (dedicated) {
                adapter.dedicatedUsageBytes += bytes;
            } else {
                adapter.sharedUsageBytes += bytes;
            }
            adapter.memoryValid = true;
        }
    };

    if (gpuDedicatedOk_) {
        accumulateMemory(gpuDedicatedCounter_, true);
    }
    if (gpuSharedOk_) {
        accumulateMemory(gpuSharedCounter_, false);
    }

    return result;
}

DetailsSample DetailsCollector::Sample(bool active) {
    DetailsSample sample;
    if (!active) {
        Close();
        return sample;
    }

    if (query_ == nullptr) {
        // Open() collects the initial PDH baseline. The next call reads values.
        if (!Open()) {
            // Tell the UI that details were attempted and are unavailable,
            // instead of leaving it in "sampling" forever.
            sample.sampled = true;
        }
        return sample;
    }

    if (PdhCollectQueryData(query_) != ERROR_SUCCESS) {
        Close();
        sample.sampled = true;
        return sample;
    }

    sample.sampled = true;
    if (coreOk_) {
        sample.cores = ReadCoreSamples();
    }
    if (gpuEngineOk_ || gpuDedicatedOk_ || gpuSharedOk_) {
        sample.gpus = ReadGpuSamples();
    }
    return sample;
}

}  // namespace wm
