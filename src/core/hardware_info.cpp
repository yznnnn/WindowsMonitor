#include "core/hardware_info.h"

#include <windows.h>
#include <objbase.h>
#include <oleauto.h>
#include <wbemidl.h>
#include <strsafe.h>

#include <algorithm>
#include <cstdint>
#include <cwchar>
#include <cwctype>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace wm {
namespace {

std::wstring TrimCopy(std::wstring text) {
    const auto isSpace = [](wchar_t ch) {
        return ch == L' ' || ch == L'\t' || ch == L'\r' || ch == L'\n' || ch == 0x00A0;
    };
    std::size_t start = 0;
    while (start < text.size() && isSpace(text[start])) {
        ++start;
    }
    std::size_t end = text.size();
    while (end > start && isSpace(text[end - 1])) {
        --end;
    }
    return text.substr(start, end - start);
}

std::wstring ToLowerCopy(std::wstring text) {
    for (wchar_t& ch : text) {
        ch = static_cast<wchar_t>(std::towlower(static_cast<wint_t>(ch)));
    }
    return text;
}

bool LooksPlaceholder(const std::wstring& value) {
    const std::wstring lower = ToLowerCopy(TrimCopy(value));
    return lower.empty() || lower == L"unknown" || lower == L"not specified" ||
           lower == L"not available" || lower == L"none" ||
           lower == L"to be filled by o.e.m." || lower == L"default string";
}

void ReplaceAll(std::wstring& text, const std::wstring& needle, const std::wstring& replacement) {
    if (needle.empty()) {
        return;
    }
    std::size_t position = 0;
    while ((position = text.find(needle, position)) != std::wstring::npos) {
        text.replace(position, needle.size(), replacement);
        position += replacement.size();
    }
}

std::wstring CollapseSpaces(std::wstring text) {
    std::wstring result;
    bool previousSpace = false;
    for (wchar_t ch : text) {
        const bool space = ch == L' ' || ch == L'\t' || ch == L'\r' || ch == L'\n';
        if (space) {
            if (!previousSpace && !result.empty()) {
                result.push_back(L' ');
            }
        } else {
            result.push_back(ch);
        }
        previousSpace = space;
    }
    return TrimCopy(std::move(result));
}

std::wstring CleanCpuName(std::wstring text) {
    text = TrimCopy(std::move(text));
    ReplaceAll(text, L"(R)", L"");
    ReplaceAll(text, L"(TM)", L"");
    ReplaceAll(text, L"(r)", L"");
    ReplaceAll(text, L"(tm)", L"");
    return CollapseSpaces(std::move(text));
}

std::wstring ShortCpuName(std::wstring fullName) {
    // "13th Gen Intel Core i9-13900HX" -> "Intel Core i9-13900HX".
    const std::size_t gen = fullName.find(L" Gen ");
    if (gen != std::wstring::npos && gen > 0) {
        bool generation = false;
        for (std::size_t i = 0; i < gen; ++i) {
            if (std::iswdigit(static_cast<wint_t>(fullName[i])) != 0) {
                generation = true;
                break;
            }
        }
        if (generation) {
            fullName = TrimCopy(fullName.substr(gen + 5));
        }
    }
    return fullName;
}

std::wstring MemoryTypeName(std::uint64_t value) {
    switch (value) {
        // SMBIOS Type 17 memory-type values used by Win32_PhysicalMemory.
        case 18: return L"DDR";
        case 19: return L"DDR2";
        case 20: return L"DDR2 FB-DIMM";
        case 24: return L"DDR3";
        case 25: return L"FBD2";
        case 26: return L"DDR4";
        case 27: return L"LPDDR";
        case 28: return L"LPDDR2";
        case 29: return L"LPDDR3";
        case 30: return L"LPDDR4";
        case 32: return L"HBM";
        case 33: return L"HBM2";
        case 34: return L"DDR5";
        case 35: return L"LPDDR5";
        case 36: return L"HBM3";
        default: return {};
    }
}

std::wstring FormFactorName(std::uint64_t value) {
    switch (value) {
        case 8: return L"DIMM";
        case 12: return L"SODIMM";
        default: return {};
    }
}

std::wstring ArchitectureName(std::uint64_t value) {
    switch (value) {
        case 0: return L"x86";
        case 5: return L"ARM";
        case 9: return L"x64";
        case 12: return L"ARM64";
        default: return {};
    }
}

std::wstring VariantToString(VARIANT& value) {
    if (value.vt == VT_BSTR) {
        return value.bstrVal != nullptr ? std::wstring(value.bstrVal) : std::wstring();
    }
    if (value.vt == VT_NULL || value.vt == VT_EMPTY) {
        return {};
    }
    VARIANT converted;
    VariantInit(&converted);
    std::wstring result;
    if (SUCCEEDED(VariantChangeType(&converted, &value, 0, VT_BSTR)) &&
        converted.bstrVal != nullptr) {
        result = converted.bstrVal;
    }
    VariantClear(&converted);
    return result;
}

bool VariantToUint64(VARIANT& value, std::uint64_t& result) {
    if (value.vt == VT_UI8) {
        result = value.ullVal;
        return true;
    }
    if (value.vt == VT_BSTR && value.bstrVal != nullptr) {
        wchar_t* end = nullptr;
        const unsigned long long parsed = wcstoull(value.bstrVal, &end, 10);
        if (end != value.bstrVal) {
            result = static_cast<std::uint64_t>(parsed);
            return true;
        }
        return false;
    }
    VARIANT converted;
    VariantInit(&converted);
    const HRESULT hr = VariantChangeType(&converted, &value, 0, VT_UI8);
    const bool ok = SUCCEEDED(hr);
    if (ok) {
        result = converted.ullVal;
    }
    VariantClear(&converted);
    return ok;
}

std::wstring GetStringProperty(IWbemClassObject* object, const wchar_t* name) {
    VARIANT value;
    VariantInit(&value);
    std::wstring result;
    if (SUCCEEDED(object->Get(name, 0, &value, nullptr, nullptr))) {
        result = VariantToString(value);
    }
    VariantClear(&value);
    return result;
}

bool GetUintProperty(IWbemClassObject* object, const wchar_t* name, std::uint64_t& value) {
    VARIANT variant;
    VariantInit(&variant);
    bool ok = false;
    if (SUCCEEDED(object->Get(name, 0, &variant, nullptr, nullptr))) {
        ok = VariantToUint64(variant, value);
    }
    VariantClear(&variant);
    return ok;
}

template <typename Callback>
void ForEachWmiObject(IWbemServices* services, const wchar_t* query, Callback&& callback) {
    if (services == nullptr) {
        return;
    }
    BSTR language = SysAllocString(L"WQL");
    BSTR expression = SysAllocString(query);
    IEnumWbemClassObject* enumerator = nullptr;
    HRESULT hr = services->ExecQuery(
        language, expression,
        WBEM_FLAG_FORWARD_ONLY | WBEM_FLAG_RETURN_IMMEDIATELY, nullptr, &enumerator);
    SysFreeString(language);
    SysFreeString(expression);
    if (FAILED(hr) || enumerator == nullptr) {
        return;
    }

    for (;;) {
        IWbemClassObject* object = nullptr;
        ULONG returned = 0;
        const LONG waitForever = -1;
        hr = enumerator->Next(waitForever, 1, &object, &returned);
        if (FAILED(hr) || returned == 0 || object == nullptr) {
            break;
        }
        callback(object);
        object->Release();
    }
    enumerator->Release();
}

std::wstring FormatYmd(int year, int month, int day) {
    wchar_t buffer[24]{};
    StringCchPrintfW(buffer, _countof(buffer), L"%04d-%02d-%02d", year, month, day);
    return buffer;
}

std::wstring FormatWmiDate(VARIANT& value) {
    if (value.vt == VT_DATE) {
        SYSTEMTIME time{};
        if (VariantTimeToSystemTime(value.date, &time) != FALSE) {
            return FormatYmd(static_cast<int>(time.wYear), static_cast<int>(time.wMonth),
                             static_cast<int>(time.wDay));
        }
    }
    const std::wstring text = TrimCopy(VariantToString(value));
    if (text.size() >= 8) {
        for (std::size_t i = 0; i < 8; ++i) {
            if (std::iswdigit(static_cast<wint_t>(text[i])) == 0) {
                return {};
            }
        }
        const int year = (text[0] - L'0') * 1000 + (text[1] - L'0') * 100 +
                         (text[2] - L'0') * 10 + (text[3] - L'0');
        const int month = (text[4] - L'0') * 10 + (text[5] - L'0');
        const int day = (text[6] - L'0') * 10 + (text[7] - L'0');
        if (year >= 1970 && month >= 1 && month <= 12 && day >= 1 && day <= 31) {
            return FormatYmd(year, month, day);
        }
    }
    return {};
}

std::wstring ParseDeviceId(const std::wstring& pnpDeviceId) {
    std::wstring upper = pnpDeviceId;
    for (wchar_t& ch : upper) {
        ch = static_cast<wchar_t>(std::towupper(static_cast<wint_t>(ch)));
    }
    const std::size_t ven = upper.find(L"VEN_");
    const std::size_t dev = upper.find(L"DEV_");
    if (ven == std::wstring::npos || dev == std::wstring::npos ||
        ven + 8 > upper.size() || dev + 8 > upper.size()) {
        return {};
    }
    return upper.substr(ven + 4, 4) + L":" + upper.substr(dev + 4, 4);
}

void CollectCpu(IWbemServices* services, CpuHardwareInfo& cpu) {
    ForEachWmiObject(
        services,
        L"SELECT Name, NumberOfCores, NumberOfLogicalProcessors, MaxClockSpeed, "
        L"L2CacheSize, L3CacheSize, SocketDesignation, Architecture FROM Win32_Processor",
        [&](IWbemClassObject* object) {
            if (cpu.fullName.empty()) {
                cpu.fullName = CleanCpuName(GetStringProperty(object, L"Name"));
                cpu.name = ShortCpuName(cpu.fullName);
            }
            std::uint64_t value = 0;
            if (GetUintProperty(object, L"NumberOfCores", value)) {
                cpu.physicalCores += static_cast<unsigned>(std::min<std::uint64_t>(value, 4096));
            }
            if (GetUintProperty(object, L"NumberOfLogicalProcessors", value)) {
                cpu.logicalCores += static_cast<unsigned>(std::min<std::uint64_t>(value, 4096));
            }
            if (GetUintProperty(object, L"L2CacheSize", value)) {
                cpu.l2CacheBytes += value * 1024ULL;
            }
            if (GetUintProperty(object, L"L3CacheSize", value)) {
                cpu.l3CacheBytes += value * 1024ULL;
            }
            if (GetUintProperty(object, L"MaxClockSpeed", value) && value > cpu.baseMhz) {
                cpu.baseMhz = static_cast<unsigned>(std::min<std::uint64_t>(value, 100000));
            }
            if (cpu.socket.empty()) {
                cpu.socket = TrimCopy(GetStringProperty(object, L"SocketDesignation"));
            }
            if (cpu.architecture.empty() && GetUintProperty(object, L"Architecture", value)) {
                cpu.architecture = ArchitectureName(value);
            }
        });
    if (cpu.architecture.empty()) {
        SYSTEM_INFO info{};
        GetNativeSystemInfo(&info);
        switch (info.wProcessorArchitecture) {
            case PROCESSOR_ARCHITECTURE_AMD64: cpu.architecture = L"x64"; break;
            case PROCESSOR_ARCHITECTURE_INTEL: cpu.architecture = L"x86"; break;
            case PROCESSOR_ARCHITECTURE_ARM64: cpu.architecture = L"ARM64"; break;
            case PROCESSOR_ARCHITECTURE_ARM: cpu.architecture = L"ARM"; break;
            default: break;
        }
    }
}

void CollectMemory(IWbemServices* services, std::vector<MemoryModuleInfo>& modules) {
    ForEachWmiObject(
        services,
        L"SELECT Manufacturer, PartNumber, Capacity, Speed, ConfiguredClockSpeed, "
        L"SMBIOSMemoryType, FormFactor, DeviceLocator FROM Win32_PhysicalMemory",
        [&](IWbemClassObject* object) {
            MemoryModuleInfo module;
            module.manufacturer = TrimCopy(GetStringProperty(object, L"Manufacturer"));
            module.partNumber = TrimCopy(GetStringProperty(object, L"PartNumber"));
            if (LooksPlaceholder(module.manufacturer)) {
                module.manufacturer.clear();
            }
            if (LooksPlaceholder(module.partNumber)) {
                module.partNumber.clear();
            }
            module.locator = TrimCopy(GetStringProperty(object, L"DeviceLocator"));

            std::uint64_t value = 0;
            if (GetUintProperty(object, L"Capacity", value)) {
                module.capacityBytes = value;
            }
            if (GetUintProperty(object, L"Speed", value)) {
                module.speed = static_cast<unsigned>(std::min<std::uint64_t>(value, 1000000));
            }
            if (GetUintProperty(object, L"ConfiguredClockSpeed", value)) {
                module.configuredSpeed =
                    static_cast<unsigned>(std::min<std::uint64_t>(value, 1000000));
            }
            if (GetUintProperty(object, L"SMBIOSMemoryType", value)) {
                module.type = MemoryTypeName(value);
            }
            if (GetUintProperty(object, L"FormFactor", value)) {
                module.formFactor = FormFactorName(value);
            }
            if (module.capacityBytes != 0 || !module.partNumber.empty() ||
                !module.manufacturer.empty()) {
                modules.push_back(std::move(module));
            }
        });
}

void CollectGpus(IWbemServices* services, std::vector<GpuHardwareInfo>& gpus) {
    ForEachWmiObject(
        services,
        L"SELECT Name, DriverVersion, DriverDate, PNPDeviceID FROM Win32_VideoController",
        [&](IWbemClassObject* object) {
            GpuHardwareInfo gpu;
            gpu.name = TrimCopy(GetStringProperty(object, L"Name"));
            gpu.driverVersion = TrimCopy(GetStringProperty(object, L"DriverVersion"));
            gpu.deviceId = ParseDeviceId(GetStringProperty(object, L"PNPDeviceID"));

            VARIANT date;
            VariantInit(&date);
            if (SUCCEEDED(object->Get(L"DriverDate", 0, &date, nullptr, nullptr))) {
                gpu.driverDate = FormatWmiDate(date);
            }
            VariantClear(&date);
            if (!gpu.name.empty()) {
                gpus.push_back(std::move(gpu));
            }
        });
}

void CollectSystem(IWbemServices* services, std::wstring& model) {
    ForEachWmiObject(services, L"SELECT Manufacturer, Model FROM Win32_ComputerSystem",
                     [&](IWbemClassObject* object) {
                         if (!model.empty()) {
                             return;
                         }
                         std::wstring candidate = TrimCopy(GetStringProperty(object, L"Model"));
                         if (LooksPlaceholder(candidate)) {
                             candidate = TrimCopy(GetStringProperty(object, L"Manufacturer"));
                         }
                         if (!LooksPlaceholder(candidate)) {
                             model = CollapseSpaces(candidate);
                         }
                     });
}

HardwareInfo CollectHardwareInfo() {
    HardwareInfo info;

    const HRESULT initResult = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    const bool shouldUninitialize = SUCCEEDED(initResult);
    if (FAILED(initResult) && initResult != RPC_E_CHANGED_MODE) {
        return info;
    }

    IWbemLocator* locator = nullptr;
    IWbemServices* services = nullptr;
    if (SUCCEEDED(CoCreateInstance(CLSID_WbemLocator, nullptr, CLSCTX_INPROC_SERVER,
                                   IID_IWbemLocator, reinterpret_cast<void**>(&locator))) &&
        locator != nullptr) {
        BSTR namespacePath = SysAllocString(L"ROOT\\CIMV2");
        if (namespacePath != nullptr &&
            SUCCEEDED(locator->ConnectServer(namespacePath, nullptr, nullptr, nullptr, 0, nullptr,
                                             nullptr, &services)) &&
            services != nullptr) {
            CoSetProxyBlanket(services, RPC_C_AUTHN_WINNT, RPC_C_AUTHZ_NONE, nullptr,
                              RPC_C_AUTHN_LEVEL_CALL, RPC_C_IMP_LEVEL_IMPERSONATE, nullptr,
                              EOAC_NONE);
            CollectCpu(services, info.cpu);
            CollectMemory(services, info.memoryModules);
            CollectGpus(services, info.gpus);
            CollectSystem(services, info.systemModel);
        }
        if (namespacePath != nullptr) {
            SysFreeString(namespacePath);
        }
        if (services != nullptr) {
            services->Release();
        }
        locator->Release();
    }

    if (shouldUninitialize) {
        CoUninitialize();
    }
    return info;
}

}  // namespace

struct HardwareInventory::State {
    mutable std::mutex mutex;
    std::shared_ptr<const HardwareInfo> info;
};

HardwareInventory::HardwareInventory() : state_(std::make_shared<State>()) {}

HardwareInventory::~HardwareInventory() = default;

bool HardwareInventory::Start() {
    if (started_) {
        return false;
    }
    started_ = true;
    std::shared_ptr<State> state = state_;
    try {
        std::thread worker([state = std::move(state)] {
            try {
                auto info = std::make_shared<HardwareInfo>(CollectHardwareInfo());
                std::lock_guard<std::mutex> lock(state->mutex);
                state->info = std::move(info);
            } catch (...) {
                // Leave state->info empty so views show unavailable instead of
                // letting an exception escape the detached thread and terminate.
            }
        });
        // Deliberately detached: WMI has no reliable cancellation and a local
        // provider can block indefinitely. The worker owns a shared State, so
        // it never dereferences a destroyed HardwareInventory.
        worker.detach();
        return true;
    } catch (...) {
        // Hardware details are optional. Leaving state->info empty makes views show
        // their unavailable state without blocking or inventing data.
        return false;
    }
}

std::shared_ptr<const HardwareInfo> HardwareInventory::TryGet() const {
    std::lock_guard<std::mutex> lock(state_->mutex);
    return state_->info;
}

}  // namespace wm
