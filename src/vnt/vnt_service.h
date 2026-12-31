#pragma once

#include <windows.h>

#include <string>
#include <vector>

namespace wm::vnt {

// Owns the embedded vnt2_web.exe child process. The child listens on an
// ephemeral loopback port with a per-launch bearer token; its stdout/stderr are
// captured to a log file so start failures (which some paths only write there)
// can be surfaced. The process is bound to a KILL_ON_JOB_CLOSE job so it exits
// with WindowsMonitor.
class VntService {
public:
    VntService() = default;
    ~VntService();

    VntService(const VntService&) = delete;
    VntService& operator=(const VntService&) = delete;

    // Extracts the payload, launches vnt2_web.exe and waits for the listening
    // line. Returns false and sets error on failure.
    bool Start(std::wstring* error);
    void Stop();

    bool IsRunning() const;
    unsigned short port() const { return port_; }
    const std::wstring& token() const { return token_; }

    // Last "启动 VNT 实例 <fileName> 失败: <reason>" line from the captured
    // console output, or an empty string when none was logged.
    std::wstring LastInstanceFailure(const std::wstring& fileName) const;
    // Short tail of the captured output for launch/handshake diagnostics.
    std::wstring OutputTail() const;

private:
    bool WaitUntilReady(std::wstring* error);
    std::string ReadConsoleLog() const;

    HANDLE process_ = nullptr;
    HANDLE job_ = nullptr;
    unsigned short port_ = 0;
    std::wstring token_;
    std::wstring logPath_;
};

}  // namespace wm::vnt
