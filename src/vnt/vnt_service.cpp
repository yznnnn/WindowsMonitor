#include "vnt/vnt_service.h"

#include "core/json.h"
#include "vnt/vnt_payload.h"
#include "vnt/vnt_store.h"

#include <bcrypt.h>

#include <algorithm>
#include <cwctype>
#include <string>
#include <vector>

namespace wm::vnt {
namespace {

constexpr DWORD kReadyTimeoutMs = 8000;
constexpr DWORD kMaxConsoleReadBytes = 256 * 1024;
constexpr wchar_t kListeningMarker[] = L"Listening on http://";

std::wstring FormatError(const wchar_t* what, DWORD code) {
    return std::wstring(what) + L"（错误 " + std::to_wstring(static_cast<unsigned long>(code)) +
           L"）";
}

std::wstring GenerateToken() {
    unsigned char bytes[24]{};
    if (BCryptGenRandom(nullptr, bytes, static_cast<ULONG>(sizeof(bytes)),
                        BCRYPT_USE_SYSTEM_PREFERRED_RNG) < 0) {
        const ULONGLONG fallback = GetTickCount64() ^ (static_cast<ULONGLONG>(GetCurrentProcessId())
                                                       << 32);
        for (std::size_t i = 0; i < sizeof(bytes); ++i) {
            bytes[i] = static_cast<unsigned char>((fallback >> ((i % 8) * 8)) & 0xFF);
        }
    }
    static constexpr wchar_t kHex[] = L"0123456789abcdef";
    std::wstring token;
    token.reserve(sizeof(bytes) * 2);
    for (const unsigned char byte : bytes) {
        token.push_back(kHex[byte >> 4]);
        token.push_back(kHex[byte & 0x0F]);
    }
    return token;
}

std::wstring TrimLine(const std::wstring& line) {
    std::size_t begin = 0;
    std::size_t end = line.size();
    const auto space = [](wchar_t c) { return c == L' ' || c == L'\t' || c == L'\r' || c == L'\n'; };
    while (begin < end && space(line[begin])) {
        ++begin;
    }
    while (end > begin && space(line[end - 1])) {
        --end;
    }
    return line.substr(begin, end - begin);
}

std::vector<std::wstring> SplitLines(const std::wstring& text) {
    std::vector<std::wstring> lines;
    std::size_t start = 0;
    while (start <= text.size()) {
        const std::size_t newline = text.find(L'\n', start);
        const std::wstring line =
            newline == std::wstring::npos ? text.substr(start) : text.substr(start, newline - start);
        lines.push_back(line);
        if (newline == std::wstring::npos) {
            break;
        }
        start = newline + 1;
    }
    return lines;
}

struct AttrList {
    LPPROC_THREAD_ATTRIBUTE_LIST value = nullptr;
    ~AttrList() {
        if (value != nullptr) {
            DeleteProcThreadAttributeList(value);
            HeapFree(GetProcessHeap(), 0, value);
        }
    }
};

}  // namespace

VntService::~VntService() {
    Stop();
}

bool VntService::IsRunning() const {
    if (process_ == nullptr) {
        return false;
    }
    DWORD code = 0;
    return GetExitCodeProcess(process_, &code) != FALSE && code == STILL_ACTIVE;
}

std::string VntService::ReadConsoleLog() const {
    if (logPath_.empty()) {
        return {};
    }
    const HANDLE file = CreateFileW(logPath_.c_str(), GENERIC_READ,
                                    FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                    nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        return {};
    }
    LARGE_INTEGER size{};
    if (GetFileSizeEx(file, &size) == FALSE || size.QuadPart <= 0) {
        CloseHandle(file);
        return {};
    }
    LONGLONG offset = 0;
    if (static_cast<unsigned long long>(size.QuadPart) > kMaxConsoleReadBytes) {
        offset = size.QuadPart - static_cast<LONGLONG>(kMaxConsoleReadBytes);
        LARGE_INTEGER position{};
        position.QuadPart = offset;
        SetFilePointerEx(file, position, nullptr, FILE_BEGIN);
    }
    std::string content;
    char buffer[8192];
    for (;;) {
        DWORD read = 0;
        if (ReadFile(file, buffer, sizeof(buffer), &read, nullptr) == FALSE || read == 0) {
            break;
        }
        content.append(buffer, read);
    }
    CloseHandle(file);
    return content;
}

std::wstring VntService::OutputTail() const {
    const std::wstring wide = Utf8ToWide(ReadConsoleLog());
    const std::vector<std::wstring> lines = SplitLines(wide);
    std::wstring tail;
    for (auto it = lines.rbegin(); it != lines.rend(); ++it) {
        const std::wstring line = TrimLine(*it);
        if (!line.empty()) {
            tail = line;
            break;
        }
    }
    if (tail.size() > 200) {
        tail.resize(200);
        tail += L"…";
    }
    return tail;
}

std::wstring VntService::LastInstanceFailure(const std::wstring& fileName) const {
    if (fileName.empty()) {
        return {};
    }
    const std::wstring wide = Utf8ToWide(ReadConsoleLog());
    const std::wstring prefix = L"启动 VNT 实例 " + fileName + L" 失败: ";
    std::wstring reason;
    std::size_t search = 0;
    while (search < wide.size()) {
        const std::size_t position = wide.find(prefix, search);
        if (position == std::wstring::npos) {
            break;
        }
        const std::size_t reasonStart = position + prefix.size();
        std::size_t reasonEnd = wide.find_first_of(L"\r\n", reasonStart);
        if (reasonEnd == std::wstring::npos) {
            reasonEnd = wide.size();
        }
        reason = TrimLine(wide.substr(reasonStart, reasonEnd - reasonStart));
        search = reasonEnd;
    }
    return reason;
}

bool VntService::Start(std::wstring* error) {
    if (error != nullptr) {
        error->clear();
    }
    Stop();

    std::wstring directoryError;
    std::wstring payloadError;
    const std::wstring dataDirectory = VntDataDir();
    const std::wstring executable = EnsureVntPayload(&payloadError);
    if (executable.empty()) {
        if (error != nullptr) {
            *error = payloadError.empty() ? L"无法准备 VNT 服务" : payloadError;
        }
        return false;
    }
    if (!EnsureVntDataDir(&directoryError)) {
        if (error != nullptr) {
            *error = directoryError.empty() ? L"无法准备 VNT 数据目录" : directoryError;
        }
        return false;
    }

    token_ = GenerateToken();
    logPath_ = dataDirectory + L"\\vnt2-web.console.log";

    SECURITY_ATTRIBUTES inheritable{};
    inheritable.nLength = sizeof(inheritable);
    inheritable.bInheritHandle = TRUE;
    const HANDLE logHandle = CreateFileW(logPath_.c_str(), GENERIC_WRITE,
                                         FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                         &inheritable, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL,
                                         nullptr);
    if (logHandle == INVALID_HANDLE_VALUE) {
        const DWORD code = GetLastError();
        if (error != nullptr) {
            *error = FormatError(L"无法创建 VNT 服务输出日志", code);
        }
        token_.clear();
        return false;
    }
    const HANDLE nulHandle = CreateFileW(L"NUL", GENERIC_READ,
                                         FILE_SHARE_READ | FILE_SHARE_WRITE, &inheritable,
                                         OPEN_EXISTING, 0, nullptr);

    std::wstring commandLine = L"\"" + executable + L"\" --addr 127.0.0.1:0 --token " + token_;
    std::vector<wchar_t> commandBuffer(commandLine.begin(), commandLine.end());
    commandBuffer.push_back(L'\0');

    STARTUPINFOEXW startup{};
    startup.StartupInfo.cb = sizeof(startup);
    startup.StartupInfo.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
    startup.StartupInfo.wShowWindow = SW_HIDE;
    startup.StartupInfo.hStdInput = nulHandle != INVALID_HANDLE_VALUE ? nulHandle : nullptr;
    startup.StartupInfo.hStdOutput = logHandle;
    startup.StartupInfo.hStdError = logHandle;

    // Only these two handles are inherited by the child.
    AttrList attributes;
    HANDLE inheritHandles[2] = {startup.StartupInfo.hStdInput, logHandle};
    SIZE_T attributeSize = 0;
    InitializeProcThreadAttributeList(nullptr, 1, 0, &attributeSize);
    attributes.value = static_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(
        HeapAlloc(GetProcessHeap(), 0, attributeSize));
    bool attributeListReady = attributes.value != nullptr &&
                              InitializeProcThreadAttributeList(attributes.value, 1, 0,
                                                                &attributeSize) != FALSE;
    if (attributeListReady) {
        attributeListReady = UpdateProcThreadAttribute(
                                 attributes.value, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST,
                                 inheritHandles, sizeof(inheritHandles), nullptr, nullptr) != FALSE;
    }
    if (attributeListReady) {
        startup.lpAttributeList = attributes.value;
    }

    PROCESS_INFORMATION processInfo{};
    DWORD creationFlags = CREATE_NO_WINDOW | CREATE_UNICODE_ENVIRONMENT;
    if (attributeListReady) {
        creationFlags |= EXTENDED_STARTUPINFO_PRESENT;
    }
    const BOOL created = CreateProcessW(
        executable.c_str(), commandBuffer.data(), nullptr, nullptr, TRUE, creationFlags, nullptr,
        dataDirectory.c_str(), &startup.StartupInfo, &processInfo);
    const DWORD createError = GetLastError();
    CloseHandle(logHandle);
    if (nulHandle != INVALID_HANDLE_VALUE) {
        CloseHandle(nulHandle);
    }
    if (created == FALSE) {
        if (error != nullptr) {
            *error = FormatError(L"无法启动 VNT 服务", createError);
        }
        token_.clear();
        return false;
    }
    CloseHandle(processInfo.hThread);
    process_ = processInfo.hProcess;

    const HANDLE job = CreateJobObjectW(nullptr, nullptr);
    if (job != nullptr) {
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION limitInfo{};
        limitInfo.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        if (SetInformationJobObject(job, JobObjectExtendedLimitInformation, &limitInfo,
                                    sizeof(limitInfo)) != FALSE &&
            AssignProcessToJobObject(job, process_) != FALSE) {
            job_ = job;
        } else {
            CloseHandle(job);
        }
    }

    if (!WaitUntilReady(error)) {
        Stop();
        return false;
    }
    return true;
}

bool VntService::WaitUntilReady(std::wstring* error) {
    const ULONGLONG deadline = GetTickCount64() + kReadyTimeoutMs;
    while (GetTickCount64() < deadline) {
        if (!IsRunning()) {
            const std::wstring tail = OutputTail();
            if (error != nullptr) {
                *error = L"VNT 服务启动失败" + (tail.empty() ? std::wstring() : L"：" + tail);
            }
            return false;
        }
        const std::wstring output = Utf8ToWide(ReadConsoleLog());
        const std::size_t marker = output.rfind(kListeningMarker);
        if (marker != std::wstring::npos) {
            std::size_t cursor = marker + (sizeof(kListeningMarker) / sizeof(wchar_t)) - 1;
            while (cursor < output.size()) {
                const std::size_t colon = output.find(L':', cursor);
                if (colon == std::wstring::npos) {
                    break;
                }
                cursor = colon + 1;
                unsigned int port = 0;
                int digits = 0;
                while (cursor < output.size() && output[cursor] >= L'0' &&
                       output[cursor] <= L'9') {
                    port = port * 10 + static_cast<unsigned int>(output[cursor] - L'0');
                    ++cursor;
                    ++digits;
                }
                if (digits >= 2 && port > 0 && port <= 65535) {
                    port_ = static_cast<unsigned short>(port);
                    return true;
                }
            }
        }
        Sleep(25);
    }
    if (error != nullptr) {
        const std::wstring tail = OutputTail();
        *error = L"等待 VNT 服务启动超时" + (tail.empty() ? std::wstring() : L"：" + tail);
    }
    return false;
}

void VntService::Stop() {
    if (process_ != nullptr) {
        if (IsRunning()) {
            TerminateProcess(process_, 0);
        }
        WaitForSingleObject(process_, 2000);
        CloseHandle(process_);
        process_ = nullptr;
    }
    if (job_ != nullptr) {
        CloseHandle(job_);
        job_ = nullptr;
    }
    port_ = 0;
    token_.clear();
}

}  // namespace wm::vnt
