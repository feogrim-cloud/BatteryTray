// Real widget renderer/window/tooltip code on hidden in-process taskbar hosts.
// Only monitor discovery/DPI is synthetic; never attaches to Explorer's taskbar.
#include <windows.h>
#include <commctrl.h>
#include <cassert>
#include <cstdio>
#include <string>
#include <vector>
struct Screen { HMONITOR monitor; HWND host; bool primary, attached; };
std::vector<Screen> screens;
HWND clockWindow, secondaryClock;
int monitorQueries = 0, windowQueries = 0;
UINT secondaryDpi = 144;
const wchar_t* secondaryDate = L"09.12.2026";
DWORD clockTextScale = 100;
LSTATUS WINAPI TestRegGetValueW(HKEY key, LPCWSTR path, LPCWSTR name, DWORD flags, LPDWORD type,
                                PVOID data, LPDWORD bytes) {
    if (key == HKEY_CURRENT_USER && name && !wcscmp(name, L"TextScaleFactor") &&
        path && !wcscmp(path, L"Software\\Microsoft\\Accessibility") && data && bytes && *bytes >= sizeof(DWORD)) {
        *static_cast<DWORD*>(data) = clockTextScale;
        *bytes = sizeof(DWORD);
        return ERROR_SUCCESS;
    }
    return RegGetValueW(key, path, name, flags, type, data, bytes);
}
int WINAPI TestGetDateFormatEx(LPCWSTR, DWORD, const SYSTEMTIME*, LPCWSTR, LPWSTR out, int size, LPCWSTR) {
    return wcscpy_s(out, size, secondaryDate) == 0 ? (int)wcslen(secondaryDate) + 1 : 0;
}
int WINAPI TestGetTimeFormatEx(LPCWSTR, DWORD, const SYSTEMTIME*, LPCWSTR, LPWSTR out, int size) {
    return wcscpy_s(out, size, L"12:57") == 0 ? 6 : 0;
}
BOOL WINAPI TestEnumDisplayMonitors(HDC, LPCRECT, MONITORENUMPROC callback, LPARAM param) {
    ++monitorQueries;
    for (auto& s : screens) if (s.attached && !callback(s.monitor, nullptr, nullptr, param)) break;
    return TRUE;
}
BOOL WINAPI TestGetMonitorInfoW(HMONITOR monitor, LPMONITORINFO info) {
    for (auto& s : screens) if (s.monitor == monitor && s.attached) {
        auto* mi = reinterpret_cast<MONITORINFOEXW*>(info);
        mi->rcMonitor = s.primary ? RECT{0,0,1920,1080} : RECT{-1920,0,0,1080};
        mi->rcWork = mi->rcMonitor;
        mi->dwFlags = s.primary ? MONITORINFOF_PRIMARY : 0;
        wcscpy_s(mi->szDevice, s.primary ? L"\\\\.\\DISPLAY1" : L"\\\\.\\DISPLAY2");
        return TRUE;
    }
    return FALSE;
}
BOOL WINAPI TestEnumDisplayDevicesW(LPCWSTR device, DWORD index, PDISPLAY_DEVICEW out, DWORD flags) {
    assert(flags == EDD_GET_DEVICE_INTERFACE_NAME);
    if (index || !device) return FALSE;
    out->StateFlags = DISPLAY_DEVICE_ACTIVE;
    wcscpy_s(out->DeviceString, L"Test monitor");
    wcscpy_s(out->DeviceID, wcsstr(device, L"DISPLAY1") ? L"DISPLAY#MAIN#stable" : L"DISPLAY#SECOND#stable");
    return TRUE;
}
BOOL WINAPI TestEnumWindows(WNDENUMPROC callback, LPARAM param) {
    ++windowQueries;
    for (auto& s : screens) if (s.attached && IsWindow(s.host) && !callback(s.host, param)) break;
    return TRUE;
}
int WINAPI TestGetClassNameW(HWND window, LPWSTR out, int count) {
    for (auto& s : screens) if (s.host == window) {
        const wchar_t* cls = s.primary ? L"Shell_TrayWnd" : L"Shell_SecondaryTrayWnd";
        wcsncpy_s(out, count, cls, _TRUNCATE);
        return (int)wcslen(out);
    }
    if (window == clockWindow) {
        wcsncpy_s(out, count, L"TrayNotifyWnd", _TRUNCATE);
        return (int)wcslen(out);
    }
    if (window == secondaryClock) {
        wcsncpy_s(out, count, L"ClockButton", _TRUNCATE);
        return (int)wcslen(out);
    }
    return GetClassNameW(window, out, count);
}
BOOL WINAPI TestIsWindowVisible(HWND window) {
    for (auto& s : screens) if (s.host == window) return s.attached && IsWindow(window);
    return IsWindowVisible(window);
}
HMONITOR WINAPI TestMonitorFromWindow(HWND window, DWORD) {
    for (auto& s : screens) if (s.host == window) return s.monitor;
    return nullptr;
}
UINT WINAPI TestGetDpiForWindow(HWND window) {
    for (auto& s : screens) if (s.host == window) return s.primary ? 96 : secondaryDpi;
    return 96;
}
HWND WINAPI TestFindWindowW(LPCWSTR cls, LPCWSTR title) {
    if (cls && !wcscmp(cls, L"Shell_TrayWnd")) {
        for (auto& s : screens) if (s.primary && s.attached) return s.host;
        return nullptr;
    }
    return FindWindowW(cls, title);
}
#define EnumDisplayMonitors TestEnumDisplayMonitors
#define GetMonitorInfoW TestGetMonitorInfoW
#define EnumDisplayDevicesW TestEnumDisplayDevicesW
#define EnumWindows TestEnumWindows
#define GetClassNameW TestGetClassNameW
#define IsWindowVisible TestIsWindowVisible
#define MonitorFromWindow TestMonitorFromWindow
#define GetDpiForWindow TestGetDpiForWindow
#define FindWindowW TestFindWindowW
#define RegGetValueW TestRegGetValueW
#define GetDateFormatEx TestGetDateFormatEx
#define GetTimeFormatEx TestGetTimeFormatEx
#include "../src/widget.cpp"
#undef GetTimeFormatEx
#undef GetDateFormatEx
#undef RegGetValueW
#undef EnumDisplayMonitors
#undef GetMonitorInfoW
#undef EnumDisplayDevicesW
#undef EnumWindows
#undef GetClassNameW
#undef IsWindowVisible
#undef MonitorFromWindow
#undef GetDpiForWindow
#undef FindWindowW

HWND Host(int x, int height) {
    return CreateWindowExW(0, L"STATIC", L"hidden synthetic taskbar", WS_POPUP,
                           x, 1032, 1920, height, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
}
void CheckTip(HWND notify) {
    wchar_t text[256]{};
    TTTOOLINFOW ti{sizeof(ti)};
    ti.hwnd = notify; ti.uId = (UINT_PTR)g_wnd; ti.lpszText = text;
    SendMessageW(g_tip, TTM_GETTEXTW, 256, (LPARAM)&ti);
    assert(std::wstring(text) == L"Клавиатура 73%");
}
int main() {
    HINSTANCE instance = GetModuleHandleW(nullptr);
    HWND notify = Host(0, 1);
    screens = {{(HMONITOR)1, Host(0, 48), true, true}, {(HMONITOR)2, Host(-1920, 72), false, true}};
    clockWindow = CreateWindowExW(0, L"STATIC", L"", WS_CHILD, 1740, 0, 180, 48,
                                  screens[0].host, nullptr, instance, nullptr);
    auto monitors = widget::Monitors();
    assert(monitors.size() == 2 && monitors[0].primary && !monitors[0].label.empty());
    const std::wstring second = monitors[1].id;
    assert(second == L"monitor:display#second#stable");
    widget::SetItems({{DeviceKind::Keyboard, 73}}, L"Клавиатура 73%");
    widget::SetMonitor(second);
    assert(widget::Create(instance, notify, WM_APP + 42, false));
    assert(GetParent(g_wnd) == screens[1].host && widget::Alive());
    assert(g_size.cx > 30 && g_size.cy == 72 && g_lastDpi == 144);
    RECT rect{};
    for (UINT dpi : {96u, 120u, 192u, 144u}) {
        secondaryDpi = dpi;
        assert(widget::Reposition() && GetWindowRect(g_wnd, &rect));
        // Right-aligned date ends about 10 DIPs from the screen edge. About
        // 60 DIPs of text plus the small separation must fit in this strip.
        const int rightStrip = MulDiv(-rect.right, 96, dpi);
        assert(rightStrip >= 65 && rightStrip <= 85);
    }
    const LONG shortDateRight = rect.right;
    clockTextScale = 150;
    assert(widget::Reposition() && GetWindowRect(g_wnd, &rect) && rect.right < shortDateRight - 20);
    clockTextScale = 100;
    secondaryDate = L"Wednesday, 9 December 2026";
    assert(widget::Reposition() && GetWindowRect(g_wnd, &rect));
    assert(rect.right < shortDateRight - 50);
    secondaryDate = L"09.12.2026";
    assert(widget::Reposition() && GetWindowRect(g_wnd, &rect) && rect.right == shortDateRight);
    secondaryClock = CreateWindowExW(0, L"STATIC", L"", WS_CHILD, 1600, 0, 320, 72,
                                     screens[1].host, nullptr, instance, nullptr);
    assert(secondaryClock && widget::Reposition() && GetWindowRect(g_wnd, &rect));
    assert(rect.right == -320 - 3); // use the actual clock edge and the 2-DIP gap
    DestroyWindow(secondaryClock);
    secondaryClock = nullptr;
    assert(widget::Reposition() && GetWindowRect(g_wnd, &rect) && rect.right == shortDateRight);
    CheckTip(notify);
    const int queryCount = monitorQueries, windowsCount = windowQueries;
    g_selectionAt = GetTickCount64();
    assert(widget::Alive() && widget::Reposition() && widget::Alive());
    assert(monitorQueries == queryCount && windowQueries == windowsCount); // one cached topology query per tick
    const int secondWidth = g_size.cx;
    screens[1].attached = false;
    g_selectionKnown = false; // simulate the next controller tick, without sleeping
    assert(!widget::Alive());
    assert(widget::Reposition());
    assert(GetParent(g_wnd) == screens[0].host && g_lastDpi == 96 && g_size.cx < secondWidth);
    assert(GetWindowRect(g_wnd, &rect) && rect.right == 1740 - 2);
    assert(g_items.size() == 1 && g_items[0].percent == 73);
    CheckTip(notify);
    screens[1].attached = true;
    g_selectionKnown = false;
    assert(widget::Reposition() && GetParent(g_wnd) == screens[1].host);
    CheckTip(notify);
    DestroyWindow(screens[1].host); // Explorer/taskbar recreation
    screens[1].host = Host(-1920, 72);
    g_selectionKnown = false;
    assert(!widget::Alive());
    assert(widget::Create(instance, notify, WM_APP + 42, false));
    assert(GetParent(g_wnd) == screens[1].host && g_items[0].percent == 73);
    CheckTip(notify);
    screens[1].attached = false; screens[0].attached = false;
    g_selectionKnown = false;
    assert(!widget::Reposition());
    screens[0].attached = true;
    g_selectionKnown = false;
    assert(widget::Create(instance, notify, WM_APP + 42, false));
    assert(GetParent(g_wnd) == screens[0].host && g_items[0].percent == 73);
    const int beforePrimary = monitorQueries;
    widget::SetMonitor(L"");
    assert(GetParent(g_wnd) == screens[0].host && monitorQueries == beforePrimary); // primary fast path
    CheckTip(notify);
    widget::Destroy();
    DestroyWindow(screens[0].host); DestroyWindow(screens[1].host); DestroyWindow(notify);
    puts("real widget hidden-host render, tooltip, DPI, disconnect/reconnect and Explorer recreation passed");
}
