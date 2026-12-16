#include <winsock2.h>
#include <windows.h>
#include <commctrl.h>

#include "ui/MainWindow.h"
#include "wiz/WizClient.h"

#include <cstring>

int WINAPI WinMain(HINSTANCE hInstance, HINSTANCE, LPSTR, int nCmdShow) {
    // Ensure Per-Monitor v2 DPI awareness regardless of MinGW default manifest ordering.
    if (HMODULE user32 = GetModuleHandleW(L"user32.dll")) {
        using SetDpiCtxFn = BOOL(WINAPI*)(DPI_AWARENESS_CONTEXT);
        if (FARPROC proc = GetProcAddress(user32, "SetProcessDpiAwarenessContext")) {
            SetDpiCtxFn setDpiCtx = nullptr;
            static_assert(sizeof(setDpiCtx) == sizeof(proc));
            std::memcpy(&setDpiCtx, &proc, sizeof(setDpiCtx));
            setDpiCtx(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
        }
    }

    HANDLE singleMutex = CreateMutexW(nullptr, TRUE, L"Local\\AmbiWiZ_SingleInstance");
    if (singleMutex && GetLastError() == ERROR_ALREADY_EXISTS) {
        HWND existing = FindWindowW(L"AmbiWiZMainWindow", nullptr);
        if (existing) {
            ShowWindow(existing, SW_RESTORE);
            SetForegroundWindow(existing);
        }
        CloseHandle(singleMutex);
        return 0;
    }

    INITCOMMONCONTROLSEX icc{};
    icc.dwSize = sizeof(icc);
    icc.dwICC = ICC_BAR_CLASSES | ICC_STANDARD_CLASSES;
    InitCommonControlsEx(&icc);

    ambiwiz::WinsockGuard winsock;
    if (!winsock.initialized()) {
        MessageBoxW(nullptr, L"Winsock2 network initialization error.",
                    L"AmbiWiZ", MB_ICONERROR | MB_OK);
        if (singleMutex) {
            CloseHandle(singleMutex);
        }
        return 1;
    }

    ambiwiz::MainWindow mainWin(hInstance);
    if (!mainWin.create(nCmdShow)) {
        if (singleMutex) {
            CloseHandle(singleMutex);
        }
        return 1;
    }

    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        if (!IsDialogMessageW(mainWin.handle(), &msg)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }

    if (singleMutex) {
        CloseHandle(singleMutex);
    }
    return static_cast<int>(msg.wParam);
}
