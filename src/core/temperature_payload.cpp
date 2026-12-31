#include "core/temperature_payload.h"
#include "core/secure_storage.h"

#include <windows.h>
#include <bcrypt.h>
#include <shlobj.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <iterator>
#include <string>
#include <vector>

namespace wm {
namespace {

namespace fs = std::filesystem;

constexpr std::size_t kSha256Bytes = 32;

struct PayloadSpec {
    UINT resourceId;
    const wchar_t* name;
};

// Keep this list in sync with WM_LHM_FILES / the generated temperature_payload.rc
// in CMakeLists.txt. The first resource is the helper executable.
constexpr PayloadSpec kPayloadSpecs[] = {
    {301, L"WindowsMonitor.SensorHost.exe"},
    {302, L"LibreHardwareMonitorLib.dll"},
    {303, L"HidSharp.dll"},
    {304, L"DiskInfoToolkit.dll"},
    {305, L"RAMSPDToolkit-NDD.dll"},
    {306, L"BlackSharp.Core.dll"},
    {307, L"System.Memory.dll"},
    {308, L"System.Buffers.dll"},
    {309, L"System.Numerics.Vectors.dll"},
    {310, L"System.Runtime.CompilerServices.Unsafe.dll"},
    {311, L"System.Security.AccessControl.dll"},
    {312, L"System.Security.Principal.Windows.dll"},
    {313, L"System.Threading.AccessControl.dll"},
};

struct PayloadFile {
    UINT resourceId;
    const wchar_t* name;
    const void* data;
    std::size_t size;
};

void SetError(std::wstring* error, const std::wstring& text) {
    if (error != nullptr) {
        *error = text;
    }
}

std::wstring ErrorWithCode(const wchar_t* what, DWORD code) {
    return std::wstring(what) + L"（错误 " + std::to_wstring(static_cast<unsigned long>(code)) +
           L"）";
}

bool LoadPayload(std::vector<PayloadFile>& files, std::wstring* error) {
    const HMODULE module = GetModuleHandleW(nullptr);
    files.clear();
    files.reserve(std::size(kPayloadSpecs));
    for (const PayloadSpec& spec : kPayloadSpecs) {
        const HRSRC resource =
            FindResourceW(module, MAKEINTRESOURCEW(spec.resourceId), MAKEINTRESOURCEW(10));
        if (resource == nullptr) {
            SetError(error, L"当前构建没有内置温度辅助进程");
            return false;
        }
        const DWORD size = SizeofResource(module, resource);
        const HGLOBAL loaded = LoadResource(module, resource);
        const void* data = loaded != nullptr ? LockResource(loaded) : nullptr;
        if (data == nullptr || size == 0) {
            SetError(error, L"内置温度辅助进程资源损坏");
            return false;
        }
        files.push_back(
            PayloadFile{spec.resourceId, spec.name, data, static_cast<std::size_t>(size)});
    }
    return true;
}

bool Sha256(const void* data, std::size_t size, std::array<unsigned char, kSha256Bytes>& digest) {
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
    return ok;
}

std::wstring HexDigest(const std::array<unsigned char, kSha256Bytes>& digest) {
    static constexpr wchar_t kHex[] = L"0123456789abcdef";
    std::wstring text(kSha256Bytes * 2, L'0');
    for (std::size_t i = 0; i < digest.size(); ++i) {
        text[i * 2] = kHex[digest[i] >> 4];
        text[i * 2 + 1] = kHex[digest[i] & 0x0f];
    }
    return text;
}

bool ComputePayloadKey(const std::vector<PayloadFile>& files, std::wstring& key) {
    std::vector<unsigned char> concatenated;
    std::size_t totalSize = 0;
    for (const PayloadFile& file : files) {
        totalSize += file.size;
    }
    concatenated.reserve(totalSize);
    for (const PayloadFile& file : files) {
        const auto* bytes = static_cast<const unsigned char*>(file.data);
        concatenated.insert(concatenated.end(), bytes, bytes + file.size);
    }

    std::array<unsigned char, kSha256Bytes> digest{};
    if (!Sha256(concatenated.data(), concatenated.size(), digest)) {
        return false;
    }
    key = HexDigest(digest);
    return true;
}

bool FileMatches(const fs::path& path, const PayloadFile& expected) {
    return secure::FileMatchesBytes(path.wstring(), expected.data, expected.size);
}

bool DirectoryMatches(const fs::path& directory, const std::vector<PayloadFile>& files) {
    for (const PayloadFile& file : files) {
        if (!FileMatches(directory / file.name, file)) {
            return false;
        }
    }
    return true;
}

bool WritePayloadFile(const fs::path& path, const PayloadFile& file, DWORD& errorCode) {
    const HANDLE handle = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW,
                                      FILE_ATTRIBUTE_NORMAL, nullptr);
    if (handle == INVALID_HANDLE_VALUE) {
        errorCode = GetLastError();
        return false;
    }

    const auto* bytes = static_cast<const unsigned char*>(file.data);
    std::size_t offset = 0;
    bool ok = true;
    while (offset < file.size) {
        const DWORD chunk = static_cast<DWORD>(
            std::min<std::size_t>(file.size - offset, 1024 * 1024));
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

bool IsPayloadDirectoryName(const std::wstring& name) {
    if (name.rfind(L"tmp-", 0) == 0) {
        return true;
    }
    if (name.size() != kSha256Bytes * 2) {
        return false;
    }
    return std::all_of(name.begin(), name.end(), [](wchar_t character) {
        return (character >= L'0' && character <= L'9') ||
               (character >= L'a' && character <= L'f');
    });
}

void CleanupOtherPayloadDirectories(const fs::path& runtimeDirectory, const std::wstring& keep) {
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
        if (name == keep || !IsPayloadDirectoryName(name)) {
            continue;
        }
        // Best effort: an older helper may still be exiting and hold its exe open.
        std::error_code ignored;
        fs::remove_all(entry.path(), ignored);
    }
}

// Replaces payload contents inside an already-existing target directory using
// same-volume per-file moves. Each staged file already carries its protected
// read-only ACL, which MoveFileEx preserves within the volume.
bool ReplacePayloadContents(const fs::path& stagingDirectory,
                            const fs::path& finalDirectory,
                            const std::vector<PayloadFile>& files) {
    std::error_code ec;
    if (!secure::GrantCurrentUserDirectoryRepairRights(finalDirectory.wstring())) {
        return false;
    }
    for (const PayloadFile& file : files) {
        const fs::path target = finalDirectory / file.name;
        if (MoveFileExW((stagingDirectory / file.name).c_str(), target.c_str(),
                        MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) == FALSE) {
            return false;
        }
        secure::ApplyAdminOnlyFileAcl(target.wstring());
    }
    // Remove unexpected regular files left behind in a tampered directory.
    fs::directory_iterator it(finalDirectory, ec);
    const fs::directory_iterator end;
    for (; !ec && it != end; it.increment(ec)) {
        const fs::path candidate = it->path();
        const std::wstring name = candidate.filename().wstring();
        const bool known = std::any_of(files.begin(), files.end(), [&](const PayloadFile& f) {
            return name == f.name;
        });
        if (!known) {
            const DWORD attrs = GetFileAttributesW(candidate.c_str());
            if (attrs != INVALID_FILE_ATTRIBUTES &&
                (attrs & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DIRECTORY)) == 0) {
                DeleteFileW(candidate.c_str());
            }
        }
    }
    secure::ApplyAdminOnlyDirectoryAcl(finalDirectory.wstring());
    std::error_code removeEc;
    fs::remove(stagingDirectory, removeEc);
    return true;
}

}  // namespace

std::wstring EnsureTemperaturePayload(const std::wstring& runtimeDirectory, std::wstring* error,
                                      bool hardenRuntimeRoot) {
    if (error != nullptr) {
        error->clear();
    }
    if (runtimeDirectory.empty()) {
        SetError(error, L"温度运行时目录无效");
        return {};
    }

    std::vector<PayloadFile> files;
    if (!LoadPayload(files, error)) {
        return {};
    }

    std::wstring key;
    if (!ComputePayloadKey(files, key)) {
        SetError(error, L"无法计算温度辅助进程校验值");
        return {};
    }

    const fs::path runtime(runtimeDirectory);
    const fs::path finalDirectory = runtime / key;
    const bool elevated = secure::IsCurrentProcessElevated();

    std::error_code ec;
    fs::create_directories(runtime, ec);
    if (ec) {
        SetError(error, ErrorWithCode(L"无法创建温度运行时目录", static_cast<DWORD>(ec.value())));
        return {};
    }
    // Elevated processes lock down the runtime root before staging anything in
    // it so a medium-integrity process can never write into it. Non-elevated
    // probes (for example --prepare-temperature under RunAsInvoker) apply the
    // same ACL after the initial payload has been placed inside.
    if (elevated && hardenRuntimeRoot &&
        !secure::EnsureSecureDirectory(runtime.wstring(), error)) {
        return {};
    }

    if (secure::VerifySecureDirectory(finalDirectory.wstring()) &&
        DirectoryMatches(finalDirectory, files) &&
        (!hardenRuntimeRoot || secure::VerifySecureDirectory(runtime.wstring()))) {
        for (const PayloadFile& file : files) {
            secure::ApplyAdminOnlyFileAcl((finalDirectory / file.name).wstring());
        }
        CleanupOtherPayloadDirectories(runtime, key);
        return (finalDirectory / files[0].name).wstring();
    }

    // Non-elevated staging into an existing user-owned runtime directory:
    // restore temporary owner-write (owner already holds implicit WRITE_DAC)
    // and lock it back down after installing. Once elevated runs transfer
    // ownership to Administrators this step fails for non-admins as intended.
    if (!elevated && hardenRuntimeRoot) {
        secure::GrantCurrentUserDirectoryRepairRights(runtime.wstring());
    }

    // Stage in the parent directory (same volume, user-writable for non-admin
    // smoke runs) and only lock down DACLs after the files are written.
    const fs::path stagingParent = runtime.parent_path().empty() ? runtime : runtime.parent_path();
    fs::path stagingDirectory;
    for (int attempt = 0; attempt < 100; ++attempt) {
        const std::wstring name = L"wm-payload-tmp-" + std::to_wstring(GetCurrentProcessId()) +
                                  L"-" + std::to_wstring(GetTickCount64()) + L"-" +
                                  std::to_wstring(attempt);
        const fs::path candidate = stagingParent / name;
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
        SetError(error, L"无法创建温度辅助进程临时目录");
        return {};
    }

    bool written = true;
    DWORD writeError = 0;
    for (const PayloadFile& file : files) {
        if (!WritePayloadFile(stagingDirectory / file.name, file, writeError)) {
            written = false;
            break;
        }
    }
    if (!written) {
        std::error_code ignored;
        fs::remove_all(stagingDirectory, ignored);
        SetError(error, ErrorWithCode(L"无法写入温度辅助进程文件", writeError));
        return {};
    }

    if (!DirectoryMatches(stagingDirectory, files)) {
        std::error_code ignored;
        fs::remove_all(stagingDirectory, ignored);
        SetError(error, L"温度辅助进程写入后校验失败");
        return {};
    }

    DWORD attrs = GetFileAttributesW(finalDirectory.wstring().c_str());
    if (attrs != INVALID_FILE_ATTRIBUTES &&
        (attrs & (FILE_ATTRIBUTE_REPARSE_POINT | ~FILE_ATTRIBUTE_DIRECTORY)) != 0) {
        RemoveDirectoryW(finalDirectory.wstring().c_str());
        DeleteFileW(finalDirectory.wstring().c_str());
        attrs = INVALID_FILE_ATTRIBUTES;
    }

    bool installed = false;
    if (attrs == INVALID_FILE_ATTRIBUTES) {
        std::error_code renameError;
        fs::rename(stagingDirectory, finalDirectory, renameError);
        installed = !renameError;
        if (installed) {
            for (const PayloadFile& file : files) {
                if (!secure::ApplyAdminOnlyFileAcl((finalDirectory / file.name).wstring())) {
                    installed = false;
                    break;
                }
            }
        }
    } else {
        // Move while staging still has default owner-writable DACL so source
        // files can be deleted from staging by non-elevated owners.
        installed = ReplacePayloadContents(stagingDirectory, finalDirectory, files);
        if (!installed) {
            std::error_code ignored;
            fs::remove_all(stagingDirectory, ignored);
            if (secure::VerifySecureDirectory(finalDirectory.wstring()) &&
                DirectoryMatches(finalDirectory, files)) {
                installed = true;
            }
        }
    }

    if (!installed ||
        (hardenRuntimeRoot && !secure::EnsureSecureDirectory(runtime.wstring(), nullptr)) ||
        !secure::ApplyAdminOnlyDirectoryAcl(finalDirectory.wstring()) ||
        !secure::VerifySecureDirectory(finalDirectory.wstring()) ||
        !DirectoryMatches(finalDirectory, files)) {
        SetError(error, L"无法准备安全温度辅助进程目录（请以管理员权限运行一次以修复）");
        return {};
    }

    CleanupOtherPayloadDirectories(runtime, key);
    return (finalDirectory / files[0].name).wstring();
}

std::wstring EnsureTemperaturePayload(std::wstring* error) {
    if (error != nullptr) {
        error->clear();
    }

    wchar_t localAppData[MAX_PATH]{};
    const HRESULT result = SHGetFolderPathW(nullptr, CSIDL_LOCAL_APPDATA | CSIDL_FLAG_CREATE,
                                            nullptr, SHGFP_TYPE_CURRENT, localAppData);
    if (FAILED(result)) {
        SetError(error, L"无法读取当前用户的本地应用数据目录");
        return {};
    }

    std::wstring runtimeDirectory = localAppData;
    runtimeDirectory += L"\\WindowsMonitor\\runtime";
    return EnsureTemperaturePayload(runtimeDirectory, error);
}

std::wstring EnsureTemperaturePayloadNonElevatedFallback(std::wstring* error) {
    std::wstring helper = EnsureTemperaturePayload(error);
    if (!helper.empty() || secure::IsCurrentProcessElevated()) {
        return helper;
    }

    wchar_t localAppData[MAX_PATH]{};
    if (FAILED(SHGetFolderPathW(nullptr, CSIDL_LOCAL_APPDATA | CSIDL_FLAG_CREATE, nullptr,
                                SHGFP_TYPE_CURRENT, localAppData))) {
        return {};
    }
    // Root stays user-writable so subsequent non-elevated builds (which produce
    // a fresh payload SHA-256 per compile) can extract alongside older ones;
    // every payload subdirectory and file still gets admin-only write ACLs.
    const std::wstring fallbackRoot =
        std::wstring(localAppData) + L"\\WindowsMonitor\\runtime-unprivileged";
    return EnsureTemperaturePayload(fallbackRoot, error, false);
}

}  // namespace wm




