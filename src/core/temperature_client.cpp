#include "core/temperature_client.h"

#include <shellapi.h>

#include <algorithm>
#include <cstdlib>
#include <cwchar>
#include <string>
#include <utility>
#include <vector>

namespace wm {
namespace {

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

std::wstring ModuleDirectory() {
    std::wstring path(MAX_PATH, L'\0');
    for (;;) {
        const DWORD length =
            GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size()));
        if (length == 0) {
            return {};
        }
        if (length < path.size() - 1) {
            path.resize(length);
            break;
        }
        path.resize(path.size() * 2);
    }
    const std::size_t slash = path.find_last_of(L"\\/");
    if (slash == std::wstring::npos) {
        return {};
    }
    return path.substr(0, slash + 1);
}

}  // namespace

TemperatureClient::~TemperatureClient() {
    Stop();
}

std::wstring TemperatureClient::HelperPath() {
    return ModuleDirectory() + L"WindowsMonitor.SensorHost.exe";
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

    {
        std::lock_guard<std::mutex> lock(stateMutex_);
        state_ = TemperatureState{};
        state_.status = L"正在启动温度辅助进程…";
        pending_.clear();
    }

    stopRequested_.store(false, std::memory_order_release);
    stopEvent_ = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (stopEvent_ == nullptr) {
        std::lock_guard<std::mutex> lock(stateMutex_);
        state_.status = L"无法创建温度辅助进程停止事件";
        return false;
    }

    static std::atomic<std::uint32_t> sequence{0};
    const std::uint32_t id = sequence.fetch_add(1, std::memory_order_relaxed);
    wchar_t shortName[128]{};
    swprintf_s(shortName, _countof(shortName), L"WindowsMonitor.SensorHost.%lu.%lu",
               static_cast<unsigned long>(GetCurrentProcessId()),
               static_cast<unsigned long>(id));
    const std::wstring pipeName = std::wstring(L"\\\\.\\pipe\\") + shortName;

    pipe_ = CreateNamedPipeW(pipeName.c_str(),
                             PIPE_ACCESS_INBOUND | FILE_FLAG_OVERLAPPED,
                             PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT, 1, 0, 4096, 0,
                             nullptr);
    if (pipe_ == INVALID_HANDLE_VALUE || pipe_ == nullptr) {
        pipe_ = nullptr;
        CloseHandle(stopEvent_);
        stopEvent_ = nullptr;
        std::lock_guard<std::mutex> lock(stateMutex_);
        state_.status = L"无法创建温度辅助进程通信管道";
        return false;
    }

    running_.store(true, std::memory_order_release);
    thread_ = std::thread(&TemperatureClient::ReaderLoop, this);

    const std::wstring helper = HelperPath();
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
        Stop();
        std::lock_guard<std::mutex> lock(stateMutex_);
        if (error == ERROR_CANCELLED) {
            state_.status = L"温度监控需要管理员授权（已取消）";
        } else if (error == ERROR_FILE_NOT_FOUND) {
            state_.status = L"未找到 WindowsMonitor.SensorHost.exe";
        } else {
            wchar_t buffer[96]{};
            swprintf_s(buffer, _countof(buffer), L"无法启动温度辅助进程（错误 %lu）",
                       static_cast<unsigned long>(error));
            state_.status = buffer;
        }
        return false;
    }
    if (info.hProcess != nullptr) {
        CloseHandle(info.hProcess);
    }
    return true;
}

void TemperatureClient::Stop() {
    stopRequested_.store(true, std::memory_order_release);
    if (stopEvent_ != nullptr) {
        SetEvent(stopEvent_);
    }
    if (thread_.joinable()) {
        thread_.join();
    }
    if (stopEvent_ != nullptr) {
        CloseHandle(stopEvent_);
        stopEvent_ = nullptr;
    }
    if (pipe_ != nullptr) {
        CloseHandle(pipe_);
        pipe_ = nullptr;
    }
    running_.store(false, std::memory_order_release);
    stopRequested_.store(false, std::memory_order_release);
    std::lock_guard<std::mutex> lock(stateMutex_);
    state_.connected = false;
    state_.elevated = false;
    state_.status = L"温度监控未启用";
    state_.readings.clear();
    pending_.clear();
}

void TemperatureClient::ReaderLoop() {
    HANDLE connectEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (connectEvent == nullptr) {
        running_.store(false, std::memory_order_release);
        return;
    }

    OVERLAPPED connectOverlapped{};
    connectOverlapped.hEvent = connectEvent;
    BOOL connected = ConnectNamedPipe(pipe_, &connectOverlapped);
    DWORD connectError = GetLastError();
    bool ok = connected != FALSE || connectError == ERROR_PIPE_CONNECTED;
    if (!ok && connectError == ERROR_IO_PENDING) {
        HANDLE waits[2] = {connectEvent, stopEvent_};
        const DWORD wait = WaitForMultipleObjects(2, waits, FALSE, INFINITE);
        if (wait == WAIT_OBJECT_0 + 1) {
            CancelIoEx(pipe_, &connectOverlapped);
            CloseHandle(connectEvent);
            if (pipe_ != nullptr) {
                CloseHandle(pipe_);
                pipe_ = nullptr;
            }
            running_.store(false, std::memory_order_release);
            return;
        }
        DWORD transferred = 0;
        ok = GetOverlappedResult(pipe_, &connectOverlapped, &transferred, FALSE) != FALSE;
    }
    CloseHandle(connectEvent);

    if (!ok) {
        {
            std::lock_guard<std::mutex> lock(stateMutex_);
            state_.connected = false;
            state_.status = L"无法连接温度辅助进程（可能需要管理员权限）";
            state_.readings.clear();
        }
        if (pipe_ != nullptr) {
            CloseHandle(pipe_);
            pipe_ = nullptr;
        }
        running_.store(false, std::memory_order_release);
        return;
    }

    {
        std::lock_guard<std::mutex> lock(stateMutex_);
        state_.connected = true;
        state_.status = L"温度辅助进程已连接";
        state_.readings.clear();
        pending_.clear();
    }

    std::string pendingText;
    while (!stopRequested_.load(std::memory_order_acquire)) {
        HANDLE readEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        if (readEvent == nullptr) {
            break;
        }
        OVERLAPPED readOverlapped{};
        readOverlapped.hEvent = readEvent;
        char buffer[4096];
        DWORD bytesRead = 0;
        const BOOL read = ReadFile(pipe_, buffer, sizeof(buffer), &bytesRead, &readOverlapped);
        const DWORD readError = GetLastError();
        bool success = read != FALSE;
        if (!success && readError == ERROR_IO_PENDING) {
            HANDLE waits[2] = {readEvent, stopEvent_};
            const DWORD wait = WaitForMultipleObjects(2, waits, FALSE, INFINITE);
            if (wait == WAIT_OBJECT_0 + 1) {
                CancelIoEx(pipe_, &readOverlapped);
                CloseHandle(readEvent);
                break;
            }
            success = GetOverlappedResult(pipe_, &readOverlapped, &bytesRead, FALSE) != FALSE;
        }
        CloseHandle(readEvent);
        if (!success || bytesRead == 0) {
            break;
        }

        pendingText.append(buffer, bytesRead);
        for (;;) {
            const std::size_t newline = pendingText.find('\n');
            if (newline == std::string::npos) {
                break;
            }
            std::string line = pendingText.substr(0, newline);
            pendingText.erase(0, newline + 1);
            if (!line.empty() && line.back() == '\r') {
                line.pop_back();
            }
            ProcessLine(line);
        }
    }

    {
        std::lock_guard<std::mutex> lock(stateMutex_);
        state_.connected = false;
        state_.status = stopRequested_.load(std::memory_order_acquire)
                            ? L"温度监控未启用"
                            : L"温度辅助进程已退出";
        state_.readings.clear();
        pending_.clear();
    }
    if (pipe_ != nullptr) {
        CloseHandle(pipe_);
        pipe_ = nullptr;
    }
    running_.store(false, std::memory_order_release);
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
            state_.status = L"未读取到温度传感器";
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
        if (end == fields[4].c_str()) {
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
