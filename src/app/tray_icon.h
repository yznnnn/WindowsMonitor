#pragma once

#include <windows.h>
#include <shellapi.h>

#include <string>

namespace wm {

// Returns an icon owned by the caller. The icon is a ring showing CPU usage.
HICON CreateCpuIcon(int size, double percent, bool valid);

class TrayIcon {
public:
    TrayIcon(HWND window, UINT callbackMessage, UINT iconId);
    ~TrayIcon();

    TrayIcon(const TrayIcon&) = delete;
    TrayIcon& operator=(const TrayIcon&) = delete;

    bool Add();
    bool ReAdd();
    void Remove();

    // Takes ownership of the icon when it succeeds.
    bool SetIcon(HICON icon);
    bool SetTip(const std::wstring& tip);
    bool IsAdded() const { return added_; }

private:
    NOTIFYICONDATAW MakeData(DWORD flags) const;
    bool Notify(DWORD message, DWORD flags);

    HWND window_ = nullptr;
    UINT callbackMessage_ = 0;
    UINT iconId_ = 1;
    HICON icon_ = nullptr;
    std::wstring tip_;
    bool added_ = false;
};

}  // namespace wm
