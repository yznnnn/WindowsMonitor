#pragma once

#include <windows.h>

#include <cstdint>
#include <string>

namespace wm {

void EnablePerMonitorDpiAwareness();
UINT GetWindowDpi(HWND window);
int ScaleForDpi(int value, UINT dpi);
std::wstring GetModulePath();
std::wstring FormatBytes(std::uint64_t bytes, int decimals = 1);
std::wstring FormatByteRate(double bytesPerSecond);
bool IsFullscreenOrPresentationActive();

}  // namespace wm
