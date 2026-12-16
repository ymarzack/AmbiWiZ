#pragma once

#include <windows.h>

#include "app/Config.h"
#include "capture/ScreenCapture.h"
#include "sync/SyncEngine.h"
#include "ui/TrayIcon.h"
#include "wiz/WizDevice.h"

#include <atomic>
#include <filesystem>
#include <mutex>
#include <optional>
#include <thread>
#include <vector>

namespace ambiwiz {

/// Main Win32 application window coordinating bulb discovery, live settings, preview, and tray.
class MainWindow {
public:
    static constexpr UINT kMsgDiscoveryDone = WM_USER + 2;
    static constexpr UINT kMsgManualPingDone = WM_USER + 3;
    static constexpr UINT_PTR kStatsTimerId = 1;

    explicit MainWindow(HINSTANCE hInstance);
    ~MainWindow();

    MainWindow(const MainWindow&) = delete;
    MainWindow& operator=(const MainWindow&) = delete;

    bool create(int nCmdShow);
    HWND handle() const { return hwnd_; }

private:
    static LRESULT CALLBACK windowProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    LRESULT handleMessage(UINT msg, WPARAM wParam, LPARAM lParam);

    void onCreate();
    void onDestroy();
    void onCommand(WORD id, WORD code, HWND ctrl);
    void onHScroll(HWND trackbar);
    void onPaint();
    void onTimer();

    void buildControls();
    void populateMonitors();
    void applyConfigToControls();
    void readSlidersAndUpdateConfig();
    void updateSliderLabels();
    void syncPresetComboFromGains();
    void updateSyncButtonState();
    void refreshBulbCombo(const std::string& selectMacOrIp);

    void startAsyncDiscovery(bool resolveSavedFirst);
    void startAsyncManualPing(const std::string& ip);
    void joinAsyncWorker();

    void toggleSync();
    void showFromTray();
    void quitApplication();

    int scale(int logicalPx) const;

    HINSTANCE hInstance_ = nullptr;
    HWND hwnd_ = nullptr;
    HFONT uiFont_ = nullptr;
    HFONT boldFont_ = nullptr;
    HICON appIconLarge_ = nullptr;
    HICON appIconSmall_ = nullptr;
    UINT dpi_ = 96;

    // Controls
    HWND bulbCombo_ = nullptr;
    HWND scanBtn_ = nullptr;
    HWND manualIpEdit_ = nullptr;
    HWND useIpBtn_ = nullptr;
    HWND bulbStatusLabel_ = nullptr;

    HWND monitorCombo_ = nullptr;
    HWND syncBtn_ = nullptr;
    RECT previewBoxRect_{};
    RECT previewTextRect_{};

    HWND modeCombo_ = nullptr;
    HWND freqSlider_ = nullptr;
    HWND freqValLabel_ = nullptr;
    HWND smoothSlider_ = nullptr;
    HWND smoothValLabel_ = nullptr;
    HWND satSlider_ = nullptr;
    HWND satValLabel_ = nullptr;
    HWND minDimSlider_ = nullptr;
    HWND minDimValLabel_ = nullptr;
    HWND midDimSlider_ = nullptr;
    HWND midDimValLabel_ = nullptr;
    HWND maxDimSlider_ = nullptr;
    HWND maxDimValLabel_ = nullptr;

    HWND chkRestore_ = nullptr;
    HWND chkBlackOff_ = nullptr;
    HWND chkTray_ = nullptr;

    HWND presetCombo_ = nullptr;
    HWND gainRSlider_ = nullptr;
    HWND gainRValLabel_ = nullptr;
    HWND gainGSlider_ = nullptr;
    HWND gainGValLabel_ = nullptr;
    HWND gainBSlider_ = nullptr;
    HWND gainBValLabel_ = nullptr;
    HWND chkWhiteLed_ = nullptr;
    HWND whiteTempSlider_ = nullptr;
    HWND whiteTempValLabel_ = nullptr;

    // State
    std::filesystem::path configPath_;
    AppConfig config_{};
    std::vector<MonitorInfo> monitors_;
    std::vector<WizDevice> devices_;
    SyncEngine syncEngine_;
    TrayIcon trayIcon_;

    std::thread asyncWorker_;
    std::atomic<bool> asyncBusy_{false};
    std::mutex asyncResultMutex_;
    std::vector<WizDevice> pendingDevices_;
    std::optional<WizDevice> pendingManualDevice_;
    std::string pendingManualIp_;

    bool exiting_ = false;
};

} // namespace ambiwiz
