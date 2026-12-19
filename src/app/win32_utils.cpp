#include "app/win32_utils.h"

#include <shellapi.h>
#include <strsafe.h>

#include <algorithm>
#include <cmath>
#include <string>

namespace wm {

void EnablePerMonitorDpiAwareness() {
    using SetProcessDpiAwarenessContextFn = BOOL(WINAPI*)(DPI_AWARENESS_CONTEXT);
    const HMODULE user32 = GetModuleHandleW(L"user32.dll");
    if (user32 != nullptr) {
        const auto setContext = reinterpret_cast<SetProcessDpiAwarenessContextFn>(
            reinterpret_cast<void*>(GetProcAddress(user32, "SetProcessDpiAwarenessContext")));
        if (setContext != nullptr) {
            // DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2 == (HANDLE)-4
            const auto perMonitorAwareV2 = reinterpret_cast<DPI_AWARENESS_CONTEXT>(-4);
            if (setContext(perMonitorAwareV2)) {
                return;
            }
        }
    }
    SetProcessDPIAware();
}

UINT GetWindowDpi(HWND window) {
    using GetDpiForWindowFn = UINT(WINAPI*)(HWND);
    const HMODULE user32 = GetModuleHandleW(L"user32.dll");
    if (user32 != nullptr) {
        const auto getDpi = reinterpret_cast<GetDpiForWindowFn>(
            reinterpret_cast<void*>(GetProcAddress(user32, "GetDpiForWindow")));
        if (getDpi != nullptr && window != nullptr) {
            const UINT dpi = getDpi(window);
            if (dpi != 0) {
                return dpi;
            }
        }
    }

    HDC dc = GetDC(window);
    if (dc == nullptr) {
        return 96;
    }
    const int dpi = GetDeviceCaps(dc, LOGPIXELSX);
    ReleaseDC(window, dc);
    return dpi > 0 ? static_cast<UINT>(dpi) : 96;
}

int ScaleForDpi(int value, UINT dpi) {
    return MulDiv(value, static_cast<int>(dpi), 96);
}

std::wstring GetModulePath() {
    std::wstring path(MAX_PATH, L'\0');
    for (;;) {
        const DWORD length =
            GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size()));
        if (length == 0) {
            return {};
        }
        if (length < path.size() - 1) {
            path.resize(length);
            return path;
        }
        path.resize(path.size() * 2);
    }
}

std::wstring FormatBytes(std::uint64_t bytes, int decimals) {
    constexpr double kKiB = 1024.0;
    constexpr double kMiB = kKiB * 1024.0;
    constexpr double kGiB = kMiB * 1024.0;

    wchar_t buffer[64]{};
    if (bytes >= static_cast<std::uint64_t>(kGiB)) {
        StringCchPrintfW(buffer, _countof(buffer), L"%.*f GB", decimals,
                         static_cast<double>(bytes) / kGiB);
    } else if (bytes >= static_cast<std::uint64_t>(kMiB)) {
        StringCchPrintfW(buffer, _countof(buffer), L"%.*f MB", decimals,
                         static_cast<double>(bytes) / kMiB);
    } else if (bytes >= static_cast<std::uint64_t>(kKiB)) {
        StringCchPrintfW(buffer, _countof(buffer), L"%.*f KB", decimals,
                         static_cast<double>(bytes) / kKiB);
    } else {
        StringCchPrintfW(buffer, _countof(buffer), L"%llu B",
                         static_cast<unsigned long long>(bytes));
    }
    return buffer;
}

std::wstring FormatByteRate(double bytesPerSecond) {
    if (!std::isfinite(bytesPerSecond) || bytesPerSecond < 0.0) {
        return L"—";
    }

    constexpr double kKiB = 1024.0;
    constexpr double kMiB = kKiB * 1024.0;
    constexpr double kGiB = kMiB * 1024.0;

    wchar_t buffer[64]{};
    if (bytesPerSecond >= kGiB) {
        StringCchPrintfW(buffer, _countof(buffer), L"%.1f GB/s", bytesPerSecond / kGiB);
    } else if (bytesPerSecond >= kMiB) {
        StringCchPrintfW(buffer, _countof(buffer), L"%.1f MB/s", bytesPerSecond / kMiB);
    } else if (bytesPerSecond >= kKiB) {
        StringCchPrintfW(buffer, _countof(buffer), L"%.1f KB/s", bytesPerSecond / kKiB);
    } else {
        StringCchPrintfW(buffer, _countof(buffer), L"%.0f B/s", bytesPerSecond);
    }
    return buffer;
}

bool IsFullscreenOrPresentationActive() {
    QUERY_USER_NOTIFICATION_STATE state = QUNS_ACCEPTS_NOTIFICATIONS;
    if (FAILED(SHQueryUserNotificationState(&state))) {
        return false;
    }
    return state == QUNS_BUSY || state == QUNS_RUNNING_D3D_FULL_SCREEN ||
           state == QUNS_PRESENTATION_MODE;
}

}  // namespace wm
