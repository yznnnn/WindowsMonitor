#include "ui/tray_icon.h"

#include <objidl.h>
#include <gdiplus.h>
#include <shellapi.h>
#include <strsafe.h>

#include <algorithm>

namespace wm {
namespace {

constexpr int kAppIconResource = 101;
constexpr int kTrayDarkResource = 102;
constexpr int kTrayLightResource = 103;

HICON FallbackIcon() {
    const HICON systemIcon = LoadIconW(nullptr, IDI_APPLICATION);
    return systemIcon != nullptr ? CopyIcon(systemIcon) : nullptr;
}

}  // namespace

HICON LoadBrandResource(int resourceId, int size) {
    if (size < 8) {
        size = 8;
    }
    HICON icon = static_cast<HICON>(LoadImageW(GetModuleHandleW(nullptr),
                                               MAKEINTRESOURCEW(resourceId), IMAGE_ICON, size,
                                               size, LR_DEFAULTCOLOR));
    return icon != nullptr ? icon : FallbackIcon();
}

HICON LoadAppBrandIcon(int size) {
    return LoadBrandResource(kAppIconResource, size);
}

HICON LoadTrayBrandIcon(bool lightTaskbar, int size) {
    return LoadBrandResource(lightTaskbar ? kTrayLightResource : kTrayDarkResource, size);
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
        icon_ = LoadTrayBrandIcon(true, GetSystemMetrics(SM_CXSMICON));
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
    if (tip == tip_) {
        return true;
    }
    tip_ = tip;
    if (!added_) {
        return true;
    }
    return Notify(NIM_MODIFY, NIF_TIP | NIF_SHOWTIP);
}

}  // namespace wm
