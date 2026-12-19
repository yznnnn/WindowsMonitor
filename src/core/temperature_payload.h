#pragma once

#include <string>

namespace wm {

// Resource IDs used by the generated temperature_payload.rc:
//   301 WindowsMonitor.SensorHost.exe
//   302 LibreHardwareMonitorLib.dll
//   303 HidSharp.dll
//
// Extracts the embedded helper payload to <runtimeDirectory>\<payload-sha256>\,
// verifies files that already exist there, and returns the path to the helper
// executable. Returns an empty string and sets error on failure.
std::wstring EnsureTemperaturePayload(const std::wstring& runtimeDirectory,
                                      std::wstring* error);

// Same as above, using %LOCALAPPDATA%\WindowsMonitor\runtime.
std::wstring EnsureTemperaturePayload(std::wstring* error);

}  // namespace wm
