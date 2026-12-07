#pragma once
#include <windows.h>
#include <algorithm>
#include <string>

namespace diagnostic_window {
using Report = std::wstring (*)();
inline HWND window = nullptr;
inline Report snapshot = nullptr;
constexpr int editId = 101, refreshId = 102;

inline void Refresh(HWND host) {
    if (snapshot) SetDlgItemTextW(host, editId, snapshot().c_str());
}
inline LRESULT CALLBACK Proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_CREATE: {
            auto instance = reinterpret_cast<LPCREATESTRUCTW>(lp)->hInstance;
            auto edit = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"",
                WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_VSCROLL | ES_MULTILINE | ES_AUTOVSCROLL | ES_READONLY,
                0, 0, 0, 0, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(editId)), instance, nullptr);
            auto refresh = CreateWindowW(L"BUTTON", L"Обновить отчёт", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
                0, 0, 0, 0, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(refreshId)), instance, nullptr);
            if (!edit || !refresh) return -1;
            for (auto child : {edit, refresh})
                SendMessageW(child, WM_SETFONT, reinterpret_cast<WPARAM>(GetStockObject(DEFAULT_GUI_FONT)), TRUE);
            Refresh(hwnd);
            return 0;
        }
        case WM_SIZE: {
            int w = LOWORD(lp), h = HIWORD(lp);
            const int pad = MulDiv(8, GetDpiForWindow(hwnd), 96);
            const int button = MulDiv(32, GetDpiForWindow(hwnd), 96);
            MoveWindow(GetDlgItem(hwnd, editId), pad, pad, std::max(0, w - 2*pad), std::max(0, h - button - 3*pad), TRUE);
            MoveWindow(GetDlgItem(hwnd, refreshId), pad, h - button - pad, 16*pad, button, TRUE);
            return 0;
        }
        case WM_COMMAND:
            if (LOWORD(wp) == IDCANCEL) { DestroyWindow(hwnd); return 0; }
            if (LOWORD(wp) == refreshId && HIWORD(wp) == BN_CLICKED) { Refresh(hwnd); return 0; }
            break;
        case WM_DESTROY: window = nullptr; return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}
inline bool Show(HINSTANCE instance, HWND owner, Report report) {
    snapshot = report;
    if (!window) {
        constexpr auto cls = L"BatteryTrayLocalDiagnostics";
        WNDCLASSW wc{};
        wc.lpfnWndProc = Proc;
        wc.hInstance = instance;
        wc.lpszClassName = cls;
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_BTNFACE + 1);
        if (!RegisterClassW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) return false;
        window = CreateWindowW(cls, L"BatteryTray — диагностика устройств", WS_OVERLAPPEDWINDOW,
            CW_USEDEFAULT, CW_USEDEFAULT, 720, 480, owner, nullptr, instance, nullptr);
        if (!window) return false;
    } else Refresh(window);
    ShowWindow(window, IsIconic(window) ? SW_RESTORE : SW_SHOW);
    SetForegroundWindow(window);
    return true;
}
}  // namespace diagnostic_window
