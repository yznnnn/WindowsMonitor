#pragma once

#include "core/vnt_types.h"

#include <string>
#include <vector>

namespace wm::vnt {

// %LOCALAPPDATA%\WindowsMonitor\vnt — vnt2_web's working directory and the
// local profile store. Only SYSTEM/Administrators may write when elevated.
std::wstring VntDataDir();

bool EnsureVntDataDir(std::wstring* error = nullptr);

// Profiles are stored as UTF-8 JSON in <VntDataDir()>\profiles.json.
// A missing store yields an empty list; malformed data returns false.
bool LoadVntProfiles(std::vector<VntProfile>& profiles, std::wstring* error = nullptr);
bool SaveVntProfiles(const std::vector<VntProfile>& profiles, std::wstring* error = nullptr);

// Random config file name for a new profile: "vnt-<16 hex>.toml".
std::wstring NewVntProfileId();

}  // namespace wm::vnt
