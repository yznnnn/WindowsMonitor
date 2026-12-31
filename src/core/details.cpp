#include "core/details.h"

#include <dxgi.h>
#include <objbase.h>
#include <pdhmsg.h>
#include <setupapi.h>

#include <algorithm>
#include <cstring>
#include <cwchar>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace wm {

struct RawCounterItem {
    std::wstring name;
    double doubleValue = 0.0;
    long long largeValue = 0;
    bool valid = true;
};

namespace {

constexpr wchar_t kCoreCounterPath[] = L"\\Processor Information(*)\\% Processor Time";
constexpr wchar_t kGpuEngineCounterPath[] = L"\\GPU Engine(*)\\Utilization Percentage";
constexpr wchar_t kGpuDedicatedCounterPath[] = L"\\GPU Adapter Memory(*)\\Dedicated Usage";
constexpr wchar_t kGpuSharedCounterPath[] = L"\\GPU Adapter Memory(*)\\Shared Usage";

// Display adapters expose their DXGI LUID and installed driver version through
// the SetupAPI device property store. The LUID property is not named in the
// public SDK headers, but is the same property used to associate a PnP display
// device with its DXGI adapter.
constexpr GUID kDisplayClassGuid = {
    0x4d36e968, 0xe325, 0x11ce, {0xbf, 0xc1, 0x08, 0x00, 0x2b, 0xe1, 0x03, 0x18}};
constexpr DEVPROPKEY kDisplayAdapterLuidProperty = {
    {0x60b193cb, 0x5276, 0x4d0f, {0x96, 0xfc, 0xf1, 0x73, 0xab, 0xad, 0x3e, 0xc6}}, 2};
constexpr DEVPROPKEY kDisplayDriverVersionProperty = {
    {0xa8b865dd, 0x2e3d, 0x4094, {0xad, 0x97, 0xe5, 0x93, 0xa7, 0x0c, 0x75, 0xd6}}, 3};
constexpr std::uint32_t kNvidiaVendorId = 0x10DE;

bool IsValidCounterStatus(PDH_STATUS status) {
    return status == PDH_CSTATUS_VALID_DATA || status == PDH_CSTATUS_NEW_DATA;
}

// Fills result in place (reusing vector and wstring capacity) from a shared
// byte buffer. Skips invalid items unless includeInvalid is set.
void ReadCounterArray(PDH_HCOUNTER counter, DWORD format, std::vector<BYTE>& buffer,
                      std::vector<RawCounterItem>& result,
                      bool includeInvalid = false) {
    if (counter == nullptr) {
        return;
    }

    DWORD bufferSize = 0;
    DWORD itemCount = 0;
    PDH_STATUS status = PdhGetFormattedCounterArrayW(counter, format, &bufferSize, &itemCount,
                                                      nullptr);
    if (status != static_cast<PDH_STATUS>(PDH_MORE_DATA) || bufferSize == 0) {
        return;
    }

    if (buffer.size() < bufferSize) {
        buffer.resize(bufferSize);
    }
    auto* items = reinterpret_cast<PDH_FMT_COUNTERVALUE_ITEM_W*>(buffer.data());
    status = PdhGetFormattedCounterArrayW(counter, format, &bufferSize, &itemCount, items);
    if (status != ERROR_SUCCESS) {
        return;
    }

    // Keep existing RawCounterItem objects alive so their wstring capacities
    // and vector heap block are reused on steady-state frames.
    std::size_t used = 0;
    for (DWORD i = 0; i < itemCount; ++i) {
        const PDH_FMT_COUNTERVALUE_ITEM_W& item = items[i];
        const bool valid = IsValidCounterStatus(item.FmtValue.CStatus);
        if (!valid && !includeInvalid) {
            continue;
        }
        if (used >= result.size()) {
            result.emplace_back();
        }
        RawCounterItem& raw = result[used++];
        raw.name.assign(item.szName != nullptr ? item.szName : L"");
        raw.valid = valid;
        raw.doubleValue = 0.0;
        raw.largeValue = 0;
        if (valid) {
            if ((format & PDH_FMT_LARGE) != 0) {
                raw.largeValue = item.FmtValue.largeValue;
            } else {
                raw.doubleValue = item.FmtValue.doubleValue;
            }
        }
    }
    if (result.size() > used) {
        result.resize(used);
    }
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

std::uint64_t GpuLuidKey(std::uint32_t high, std::uint32_t low) {
    return (static_cast<std::uint64_t>(high) << 32) | low;
}

// 64-bit FNV-1a hash over the canonical instance suffix starting at "luid_0x".
// Aggregates GPU engine counters by integer key without allocating wstring keys.
std::uint64_t EngineInstanceKey(const wchar_t* instanceName) {
    const wchar_t* start = wcsstr(instanceName, L"luid_0x");
    if (start == nullptr) {
        return 0;
    }
    std::uint64_t hash = 1469598103934665603ULL;
    for (const wchar_t* p = start; *p != L'\0'; ++p) {
        hash ^= static_cast<std::uint16_t>(*p);
        hash *= 1099511628211ULL;
    }
    return hash;
}

struct DisplayDeviceInfo {
    std::wstring driverVersion;
    bool remoteDisplay = false;
};

std::unordered_map<std::uint64_t, DisplayDeviceInfo> ReadDisplayDevicesByLuid() {
    std::unordered_map<std::uint64_t, DisplayDeviceInfo> devicesByLuid;
    HDEVINFO devices =
        SetupDiGetClassDevsW(&kDisplayClassGuid, nullptr, nullptr, DIGCF_PRESENT);
    if (devices == INVALID_HANDLE_VALUE) {
        return devicesByLuid;
    }

    for (DWORD index = 0;; ++index) {
        SP_DEVINFO_DATA device{};
        device.cbSize = sizeof(device);
        if (!SetupDiEnumDeviceInfo(devices, index, &device)) {
            break;
        }

        std::uint64_t rawLuid = 0;
        DEVPROPTYPE luidType = DEVPROP_TYPE_EMPTY;
        DWORD luidSize = 0;
        if (!SetupDiGetDevicePropertyW(devices, &device, &kDisplayAdapterLuidProperty,
                                       &luidType, reinterpret_cast<PBYTE>(&rawLuid),
                                       sizeof(rawLuid), &luidSize, 0) ||
            luidType != DEVPROP_TYPE_UINT64 || luidSize != sizeof(rawLuid)) {
            continue;
        }

        DisplayDeviceInfo info;
        wchar_t instanceId[512]{};
        DWORD instanceChars = 0;
        if (SetupDiGetDeviceInstanceIdW(devices, &device, instanceId,
                                        static_cast<DWORD>(ARRAYSIZE(instanceId)),
                                        &instanceChars)) {
            info.remoteDisplay = IsRemoteDisplayDeviceInstance(instanceId);
        }

        wchar_t buffer[128]{};
        DEVPROPTYPE versionType = DEVPROP_TYPE_EMPTY;
        DWORD versionBytes = 0;
        if (SetupDiGetDevicePropertyW(devices, &device, &kDisplayDriverVersionProperty,
                                      &versionType, reinterpret_cast<PBYTE>(buffer),
                                      sizeof(buffer), &versionBytes, 0) &&
            versionType == DEVPROP_TYPE_STRING && versionBytes > sizeof(wchar_t)) {
            info.driverVersion = buffer;
        }
        devicesByLuid.emplace(rawLuid, std::move(info));
    }

    SetupDiDestroyDeviceInfoList(devices);
    return devicesByLuid;
}

bool ParseVersionPart(const std::wstring& version, std::size_t& position, std::uint32_t& value) {
    const std::size_t start = position;
    std::uint64_t parsed = 0;
    while (position < version.size() && version[position] >= L'0' &&
           version[position] <= L'9') {
        parsed = parsed * 10 + static_cast<std::uint64_t>(version[position] - L'0');
        if (parsed > 0xFFFFFFFFULL) {
            return false;
        }
        ++position;
    }
    if (position == start) {
        return false;
    }
    value = static_cast<std::uint32_t>(parsed);
    return true;
}

struct NvidiaDriverInfo {
    std::wstring shortDriverVersion;
    std::wstring cudaVersion;
};

struct NvmlPciInfo {
    char busIdLegacy[16];
    unsigned int domain;
    unsigned int bus;
    unsigned int device;
    unsigned int pciDeviceId;
    unsigned int pciSubSystemId;
    char busId[32];
};

template <typename Function>
Function LoadNvmlFunction(HMODULE module, const char* name) {
    const FARPROC address = GetProcAddress(module, name);
    static_assert(sizeof(Function) == sizeof(address));
    Function function = nullptr;
    std::memcpy(&function, &address, sizeof(function));
    return function;
}

std::wstring WidenAscii(const char* text) {
    std::wstring result;
    if (text == nullptr) {
        return result;
    }
    for (const unsigned char* current = reinterpret_cast<const unsigned char*>(text);
         *current != '\0'; ++current) {
        if (*current < 0x20 || *current > 0x7E) {
            return {};
        }
        result.push_back(static_cast<wchar_t>(*current));
    }
    return result;
}

// One-shot NVML session run only from EnumerateAdapters. Reads driver/CUDA
// versions, PCI bus ID and the constant core slowdown temperature limit, then
// shuts down and unloads NVML immediately. Per-second sampling never touches NVML.
NvidiaDriverInfo ReadNvidiaStaticInfo(std::vector<GpuAdapterSample>& adapters) {
    NvidiaDriverInfo info;
    bool hasNvidiaAdapter = std::any_of(
        adapters.begin(), adapters.end(),
        [](const GpuAdapterSample& a) { return a.vendorId == kNvidiaVendorId; });
    if (!hasNvidiaAdapter) {
        return info;
    }

    HMODULE module = LoadLibraryExW(L"nvml.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (module == nullptr) {
        return info;
    }

    using InitFunction = int (*)();
    using ShutdownFunction = int (*)();
    using GetDriverVersionFunction = int (*)(char*, unsigned int);
    using GetCudaVersionFunction = int (*)(int*);
    using GetCountFunction = int (*)(unsigned int*);
    using GetHandleFunction = int (*)(unsigned int, void**);
    using GetPciFunction = int (*)(void*, NvmlPciInfo*);
    using GetThresholdFunction = int (*)(void*, int, unsigned int*);

    InitFunction init = LoadNvmlFunction<InitFunction>(module, "nvmlInit_v2");
    if (init == nullptr) {
        init = LoadNvmlFunction<InitFunction>(module, "nvmlInit");
    }
    const ShutdownFunction shutdown =
        LoadNvmlFunction<ShutdownFunction>(module, "nvmlShutdown");
    const GetDriverVersionFunction getDriverVersion =
        LoadNvmlFunction<GetDriverVersionFunction>(module, "nvmlSystemGetDriverVersion");
    GetCudaVersionFunction getCudaVersion =
        LoadNvmlFunction<GetCudaVersionFunction>(module, "nvmlSystemGetCudaDriverVersion_v2");
    if (getCudaVersion == nullptr) {
        getCudaVersion =
            LoadNvmlFunction<GetCudaVersionFunction>(module, "nvmlSystemGetCudaDriverVersion");
    }
    GetCountFunction getCount = LoadNvmlFunction<GetCountFunction>(module, "nvmlDeviceGetCount_v2");
    if (getCount == nullptr) {
        getCount = LoadNvmlFunction<GetCountFunction>(module, "nvmlDeviceGetCount");
    }
    GetHandleFunction getHandle =
        LoadNvmlFunction<GetHandleFunction>(module, "nvmlDeviceGetHandleByIndex_v2");
    if (getHandle == nullptr) {
        getHandle = LoadNvmlFunction<GetHandleFunction>(module, "nvmlDeviceGetHandleByIndex");
    }
    GetPciFunction getPci =
        LoadNvmlFunction<GetPciFunction>(module, "nvmlDeviceGetPciInfo_v3");
    if (getPci == nullptr) {
        getPci = LoadNvmlFunction<GetPciFunction>(module, "nvmlDeviceGetPciInfo_v2");
    }
    const GetThresholdFunction getThreshold =
        LoadNvmlFunction<GetThresholdFunction>(module, "nvmlDeviceGetTemperatureThreshold");

    if (init != nullptr && init() == 0) {
        if (getDriverVersion != nullptr) {
            char driverVersion[80]{};
            if (getDriverVersion(driverVersion,
                                 static_cast<unsigned int>(sizeof(driverVersion))) == 0) {
                info.shortDriverVersion = WidenAscii(driverVersion);
            }
        }
        int cudaVersion = 0;
        if (getCudaVersion != nullptr && getCudaVersion(&cudaVersion) == 0) {
            info.cudaVersion = FormatCudaDriverVersion(cudaVersion);
        }

        if (shutdown != nullptr && getCount != nullptr && getHandle != nullptr &&
            getThreshold != nullptr) {
            unsigned int count = 0;
            if (getCount(&count) == 0) {
                unsigned int nvidiaOrder = 0;
                for (unsigned int index = 0; index < count; ++index) {
                    void* device = nullptr;
                    if (getHandle(index, &device) != 0 || device == nullptr) {
                        continue;
                    }
                    std::size_t matched = adapters.size();
                    NvmlPciInfo pci{};
                    if (getPci != nullptr && getPci(device, &pci) == 0) {
                        const unsigned int vendorId = pci.pciDeviceId & 0xFFFFU;
                        const unsigned int deviceId = pci.pciDeviceId >> 16;
                        for (std::size_t i = 0; i < adapters.size(); ++i) {
                            if (adapters[i].vendorId == kNvidiaVendorId &&
                                ((adapters[i].deviceId == deviceId &&
                                  adapters[i].vendorId == vendorId) ||
                                 (adapters[i].deviceId == vendorId &&
                                  adapters[i].vendorId == deviceId))) {
                                matched = i;
                                if (adapters[i].subsystemId == pci.pciSubSystemId) {
                                    break;
                                }
                            }
                        }
                    }
                    if (matched == adapters.size()) {
                        for (std::size_t i = 0; i < adapters.size(); ++i) {
                            if (adapters[i].vendorId == kNvidiaVendorId) {
                                if (nvidiaOrder == index) {
                                    matched = i;
                                    break;
                                }
                                ++nvidiaOrder;
                            }
                        }
                    }
                    if (matched >= adapters.size()) {
                        continue;
                    }
                    GpuAdapterSample& adapter = adapters[matched];
                    if (adapter.pciBusId.empty() && pci.busId[0] != '\0') {
                        adapter.pciBusId = WidenAscii(pci.busId);
                    }
                    // NVML_TEMPERATURE_THRESHOLD_SLOWDOWN (= 1) is the core
                    // slowdown threshold (a constant hardware limit).
                    unsigned int slowDownC = 0;
                    if (getThreshold(device, 1, &slowDownC) == 0 && slowDownC > 0 &&
                        slowDownC < 200) {
                        adapter.temperatureLimitC = static_cast<int>(slowDownC);
                    }
                }
            }
        }

        if (shutdown != nullptr) {
            shutdown();
        }
    }

    FreeLibrary(module);
    return info;
}

}  // namespace

bool IsRemoteDisplayDeviceInstance(std::wstring_view instanceId) {
    constexpr std::wstring_view kRemoteDisplayPrefix = L"SWD\\REMOTEDISPLAYENUM\\";
    if (instanceId.size() < kRemoteDisplayPrefix.size()) {
        return false;
    }
    return CompareStringOrdinal(
               instanceId.data(), static_cast<int>(kRemoteDisplayPrefix.size()),
               kRemoteDisplayPrefix.data(), static_cast<int>(kRemoteDisplayPrefix.size()),
               TRUE) == CSTR_EQUAL;
}

bool IsUnknownGpuLuid(std::uint32_t luidHigh, std::uint32_t luidLow,
                      const std::vector<GpuAdapterSample>& adapters,
                      const std::vector<std::uint64_t>& ignoredLuids) {
    const std::uint64_t key = GpuLuidKey(luidHigh, luidLow);
    for (const GpuAdapterSample& adapter : adapters) {
        if (GpuLuidKey(adapter.luidHigh, adapter.luidLow) == key) {
            return false;
        }
    }
    return std::find(ignoredLuids.begin(), ignoredLuids.end(), key) == ignoredLuids.end();
}

bool ParseGpuLuid(const wchar_t* instanceName, std::uint32_t& high, std::uint32_t& low) {
    return ParseLuid(instanceName, high, low);
}

std::wstring NvidiaShortDriverVersion(const std::wstring& windowsDriverVersion) {
    std::uint32_t parts[4]{};
    std::size_t position = 0;
    for (int i = 0; i < 4; ++i) {
        if (!ParseVersionPart(windowsDriverVersion, position, parts[i])) {
            return {};
        }
        if (i < 3) {
            if (position >= windowsDriverVersion.size() ||
                windowsDriverVersion[position] != L'.') {
                return {};
            }
            ++position;
        }
    }
    if (position != windowsDriverVersion.size() || parts[2] > 99 || parts[3] > 9999) {
        return {};
    }

    const std::uint32_t combined = (parts[2] * 10000U + parts[3]) % 100000U;
    const std::uint32_t major = combined / 100U;
    const std::uint32_t minor = combined % 100U;
    if (major < 100U) {
        return {};
    }

    std::wstring version = std::to_wstring(major);
    version.push_back(L'.');
    if (minor < 10U) {
        version.push_back(L'0');
    }
    version += std::to_wstring(minor);
    return version;
}

std::wstring FormatCudaDriverVersion(int cudaDriverVersion) {
    if (cudaDriverVersion <= 0) {
        return {};
    }
    const int major = cudaDriverVersion / 1000;
    const int minor = (cudaDriverVersion % 1000) / 10;
    if (major <= 0) {
        return {};
    }
    return std::to_wstring(major) + L"." + std::to_wstring(minor);
}

DetailsCollector::DetailsCollector() = default;

DetailsCollector::~DetailsCollector() {
    Close();
}

bool DetailsCollector::Open(bool perCoreActive) {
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

    if (perCoreActive) {
        coreOk_ = PdhAddEnglishCounterW(query_, kCoreCounterPath, 0, &coreCounter_) == ERROR_SUCCESS;
    }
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
    ignoredLuidKeys_.clear();
    coreItems_.clear();
    engineItems_.clear();
    dedicatedItems_.clear();
    sharedItems_.clear();
    engineTotals_.clear();

    if (comInitialized_) {
        CoUninitialize();
        comInitialized_ = false;
    }
}

void DetailsCollector::EnumerateAdapters() {
    adapters_.clear();
    ignoredLuidKeys_.clear();

    const auto displayDevices = ReadDisplayDevicesByLuid();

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
        if (SUCCEEDED(adapter->GetDesc1(&description))) {
            const std::uint32_t luidHigh =
                static_cast<std::uint32_t>(description.AdapterLuid.HighPart);
            const std::uint32_t luidLow = description.AdapterLuid.LowPart;
            const std::uint64_t luidKey = GpuLuidKey(luidHigh, luidLow);
            constexpr UINT kIgnoredAdapterFlags =
                static_cast<UINT>(DXGI_ADAPTER_FLAG_SOFTWARE) |
                static_cast<UINT>(DXGI_ADAPTER_FLAG_REMOTE);
            const auto displayDevice = displayDevices.find(luidKey);
            const bool remoteDisplay = displayDevice != displayDevices.end() &&
                                       displayDevice->second.remoteDisplay;
            if ((description.Flags & kIgnoredAdapterFlags) != 0 || remoteDisplay) {
                ignoredLuidKeys_.push_back(luidKey);
                adapter->Release();
                continue;
            }

            GpuAdapterSample sample;
            sample.name = description.Description;
            sample.deviceId = description.DeviceId;
            sample.subsystemId = description.SubSysId;
            sample.luidHigh = luidHigh;
            sample.luidLow = luidLow;
            sample.dedicatedVideoMemoryBytes = description.DedicatedVideoMemory;
            if (displayDevice != displayDevices.end()) {
                sample.driverVersion = displayDevice->second.driverVersion;
            }
            sample.vendorId = description.VendorId;
            adapters_.push_back(std::move(sample));
        }
        adapter->Release();
    }

    factory->Release();

    const NvidiaDriverInfo nvidiaInfo = ReadNvidiaStaticInfo(adapters_);
    for (GpuAdapterSample& sample : adapters_) {
        if (sample.vendorId != kNvidiaVendorId) {
            continue;
        }
        sample.shortDriverVersion = nvidiaInfo.shortDriverVersion;
        if (sample.shortDriverVersion.empty()) {
            sample.shortDriverVersion = NvidiaShortDriverVersion(sample.driverVersion);
        }
        sample.cudaVersion = nvidiaInfo.cudaVersion;
    }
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

    ReadCounterArray(coreCounter_, PDH_FMT_DOUBLE, counterBuffer_, coreItems_, true);
    const std::vector<RawCounterItem>& items = coreItems_;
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
    for (int attempt = 0; attempt < 2; ++attempt) {
        if (gpuEngineOk_) {
            ReadCounterArray(gpuEngineCounter_, PDH_FMT_DOUBLE | PDH_FMT_NOCAP100,
                             counterBuffer_, engineItems_);
        } else {
            engineItems_.clear();
        }
        if (gpuDedicatedOk_) {
            ReadCounterArray(gpuDedicatedCounter_, PDH_FMT_LARGE, counterBuffer_,
                             dedicatedItems_);
        } else {
            dedicatedItems_.clear();
        }
        if (gpuSharedOk_) {
            ReadCounterArray(gpuSharedCounter_, PDH_FMT_LARGE, counterBuffer_, sharedItems_);
        } else {
            sharedItems_.clear();
        }
        const std::vector<RawCounterItem>& engineItems = engineItems_;
        const std::vector<RawCounterItem>& dedicatedItems = dedicatedItems_;
        const std::vector<RawCounterItem>& sharedItems = sharedItems_;

        if (attempt == 0) {
            auto hasUnknownLuid = [&](const std::vector<RawCounterItem>& items) {
                for (const RawCounterItem& item : items) {
                    std::uint32_t high = 0;
                    std::uint32_t low = 0;
                    if (!ParseLuid(item.name.c_str(), high, low)) {
                        continue;
                    }
                    if (IsUnknownGpuLuid(high, low, adapters_, ignoredLuidKeys_)) {
                        return true;
                    }
                }
                return false;
            };
            if (hasUnknownLuid(engineItems) || hasUnknownLuid(dedicatedItems) ||
                hasUnknownLuid(sharedItems)) {
                // A display driver update or device restart can assign new LUIDs
                // while the PDH query stays open. Re-enumerate adapters once so
                // the new LUIDs are associated with the right GPUs.
                EnumerateAdapters();
                continue;
            }
        }

        std::vector<GpuAdapterSample> result = adapters_;

        if (!engineItems.empty()) {
            engineTotals_.clear();
            for (const RawCounterItem& item : engineItems) {
                std::uint32_t high = 0;
                std::uint32_t low = 0;
                if (!ParseLuid(item.name.c_str(), high, low)) {
                    continue;
                }
                const int adapterIndex = FindAdapter(high, low);
                if (adapterIndex < 0) {
                    continue;
                }
                const std::uint64_t key = EngineInstanceKey(item.name.c_str());
                if (key == 0) {
                    continue;
                }
                EngineTotal& total = engineTotals_[key];
                total.adapterIndex = static_cast<std::size_t>(adapterIndex);
                total.sum += std::max(0.0, item.doubleValue);
            }

            for (const auto& entry : engineTotals_) {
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

        auto accumulateMemory = [&](const std::vector<RawCounterItem>& items, bool dedicated) {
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

        accumulateMemory(dedicatedItems, true);
        accumulateMemory(sharedItems, false);
        return result;
    }

    return adapters_;
}

DetailsSample DetailsCollector::Sample(bool active, bool perCoreActive) {
    DetailsSample sample;
    if (!active) {
        Close();
        return sample;
    }

    if (query_ == nullptr) {
        // Open() collects the initial PDH baseline. The next call reads values.
        if (!Open(perCoreActive)) {
            // Tell the UI that details were attempted and are unavailable,
            // instead of leaving it in "sampling" forever.
            sample.sampled = true;
        }
        return sample;
    }

    // Only attach the per-core PDH counter when per-core data is actually
    // displayed; leaving it off keeps PdhCollectQueryData from expanding the
    // per-core wildcard instances in taskbar-only modes.
    if (!perCoreActive && coreCounter_ != nullptr) {
        PdhRemoveCounter(coreCounter_);
        coreCounter_ = nullptr;
        coreOk_ = false;
    } else if (perCoreActive && coreCounter_ == nullptr) {
        coreOk_ = PdhAddEnglishCounterW(query_, kCoreCounterPath, 0, &coreCounter_) == ERROR_SUCCESS;
        if (!coreOk_) {
            coreCounter_ = nullptr;
        }
    }

    if (PdhCollectQueryData(query_) != ERROR_SUCCESS) {
        Close();
        sample.sampled = true;
        return sample;
    }

    sample.sampled = true;
    if (perCoreActive && coreOk_) {
        sample.cores = ReadCoreSamples();
    }
    if (gpuEngineOk_ || gpuDedicatedOk_ || gpuSharedOk_) {
        sample.gpus = ReadGpuSamples();
    }
    return sample;
}

}  // namespace wm
