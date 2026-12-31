#include "core/temperature_client.h"

#include "core/secure_storage.h"
#include "core/temperature_payload.h"

#include <bcrypt.h>
#include <sddl.h>
#include <shellapi.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cwchar>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

namespace wm {
namespace {

constexpr std::size_t kMaxPendingLineBytes = 16 * 1024;
constexpr double kMinPlausibleTemperatureC = -50.0;
constexpr double kMaxPlausibleTemperatureC = 150.0;

std::wstring WidenUtf8(const std::string& text) {
    if (text.empty()) {
        return {};
    }
    const int length = MultiByteToWideChar(CP_UTF8, 0, text.data(),
                                           static_cast<int>(text.size()), nullptr, 0);
    if (length <= 0) {
        return {};
    }
    std::wstring result(static_cast<std::size_t>(length), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), result.data(),
                        length);
    return result;
}

std::vector<std::string> SplitTabs(const std::string& line) {
    std::vector<std::string> fields;
    std::size_t start = 0;
    for (;;) {
        const std::size_t tab = line.find('\t', start);
        if (tab == std::string::npos) {
            fields.push_back(line.substr(start));
            break;
        }
        fields.push_back(line.substr(start, tab - start));
        start = tab + 1;
    }
    return fields;
}

struct EventHandle {
    HANDLE value = nullptr;
    EventHandle() : value(CreateEventW(nullptr, TRUE, FALSE, nullptr)) {}
    ~EventHandle() {
        if (value != nullptr) {
            CloseHandle(value);
        }
    }
    EventHandle(const EventHandle&) = delete;
    EventHandle& operator=(const EventHandle&) = delete;
};

}  // namespace

TemperatureClient::~TemperatureClient() {
    Stop();
}

bool TemperatureClient::IsRunning() const {
    return running_.load(std::memory_order_acquire) && thread_.joinable();
}

TemperatureState TemperatureClient::Latest() const {
    std::lock_guard<std::mutex> lock(stateMutex_);
    return state_;
}

bool TemperatureClient::Start(bool elevate) {
    if (thread_.joinable()) {
        Stop();
    }
    if (pipe_ != nullptr) {
        CloseHandle(pipe_);
        pipe_ = nullptr;
    }
    if (stopEvent_ != nullptr) {
        CloseHandle(stopEvent_);
        stopEvent_ = nullptr;
    }
    if (job_ != nullptr) {
        CloseHandle(job_);
        job_ = nullptr;
    }
    childPid_ = 0;

    {
        std::lock_guard<std::mutex> lock(stateMutex_);
        state_ = TemperatureState{};
        state_.status = L"正在启动温度辅助进程…";
        pending_.clear();
    }

    std::wstring payloadError;
    // elevate=true (UAC elevation) must never use a user-writable fallback root.
    const std::wstring helper =
        !elevate ? EnsureTemperaturePayloadNonElevatedFallback(&payloadError)
                 : EnsureTemperaturePayload(&payloadError);
    if (helper.empty()) {
        std::lock_guard<std::mutex> lock(stateMutex_);
        state_.status = payloadError.empty() ? L"无法准备温度辅助进程" : payloadError;
        return false;
    }

    stopEvent_ = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (stopEvent_ == nullptr) {
        std::lock_guard<std::mutex> lock(stateMutex_);
        state_.status = L"无法创建温度辅助进程停止事件";
        return false;
    }

    unsigned int randomId = 0;
    if (BCryptGenRandom(nullptr, reinterpret_cast<PUCHAR>(&randomId), sizeof(randomId),
                       BCRYPT_USE_SYSTEM_PREFERRED_RNG) < 0) {
        randomId = static_cast<unsigned int>(GetTickCount64());
    }
    static std::atomic<std::uint32_t> sequence{0};
    const std::uint32_t seq = sequence.fetch_add(1, std::memory_order_relaxed);
    wchar_t shortName[128]{};
    swprintf_s(shortName, _countof(shortName), L"WindowsMonitor.SensorHost.%lu.%08x.%lu",
               static_cast<unsigned long>(GetCurrentProcessId()), randomId,
               static_cast<unsigned long>(seq));
    const std::wstring pipeName = std::wstring(L"\\\\.\\pipe\\") + shortName;

    // Restrict pipe DACL to SYSTEM, Administrators and this user (GRGW), and
    // reject remote SMB clients outright.
    SECURITY_ATTRIBUTES pipeSa{};
    PSECURITY_DESCRIPTOR pipeSd = nullptr;
    std::wstring pipeSddl = L"D:P(A;;FA;;;SY)(A;;FA;;;BA)";
    const std::wstring userSid = secure::CurrentUserSidString();
    if (!userSid.empty()) {
        pipeSddl += L"(A;;GRGW;;;" + userSid + L")";
    }
    if (ConvertStringSecurityDescriptorToSecurityDescriptorW(pipeSddl.c_str(), SDDL_REVISION_1,
                                                              &pipeSd, nullptr) != FALSE &&
        pipeSd != nullptr) {
        pipeSa.nLength = sizeof(pipeSa);
        pipeSa.lpSecurityDescriptor = pipeSd;
        pipeSa.bInheritHandle = FALSE;
    }

    SECURITY_ATTRIBUTES* saPtr =
        pipeSa.lpSecurityDescriptor != nullptr ? &pipeSa : nullptr;
    pipe_ = CreateNamedPipeW(pipeName.c_str(),
                             PIPE_ACCESS_INBOUND | FILE_FLAG_OVERLAPPED,
                             PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT |
                                 PIPE_REJECT_REMOTE_CLIENTS,
                             1, 0, 4096, 0, saPtr);
    if (pipe_ == INVALID_HANDLE_VALUE || pipe_ == nullptr) {
        // Some Windows builds reject PIPE_REJECT_REMOTE_CLIENTS with
        // ERROR_INVALID_PARAMETER; the restrictive DACL and post-connect
        // GetNamedPipeClientProcessId check still block remote clients.
        pipe_ = CreateNamedPipeW(pipeName.c_str(),
                                 PIPE_ACCESS_INBOUND | FILE_FLAG_OVERLAPPED,
                                 PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT, 1, 0, 4096,
                                 0, saPtr);
    }
    if (pipeSd != nullptr) {
        LocalFree(pipeSd);
    }
    if (pipe_ == INVALID_HANDLE_VALUE || pipe_ == nullptr) {
        pipe_ = nullptr;
        CloseHandle(stopEvent_);
        stopEvent_ = nullptr;
        std::lock_guard<std::mutex> lock(stateMutex_);
        state_.status = L"无法创建温度辅助进程通信管道";
        return false;
    }

    // Launch the child before spawning the reader thread so childPid_ is
    // immutable and race-free when the client PID is verified after connect.
    SHELLEXECUTEINFOW info{};
    info.cbSize = sizeof(info);
    info.fMask = SEE_MASK_NOCLOSEPROCESS;
    info.lpVerb = elevate ? L"runas" : nullptr;
    info.lpFile = helper.c_str();
    info.lpParameters = shortName;
    info.nShow = SW_HIDE;
    if (!ShellExecuteExW(&info)) {
        const DWORD error = GetLastError();
        if (info.hProcess != nullptr) {
            CloseHandle(info.hProcess);
        }
        CloseHandle(pipe_);
        pipe_ = nullptr;
        CloseHandle(stopEvent_);
        stopEvent_ = nullptr;
        std::lock_guard<std::mutex> lock(stateMutex_);
        if (error == ERROR_CANCELLED) {
            state_.status = L"温度监控需要管理员授权（已取消）";
        } else if (error == ERROR_FILE_NOT_FOUND) {
            state_.status = L"未找到温度辅助进程（可能被安全软件删除）";
        } else {
            wchar_t buffer[96]{};
            swprintf_s(buffer, _countof(buffer), L"无法启动温度辅助进程（错误 %lu）",
                       static_cast<unsigned long>(error));
            state_.status = buffer;
        }
        return false;
    }

    childPid_ = info.hProcess != nullptr ? GetProcessId(info.hProcess) : 0;

    // Bind the helper to a kill-on-close Job Object so a crashed or forcibly
    // terminated main process never leaves an orphaned admin SensorHost behind.
    // AssignProcessToJobObject can fail if already in a restrictive Job; in that
    // case best-effort degrade without blocking temperature startup.
    HANDLE job = CreateJobObjectW(nullptr, nullptr);
    if (job != nullptr) {
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION limitInfo{};
        limitInfo.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        if (SetInformationJobObject(job, JobObjectExtendedLimitInformation, &limitInfo,
                                    sizeof(limitInfo)) != FALSE &&
            info.hProcess != nullptr &&
            AssignProcessToJobObject(job, info.hProcess) != FALSE) {
            job_ = job;
        } else {
            CloseHandle(job);
        }
    }
    if (info.hProcess != nullptr) {
        CloseHandle(info.hProcess);
    }
    if (childPid_ == 0) {
        CloseHandle(pipe_);
        pipe_ = nullptr;
        CloseHandle(stopEvent_);
        stopEvent_ = nullptr;
        std::lock_guard<std::mutex> lock(stateMutex_);
        state_.status = L"无法获取温度辅助进程标识";
        return false;
    }

    stopRequested_.store(false, std::memory_order_release);
    running_.store(true, std::memory_order_release);
    try {
        thread_ = std::thread(&TemperatureClient::ReaderLoop, this);
    } catch (const std::system_error&) {
        running_.store(false, std::memory_order_release);
        stopRequested_.store(false, std::memory_order_release);
        childPid_ = 0;
        CloseHandle(pipe_);
        pipe_ = nullptr;
        CloseHandle(stopEvent_);
        stopEvent_ = nullptr;
        std::lock_guard<std::mutex> lock(stateMutex_);
        state_.status = L"无法启动温度通信线程";
        if (job_ != nullptr) {
            CloseHandle(job_);
            job_ = nullptr;
        }
        return false;
    }
    return true;
}

void TemperatureClient::Stop() {
    stopRequested_.store(true, std::memory_order_release);
    if (stopEvent_ != nullptr) {
        SetEvent(stopEvent_);
    }
    if (pipe_ != nullptr) {
        CancelIoEx(pipe_, nullptr);
    }
    if (thread_.joinable()) {
        thread_.join();
    }
    // pipe_ has a single close site: after the reader thread has been joined.
    if (pipe_ != nullptr) {
        CloseHandle(pipe_);
        pipe_ = nullptr;
    }
    // Closing the last Job handle terminates any still-running helper child.
    if (job_ != nullptr) {
        CloseHandle(job_);
        job_ = nullptr;
    }
    if (stopEvent_ != nullptr) {
        CloseHandle(stopEvent_);
        stopEvent_ = nullptr;
    }
    childPid_ = 0;
    running_.store(false, std::memory_order_release);
    stopRequested_.store(false, std::memory_order_release);
    {
        std::lock_guard<std::mutex> lock(stateMutex_);
        state_.connected = false;
        state_.elevated = false;
        state_.status = L"温度监控未启用";
        state_.readings.clear();
        pending_.clear();
    }
}

void TemperatureClient::ReaderLoop() {
    std::wstring finalStatus;
    bool normalStop = false;

    auto finish = [&]() {
        running_.store(false, std::memory_order_release);
        std::lock_guard<std::mutex> lock(stateMutex_);
        state_.connected = false;
        const bool stopped = stopRequested_.load(std::memory_order_acquire);
        if (!stopped && !state_.status.empty() &&
            state_.status != L"温度辅助进程已连接" && state_.status != finalStatus) {
            // Preserve a specific SensorHost `error` reason in the status line.
            state_.status = finalStatus + L"（" + state_.status + L"）";
        } else {
            state_.status = finalStatus;
        }
        state_.readings.clear();
        pending_.clear();
    };

    try {
        EventHandle connectEvent;
        if (connectEvent.value == nullptr) {
            finalStatus = L"温度通信初始化失败";
            finish();
            return;
        }

        OVERLAPPED connectOverlapped{};
        connectOverlapped.hEvent = connectEvent.value;
        BOOL connected = ConnectNamedPipe(pipe_, &connectOverlapped);
        DWORD connectError = GetLastError();
        bool ok = connected != FALSE || connectError == ERROR_PIPE_CONNECTED;
        if (!ok && connectError == ERROR_IO_PENDING) {
            HANDLE waits[2] = {connectEvent.value, stopEvent_};
            // Bound the connect wait so an exited/never-connected helper does
            // not leave ReaderLoop blocked forever (enables App auto-retry).
            const DWORD wait = WaitForMultipleObjects(2, waits, FALSE, 20000);
            if (wait != WAIT_OBJECT_0) {
                CancelIoEx(pipe_, &connectOverlapped);
                DWORD ignoredBytes = 0;
                GetOverlappedResult(pipe_, &connectOverlapped, &ignoredBytes, TRUE);
                normalStop = stopRequested_.load(std::memory_order_acquire);
                finalStatus = normalStop ? L"温度监控未启用"
                                         : (wait == WAIT_TIMEOUT ? L"连接温度辅助进程超时"
                                                                 : L"无法连接温度辅助进程");
                DisconnectNamedPipe(pipe_);
                finish();
                return;
            }
            DWORD transferred = 0;
            ok = GetOverlappedResult(pipe_, &connectOverlapped, &transferred, FALSE) != FALSE;
        }
        connectOverlapped.hEvent = nullptr;

        if (!ok) {
            normalStop = stopRequested_.load(std::memory_order_acquire);
            finalStatus = normalStop ? L"温度监控未启用"
                                     : L"无法连接温度辅助进程（可能需要管理员权限）";
            DisconnectNamedPipe(pipe_);
            finish();
            return;
        }

        ULONG clientPid = 0;
        if (childPid_ == 0 || GetNamedPipeClientProcessId(pipe_, &clientPid) == FALSE ||
            clientPid != childPid_) {
            finalStatus = L"温度辅助进程连接身份校验失败";
            DisconnectNamedPipe(pipe_);
            finish();
            return;
        }

        {
            std::lock_guard<std::mutex> lock(stateMutex_);
            state_.connected = true;
            state_.status = L"温度辅助进程已连接";
            state_.readings.clear();
            pending_.clear();
        }

        bool protocolError = false;
        std::string pendingText;
        while (!stopRequested_.load(std::memory_order_acquire)) {
            EventHandle readEvent;
            if (readEvent.value == nullptr) {
                protocolError = true;
                break;
            }
            OVERLAPPED readOverlapped{};
            readOverlapped.hEvent = readEvent.value;
            char buffer[4096];
            DWORD bytesRead = 0;
            const BOOL read = ReadFile(pipe_, buffer, sizeof(buffer), &bytesRead, &readOverlapped);
            const DWORD readError = GetLastError();
            bool success = read != FALSE;
            if (!success && readError == ERROR_IO_PENDING) {
                HANDLE waits[2] = {readEvent.value, stopEvent_};
                const DWORD wait = WaitForMultipleObjects(2, waits, FALSE, INFINITE);
                if (wait != WAIT_OBJECT_0) {
                    CancelIoEx(pipe_, &readOverlapped);
                    DWORD ignoredBytes = 0;
                    GetOverlappedResult(pipe_, &readOverlapped, &ignoredBytes, TRUE);
                    success = false;
                } else {
                    success = GetOverlappedResult(pipe_, &readOverlapped, &bytesRead, FALSE) != FALSE;
                }
            }
            if (!success || bytesRead == 0) {
                break;
            }

            pendingText.append(buffer, bytesRead);
            std::size_t consumed = 0;
            for (;;) {
                const std::size_t newline = pendingText.find('\n', consumed);
                if (newline == std::string::npos) {
                    break;
                }
                if (newline - consumed > kMaxPendingLineBytes) {
                    protocolError = true;
                    break;
                }
                std::string line = pendingText.substr(consumed, newline - consumed);
                consumed = newline + 1;
                if (!line.empty() && line.back() == '\r') {
                    line.pop_back();
                }
                ProcessLine(line);
            }
            if (protocolError) {
                break;
            }
            if (consumed > 0) {
                pendingText.erase(0, consumed);
            }
            if (pendingText.size() > kMaxPendingLineBytes) {
                protocolError = true;
                break;
            }
        }

        normalStop = stopRequested_.load(std::memory_order_acquire);
        if (protocolError) {
            finalStatus = L"温度辅助进程数据格式异常";
        } else {
            finalStatus = normalStop ? L"温度监控未启用" : L"温度辅助进程已退出";
        }
    } catch (...) {
        // Never let an exception escape a std::thread entry point.
        finalStatus = L"温度数据解析异常";
        normalStop = stopRequested_.load(std::memory_order_acquire);
        if (normalStop) {
            finalStatus = L"温度监控未启用";
        }
    }

    if (pipe_ != nullptr) {
        DisconnectNamedPipe(pipe_);
    }
    finish();
}

void TemperatureClient::ProcessLine(const std::string& line) {
    const std::vector<std::string> fields = SplitTabs(line);
    if (fields.empty()) {
        return;
    }
    if (fields[0] == "begin") {
        std::lock_guard<std::mutex> lock(stateMutex_);
        pending_.clear();
        return;
    }
    if (fields[0] == "end") {
        std::lock_guard<std::mutex> lock(stateMutex_);
        state_.readings = pending_;
        pending_.clear();
        if (state_.readings.empty()) {
            // Keep a more specific reason reported by SensorHost (for example
            // the missing PawnIO driver) instead of overwriting it.
            if (state_.status.empty() || state_.status == L"温度辅助进程已连接") {
                state_.status = L"未读取到温度传感器";
            }
        } else {
            state_.status.clear();
        }
        return;
    }
    if (fields[0] == "info" && fields.size() >= 3 && fields[1] == "elevated") {
        std::lock_guard<std::mutex> lock(stateMutex_);
        state_.elevated = fields[2] == "1";
        return;
    }
    if (fields[0] == "temp" && fields.size() >= 5) {
        char* end = nullptr;
        const double value = std::strtod(fields[4].c_str(), &end);
        if (end == fields[4].c_str() || *end != '\0' || !std::isfinite(value) ||
            value < kMinPlausibleTemperatureC || value > kMaxPlausibleTemperatureC) {
            return;
        }
        TemperatureReading reading;
        reading.category = WidenUtf8(fields[1]);
        reading.hardware = WidenUtf8(fields[2]);
        reading.sensor = WidenUtf8(fields[3]);
        reading.celsius = value;
        std::lock_guard<std::mutex> lock(stateMutex_);
        pending_.push_back(std::move(reading));
        return;
    }
    if (fields[0] == "status" && fields.size() >= 2) {
        if (fields[1] == "starting") {
            return;
        }
        std::lock_guard<std::mutex> lock(stateMutex_);
        state_.status = WidenUtf8(fields[1]);
        return;
    }
    if (fields[0] == "error" && fields.size() >= 2) {
        std::lock_guard<std::mutex> lock(stateMutex_);
        state_.status = WidenUtf8(fields[1]);
        return;
    }
}

}  // namespace wm
