#pragma once

#include "core/vnt_types.h"

#include <string>
#include <vector>

namespace wm {

// Validation result for values entered in the profile editor or loaded from
// storage. The error text is user-facing (Chinese, covered by the UI font).
struct VntProfileValidation {
    bool ok = false;
    std::wstring error;
};

// Trim ASCII/Unicode whitespace at both ends.
std::wstring TrimVntText(const std::wstring& text);

// Splits the single-line server editor field on commas, semicolons and
// whitespace; returns trimmed, non-empty entries.
std::vector<std::wstring> SplitVntServers(const std::wstring& text);
std::wstring JoinVntServers(const std::vector<std::wstring>& servers);

// Validates the profile. Empty `id` is allowed (App assigns one on save).
VntProfileValidation ValidateVntProfile(const VntProfile& profile);

// Serializes the profile into the TOML accepted by vnt2_web's /api/config
// (UTF-8).
std::string SerializeVntProfileToml(const VntProfile& profile);

// Local profile store (JSON, UTF-8). Round-trips all fields including
// autoConnect. Malformed rows are skipped rather than aborting the whole load.
std::string SerializeVntProfilesJson(const std::vector<VntProfile>& profiles);
bool DeserializeVntProfilesJson(const std::string& utf8, std::vector<VntProfile>& out);

}  // namespace wm
