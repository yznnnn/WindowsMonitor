#pragma once

// Shared Win32 directory ACL and atomic file helpers used by elevated payload
// extraction (core) and private font cache materialisation (ui). Kept
// header-only and free of project includes so it does not cross layering
// boundaries. Callers must link advapi32.

#include <windows.h>
#include <aclapi.h>
#include <sddl.h>

#include <cstddef>
#include <cstring>
#include <filesystem>
#include <string>
#include <vector>

namespace wm::secure {

namespace detail {

class LocalSecurityDescriptor {
public:
    explicit LocalSecurityDescriptor(PSECURITY_DESCRIPTOR value) : value_(value) {}
    ~LocalSecurityDescriptor() {
        if (value_ != nullptr) {
            LocalFree(value_);
        }
    }
    PSECURITY_DESCRIPTOR get() const { return value_; }

    LocalSecurityDescriptor(const LocalSecurityDescriptor&) = delete;
    LocalSecurityDescriptor& operator=(const LocalSecurityDescriptor&) = delete;

private:
    PSECURITY_DESCRIPTOR value_ = nullptr;
};

class KernelHandle {
public:
    explicit KernelHandle(HANDLE handle) : handle_(handle) {}
    ~KernelHandle() {
        if (handle_ != nullptr && handle_ != INVALID_HANDLE_VALUE) {
            CloseHandle(handle_);
        }
    }
    HANDLE get() const { return handle_; }
    bool valid() const { return handle_ != nullptr && handle_ != INVALID_HANDLE_VALUE; }

    KernelHandle(const KernelHandle&) = delete;
    KernelHandle& operator=(const KernelHandle&) = delete;

private:
    HANDLE handle_;
};

}  // namespace detail

inline std::wstring CurrentUserSidString() {
    HANDLE token = nullptr;
    if (OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token) == FALSE) {
        return {};
    }
    DWORD needed = 0;
    GetTokenInformation(token, TokenUser, nullptr, 0, &needed);
    if (needed == 0) {
        CloseHandle(token);
        return {};
    }
    std::vector<unsigned char> buffer(needed);
    const BOOL ok = GetTokenInformation(token, TokenUser, buffer.data(), needed, &needed);
    CloseHandle(token);
    if (!ok) {
        return {};
    }
    const auto* user = reinterpret_cast<const TOKEN_USER*>(buffer.data());
    LPWSTR text = nullptr;
    if (ConvertSidToStringSidW(user->User.Sid, &text) == FALSE || text == nullptr) {
        return {};
    }
    std::wstring result(text);
    LocalFree(text);
    return result;
}

inline bool IsCurrentProcessElevated() {
    HANDLE token = nullptr;
    if (OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token) == FALSE) {
        return false;
    }
    TOKEN_ELEVATION elevation{};
    DWORD size = sizeof(elevation);
    const BOOL ok =
        GetTokenInformation(token, TokenElevation, &elevation, sizeof(elevation), &size);
    CloseHandle(token);
    return ok != FALSE && elevation.TokenIsElevated != 0;
}

// Only SYSTEM and Administrators may write; the interactive user keeps
// read/execute so non-elevated callers can verify or reuse an already prepared
// payload. 0x1200A9 = READ_CONTROL | SYNCHRONIZE | FILE_LIST_DIRECTORY |
// FILE_READ_ATTRIBUTES | FILE_READ_EA | FILE_TRAVERSE.
inline std::wstring AdminOnlyDirectorySddl() {
    // SetSecurityInfo rejects OWNER_SECURITY_INFORMATION with a NULL owner
    // (ERROR_INVALID_PARAMETER), so the owner must be part of the SDDL itself.
    const std::wstring sid = CurrentUserSidString();
    std::wstring sddl = L"O:BAD:P(A;OICI;FA;;;SY)(A;OICI;FA;;;BA)";
    if (!sid.empty()) {
        sddl += L"(A;OICI;0x1200A9;;;" + sid + L")";
    }
    return sddl;
}

inline bool ApplyDirectorySddl(const std::wstring& path, const std::wstring& sddl,
                               bool updateOwner) {
    detail::KernelHandle directory(CreateFileW(
        path.c_str(), WRITE_DAC | READ_CONTROL | (updateOwner ? WRITE_OWNER : 0),
        FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
        FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
    if (!directory.valid()) {
        return false;
    }

    PSECURITY_DESCRIPTOR rawSd = nullptr;
    if (ConvertStringSecurityDescriptorToSecurityDescriptorW(
            sddl.c_str(), SDDL_REVISION_1, &rawSd, nullptr) == FALSE ||
        rawSd == nullptr) {
        return false;
    }
    detail::LocalSecurityDescriptor sd(rawSd);

    PSID owner = nullptr;
    PACL dacl = nullptr;
    BOOL present = FALSE;
    BOOL defaulted = FALSE;
    if (GetSecurityDescriptorOwner(sd.get(), &owner, &defaulted) == FALSE ||
        GetSecurityDescriptorDacl(sd.get(), &present, &dacl, &defaulted) == FALSE || !present ||
        dacl == nullptr) {
        return false;
    }
    SECURITY_INFORMATION info = static_cast<SECURITY_INFORMATION>(
        DACL_SECURITY_INFORMATION | PROTECTED_DACL_SECURITY_INFORMATION |
        (updateOwner ? OWNER_SECURITY_INFORMATION : 0));
    return SetSecurityInfo(directory.get(), SE_FILE_OBJECT, info, owner, nullptr, dacl, nullptr) ==
           ERROR_SUCCESS;
}

inline bool ApplyAdminOnlyDirectoryAcl(const std::wstring& path) {
    return ApplyDirectorySddl(path, AdminOnlyDirectorySddl(), IsCurrentProcessElevated());
}

// 0x1200A9 = READ_CONTROL | SYNCHRONIZE | FILE_GENERIC_READ | FILE_EXECUTE on
// a file: read and launch allowed, write/delete/change-acl denied for the user.
inline bool ApplyAdminOnlyFileAcl(const std::wstring& path) {
    const std::wstring sid = CurrentUserSidString();
    if (sid.empty()) {
        return false;
    }
    detail::KernelHandle file(CreateFileW(
        path.c_str(), WRITE_DAC | READ_CONTROL, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
        OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
    if (!file.valid()) {
        return false;
    }
    PSECURITY_DESCRIPTOR rawSd = nullptr;
    const std::wstring sddl =
        L"D:P(A;;FA;;;SY)(A;;FA;;;BA)(A;;0x1200A9;;;" + sid + L")";
    if (ConvertStringSecurityDescriptorToSecurityDescriptorW(sddl.c_str(), SDDL_REVISION_1,
                                                             &rawSd, nullptr) == FALSE ||
        rawSd == nullptr) {
        return false;
    }
    detail::LocalSecurityDescriptor sd(rawSd);
    PACL dacl = nullptr;
    BOOL present = FALSE;
    BOOL defaulted = FALSE;
    if (GetSecurityDescriptorDacl(sd.get(), &present, &dacl, &defaulted) == FALSE || !present) {
        return false;
    }
    return SetSecurityInfo(file.get(), SE_FILE_OBJECT,
                           static_cast<SECURITY_INFORMATION>(DACL_SECURITY_INFORMATION |
                                                             PROTECTED_DACL_SECURITY_INFORMATION),
                           nullptr, nullptr, dacl, nullptr) == ERROR_SUCCESS;
}

// Grants the current user temporary write access while repairing a tampered
// directory. The caller must re-apply ApplyAdminOnlyDirectoryAcl afterwards.
inline bool GrantCurrentUserDirectoryRepairRights(const std::wstring& path) {
    const std::wstring sid = CurrentUserSidString();
    if (sid.empty()) {
        return false;
    }
    return ApplyDirectorySddl(
        path, L"D:(A;OICI;FA;;;SY)(A;OICI;FA;;;BA)(A;OICI;FA;;;" + sid + L")", false);
}

inline bool GrantCurrentUserFileRepairRights(const std::wstring& path) {
    const std::wstring sid = CurrentUserSidString();
    if (sid.empty()) {
        return false;
    }
    detail::KernelHandle file(CreateFileW(
        path.c_str(), WRITE_DAC | READ_CONTROL, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
        OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
    if (!file.valid()) {
        return false;
    }
    PSECURITY_DESCRIPTOR rawSd = nullptr;
    const std::wstring sddl = L"D:(A;;FA;;;SY)(A;;FA;;;BA)(A;;FA;;;" + sid + L")";
    if (ConvertStringSecurityDescriptorToSecurityDescriptorW(sddl.c_str(), SDDL_REVISION_1,
                                                             &rawSd, nullptr) == FALSE ||
        rawSd == nullptr) {
        return false;
    }
    detail::LocalSecurityDescriptor sd(rawSd);
    PACL dacl = nullptr;
    BOOL present = FALSE;
    BOOL defaulted = FALSE;
    if (GetSecurityDescriptorDacl(sd.get(), &present, &dacl, &defaulted) == FALSE || !present) {
        return false;
    }
    return SetSecurityInfo(file.get(), SE_FILE_OBJECT, DACL_SECURITY_INFORMATION, nullptr,
                           nullptr, dacl, nullptr) == ERROR_SUCCESS;
}

inline bool VerifySecureDirectory(const std::wstring& path) {
    const DWORD attributes = GetFileAttributesW(path.c_str());
    if (attributes == INVALID_FILE_ATTRIBUTES ||
        (attributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) !=
            FILE_ATTRIBUTE_DIRECTORY) {
        return false;
    }

    detail::KernelHandle directory(CreateFileW(
        path.c_str(), READ_CONTROL, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
        nullptr, OPEN_EXISTING,
        FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
    if (!directory.valid()) {
        return false;
    }

    PSID owner = nullptr;
    PACL dacl = nullptr;
    PSECURITY_DESCRIPTOR rawSd = nullptr;
    if (GetSecurityInfo(directory.get(), SE_FILE_OBJECT,
                       static_cast<SECURITY_INFORMATION>(OWNER_SECURITY_INFORMATION |
                                                        DACL_SECURITY_INFORMATION),
                       &owner, nullptr, &dacl, nullptr, &rawSd) != ERROR_SUCCESS ||
        rawSd == nullptr) {
        return false;
    }
    detail::LocalSecurityDescriptor sd(rawSd);

    SECURITY_DESCRIPTOR_CONTROL control = 0;
    DWORD revision = 0;
    if (GetSecurityDescriptorControl(sd.get(), &control, &revision) == FALSE ||
        (control & SE_DACL_PROTECTED) == 0 || dacl == nullptr) {
        return false;
    }

    // Elevated processes transfer ownership to Administrators so the implicit
    // owner WRITE_DAC right cannot be used by a medium-integrity user process.
    if (IsCurrentProcessElevated()) {
        PSID systemSid = nullptr;
        PSID adminsSid = nullptr;
        if (ConvertStringSidToSidW(L"S-1-5-18", &systemSid) == FALSE) {
            return false;
        }
        const bool adminsOk = ConvertStringSidToSidW(L"S-1-5-32-544", &adminsSid) != FALSE;
        const bool ownerOk =
            (systemSid != nullptr && EqualSid(owner, systemSid)) ||
            (adminsOk && adminsSid != nullptr && EqualSid(owner, adminsSid));
        LocalFree(systemSid);
        if (adminsSid != nullptr) {
            LocalFree(adminsSid);
        }
        if (!ownerOk) {
            return false;
        }
    }

    constexpr DWORD kWriteRights =
        GENERIC_WRITE | GENERIC_ALL | WRITE_DAC | WRITE_OWNER | DELETE | 0x00000002u |
        0x00000004u | 0x00000010u | 0x00000040u | 0x00000100u;
    PSID adminsSid = nullptr;
    PSID systemSid = nullptr;
    ConvertStringSidToSidW(L"S-1-5-32-544", &adminsSid);
    ConvertStringSidToSidW(L"S-1-5-18", &systemSid);

    bool secure = dacl->AceCount > 0;
    for (DWORD index = 0; secure && index < dacl->AceCount; ++index) {
        void* ace = nullptr;
        if (GetAce(dacl, index, &ace) == FALSE || ace == nullptr) {
            secure = false;
            break;
        }
        const auto* header = static_cast<const ACE_HEADER*>(ace);
        if (header->AceType != ACCESS_ALLOWED_ACE_TYPE) {
            continue;
        }
        const auto* allow = static_cast<const ACCESS_ALLOWED_ACE*>(ace);
        PSID sid = const_cast<PDWORD>(&allow->SidStart);
        const bool privileged =
            (systemSid != nullptr && EqualSid(sid, systemSid)) ||
            (adminsSid != nullptr && EqualSid(sid, adminsSid));
        if (!privileged && (allow->Mask & kWriteRights) != 0) {
            secure = false;
        }
    }
    if (systemSid != nullptr) {
        LocalFree(systemSid);
    }
    if (adminsSid != nullptr) {
        LocalFree(adminsSid);
    }
    return secure;
}

// Creates (or repairs) a directory whose DACL allows only SYSTEM/Administrators
// to write. Refuses or replaces reparse points so callers never write into a
// junction redirected by an unprivileged process.
inline bool EnsureSecureDirectory(const std::wstring& path, std::wstring* error = nullptr) {
    namespace fs = std::filesystem;
    std::error_code ec;
    const fs::path parent = fs::path(path).parent_path();
    if (!parent.empty()) {
        fs::create_directories(parent, ec);
    }

    const DWORD attributes = GetFileAttributesW(path.c_str());
    if (attributes != INVALID_FILE_ATTRIBUTES &&
        (attributes & (FILE_ATTRIBUTE_REPARSE_POINT | ~FILE_ATTRIBUTE_DIRECTORY)) != 0) {
        if ((attributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0) {
            RemoveDirectoryW(path.c_str());
            DeleteFileW(path.c_str());
        } else {
            DeleteFileW(path.c_str());
        }
    }
    if (GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES) {
        if (CreateDirectoryW(path.c_str(), nullptr) == FALSE &&
            GetLastError() != ERROR_ALREADY_EXISTS) {
            if (error != nullptr) {
                *error = L"无法创建安全目录（错误 " +
                         std::to_wstring(static_cast<unsigned long>(GetLastError())) + L"）";
            }
            return false;
        }
    }

    // If an existing directory rejects WRITE_DAC for the current owner or is
    // locked down with wrong contents, first restore owner-write for repair and
    // then apply the hardened DACL.
    if (!ApplyAdminOnlyDirectoryAcl(path)) {
        GrantCurrentUserDirectoryRepairRights(path);
        if (!ApplyAdminOnlyDirectoryAcl(path) || !VerifySecureDirectory(path)) {
            if (error != nullptr) {
                *error = L"无法设置安全目录权限";
            }
            return false;
        }
    }
    if (!VerifySecureDirectory(path)) {
        if (error != nullptr) {
            *error = L"目录权限校验未通过";
        }
        return false;
    }
    return true;
}

// Streaming full-byte comparison without allocating the whole expected buffer.
inline bool FileMatchesBytes(const std::wstring& path, const void* data, std::size_t size) {
    if (data == nullptr) {
        return false;
    }
    const DWORD attributes = GetFileAttributesW(path.c_str());
    if (attributes == INVALID_FILE_ATTRIBUTES ||
        (attributes & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DIRECTORY)) != 0) {
        return false;
    }

    detail::KernelHandle file(CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                                          OPEN_EXISTING,
                                          FILE_ATTRIBUTE_NORMAL | FILE_FLAG_SEQUENTIAL_SCAN |
                                              FILE_FLAG_OPEN_REPARSE_POINT,
                                          nullptr));
    if (!file.valid()) {
        return false;
    }
    LARGE_INTEGER fileSize{};
    if (GetFileSizeEx(file.get(), &fileSize) == FALSE || fileSize.QuadPart < 0 ||
        static_cast<unsigned long long>(fileSize.QuadPart) != size) {
        return false;
    }

    const auto* expected = static_cast<const unsigned char*>(data);
    std::vector<unsigned char> buffer(64 * 1024);
    std::size_t offset = 0;
    while (offset < size) {
        const DWORD chunk = static_cast<DWORD>(
            size - offset < buffer.size() ? size - offset : buffer.size());
        DWORD read = 0;
        if (ReadFile(file.get(), buffer.data(), chunk, &read, nullptr) == FALSE || read != chunk) {
            return false;
        }
        if (std::memcmp(buffer.data(), expected + offset, chunk) != 0) {
            return false;
        }
        offset += chunk;
    }
    return true;
}

inline bool WriteFileAtomically(const std::wstring& path, const void* data, std::size_t size) {
    if (data == nullptr || size == 0) {
        return false;
    }
    const std::wstring temp = path + L".tmp." + std::to_wstring(GetCurrentProcessId()) + L"." +
                              std::to_wstring(GetCurrentThreadId());
    bool ok = false;
    HANDLE file = CreateFileW(temp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                              FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        return false;
    }

    const auto* bytes = static_cast<const unsigned char*>(data);
    std::size_t offset = 0;
    ok = true;
    while (offset < size) {
        const DWORD chunk = static_cast<DWORD>(
            size - offset < 1024 * 1024 ? size - offset : 1024 * 1024);
        DWORD written = 0;
        if (WriteFile(file, bytes + offset, chunk, &written, nullptr) == FALSE || written == 0) {
            ok = false;
            break;
        }
        offset += written;
    }
    if (ok && FlushFileBuffers(file) == FALSE) {
        ok = false;
    }
    CloseHandle(file);

    if (ok) {
        ok = MoveFileExW(temp.c_str(), path.c_str(),
                         MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != FALSE;
    }
    if (!ok) {
        DeleteFileW(temp.c_str());
    }
    return ok;
}

}  // namespace wm::secure
