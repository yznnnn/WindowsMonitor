#include "app/autostart.h"

#include "app/win32_utils.h"

#include <windows.h>

#include <string>

namespace wm {
namespace {

constexpr wchar_t kRunKey[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
constexpr wchar_t kValueName[] = L"WindowsMonitor";

std::wstring QuotedModulePath() {
    const std::wstring path = GetModulePath();
    if (path.empty()) {
        return {};
    }
    return L"\"" + path + L"\"";
}

}  // namespace

bool IsAutostartEnabled() {
    HKEY key = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, kRunKey, 0, KEY_QUERY_VALUE, &key) != ERROR_SUCCESS) {
        return false;
    }

    wchar_t buffer[2048]{};
    DWORD type = 0;
    DWORD size = sizeof(buffer);
    const LONG result = RegQueryValueExW(key, kValueName, nullptr, &type,
                                         reinterpret_cast<BYTE*>(buffer), &size);
    RegCloseKey(key);
    if (result != ERROR_SUCCESS || (type != REG_SZ && type != REG_EXPAND_SZ)) {
        return false;
    }

    const std::wstring expected = QuotedModulePath();
    return !expected.empty() && _wcsicmp(buffer, expected.c_str()) == 0;
}

bool SetAutostartEnabled(bool enabled) {
    HKEY key = nullptr;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, kRunKey, 0, nullptr, 0, KEY_SET_VALUE, nullptr,
                        &key, nullptr) != ERROR_SUCCESS) {
        return false;
    }

    bool ok = false;
    if (enabled) {
        const std::wstring command = QuotedModulePath();
        if (!command.empty()) {
            const DWORD bytes = static_cast<DWORD>((command.size() + 1) * sizeof(wchar_t));
            ok = RegSetValueExW(key, kValueName, 0, REG_SZ,
                                reinterpret_cast<const BYTE*>(command.c_str()), bytes) ==
                 ERROR_SUCCESS;
        }
    } else {
        const LONG result = RegDeleteValueW(key, kValueName);
        ok = result == ERROR_SUCCESS || result == ERROR_FILE_NOT_FOUND;
    }

    RegCloseKey(key);
    return ok;
}

}  // namespace wm
