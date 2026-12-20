#pragma once

#include <windows.h>

#include <cstdint>
#include <string>

namespace wm {

void EnablePerMonitorDpiAwareness();
UINT GetWindowDpi(HWND window);
int ScaleForDpi(int value, UINT dpi);
std::wstring GetModulePath();
bool IsFullscreenOrPresentationActive();
std::uint64_t PerformanceCounterFrequency();

}  // namespace wm
