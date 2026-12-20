#pragma once

#include <windows.h>

#include <string>

namespace wm {

void EnablePerMonitorDpiAwareness();
UINT GetWindowDpi(HWND window);
int ScaleForDpi(int value, UINT dpi);
std::wstring GetModulePath();
bool IsFullscreenOrPresentationActive();

}  // namespace wm
