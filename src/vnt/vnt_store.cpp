#include "vnt/vnt_store.h"

#include "core/json.h"
#include "core/secure_storage.h"
#include "core/vnt_profile.h"

#include <windows.h>
#include <bcrypt.h>
#include <shlobj.h>

#include <filesystem>
#include <system_error>
#include <vector>

namespace wm::vnt {
namespace {

namespace fs = std::filesystem;

void SetError(std::wstring* error, const std::wstring& text) {
    if (error != nullptr) {
        *error = text;
    }
}

std::wstring ProfilesPath() {
    return VntDataDir() + L"\\profiles.json";
}

bool ReadFileBytes(const std::wstring& path, std::string& out, bool& missing) {
    missing = false;
    out.clear();
    const HANDLE file = CreateFileW(path.c_str(), GENERIC_READ,
                                    FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                    nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        const DWORD error = GetLastError();
        if (error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND) {
            missing = true;
        }
        return false;
    }
    char buffer[8192];
    for (;;) {
        DWORD read = 0;
        if (ReadFile(file, buffer, sizeof(buffer), &read, nullptr) == FALSE) {
            CloseHandle(file);
            return false;
        }
        if (read == 0) {
            break;
        }
        out.append(buffer, read);
        if (out.size() > 1024 * 1024) {
            CloseHandle(file);
            return false;
        }
    }
    CloseHandle(file);
    return true;
}

}  // namespace

std::wstring VntDataDir() {
    wchar_t localAppData[MAX_PATH]{};
    if (FAILED(SHGetFolderPathW(nullptr, CSIDL_LOCAL_APPDATA | CSIDL_FLAG_CREATE, nullptr,
                                SHGFP_TYPE_CURRENT, localAppData))) {
        return {};
    }
    return std::wstring(localAppData) + L"\\WindowsMonitor\\vnt";
}

bool EnsureVntDataDir(std::wstring* error) {
    const std::wstring directory = VntDataDir();
    if (directory.empty()) {
        SetError(error, L"无法读取当前用户的本地应用数据目录");
        return false;
    }
    if (secure::IsCurrentProcessElevated()) {
        return secure::EnsureSecureDirectory(directory, error);
    }
    std::error_code ec;
    fs::create_directories(directory, ec);
    if (ec) {
        SetError(error, L"无法创建组网数据目录");
        return false;
    }
    return true;
}

bool LoadVntProfiles(std::vector<VntProfile>& profiles, std::wstring* error) {
    profiles.clear();
    if (error != nullptr) {
        error->clear();
    }
    if (VntDataDir().empty()) {
        return true;
    }
    std::string bytes;
    bool missing = false;
    if (!ReadFileBytes(ProfilesPath(), bytes, missing)) {
        if (missing) {
            return true;
        }
        SetError(error, L"无法读取组网配置");
        return false;
    }
    if (!DeserializeVntProfilesJson(bytes, profiles)) {
        profiles.clear();
        SetError(error, L"组网配置已损坏");
        return false;
    }
    return true;
}

bool SaveVntProfiles(const std::vector<VntProfile>& profiles, std::wstring* error) {
    if (error != nullptr) {
        error->clear();
    }
    if (!EnsureVntDataDir(error)) {
        return false;
    }
    const std::string json = SerializeVntProfilesJson(profiles);
    const std::wstring path = ProfilesPath();
    if (!secure::WriteFileAtomically(path, json.data(), json.size())) {
        SetError(error, L"无法保存组网配置");
        return false;
    }
    if (secure::IsCurrentProcessElevated()) {
        secure::ApplyAdminOnlyFileAcl(path);
    }
    return true;
}

std::wstring NewVntProfileId() {
    unsigned char bytes[8]{};
    if (BCryptGenRandom(nullptr, bytes, static_cast<ULONG>(sizeof(bytes)),
                        BCRYPT_USE_SYSTEM_PREFERRED_RNG) < 0) {
        const ULONGLONG fallback = GetTickCount64() ^ (static_cast<ULONGLONG>(GetCurrentProcessId())
                                                       << 32);
        for (std::size_t i = 0; i < sizeof(bytes); ++i) {
            bytes[i] = static_cast<unsigned char>((fallback >> ((i % 8) * 8)) & 0xFF);
        }
    }
    static constexpr wchar_t kHex[] = L"0123456789abcdef";
    std::wstring id = L"vnt-";
    for (const unsigned char byte : bytes) {
        id.push_back(kHex[byte >> 4]);
        id.push_back(kHex[byte & 0x0F]);
    }
    id += L".toml";
    return id;
}

}  // namespace wm::vnt
