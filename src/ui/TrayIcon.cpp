#include "ui/TrayIcon.h"

#include <shellapi.h>

#include <cwchar>

namespace ambiwiz {

TrayIcon::~TrayIcon() {
    destroy();
}

bool TrayIcon::create(HWND owner, HICON icon, const wchar_t* tooltip) {
    destroy();
    owner_ = owner;

    NOTIFYICONDATAW nid{};
    nid.cbSize = sizeof(nid);
    nid.hWnd = owner;
    nid.uID = 1;
    nid.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
    nid.uCallbackMessage = kCallbackMessage;
    nid.hIcon = icon;
    if (tooltip) {
        std::wcsncpy(nid.szTip, tooltip, 127);
        nid.szTip[127] = L'\0';
    }

    if (!Shell_NotifyIconW(NIM_ADD, &nid)) {
        return false;
    }
    added_ = true;
    return true;
}

void TrayIcon::destroy() {
    if (!added_) {
        return;
    }
    NOTIFYICONDATAW nid{};
    nid.cbSize = sizeof(nid);
    nid.hWnd = owner_;
    nid.uID = 1;
    Shell_NotifyIconW(NIM_DELETE, &nid);
    added_ = false;
    owner_ = nullptr;
}

void TrayIcon::updateTooltip(const wchar_t* tooltip) {
    if (!added_ || !tooltip) {
        return;
    }
    NOTIFYICONDATAW nid{};
    nid.cbSize = sizeof(nid);
    nid.hWnd = owner_;
    nid.uID = 1;
    nid.uFlags = NIF_TIP;
    std::wcsncpy(nid.szTip, tooltip, 127);
    nid.szTip[127] = L'\0';
    Shell_NotifyIconW(NIM_MODIFY, &nid);
}

void TrayIcon::showContextMenu(bool syncRunning) {
    if (!owner_) {
        return;
    }
    HMENU menu = CreatePopupMenu();
    if (!menu) {
        return;
    }

    AppendMenuW(menu, MF_STRING, kCmdToggleSync,
                syncRunning ? L"Arr\u00eater la synchro" : L"D\u00e9marrer la synchro");
    AppendMenuW(menu, MF_STRING, kCmdShowWindow, L"Afficher AmbiWiZ");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, kCmdExit, L"Quitter");

    POINT pt{};
    GetCursorPos(&pt);
    SetForegroundWindow(owner_);
    TrackPopupMenu(menu, TPM_RIGHTBUTTON | TPM_BOTTOMALIGN | TPM_LEFTALIGN,
                   pt.x, pt.y, 0, owner_, nullptr);
    PostMessageW(owner_, WM_NULL, 0, 0);
    DestroyMenu(menu);
}

} // namespace ambiwiz
