#include "core/format.h"

#include <windows.h>
#include <strsafe.h>

#include <algorithm>
#include <cmath>

namespace wm {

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

std::wstring FormatFixed(double value, int decimals) {
    wchar_t buffer[64]{};
    StringCchPrintfW(buffer, _countof(buffer), L"%.*f", std::clamp(decimals, 0, 9), value);
    return buffer;
}

void SplitValueUnit(const std::wstring& text, std::wstring& number, std::wstring& unit) {
    const std::size_t space = text.rfind(L' ');
    if (space == std::wstring::npos) {
        number = text;
        unit.clear();
        return;
    }
    number = text.substr(0, space);
    unit = text.substr(space + 1);
}

}  // namespace wm
