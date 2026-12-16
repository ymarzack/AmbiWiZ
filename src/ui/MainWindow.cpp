#include "ui/MainWindow.h"

#include "resource.h"
#include "wiz/WizClient.h"

#include <commctrl.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cwchar>

namespace ambiwiz {

namespace {

constexpr wchar_t kWindowClassName[] = L"AmbiWiZMainWindow";

enum ControlId : WORD {
    IDC_BULB_COMBO = 1001,
    IDC_SCAN_BTN,
    IDC_MANUAL_IP_EDIT,
    IDC_USE_IP_BTN,
    IDC_BULB_STATUS,
    IDC_MONITOR_COMBO,
    IDC_SYNC_BTN,
    IDC_MODE_COMBO,
    IDC_FREQ_SLIDER,
    IDC_SMOOTH_SLIDER,
    IDC_SAT_SLIDER,
    IDC_MIN_DIM_SLIDER,
    IDC_MID_DIM_SLIDER,
    IDC_MAX_DIM_SLIDER,
    IDC_CHK_RESTORE,
    IDC_CHK_BLACKOFF,
    IDC_CHK_TRAY,
    IDC_PRESET_COMBO,
    IDC_GAIN_R_SLIDER,
    IDC_GAIN_G_SLIDER,
    IDC_GAIN_B_SLIDER,
    IDC_CHK_WHITE_LED,
    IDC_WHITE_TEMP_SLIDER
};

std::wstring utf8ToWide(const std::string& s) {
    if (s.empty()) {
        return {};
    }
    int len = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    if (len <= 0) {
        return {};
    }
    std::wstring out(static_cast<size_t>(len), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), out.data(), len);
    return out;
}

std::string wideToUtf8(const std::wstring& w) {
    if (w.empty()) {
        return {};
    }
    int len = WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    if (len <= 0) {
        return {};
    }
    std::string out(static_cast<size_t>(len), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), out.data(), len, nullptr, nullptr);
    return out;
}

/// Loads the embedded application icon at the requested pixel dimensions.
HICON loadAppIcon(HINSTANCE hInstance, int width, int height) {
    return static_cast<HICON>(LoadImageW(
        hInstance,
        MAKEINTRESOURCEW(IDI_APP_ICON),
        IMAGE_ICON,
        width,
        height,
        LR_DEFAULTCOLOR));
}

} // namespace

MainWindow::MainWindow(HINSTANCE hInstance)
    : hInstance_(hInstance), configPath_(defaultConfigPath()) {}

MainWindow::~MainWindow() {
    joinAsyncWorker();
    if (uiFont_) {
        DeleteObject(uiFont_);
    }
    if (boldFont_) {
        DeleteObject(boldFont_);
    }
    if (appIconLarge_) {
        DestroyIcon(appIconLarge_);
    }
    if (appIconSmall_) {
        DestroyIcon(appIconSmall_);
    }
}

int MainWindow::scale(int logicalPx) const {
    return MulDiv(logicalPx, static_cast<int>(dpi_), 96);
}

bool MainWindow::create(int nCmdShow) {
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = &MainWindow::windowProc;
    wc.hInstance = hInstance_;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_BTNFACE + 1);
    wc.lpszClassName = kWindowClassName;

    appIconLarge_ = loadAppIcon(hInstance_, GetSystemMetrics(SM_CXICON), GetSystemMetrics(SM_CYICON));
    appIconSmall_ = loadAppIcon(hInstance_, GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON));
    wc.hIcon = appIconLarge_;
    wc.hIconSm = appIconSmall_;

    RegisterClassExW(&wc);

    // Query system DPI before creating the window for crisp initial sizing.
    HDC screen = GetDC(nullptr);
    dpi_ = static_cast<UINT>(GetDeviceCaps(screen, LOGPIXELSX));
    ReleaseDC(nullptr, screen);

    const DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;
    RECT rc{0, 0, scale(470), scale(760)};
    AdjustWindowRectEx(&rc, style, FALSE, 0);

    hwnd_ = CreateWindowExW(
        0,
        kWindowClassName,
        L"AmbiWiZ \u2014 Synchro WiZ",
        style,
        CW_USEDEFAULT, CW_USEDEFAULT,
        rc.right - rc.left, rc.bottom - rc.top,
        nullptr, nullptr, hInstance_, this);

    if (!hwnd_) {
        return false;
    }

    ShowWindow(hwnd_, nCmdShow);
    UpdateWindow(hwnd_);
    return true;
}

LRESULT CALLBACK MainWindow::windowProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    MainWindow* self = nullptr;
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
        self = static_cast<MainWindow*>(cs->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        self->hwnd_ = hwnd;
    } else {
        self = reinterpret_cast<MainWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    }

    if (self) {
        return self->handleMessage(msg, wParam, lParam);
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

LRESULT MainWindow::handleMessage(UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
        case WM_CREATE:
            onCreate();
            return 0;

        case WM_COMMAND:
            onCommand(LOWORD(wParam), HIWORD(wParam), reinterpret_cast<HWND>(lParam));
            return 0;

        case WM_HSCROLL:
            onHScroll(reinterpret_cast<HWND>(lParam));
            return 0;

        case WM_PAINT:
            onPaint();
            return 0;

        case WM_TIMER:
            if (wParam == kStatsTimerId) {
                onTimer();
            }
            return 0;

        case WM_DISPLAYCHANGE:
            populateMonitors();
            syncEngine_.updateConfig(config_);
            return 0;

        case TrayIcon::kCallbackMessage:
            if (lParam == WM_LBUTTONDBLCLK) {
                showFromTray();
            } else if (lParam == WM_RBUTTONUP || lParam == WM_CONTEXTMENU) {
                trayIcon_.showContextMenu(syncEngine_.isRunning());
            }
            return 0;

        case kMsgDiscoveryDone: {
            joinAsyncWorker();
            std::vector<WizDevice> found;
            {
                std::lock_guard<std::mutex> lock(asyncResultMutex_);
                found = std::move(pendingDevices_);
            }
            EnableWindow(scanBtn_, TRUE);
            SetWindowTextW(scanBtn_, L"Scanner");

            devices_ = std::move(found);
            std::string targetKey = !config_.bulbMac.empty() ? config_.bulbMac : config_.bulbIp;
            refreshBulbCombo(targetKey);

            if (devices_.empty()) {
                SetWindowTextW(bulbStatusLabel_, L"Aucune ampoule d\u00e9tect\u00e9e (saisir l'IP manuellement si besoin)");
            } else if (!config_.bulbIp.empty()) {
                std::wstring msgText = L"Connect\u00e9e : " + utf8ToWide(config_.bulbIp);
                if (!config_.bulbMac.empty()) {
                    msgText += L" (MAC " + utf8ToWide(config_.bulbMac) + L")";
                }
                SetWindowTextW(bulbStatusLabel_, msgText.c_str());
            } else {
                std::wstring msgText = std::to_wstring(devices_.size()) + L" ampoule(s) trouv\u00e9e(s)";
                SetWindowTextW(bulbStatusLabel_, msgText.c_str());
            }
            return 0;
        }

        case kMsgManualPingDone: {
            joinAsyncWorker();
            std::optional<WizDevice> dev;
            std::string ip;
            {
                std::lock_guard<std::mutex> lock(asyncResultMutex_);
                dev = pendingManualDevice_;
                ip = pendingManualIp_;
            }
            EnableWindow(useIpBtn_, TRUE);

            if (dev) {
                bool updated = false;
                for (auto& existing : devices_) {
                    if ((!dev->mac.empty() && existing.mac == dev->mac) || existing.ip == dev->ip) {
                        existing = *dev;
                        updated = true;
                        break;
                    }
                }
                if (!updated) {
                    devices_.push_back(*dev);
                }
                config_.bulbIp = dev->ip;
                config_.bulbMac = dev->mac;
                config_.bulbModule = dev->moduleName;
                saveConfig(configPath_, config_);
                refreshBulbCombo(dev->mac.empty() ? dev->ip : dev->mac);

                std::wstring status = L"Connect\u00e9e : " + utf8ToWide(dev->ip) +
                                      L" (MAC " + utf8ToWide(dev->mac) + L")";
                SetWindowTextW(bulbStatusLabel_, status.c_str());
            } else {
                // Keep manual IP even if ping timed out (e.g. bulb powered off temporarily).
                config_.bulbIp = ip;
                config_.bulbMac.clear();
                config_.bulbModule = "Manuel";
                saveConfig(configPath_, config_);
                WizDevice fallback;
                fallback.ip = ip;
                fallback.moduleName = "Manuel (sans r\u00e9ponse)";
                devices_.push_back(fallback);
                refreshBulbCombo(ip);
                SetWindowTextW(bulbStatusLabel_, L"IP enregistr\u00e9e (aucune r\u00e9ponse au ping)");
            }
            return 0;
        }

        case WM_SYSCOMMAND:
            if ((wParam & 0xFFF0) == SC_MINIMIZE && config_.minimizeToTray) {
                ShowWindow(hwnd_, SW_HIDE);
                return 0;
            }
            break;

        case WM_CLOSE:
            if (!exiting_ && config_.minimizeToTray) {
                ShowWindow(hwnd_, SW_HIDE);
                return 0;
            }
            quitApplication();
            return 0;

        case WM_DESTROY:
            onDestroy();
            PostQuitMessage(0);
            return 0;
    }

    return DefWindowProcW(hwnd_, msg, wParam, lParam);
}

void MainWindow::onCreate() {
    uiFont_ = CreateFontW(-scale(13), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                          DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                          CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");
    boldFont_ = CreateFontW(-scale(13), 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE,
                            DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                            CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");

    config_ = loadConfig(configPath_);
    buildControls();
    populateMonitors();
    applyConfigToControls();

    trayIcon_.create(hwnd_, appIconSmall_, L"AmbiWiZ \u2014 Pr\u00eat");
    SetTimer(hwnd_, kStatsTimerId, 100, nullptr);

    // Automatically resolve remembered bulb or scan on startup.
    const bool hasSaved = !config_.bulbMac.empty() || !config_.bulbIp.empty();
    startAsyncDiscovery(hasSaved);
}

void MainWindow::onDestroy() {
    KillTimer(hwnd_, kStatsTimerId);
    syncEngine_.stop();
    joinAsyncWorker();
    trayIcon_.destroy();
    saveConfig(configPath_, config_);
}

void MainWindow::buildControls() {
    const int margin = scale(14);
    const int fullW = scale(442);

    auto makeCtrl = [&](const wchar_t* cls, const wchar_t* text, DWORD style,
                        int x, int y, int w, int h, WORD id, HFONT font = nullptr) -> HWND {
        HWND hWnd = CreateWindowExW(0, cls, text, WS_CHILD | WS_VISIBLE | style,
                                    x, y, w, h, hwnd_,
                                    reinterpret_cast<HMENU>(static_cast<UINT_PTR>(id)),
                                    hInstance_, nullptr);
        SendMessageW(hWnd, WM_SETFONT, reinterpret_cast<WPARAM>(font ? font : uiFont_), TRUE);
        return hWnd;
    };

    // Section 1: Ampoule WiZ
    int y = scale(10);
    makeCtrl(L"BUTTON", L"Ampoule WiZ (Wi-Fi local)", BS_GROUPBOX,
             margin, y, fullW, scale(122), 0, boldFont_);

    bulbCombo_ = makeCtrl(L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_VSCROLL | WS_TABSTOP,
                          margin + scale(12), y + scale(24), scale(318), scale(160), IDC_BULB_COMBO);
    scanBtn_ = makeCtrl(L"BUTTON", L"Scanner", BS_PUSHBUTTON | WS_TABSTOP,
                        margin + scale(338), y + scale(23), scale(92), scale(25), IDC_SCAN_BTN);

    makeCtrl(L"STATIC", L"IP manuelle :", SS_LEFT,
             margin + scale(12), y + scale(61), scale(82), scale(18), 0);
    manualIpEdit_ = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"",
                                    WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL | WS_TABSTOP,
                                    margin + scale(96), y + scale(58), scale(234), scale(23),
                                    hwnd_, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(IDC_MANUAL_IP_EDIT)),
                                    hInstance_, nullptr);
    SendMessageW(manualIpEdit_, WM_SETFONT, reinterpret_cast<WPARAM>(uiFont_), TRUE);

    useIpBtn_ = makeCtrl(L"BUTTON", L"Utiliser IP", BS_PUSHBUTTON | WS_TABSTOP,
                         margin + scale(338), y + scale(57), scale(92), scale(25), IDC_USE_IP_BTN);

    bulbStatusLabel_ = makeCtrl(L"STATIC", L"Recherche sur le r\u00e9seau...", SS_LEFT | SS_ENDELLIPSIS,
                                margin + scale(12), y + scale(92), scale(418), scale(18), IDC_BULB_STATUS);

    // Section 2: Synchronisation
    y += scale(132);
    makeCtrl(L"BUTTON", L"Synchronisation \u00c9cran", BS_GROUPBOX,
             margin, y, fullW, scale(128), 0, boldFont_);

    makeCtrl(L"STATIC", L"\u00c9cran :", SS_LEFT,
             margin + scale(12), y + scale(28), scale(55), scale(18), 0);
    monitorCombo_ = makeCtrl(L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_VSCROLL | WS_TABSTOP,
                             margin + scale(70), y + scale(24), scale(210), scale(140), IDC_MONITOR_COMBO);

    syncBtn_ = makeCtrl(L"BUTTON", L"D\u00e9marrer", BS_PUSHBUTTON | WS_TABSTOP,
                        margin + scale(290), y + scale(23), scale(140), scale(28), IDC_SYNC_BTN, boldFont_);

    previewBoxRect_ = {margin + scale(12), y + scale(62), margin + scale(78), y + scale(112)};
    previewTextRect_ = {margin + scale(90), y + scale(64), margin + scale(430), y + scale(112)};

    // Section 3: Réglages
    y += scale(138);
    makeCtrl(L"BUTTON", L"R\u00e9glages", BS_GROUPBOX,
             margin, y, fullW, scale(272), 0, boldFont_);

    makeCtrl(L"STATIC", L"Algorithme :", SS_LEFT,
             margin + scale(12), y + scale(27), scale(95), scale(18), 0);
    modeCombo_ = makeCtrl(L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_TABSTOP,
                          margin + scale(118), y + scale(23), scale(312), scale(100), IDC_MODE_COMBO);
    SendMessageW(modeCombo_, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"Dominante vive (Recommand\u00e9)"));
    SendMessageW(modeCombo_, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"Moyenne globale"));

    auto addSliderRow = [&](int rowY, const wchar_t* label, WORD id,
                            int minVal, int maxVal, HWND& sliderOut, HWND& valLabelOut) {
        makeCtrl(L"STATIC", label, SS_LEFT, margin + scale(12), rowY + scale(4), scale(118), scale(18), 0);
        sliderOut = makeCtrl(TRACKBAR_CLASSW, L"", TBS_HORZ | TBS_NOTICKS | WS_TABSTOP,
                             margin + scale(132), rowY, scale(236), scale(22), id);
        SendMessageW(sliderOut, TBM_SETRANGE, TRUE, MAKELPARAM(minVal, maxVal));
        valLabelOut = makeCtrl(L"STATIC", L"", SS_RIGHT,
                               margin + scale(372), rowY + scale(4), scale(58), scale(18), 0);
    };

    int sy = y + scale(54);
    const int step = scale(26);
    addSliderRow(sy + step * 0, L"Fr\u00e9quence :", IDC_FREQ_SLIDER, 1, 20, freqSlider_, freqValLabel_);
    addSliderRow(sy + step * 1, L"Lissage :", IDC_SMOOTH_SLIDER, 0, 95, smoothSlider_, smoothValLabel_);
    addSliderRow(sy + step * 2, L"Boost saturation :", IDC_SAT_SLIDER, 0, 200, satSlider_, satValLabel_);
    addSliderRow(sy + step * 3, L"Luminosit\u00e9 min :", IDC_MIN_DIM_SLIDER, 10, 100, minDimSlider_, minDimValLabel_);
    addSliderRow(sy + step * 4, L"Luminosit\u00e9 moy. :", IDC_MID_DIM_SLIDER, 25, 250, midDimSlider_, midDimValLabel_);
    addSliderRow(sy + step * 5, L"Luminosit\u00e9 max :", IDC_MAX_DIM_SLIDER, 10, 100, maxDimSlider_, maxDimValLabel_);

    int cy = sy + step * 6 + scale(6);
    chkRestore_ = makeCtrl(L"BUTTON", L"Restaurer l'ampoule \u00e0 l'arr\u00eat",
                           BS_AUTOCHECKBOX | WS_TABSTOP,
                           margin + scale(12), cy, scale(215), scale(20), IDC_CHK_RESTORE);
    chkBlackOff_ = makeCtrl(L"BUTTON", L"\u00c9teindre sur \u00e9cran noir",
                            BS_AUTOCHECKBOX | WS_TABSTOP,
                            margin + scale(235), cy, scale(195), scale(20), IDC_CHK_BLACKOFF);
    chkTray_ = makeCtrl(L"BUTTON", L"R\u00e9duire dans la zone de notification",
                        BS_AUTOCHECKBOX | WS_TABSTOP,
                        margin + scale(12), cy + scale(22), scale(300), scale(20), IDC_CHK_TRAY);

    // Section 4: Calibration ampoule (Blanc & RGB)
    y += scale(282);
    makeCtrl(L"BUTTON", L"Calibration ampoule (Blanc & RGB)", BS_GROUPBOX,
             margin, y, fullW, scale(186), 0, boldFont_);

    makeCtrl(L"STATIC", L"Profil :", SS_LEFT,
             margin + scale(12), y + scale(27), scale(95), scale(18), 0);
    presetCombo_ = makeCtrl(L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_TABSTOP,
                            margin + scale(118), y + scale(23), scale(312), scale(120), IDC_PRESET_COMBO);
    SendMessageW(presetCombo_, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"Standard (100 / 100 / 100)"));
    SendMessageW(presetCombo_, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"Philips WiZ \u2014 Blanc neutre (100 / 85 / 55)"));
    SendMessageW(presetCombo_, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"Chaud / Cin\u00e9ma (100 / 70 / 30)"));
    SendMessageW(presetCombo_, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"Personnalis\u00e9"));

    int calY = y + scale(54);
    const int calStep = scale(24);
    addSliderRow(calY + calStep * 0, L"Gain Rouge :", IDC_GAIN_R_SLIDER, 0, 100, gainRSlider_, gainRValLabel_);
    addSliderRow(calY + calStep * 1, L"Gain Vert :", IDC_GAIN_G_SLIDER, 0, 100, gainGSlider_, gainGValLabel_);
    addSliderRow(calY + calStep * 2, L"Gain Bleu :", IDC_GAIN_B_SLIDER, 0, 100, gainBSlider_, gainBValLabel_);

    chkWhiteLed_ = makeCtrl(L"BUTTON", L"Utiliser les LEDs blanches sur \u00e9crans clairs",
                            BS_AUTOCHECKBOX | WS_TABSTOP,
                            margin + scale(12), calY + calStep * 3 + scale(4), scale(390), scale(20), IDC_CHK_WHITE_LED);
    addSliderRow(calY + calStep * 3 + scale(28), L"Temp. blanc :", IDC_WHITE_TEMP_SLIDER,
                 2700, 6500, whiteTempSlider_, whiteTempValLabel_);
}

void MainWindow::populateMonitors() {
    monitors_ = enumerateMonitors();
    SendMessageW(monitorCombo_, CB_RESETCONTENT, 0, 0);
    for (const auto& mon : monitors_) {
        SendMessageW(monitorCombo_, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(mon.label.c_str()));
    }
    if (!monitors_.empty()) {
        int idx = resolveMonitorIndex(monitors_, config_.monitorIndex, config_.monitorId, config_.monitorName);
        SendMessageW(monitorCombo_, CB_SETCURSEL, static_cast<WPARAM>(idx), 0);

        const auto& chosen = monitors_[idx];
        const std::string chosenId = wideToUtf8(chosen.deviceId);
        const std::string chosenName = wideToUtf8(chosen.deviceName);
        const bool wasMissingId = config_.monitorId.empty();
        config_.monitorIndex = idx;
        if (wasMissingId || chosenId == config_.monitorId) {
            config_.monitorId = chosenId;
            config_.monitorName = chosenName;
            if (wasMissingId && !chosenId.empty()) {
                saveConfig(configPath_, config_);
            }
        }
    }
}

void MainWindow::applyConfigToControls() {
    SetWindowTextW(manualIpEdit_, utf8ToWide(config_.bulbIp).c_str());

    SendMessageW(modeCombo_, CB_SETCURSEL,
                 static_cast<WPARAM>(config_.colorMode == ColorMode::GlobalAverage ? 1 : 0), 0);

    SendMessageW(freqSlider_, TBM_SETPOS, TRUE, config_.frequencyHz);
    SendMessageW(smoothSlider_, TBM_SETPOS, TRUE, static_cast<LPARAM>(std::lround(config_.smoothing * 100.0f)));
    SendMessageW(satSlider_, TBM_SETPOS, TRUE, static_cast<LPARAM>(std::lround(config_.saturationBoost * 100.0f)));
    SendMessageW(minDimSlider_, TBM_SETPOS, TRUE, config_.minDimming);
    SendMessageW(midDimSlider_, TBM_SETPOS, TRUE, static_cast<LPARAM>(std::lround(config_.midBrightness * 100.0f)));
    SendMessageW(maxDimSlider_, TBM_SETPOS, TRUE, config_.maxDimming);

    SendMessageW(chkRestore_, BM_SETCHECK, config_.restoreOnStop ? BST_CHECKED : BST_UNCHECKED, 0);
    SendMessageW(chkBlackOff_, BM_SETCHECK, config_.turnOffOnBlack ? BST_CHECKED : BST_UNCHECKED, 0);
    SendMessageW(chkTray_, BM_SETCHECK, config_.minimizeToTray ? BST_CHECKED : BST_UNCHECKED, 0);

    SendMessageW(gainRSlider_, TBM_SETPOS, TRUE, static_cast<LPARAM>(std::lround(config_.gainR * 100.0f)));
    SendMessageW(gainGSlider_, TBM_SETPOS, TRUE, static_cast<LPARAM>(std::lround(config_.gainG * 100.0f)));
    SendMessageW(gainBSlider_, TBM_SETPOS, TRUE, static_cast<LPARAM>(std::lround(config_.gainB * 100.0f)));
    SendMessageW(chkWhiteLed_, BM_SETCHECK, config_.useWhiteLedOnNeutral ? BST_CHECKED : BST_UNCHECKED, 0);
    SendMessageW(whiteTempSlider_, TBM_SETPOS, TRUE, config_.whiteTempK);
    EnableWindow(whiteTempSlider_, config_.useWhiteLedOnNeutral ? TRUE : FALSE);

    syncPresetComboFromGains();
    updateSliderLabels();
}

void MainWindow::syncPresetComboFromGains() {
    int r = static_cast<int>(std::lround(config_.gainR * 100.0f));
    int g = static_cast<int>(std::lround(config_.gainG * 100.0f));
    int b = static_cast<int>(std::lround(config_.gainB * 100.0f));

    int presetIdx = 3; // Personnalisé
    if (r == 100 && g == 100 && b == 100) {
        presetIdx = 0;
    } else if (r == 100 && g == 85 && b == 55) {
        presetIdx = 1;
    } else if (r == 100 && g == 70 && b == 30) {
        presetIdx = 2;
    }
    SendMessageW(presetCombo_, CB_SETCURSEL, static_cast<WPARAM>(presetIdx), 0);
}

void MainWindow::updateSliderLabels() {
    wchar_t buf[32];
    std::swprintf(buf, 32, L"%d Hz", config_.frequencyHz);
    SetWindowTextW(freqValLabel_, buf);

    std::swprintf(buf, 32, L"%d %%", static_cast<int>(std::lround(config_.smoothing * 100.0f)));
    SetWindowTextW(smoothValLabel_, buf);

    std::swprintf(buf, 32, L"%d %%", static_cast<int>(std::lround(config_.saturationBoost * 100.0f)));
    SetWindowTextW(satValLabel_, buf);

    std::swprintf(buf, 32, L"%d %%", static_cast<int>(config_.minDimming));
    SetWindowTextW(minDimValLabel_, buf);

    std::swprintf(buf, 32, L"%d %%", static_cast<int>(std::lround(config_.midBrightness * 100.0f)));
    SetWindowTextW(midDimValLabel_, buf);

    std::swprintf(buf, 32, L"%d %%", static_cast<int>(config_.maxDimming));
    SetWindowTextW(maxDimValLabel_, buf);

    std::swprintf(buf, 32, L"%d %%", static_cast<int>(std::lround(config_.gainR * 100.0f)));
    SetWindowTextW(gainRValLabel_, buf);

    std::swprintf(buf, 32, L"%d %%", static_cast<int>(std::lround(config_.gainG * 100.0f)));
    SetWindowTextW(gainGValLabel_, buf);

    std::swprintf(buf, 32, L"%d %%", static_cast<int>(std::lround(config_.gainB * 100.0f)));
    SetWindowTextW(gainBValLabel_, buf);

    std::swprintf(buf, 32, L"%d K", config_.whiteTempK);
    SetWindowTextW(whiteTempValLabel_, buf);
}

void MainWindow::readSlidersAndUpdateConfig() {
    config_.frequencyHz = static_cast<int>(SendMessageW(freqSlider_, TBM_GETPOS, 0, 0));
    config_.smoothing = static_cast<float>(SendMessageW(smoothSlider_, TBM_GETPOS, 0, 0)) / 100.0f;
    config_.saturationBoost = static_cast<float>(SendMessageW(satSlider_, TBM_GETPOS, 0, 0)) / 100.0f;

    int minD = static_cast<int>(SendMessageW(minDimSlider_, TBM_GETPOS, 0, 0));
    int maxD = static_cast<int>(SendMessageW(maxDimSlider_, TBM_GETPOS, 0, 0));
    if (minD > maxD) {
        maxD = minD;
        SendMessageW(maxDimSlider_, TBM_SETPOS, TRUE, maxD);
    }
    config_.minDimming = static_cast<uint8_t>(minD);
    config_.midBrightness = static_cast<float>(SendMessageW(midDimSlider_, TBM_GETPOS, 0, 0)) / 100.0f;
    config_.maxDimming = static_cast<uint8_t>(maxD);

    config_.gainR = static_cast<float>(SendMessageW(gainRSlider_, TBM_GETPOS, 0, 0)) / 100.0f;
    config_.gainG = static_cast<float>(SendMessageW(gainGSlider_, TBM_GETPOS, 0, 0)) / 100.0f;
    config_.gainB = static_cast<float>(SendMessageW(gainBSlider_, TBM_GETPOS, 0, 0)) / 100.0f;
    config_.whiteTempK = static_cast<int>(SendMessageW(whiteTempSlider_, TBM_GETPOS, 0, 0));

    clampConfig(config_);
    syncPresetComboFromGains();
    updateSliderLabels();
    syncEngine_.updateConfig(config_);
    saveConfig(configPath_, config_);
}

void MainWindow::refreshBulbCombo(const std::string& selectMacOrIp) {
    SendMessageW(bulbCombo_, CB_RESETCONTENT, 0, 0);
    int selectedIdx = -1;
    for (size_t i = 0; i < devices_.size(); ++i) {
        const auto& d = devices_[i];
        std::string text = d.ip;
        if (!d.mac.empty()) {
            text += " \u2014 " + d.mac;
        }
        if (!d.moduleName.empty()) {
            text += " (" + d.moduleName + ")";
        }
        std::wstring wtext = utf8ToWide(text);
        SendMessageW(bulbCombo_, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(wtext.c_str()));

        if (!selectMacOrIp.empty() &&
            (d.mac == selectMacOrIp || d.ip == selectMacOrIp)) {
            selectedIdx = static_cast<int>(i);
        }
    }

    if (selectedIdx < 0 && !devices_.empty()) {
        selectedIdx = 0;
    }
    if (selectedIdx >= 0) {
        SendMessageW(bulbCombo_, CB_SETCURSEL, static_cast<WPARAM>(selectedIdx), 0);
        const auto& sel = devices_[selectedIdx];
        config_.bulbIp = sel.ip;
        config_.bulbMac = sel.mac;
        config_.bulbModule = sel.moduleName;
        SetWindowTextW(manualIpEdit_, utf8ToWide(sel.ip).c_str());
        saveConfig(configPath_, config_);
    }
}

void MainWindow::startAsyncDiscovery(bool resolveSavedFirst) {
    if (asyncBusy_.load()) {
        return;
    }
    joinAsyncWorker();
    asyncBusy_.store(true);
    EnableWindow(scanBtn_, FALSE);
    SetWindowTextW(scanBtn_, L"Scan...");
    SetWindowTextW(bulbStatusLabel_, resolveSavedFirst
                                         ? L"Reconnexion \u00e0 l'ampoule m\u00e9moris\u00e9e..."
                                         : L"Recherche sur le r\u00e9seau Wi-Fi...");

    const std::string savedMac = config_.bulbMac;
    const std::string savedIp = config_.bulbIp;

    asyncWorker_ = std::thread([this, resolveSavedFirst, savedMac, savedIp]() {
        WizClient client;
        std::vector<WizDevice> list;

        if (resolveSavedFirst) {
            if (auto resolved = client.resolveSavedDevice(savedMac, savedIp)) {
                list.push_back(*resolved);
            }
        }
        if (list.empty()) {
            list = client.discover(1200);
        }

        {
            std::lock_guard<std::mutex> lock(asyncResultMutex_);
            pendingDevices_ = std::move(list);
        }
        asyncBusy_.store(false);
        PostMessageW(hwnd_, kMsgDiscoveryDone, 0, 0);
    });
}

void MainWindow::startAsyncManualPing(const std::string& ip) {
    if (ip.empty() || asyncBusy_.load()) {
        return;
    }
    joinAsyncWorker();
    asyncBusy_.store(true);
    EnableWindow(useIpBtn_, FALSE);
    SetWindowTextW(bulbStatusLabel_, L"Test de connexion sur l'IP...");

    asyncWorker_ = std::thread([this, ip]() {
        WizClient client;
        auto dev = client.ping(ip, 450);
        {
            std::lock_guard<std::mutex> lock(asyncResultMutex_);
            pendingManualDevice_ = dev;
            pendingManualIp_ = ip;
        }
        asyncBusy_.store(false);
        PostMessageW(hwnd_, kMsgManualPingDone, 0, 0);
    });
}

void MainWindow::joinAsyncWorker() {
    if (asyncWorker_.joinable()) {
        asyncWorker_.join();
    }
}

void MainWindow::onCommand(WORD id, WORD code, HWND) {
    switch (id) {
        case IDC_SCAN_BTN:
            startAsyncDiscovery(false);
            break;

        case IDC_USE_IP_BTN: {
            wchar_t ipBuf[64] = {};
            GetWindowTextW(manualIpEdit_, ipBuf, 64);
            std::string ip = wideToUtf8(ipBuf);
            if (ip.empty()) {
                MessageBoxW(hwnd_, L"Veuillez saisir une adresse IP locale valide.",
                            L"AmbiWiZ", MB_ICONINFORMATION | MB_OK);
                break;
            }
            startAsyncManualPing(ip);
            break;
        }

        case IDC_BULB_COMBO:
            if (code == CBN_SELCHANGE) {
                int idx = static_cast<int>(SendMessageW(bulbCombo_, CB_GETCURSEL, 0, 0));
                if (idx >= 0 && idx < static_cast<int>(devices_.size())) {
                    config_.bulbIp = devices_[idx].ip;
                    config_.bulbMac = devices_[idx].mac;
                    config_.bulbModule = devices_[idx].moduleName;
                    SetWindowTextW(manualIpEdit_, utf8ToWide(config_.bulbIp).c_str());
                    saveConfig(configPath_, config_);
                    syncEngine_.updateConfig(config_);
                    std::wstring status = L"S\u00e9lectionn\u00e9e : " + utf8ToWide(config_.bulbIp) +
                                          L" (MAC " + utf8ToWide(config_.bulbMac) + L")";
                    SetWindowTextW(bulbStatusLabel_, status.c_str());
                }
            }
            break;

        case IDC_MONITOR_COMBO:
            if (code == CBN_SELCHANGE) {
                int idx = static_cast<int>(SendMessageW(monitorCombo_, CB_GETCURSEL, 0, 0));
                if (idx >= 0 && idx < static_cast<int>(monitors_.size())) {
                    config_.monitorIndex = idx;
                    config_.monitorId = wideToUtf8(monitors_[idx].deviceId);
                    config_.monitorName = wideToUtf8(monitors_[idx].deviceName);
                    syncEngine_.updateConfig(config_);
                    saveConfig(configPath_, config_);
                }
            }
            break;

        case IDC_MODE_COMBO:
            if (code == CBN_SELCHANGE) {
                int idx = static_cast<int>(SendMessageW(modeCombo_, CB_GETCURSEL, 0, 0));
                config_.colorMode = (idx == 1) ? ColorMode::GlobalAverage : ColorMode::DominantVibrant;
                syncEngine_.updateConfig(config_);
                saveConfig(configPath_, config_);
            }
            break;

        case IDC_SYNC_BTN:
            toggleSync();
            break;

        case IDC_CHK_RESTORE:
            config_.restoreOnStop = (SendMessageW(chkRestore_, BM_GETCHECK, 0, 0) == BST_CHECKED);
            syncEngine_.updateConfig(config_);
            saveConfig(configPath_, config_);
            break;

        case IDC_CHK_BLACKOFF:
            config_.turnOffOnBlack = (SendMessageW(chkBlackOff_, BM_GETCHECK, 0, 0) == BST_CHECKED);
            syncEngine_.updateConfig(config_);
            saveConfig(configPath_, config_);
            break;

        case IDC_CHK_TRAY:
            config_.minimizeToTray = (SendMessageW(chkTray_, BM_GETCHECK, 0, 0) == BST_CHECKED);
            saveConfig(configPath_, config_);
            break;

        case IDC_PRESET_COMBO:
            if (code == CBN_SELCHANGE) {
                int idx = static_cast<int>(SendMessageW(presetCombo_, CB_GETCURSEL, 0, 0));
                if (idx == 0) {
                    config_.gainR = 1.00f; config_.gainG = 1.00f; config_.gainB = 1.00f;
                } else if (idx == 1) {
                    config_.gainR = 1.00f; config_.gainG = 0.85f; config_.gainB = 0.55f;
                } else if (idx == 2) {
                    config_.gainR = 1.00f; config_.gainG = 0.70f; config_.gainB = 0.30f;
                }
                if (idx >= 0 && idx <= 2) {
                    SendMessageW(gainRSlider_, TBM_SETPOS, TRUE, static_cast<LPARAM>(std::lround(config_.gainR * 100.0f)));
                    SendMessageW(gainGSlider_, TBM_SETPOS, TRUE, static_cast<LPARAM>(std::lround(config_.gainG * 100.0f)));
                    SendMessageW(gainBSlider_, TBM_SETPOS, TRUE, static_cast<LPARAM>(std::lround(config_.gainB * 100.0f)));
                    updateSliderLabels();
                    syncEngine_.updateConfig(config_);
                    saveConfig(configPath_, config_);
                }
            }
            break;

        case IDC_CHK_WHITE_LED:
            config_.useWhiteLedOnNeutral = (SendMessageW(chkWhiteLed_, BM_GETCHECK, 0, 0) == BST_CHECKED);
            EnableWindow(whiteTempSlider_, config_.useWhiteLedOnNeutral ? TRUE : FALSE);
            syncEngine_.updateConfig(config_);
            saveConfig(configPath_, config_);
            break;

        case TrayIcon::kCmdToggleSync:
            toggleSync();
            break;

        case TrayIcon::kCmdShowWindow:
            showFromTray();
            break;

        case TrayIcon::kCmdExit:
            quitApplication();
            break;
    }
}

void MainWindow::onHScroll(HWND trackbar) {
    if (trackbar == freqSlider_ || trackbar == smoothSlider_ || trackbar == satSlider_ ||
        trackbar == minDimSlider_ || trackbar == midDimSlider_ || trackbar == maxDimSlider_ ||
        trackbar == gainRSlider_ || trackbar == gainGSlider_ || trackbar == gainBSlider_ ||
        trackbar == whiteTempSlider_) {
        readSlidersAndUpdateConfig();
    }
}

void MainWindow::toggleSync() {
    if (syncEngine_.isRunning()) {
        syncEngine_.stop();
        updateSyncButtonState();
        return;
    }

    if (config_.bulbIp.empty()) {
        MessageBoxW(hwnd_,
                    L"Aucune ampoule WiZ s\u00e9lectionn\u00e9e.\nCliquez sur Scanner ou saisissez son IP locale.",
                    L"AmbiWiZ", MB_ICONWARNING | MB_OK);
        return;
    }

    if (!syncEngine_.start(config_)) {
        MessageBoxW(hwnd_, L"Impossible de d\u00e9marrer la synchronisation.",
                    L"AmbiWiZ", MB_ICONERROR | MB_OK);
    }
    updateSyncButtonState();
}

void MainWindow::updateSyncButtonState() {
    const bool running = syncEngine_.isRunning();
    SetWindowTextW(syncBtn_, running ? L"Arr\u00eater" : L"D\u00e9marrer");
    trayIcon_.updateTooltip(running ? L"AmbiWiZ \u2014 Synchronisation active"
                                    : L"AmbiWiZ \u2014 Arr\u00eat\u00e9");
    InvalidateRect(hwnd_, &previewBoxRect_, FALSE);
    InvalidateRect(hwnd_, &previewTextRect_, FALSE);
}

void MainWindow::onTimer() {
    if (!IsWindowVisible(hwnd_)) {
        return;
    }
    static bool lastRunning = false;
    bool nowRunning = syncEngine_.isRunning();
    if (nowRunning != lastRunning) {
        lastRunning = nowRunning;
        updateSyncButtonState();
    }
    if (nowRunning) {
        InvalidateRect(hwnd_, &previewBoxRect_, FALSE);
        InvalidateRect(hwnd_, &previewTextRect_, FALSE);
    }
}

void MainWindow::onPaint() {
    PAINTSTRUCT ps{};
    HDC hdc = BeginPaint(hwnd_, &ps);

    const SyncStats stats = syncEngine_.getStats();

    // Draw color preview swatch scaled visually by dimming.
    const float visScale = stats.running
                               ? (0.25f + 0.75f * (static_cast<float>(stats.currentColor.dimming) / 100.0f))
                               : 1.0f;
    COLORREF swatchColor = RGB(45, 48, 54);
    if (stats.running) {
        if (stats.currentColor.isBlack) {
            swatchColor = config_.turnOffOnBlack ? RGB(10, 10, 12) : RGB(46, 42, 34);
        } else if (config_.useWhiteLedOnNeutral && stats.currentColor.isNeutral) {
            swatchColor = RGB(static_cast<BYTE>(255 * visScale),
                              static_cast<BYTE>(246 * visScale),
                              static_cast<BYTE>(232 * visScale));
        } else {
            swatchColor = RGB(static_cast<BYTE>(stats.currentColor.r * visScale),
                              static_cast<BYTE>(stats.currentColor.g * visScale),
                              static_cast<BYTE>(stats.currentColor.b * visScale));
        }
    }

    HBRUSH fillBrush = CreateSolidBrush(swatchColor);
    FillRect(hdc, &previewBoxRect_, fillBrush);
    DeleteObject(fillBrush);

    HBRUSH borderBrush = CreateSolidBrush(RGB(130, 130, 135));
    FrameRect(hdc, &previewBoxRect_, borderBrush);
    DeleteObject(borderBrush);

    // Draw preview stats text cleanly on background.
    FillRect(hdc, &previewTextRect_, reinterpret_cast<HBRUSH>(COLOR_BTNFACE + 1));
    SetBkMode(hdc, TRANSPARENT);
    SetTextColor(hdc, GetSysColor(COLOR_WINDOWTEXT));
    HGDIOBJ oldFont = SelectObject(hdc, uiFont_);

    std::wstring infoText;
    if (stats.running) {
        wchar_t line2[128];
        if (stats.currentColor.isBlack) {
            std::swprintf(line2, 128,
                          config_.turnOffOnBlack
                              ? L"Ampoule \u00e9teinte"
                              : L"Blanc neutre 3000K  \u2022  Luminosit\u00e9 : %u%%",
                          static_cast<unsigned>(config_.minDimming));
        } else if (config_.useWhiteLedOnNeutral && stats.currentColor.isNeutral) {
            std::swprintf(line2, 128,
                          L"LEDs blanches %d K  \u2022  Luminosit\u00e9 : %u%%",
                          config_.whiteTempK,
                          stats.currentColor.dimming);
        } else {
            std::swprintf(line2, 128,
                          L"RGB(%u, %u, %u)  \u2022  Luminosit\u00e9 : %u%%",
                          stats.currentColor.r, stats.currentColor.g, stats.currentColor.b,
                          stats.currentColor.dimming);
        }
        wchar_t line3[128];
        std::swprintf(line3, 128, L"  \u2022  Envoi : %d pkt/s", stats.packetsPerSec);

        infoText = utf8ToWide(stats.statusMessage) + L"\n" + line2 +
                   L"\nCapture : " + utf8ToWide(stats.backendName) + line3;
    } else {
        infoText = L"Synchronisation inactive\nCliquez sur D\u00e9marrer pour synchroniser votre ampoule WiZ.";
    }
    DrawTextW(hdc, infoText.c_str(), -1, &previewTextRect_, DT_LEFT | DT_WORDBREAK);

    SelectObject(hdc, oldFont);
    EndPaint(hwnd_, &ps);
}

void MainWindow::showFromTray() {
    ShowWindow(hwnd_, SW_RESTORE);
    SetForegroundWindow(hwnd_);
}

void MainWindow::quitApplication() {
    exiting_ = true;
    syncEngine_.stop();
    saveConfig(configPath_, config_);
    trayIcon_.destroy();
    DestroyWindow(hwnd_);
}

} // namespace ambiwiz
