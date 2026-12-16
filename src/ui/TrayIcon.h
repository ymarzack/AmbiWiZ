#pragma once

#include <windows.h>

namespace ambiwiz {

/// Manages the Windows notification area (system tray) icon and its context menu.
class TrayIcon {
public:
    static constexpr UINT kCallbackMessage = WM_USER + 1;
    static constexpr UINT kCmdToggleSync = 40001;
    static constexpr UINT kCmdShowWindow = 40002;
    static constexpr UINT kCmdExit = 40003;

    TrayIcon() = default;
    ~TrayIcon();

    TrayIcon(const TrayIcon&) = delete;
    TrayIcon& operator=(const TrayIcon&) = delete;

    bool create(HWND owner, HICON icon, const wchar_t* tooltip);
    void destroy();
    void updateTooltip(const wchar_t* tooltip);
    void showContextMenu(bool syncRunning);

private:
    HWND owner_ = nullptr;
    bool added_ = false;
};

} // namespace ambiwiz
