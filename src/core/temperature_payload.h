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
                                      std::wstring* error,
                                      bool hardenRuntimeRoot = true);

// Same as above, using %LOCALAPPDATA%\WindowsMonitor\runtime.
std::wstring EnsureTemperaturePayload(std::wstring* error);

// For non-elevated helper launches (e.g. wm_temp_probe) and RunAsInvoker smoke
// checks. Only when the current process is not elevated, falls back to a
// user-writable root (payload subdirectories/files remain hardened) if the
// admin-locked runtime root rejects a new payload hash.
std::wstring EnsureTemperaturePayloadNonElevatedFallback(std::wstring* error);

}  // namespace wm
