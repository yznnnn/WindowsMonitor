#include "platform/settings.h"

#include "core/settings_update.h"

#include <windows.h>

#include <limits>

namespace wm {
namespace {

constexpr wchar_t kSettingsKey[] = L"Software\\WindowsMonitor";

bool ReadDword(HKEY key, const wchar_t* name, DWORD& value) {
    DWORD type = 0;
    DWORD size = sizeof(value);
    const LSTATUS status =
        RegQueryValueExW(key, name, nullptr, &type, reinterpret_cast<BYTE*>(&value), &size);
    return status == ERROR_SUCCESS && type == REG_DWORD && size == sizeof(DWORD);
}

void WriteDword(HKEY key, const wchar_t* name, DWORD value) {
    RegSetValueExW(key, name, 0, REG_DWORD, reinterpret_cast<const BYTE*>(&value),
                   sizeof(value));
}

}  // namespace

MiniBarSettings LoadMiniBarSettings() {
    MiniBarSettings settings;
    HKEY key = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, kSettingsKey, 0, KEY_QUERY_VALUE, &key) != ERROR_SUCCESS) {
        return settings;
    }

    DWORD enabled = 0;
    if (ReadDword(key, L"MiniBarEnabled", enabled)) {
        settings.enabled = enabled != 0;
    }

    DWORD x = 0;
    DWORD y = 0;
    if (ReadDword(key, L"MiniBarX", x) && ReadDword(key, L"MiniBarY", y)) {
        settings.hasPosition = true;
        settings.x = static_cast<int>(x);
        settings.y = static_cast<int>(y);
    }
    RegCloseKey(key);
    return settings;
}

void SaveMiniBarEnabled(bool enabled) {
    HKEY key = nullptr;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, kSettingsKey, 0, nullptr, 0, KEY_SET_VALUE, nullptr,
                        &key, nullptr) != ERROR_SUCCESS) {
        return;
    }
    WriteDword(key, L"MiniBarEnabled", enabled ? 1 : 0);
    RegCloseKey(key);
}

void SaveMiniBarPosition(int x, int y) {
    HKEY key = nullptr;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, kSettingsKey, 0, nullptr, 0, KEY_SET_VALUE, nullptr,
                        &key, nullptr) != ERROR_SUCCESS) {
        return;
    }
    WriteDword(key, L"MiniBarX", static_cast<DWORD>(x));
    WriteDword(key, L"MiniBarY", static_cast<DWORD>(y));
    RegCloseKey(key);
}

bool LoadTemperatureEnabled() {
    HKEY key = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, kSettingsKey, 0, KEY_QUERY_VALUE, &key) != ERROR_SUCCESS) {
        return false;
    }
    DWORD enabled = 0;
    const bool found = ReadDword(key, L"TemperatureEnabled", enabled);
    RegCloseKey(key);
    return found && enabled != 0;
}

void SaveTemperatureEnabled(bool enabled) {
    HKEY key = nullptr;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, kSettingsKey, 0, nullptr, 0, KEY_SET_VALUE, nullptr,
                        &key, nullptr) != ERROR_SUCCESS) {
        return;
    }
    WriteDword(key, L"TemperatureEnabled", enabled ? 1 : 0);
    RegCloseKey(key);
}

bool LoadTaskbarBarEnabled() {
    HKEY key = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, kSettingsKey, 0, KEY_QUERY_VALUE, &key) != ERROR_SUCCESS) {
        return true;
    }
    DWORD enabled = 1;
    ReadDword(key, L"TaskbarBarEnabled", enabled);
    RegCloseKey(key);
    return enabled != 0;
}

void SaveTaskbarBarEnabled(bool enabled) {
    HKEY key = nullptr;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, kSettingsKey, 0, nullptr, 0, KEY_SET_VALUE, nullptr,
                        &key, nullptr) != ERROR_SUCCESS) {
        return;
    }
    WriteDword(key, L"TaskbarBarEnabled", enabled ? 1 : 0);
    RegCloseKey(key);
}

UiSettings LoadUiSettings() {
    UiSettings settings;
    HKEY key = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, kSettingsKey, 0, KEY_QUERY_VALUE, &key) != ERROR_SUCCESS) {
        return settings;
    }
    const auto load = [&](const wchar_t* name, UiSettingField field) {
        DWORD value = 0;
        if (!ReadDword(key, name, value)) {
            return;
        }
        // TaskbarGpu=-1 (automatic) is stored as a two's-complement DWORD.
        if (value == std::numeric_limits<DWORD>::max()) {
            TryApplyUiSetting(settings, field, -1);
        } else if (value <= static_cast<DWORD>(std::numeric_limits<int>::max())) {
            TryApplyUiSetting(settings, field, static_cast<int>(value));
        }
    };
    load(L"ThemePreference", UiSettingField::ThemePreference);
    load(L"TaskbarMode", UiSettingField::TaskbarMode);
    load(L"TaskbarGpu", UiSettingField::TaskbarGpu);
    load(L"SampleIntervalMs", UiSettingField::SamplingInterval);
    load(L"PanelHistorySec", UiSettingField::HistoryWindow);
    RegCloseKey(key);
    return settings;
}

void SaveUiSettings(const UiSettings& settings) {
    HKEY key = nullptr;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, kSettingsKey, 0, nullptr, 0, KEY_SET_VALUE, nullptr,
                        &key, nullptr) != ERROR_SUCCESS) {
        return;
    }
    WriteDword(key, L"ThemePreference",
               static_cast<DWORD>(static_cast<int>(settings.themePreference)));
    WriteDword(key, L"TaskbarMode",
               static_cast<DWORD>(static_cast<int>(settings.taskbarMode)));
    WriteDword(key, L"TaskbarGpu", static_cast<DWORD>(settings.taskbarGpu));
    WriteDword(key, L"SampleIntervalMs", static_cast<DWORD>(settings.intervalMs));
    WriteDword(key, L"PanelHistorySec", static_cast<DWORD>(settings.panelHistorySec));
    RegCloseKey(key);
}

bool IsSystemLightTheme(bool appsTheme) {
    DWORD value = 1;
    DWORD size = sizeof(value);
    const wchar_t* name = appsTheme ? L"AppsUseLightTheme" : L"SystemUsesLightTheme";
    const LSTATUS status =
        RegGetValueW(HKEY_CURRENT_USER,
                     L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize", name,
                     RRF_RT_REG_DWORD, nullptr, &value, &size);
    return status != ERROR_SUCCESS || value != 0;
}

bool ResolvePanelLightTheme(const UiSettings& settings) {
    if (settings.themePreference == ThemePreference::Light) {
        return true;
    }
    if (settings.themePreference == ThemePreference::Dark) {
        return false;
    }
    return IsSystemLightTheme(true);
}

}  // namespace wm
