#include "vnt/vnt_payload.h"

#include "core/secure_storage.h"

#include <windows.h>
#include <bcrypt.h>
#include <shlobj.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <filesystem>
#include <string>
#include <system_error>
#include <vector>

namespace wm::vnt {
namespace {

namespace fs = std::filesystem;

constexpr UINT kVntPayloadResourceId = 401;
constexpr wchar_t kVntPayloadFileName[] = L"vnt2_web.exe";
constexpr wchar_t kVntPayloadPrefix[] = L"vnt-";
constexpr std::size_t kSha256Bytes = 32;

void SetError(std::wstring* error, const std::wstring& text) {
    if (error != nullptr) {
        *error = text;
    }
}

std::wstring ErrorWithCode(const wchar_t* what, DWORD code) {
    return std::wstring(what) + L"（错误 " + std::to_wstring(static_cast<unsigned long>(code)) +
           L"）";
}

bool Sha256Hex(const void* data, std::size_t size, std::wstring& hex) {
    BCRYPT_ALG_HANDLE algorithm = nullptr;
    if (BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_SHA256_ALGORITHM, nullptr, 0) < 0) {
        return false;
    }
    DWORD objectLength = 0;
    DWORD resultLength = 0;
    bool ok = BCryptGetProperty(algorithm, BCRYPT_OBJECT_LENGTH,
                                reinterpret_cast<PUCHAR>(&objectLength), sizeof(objectLength),
                                &resultLength, 0) >= 0;
    std::vector<unsigned char> hashObject;
    BCRYPT_HASH_HANDLE hash = nullptr;
    if (ok) {
        hashObject.resize(objectLength);
        ok = BCryptCreateHash(algorithm, &hash, hashObject.data(), objectLength, nullptr, 0, 0) >= 0;
    }
    std::array<unsigned char, kSha256Bytes> digest{};
    if (ok) {
        ok = BCryptHashData(hash, reinterpret_cast<PUCHAR>(const_cast<void*>(data)),
                            static_cast<ULONG>(size), 0) >= 0;
    }
    if (ok) {
        ok = BCryptFinishHash(hash, digest.data(), static_cast<ULONG>(digest.size()), 0) >= 0;
    }
    if (hash != nullptr) {
        BCryptDestroyHash(hash);
    }
    BCryptCloseAlgorithmProvider(algorithm, 0);
    if (!ok) {
        return false;
    }
    static constexpr wchar_t kHex[] = L"0123456789abcdef";
    hex.assign(kSha256Bytes * 2, L'0');
    for (std::size_t i = 0; i < digest.size(); ++i) {
        hex[i * 2] = kHex[digest[i] >> 4];
        hex[i * 2 + 1] = kHex[digest[i] & 0x0f];
    }
    return true;
}

bool WriteAllBytes(const fs::path& path, const void* data, std::size_t size, DWORD& errorCode) {
    const HANDLE handle = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW,
                                      FILE_ATTRIBUTE_NORMAL, nullptr);
    if (handle == INVALID_HANDLE_VALUE) {
        errorCode = GetLastError();
        return false;
    }
    const auto* bytes = static_cast<const unsigned char*>(data);
    std::size_t offset = 0;
    bool ok = true;
    while (offset < size) {
        const DWORD chunk =
            static_cast<DWORD>(std::min<std::size_t>(size - offset, 1024 * 1024));
        DWORD written = 0;
        if (WriteFile(handle, bytes + offset, chunk, &written, nullptr) == FALSE || written == 0) {
            ok = false;
            break;
        }
        offset += written;
    }
    if (ok) {
        ok = FlushFileBuffers(handle) != FALSE;
    }
    if (!ok) {
        errorCode = GetLastError();
    }
    CloseHandle(handle);
    return ok;
}

bool HasVntPayloadPrefix(const std::wstring& name) {
    return name.rfind(kVntPayloadPrefix, 0) == 0 && name.size() > 16;
}

void CleanupOtherVntDirectories(const fs::path& runtimeDirectory, const std::wstring& keep) {
    std::error_code enumerationError;
    fs::directory_iterator iterator(runtimeDirectory, enumerationError);
    const fs::directory_iterator end;
    while (!enumerationError && iterator != end) {
        const fs::directory_entry entry = *iterator;
        iterator.increment(enumerationError);
        std::error_code typeError;
        if (!entry.is_directory(typeError) || typeError || entry.is_symlink(typeError)) {
            continue;
        }
        const DWORD attributes = GetFileAttributesW(entry.path().c_str());
        if (attributes != INVALID_FILE_ATTRIBUTES &&
            (attributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0) {
            continue;
        }
        const std::wstring name = entry.path().filename().wstring();
        if (name == keep || !HasVntPayloadPrefix(name)) {
            continue;
        }
        std::error_code ignored;
        fs::remove_all(entry.path(), ignored);
    }
}

}  // namespace

std::wstring EnsureVntPayload(std::wstring* error) {
    if (error != nullptr) {
        error->clear();
    }

    const HMODULE module = GetModuleHandleW(nullptr);
    const HRSRC resource = FindResourceW(module, MAKEINTRESOURCEW(kVntPayloadResourceId),
                                         MAKEINTRESOURCEW(10));
    if (resource == nullptr) {
        SetError(error, L"当前构建没有内置 VNT 服务");
        return {};
    }
    const DWORD resourceSize = SizeofResource(module, resource);
    const HGLOBAL loaded = LoadResource(module, resource);
    const void* data = loaded != nullptr ? LockResource(loaded) : nullptr;
    if (data == nullptr || resourceSize == 0) {
        SetError(error, L"内置 VNT 服务资源损坏");
        return {};
    }
    const auto size = static_cast<std::size_t>(resourceSize);

    std::wstring key;
    if (!Sha256Hex(data, size, key)) {
        SetError(error, L"无法计算 VNT 服务校验值");
        return {};
    }

    wchar_t localAppData[MAX_PATH]{};
    if (FAILED(SHGetFolderPathW(nullptr, CSIDL_LOCAL_APPDATA | CSIDL_FLAG_CREATE, nullptr,
                                SHGFP_TYPE_CURRENT, localAppData))) {
        SetError(error, L"无法读取当前用户的本地应用数据目录");
        return {};
    }
    const bool elevated = secure::IsCurrentProcessElevated();
    // The runtime root is shared with the temperature payload; vnt payload
    // directories use a distinct "vnt-" prefix so the temperature cleanup
    // routine (which only removes 64-hex directories) never deletes them.
    fs::path runtime = fs::path(localAppData) / L"WindowsMonitor" /
                       (elevated ? L"runtime" : L"runtime-unprivileged");
    const std::wstring directoryName = std::wstring(kVntPayloadPrefix) + key;
    const fs::path finalDirectory = runtime / directoryName;
    const fs::path exePath = finalDirectory / kVntPayloadFileName;

    std::error_code ec;
    if (elevated) {
        std::wstring directoryError;
        if (!secure::EnsureSecureDirectory(runtime.wstring(), &directoryError)) {
            SetError(error, directoryError.empty() ? L"无法准备 VNT 运行时目录" : directoryError);
            return {};
        }
    } else {
        fs::create_directories(runtime, ec);
        if (ec) {
            SetError(error, ErrorWithCode(L"无法创建 VNT 运行时目录",
                                          static_cast<DWORD>(ec.value())));
            return {};
        }
    }

    const auto installed = [&]() {
        if (secure::FileMatchesBytes(exePath.wstring(), data, size)) {
            if (!elevated) {
                return true;
            }
            return secure::VerifySecureDirectory(finalDirectory.wstring());
        }
        return false;
    };
    if (installed()) {
        if (elevated) {
            secure::ApplyAdminOnlyFileAcl(exePath.wstring());
        }
        CleanupOtherVntDirectories(runtime, directoryName);
        return exePath.wstring();
    }

    // Replace a partially written or tampered payload directory.
    if (GetFileAttributesW(finalDirectory.c_str()) != INVALID_FILE_ATTRIBUTES) {
        std::error_code removeError;
        fs::remove_all(finalDirectory, removeError);
        if (GetFileAttributesW(finalDirectory.c_str()) != INVALID_FILE_ATTRIBUTES) {
            SetError(error, L"无法修复 VNT 服务目录（请以管理员权限运行一次）");
            return {};
        }
    }

    fs::path stagingDirectory;
    for (int attempt = 0; attempt < 100; ++attempt) {
        const std::wstring name = L"wm-vnt-tmp-" + std::to_wstring(GetCurrentProcessId()) + L"-" +
                                  std::to_wstring(GetTickCount64()) + L"-" +
                                  std::to_wstring(attempt);
        const fs::path candidate = runtime / name;
        std::error_code createError;
        if (fs::create_directory(candidate, createError)) {
            stagingDirectory = candidate;
            break;
        }
        if (createError && createError.value() != ERROR_ALREADY_EXISTS) {
            break;
        }
    }
    if (stagingDirectory.empty()) {
        SetError(error, L"无法创建 VNT 服务临时目录");
        return {};
    }

    DWORD writeError = 0;
    if (!WriteAllBytes(stagingDirectory / kVntPayloadFileName, data, size, writeError)) {
        std::error_code ignored;
        fs::remove_all(stagingDirectory, ignored);
        SetError(error, ErrorWithCode(L"无法写入 VNT 服务文件", writeError));
        return {};
    }
    if (!secure::FileMatchesBytes((stagingDirectory / kVntPayloadFileName).wstring(), data,
                                  size)) {
        std::error_code ignored;
        fs::remove_all(stagingDirectory, ignored);
        SetError(error, L"VNT 服务写入后校验失败");
        return {};
    }

    std::error_code renameError;
    fs::rename(stagingDirectory, finalDirectory, renameError);
    if (renameError) {
        std::error_code ignored;
        fs::remove_all(stagingDirectory, ignored);
        SetError(error, L"无法安装 VNT 服务文件");
        return {};
    }
    if (elevated) {
        if (!secure::ApplyAdminOnlyFileAcl(exePath.wstring()) ||
            !secure::ApplyAdminOnlyDirectoryAcl(finalDirectory.wstring()) ||
            !secure::VerifySecureDirectory(finalDirectory.wstring()) ||
            !secure::FileMatchesBytes(exePath.wstring(), data, size)) {
            SetError(error, L"无法准备安全 VNT 服务目录（请以管理员权限运行一次）");
            return {};
        }
    } else if (!secure::FileMatchesBytes(exePath.wstring(), data, size)) {
        SetError(error, L"VNT 服务校验失败");
        return {};
    }
    CleanupOtherVntDirectories(runtime, directoryName);
    return exePath.wstring();
}

}  // namespace wm::vnt
