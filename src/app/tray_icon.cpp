#include "app/tray_icon.h"

#include <objidl.h>
#include <gdiplus.h>
#include <shellapi.h>
#include <strsafe.h>

#include <algorithm>

namespace wm {
namespace {

HICON FallbackIcon() {
    const HICON systemIcon = LoadIconW(nullptr, IDI_APPLICATION);
    return systemIcon != nullptr ? CopyIcon(systemIcon) : nullptr;
}

}  // namespace

HICON CreateCpuIcon(int size, double percent, bool valid) {
    if (size < 8) {
        size = 8;
    }

    Gdiplus::Bitmap bitmap(size, size, PixelFormat32bppARGB);
    if (bitmap.GetLastStatus() != Gdiplus::Ok) {
        return FallbackIcon();
    }

    Gdiplus::Graphics graphics(&bitmap);
    graphics.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
    graphics.Clear(Gdiplus::Color(0, 0, 0, 0));

    const float inset = std::max(1.0f, static_cast<float>(size) * 0.12f);
    const float thickness = std::max(2.0f, static_cast<float>(size) * 0.16f);
    const Gdiplus::RectF ring(inset, inset, static_cast<float>(size) - inset * 2.0f,
                              static_cast<float>(size) - inset * 2.0f);

    Gdiplus::Pen backgroundPen(Gdiplus::Color(145, 190, 195, 205), thickness);
    backgroundPen.SetStartCap(Gdiplus::LineCapRound);
    backgroundPen.SetEndCap(Gdiplus::LineCapRound);
    graphics.DrawEllipse(&backgroundPen, ring);

    if (valid) {
        const double clamped = std::clamp(percent, 0.0, 100.0);
        Gdiplus::Color accent(255, 75, 200, 120);
        if (clamped >= 85.0) {
            accent = Gdiplus::Color(255, 238, 95, 95);
        } else if (clamped >= 60.0) {
            accent = Gdiplus::Color(255, 245, 180, 60);
        }

        Gdiplus::Pen arcPen(accent, thickness);
        arcPen.SetStartCap(Gdiplus::LineCapRound);
        arcPen.SetEndCap(Gdiplus::LineCapRound);
        const float sweep = static_cast<float>(clamped * 3.6);
        if (sweep >= 359.9f) {
            graphics.DrawEllipse(&arcPen, ring);
        } else if (sweep > 0.5f) {
            graphics.DrawArc(&arcPen, ring, -90.0f, sweep);
        }
    }

    HICON icon = nullptr;
    if (bitmap.GetHICON(&icon) != Gdiplus::Ok || icon == nullptr) {
        return FallbackIcon();
    }
    return icon;
}

TrayIcon::TrayIcon(HWND window, UINT callbackMessage, UINT iconId)
    : window_(window), callbackMessage_(callbackMessage), iconId_(iconId) {}

TrayIcon::~TrayIcon() {
    Remove();
    if (icon_ != nullptr) {
        DestroyIcon(icon_);
        icon_ = nullptr;
    }
}

NOTIFYICONDATAW TrayIcon::MakeData(DWORD flags) const {
    NOTIFYICONDATAW data{};
    data.cbSize = sizeof(data);
    data.hWnd = window_;
    data.uID = iconId_;
    data.uFlags = flags;
    data.uCallbackMessage = callbackMessage_;
    data.hIcon = icon_;
    data.uVersion = NOTIFYICON_VERSION_4;
    if (!tip_.empty()) {
        StringCchCopyW(data.szTip, _countof(data.szTip), tip_.c_str());
    }
    return data;
}

bool TrayIcon::Notify(DWORD message, DWORD flags) {
    NOTIFYICONDATAW data = MakeData(flags);
    return Shell_NotifyIconW(message, &data) != FALSE;
}

bool TrayIcon::Add() {
    if (icon_ == nullptr) {
        icon_ = CreateCpuIcon(GetSystemMetrics(SM_CXSMICON), 0.0, false);
    }
    if (icon_ == nullptr) {
        return false;
    }

    constexpr DWORD kFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP | NIF_SHOWTIP;
    if (!Notify(NIM_ADD, kFlags)) {
        return false;
    }
    added_ = true;

    // Version 4 delivers NIN_SELECT / NIN_KEYSELECT / WM_CONTEXTMENU.
    NOTIFYICONDATAW data = MakeData(0);
    data.uVersion = NOTIFYICON_VERSION_4;
    Shell_NotifyIconW(NIM_SETVERSION, &data);
    return true;
}

bool TrayIcon::ReAdd() {
    added_ = false;
    return Add();
}

void TrayIcon::Remove() {
    if (!added_) {
        return;
    }
    NOTIFYICONDATAW data = MakeData(0);
    Shell_NotifyIconW(NIM_DELETE, &data);
    added_ = false;
}

bool TrayIcon::SetIcon(HICON icon) {
    if (icon == nullptr) {
        return false;
    }

    HICON previous = icon_;
    icon_ = icon;
    if (added_) {
        constexpr DWORD kFlags = NIF_ICON | NIF_TIP | NIF_SHOWTIP;
        if (!Notify(NIM_MODIFY, kFlags)) {
            icon_ = previous;
            return false;
        }
    }
    if (previous != nullptr) {
        DestroyIcon(previous);
    }
    return true;
}

bool TrayIcon::SetTip(const std::wstring& tip) {
    tip_ = tip;
    if (!added_) {
        return true;
    }
    return Notify(NIM_MODIFY, NIF_TIP | NIF_SHOWTIP);
}

}  // namespace wm
