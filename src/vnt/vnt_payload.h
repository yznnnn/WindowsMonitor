#pragma once

#include <string>

namespace wm::vnt {

// Resource ID used by the generated vnt_payload.rc:
//   401 vnt2_web.exe (vnt v2.0.13, Apache-2.0)
//
// Extracts the embedded vnt2_web.exe into
// %LOCALAPPDATA%\WindowsMonitor\runtime\vnt-<payload-sha256> (a file named
// vnt2_web.exe), verifies existing bytes and returns the full path to the
// executable. Returns an empty string and sets error on failure.
std::wstring EnsureVntPayload(std::wstring* error);

}  // namespace wm::vnt
