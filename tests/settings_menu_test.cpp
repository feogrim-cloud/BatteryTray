#include <windows.h>
#include <shellapi.h>
#include <atomic>
#include <cassert>
#include <cstdio>
#include <map>
#include <string>
#include <vector>
#include <type_traits>
#include "../src/widget.h"

struct Stored { DWORD type; std::vector<BYTE> bytes; };
std::map<std::wstring, Stored> registry;
LSTATUS WINAPI TestRegGet(HKEY, LPCWSTR, LPCWSTR name, DWORD flags, LPDWORD type, PVOID data, LPDWORD size) {
    auto it = registry.find(name ? name : L"");
    if (it == registry.end()) return ERROR_FILE_NOT_FOUND;
    const auto& value = it->second;
    if (value.type != REG_DWORD && value.type != REG_SZ) return ERROR_UNSUPPORTED_TYPE;
    if ((value.type == REG_DWORD && !(flags & RRF_RT_REG_DWORD)) ||
        (value.type == REG_SZ && !(flags & RRF_RT_REG_SZ))) return ERROR_UNSUPPORTED_TYPE;
    if (type) *type = value.type;
    DWORD needed = static_cast<DWORD>(value.bytes.size());
    if (!data) { *size = needed; return ERROR_SUCCESS; }
    DWORD capacity = *size; *size = needed;
    if (capacity < needed) return ERROR_MORE_DATA;
    memcpy(data, value.bytes.data(), needed);
    return ERROR_SUCCESS;
}
LSTATUS WINAPI TestRegSet(HKEY key, LPCWSTR path, LPCWSTR name, DWORD type, LPCVOID data, DWORD size) {
    assert(key == HKEY_CURRENT_USER && std::wstring(path) == L"Software\\BatteryTray");
    const auto* bytes = static_cast<const BYTE*>(data);
    registry[name] = { type, std::vector<BYTE>(bytes, bytes + size) };
    return ERROR_SUCCESS;
}
BOOL WINAPI TestPostMessage(HWND, UINT message, WPARAM, LPARAM value) {
    // Worker ownership is exercised, without posting into another application's window.
    if (message == WM_APP + 2) delete reinterpret_cast<std::vector<DeviceStatus>*>(value);
    return TRUE;
}
BOOL WINAPI TestNotify(DWORD, PNOTIFYICONDATAW) { return TRUE; }
std::atomic<DWORD> waitedMs{0};
DWORD WINAPI TestWait(DWORD count, const HANDLE* handles, BOOL all, DWORD timeout) {
    waitedMs.store(timeout);
    return WaitForMultipleObjects(count, handles, all, timeout);
}
UINT_PTR timerId = 0;
UINT timerMs = 0;
UINT_PTR WINAPI TestSetTimer(HWND, UINT_PTR id, UINT ms, TIMERPROC) { timerId = id; timerMs = ms; return id; }
BOOL WINAPI TestKillTimer(HWND, UINT_PTR) { return TRUE; }
struct MenuRow { std::wstring text; UINT id, state, type; std::vector<MenuRow> children; };
std::vector<MenuRow> menu;
UINT chosen = 0;
std::vector<MenuRow> CaptureMenu(HMENU h) {
    std::vector<MenuRow> rows;
    for (int i = 0; i < GetMenuItemCount(h); ++i) {
        wchar_t text[512]{};
        MENUITEMINFOW item{sizeof(item)};
        item.fMask = MIIM_ID | MIIM_STATE | MIIM_FTYPE | MIIM_SUBMENU | MIIM_STRING;
        item.dwTypeData = text; item.cch = 512;
        assert(GetMenuItemInfoW(h, i, TRUE, &item));
        rows.push_back({text, item.wID, item.fState, item.fType, item.hSubMenu ? CaptureMenu(item.hSubMenu) : std::vector<MenuRow>{}});
    }
    return rows;
}
BOOL WINAPI TestTrack(HMENU h, UINT, int, int, int, HWND, const RECT*) {
    menu = CaptureMenu(h);
    return chosen;
}
std::vector<widget::MonitorChoice> testMonitors{{L"DISPLAY_A",L"Экран 1",true},{L"DISPLAY_B",L"Экран 2",false}};
std::wstring selectedMonitor;
int monitorEnumerations=0;
namespace widget {
bool Create(HINSTANCE, HWND, UINT, bool) { return true; }
void Destroy() {}
bool Alive() { return true; }
void SetItems(const std::vector<WidgetItem>&, const std::wstring&) {}
void SetLightTheme(bool) {}
bool Reposition() { return true; }
std::vector<MonitorChoice> Monitors() { ++monitorEnumerations; return testMonitors; }
void SetMonitor(const std::wstring& id) { selectedMonitor = id; }
}
#define RegGetValueW TestRegGet
#define RegSetKeyValueW TestRegSet
#define PostMessageW TestPostMessage
#define TrackPopupMenu TestTrack
#define Shell_NotifyIconW TestNotify
#define WaitForMultipleObjects TestWait
#define SetTimer TestSetTimer
#define KillTimer TestKillTimer
#include "../src/main.cpp"
#undef RegGetValueW
#undef RegSetKeyValueW
#undef PostMessageW
#undef TrackPopupMenu
#undef Shell_NotifyIconW
#undef WaitForMultipleObjects
#undef SetTimer
#undef KillTimer
HANDLE polled, pollGate;
std::atomic<int> pollCalls{0}, activePolls{0}, maxActive{0};
std::vector<DeviceStatus> PollAllDevices() {
    int active = ++activePolls;
    if (active > maxActive.load()) maxActive.store(active);
    ++pollCalls;
    if (polled) SetEvent(polled);
    if (pollGate) assert(WaitForSingleObject(pollGate, 1000) == WAIT_OBJECT_0);
    --activePolls;
    return {};
}
std::wstring DumpHidCollections() { return {}; }
bool HasStalledPollWorkers() { return false; }
void RunDevicePolling(HANDLE stop, HANDLE refresh, const std::atomic<DWORD>& interval, const polling::Publish& publish) {
    struct Probe {
        polling::Notification signal;
        HANDLE Notification() const { return signal.Handle(); }
        bool Harvest() const { return false; }
        bool Refresh() const { PollAllDevices(); return true; }
        std::vector<DeviceStatus> Snapshot(bool) const { return {}; }
    } probe;
    polling::RunLoop(probe, stop, refresh, interval, publish);
}
bool WaitForInterval(DWORD expected) {
    for (int i = 0; i < 1000; ++i) {
        const DWORD observed = waitedMs.load();
        if (observed <= expected && observed >= expected - 1000) return true;
        Sleep(1);
    }
    return false;
}
const MenuRow* Find(const std::vector<MenuRow>& rows, const wchar_t* text) {
    for (const auto& row : rows) if (row.text == text) return &row;
    return nullptr;
}
int main() {
    static_assert(std::is_same<decltype(g_pollIntervalMs), std::atomic<DWORD>>::value, "interval shared with worker must be atomic");
    ShowMenu();
    assert(Find(menu, L"Диагностика устройств"));
    auto* interval = Find(menu, L"Интервал обновления");
    assert(interval && interval->children.size() == 3);
    assert(interval->children[2].state & MFS_CHECKED);
    assert(interval->children[2].type & MFT_RADIOCHECK);
    assert(Find(menu,L"Запускать вместе с Windows"));
    assert(Find(menu,L"Значки и проценты на панели задач"));
    assert(Find(menu,L"Монитор"));

    // Menu selection invokes the actual persistence/dispatch path, never the real registry.
    chosen = interval->children[0].id; ShowMenu();
    assert(g_pollIntervalMs.load() == 10000);
    assert(registry[L"PollIntervalSeconds"].type == REG_DWORD);
    DWORD saved = 0; memcpy(&saved,registry[L"PollIntervalSeconds"].bytes.data(),sizeof(saved));
    assert(saved == 10);
    chosen = 0; ShowMenu(); interval = Find(menu,L"Интервал обновления");
    assert(interval->children[0].state & MFS_CHECKED);
    chosen = interval->children[1].id; ShowMenu(); assert(g_pollIntervalMs.load()==30000);
    g_pollIntervalMs.store(60000); LoadPollingSettings(); assert(g_pollIntervalMs.load()==30000);

    for (DWORD invalid : {0u,1u,59u,120u,0xFFFFFFFFu}) {
        const BYTE* p = reinterpret_cast<const BYTE*>(&invalid);
        registry[L"PollIntervalSeconds"] = {REG_DWORD,{p,p+sizeof(invalid)}};
        LoadPollingSettings(); assert(g_pollIntervalMs.load()==60000);
    }
    registry[L"PollIntervalSeconds"]={REG_BINARY,{1,2,3}};
    LoadPollingSettings(); assert(g_pollIntervalMs.load()==60000);
    registry.clear(); LoadPollingSettings(); assert(g_pollIntervalMs.load()==60000 && g_monitorId.empty());

    chosen=0; ShowMenu(); auto* display=Find(menu,L"Монитор");
    assert(display && display->children.size()==3 && (display->children[0].state&MFS_CHECKED));
    assert(display->children[0].text==L"Основной монитор (авто)");
    chosen=display->children[2].id; ShowMenu();
    assert(g_monitorId==L"DISPLAY_B" && selectedMonitor==L"DISPLAY_B");
    assert(registry[L"WidgetMonitor"].type==REG_SZ);
    g_monitorId.clear(); selectedMonitor.clear(); LoadPollingSettings();
    assert(g_monitorId==L"DISPLAY_B" && selectedMonitor==L"DISPLAY_B");
    chosen=0; ShowMenu(); display=Find(menu,L"Монитор");
    assert(display->children[2].state&MFS_CHECKED);
    chosen=display->children[0].id; ShowMenu();
    assert(g_monitorId.empty() && selectedMonitor.empty());
    LoadPollingSettings(); assert(g_monitorId.empty());

    // Missing saved display stays remembered for reconnection, with primary fallback radio.
    SaveMonitorSetting(L"UNPLUGGED"); chosen=0; ShowMenu();
    display=Find(menu,L"Монитор"); assert(display->children[0].state&MFS_CHECKED);
    g_wantWidget=false; int enumerated=monitorEnumerations;
    ShowMenu(); assert(!Find(menu,L"Монитор") && monitorEnumerations==enumerated);
    g_wantWidget=true; auto original=testMonitors; testMonitors.resize(1);
    ShowMenu(); assert(!Find(menu,L"Монитор")); testMonitors=original;
    registry[L"WidgetMonitor"]={REG_DWORD,{1,0,0,0}};
    LoadPollingSettings(); assert(g_monitorId.empty());
    registry[L"WidgetMonitor"]={REG_SZ,{65}};  // malformed/odd byte count
    LoadPollingSettings(); assert(g_monitorId.empty());
    registry[L"WidgetMonitor"]={REG_SZ,std::vector<BYTE>(2048,65)};
    LoadPollingSettings(); assert(g_monitorId.empty());

    // Monitor commands cannot collide with any device command, even an oversized monitor list.
    testMonitors.clear();
    for (int i=0;i<1005;++i) testMonitors.push_back({std::to_wstring(i),L"Display "+std::to_wstring(i),i==0});
    TrayEntry entry; entry.st.key=L"mouse"; entry.st.name=L"Mouse"; entry.st.kind=DeviceKind::Mouse;
    g_entries[L"mouse"]=entry; chosen=0; ShowMenu(); display=Find(menu,L"Монитор");
    assert(display && display->children.back().id < ID_DEVICE_FIRST);
    auto visibilityBefore=g_visibilityToggles;
    chosen=display->children.back().id; ShowMenu(); assert(g_visibilityToggles==visibilityBefore);
    testMonitors=original; g_entries.clear(); chosen=0;

    // Exercise the real worker/event loop. Changing interval wakes it immediately, while
    // a blocked provider still permits only one active PollAllDevices call.
    registry.clear(); LoadPollingSettings();
    g_refreshEvt=CreateEventW(nullptr,FALSE,FALSE,nullptr);
    g_stopEvt=CreateEventW(nullptr,TRUE,FALSE,nullptr);
    polled=CreateEventW(nullptr,FALSE,FALSE,nullptr);
    pollGate=CreateEventW(nullptr,TRUE,TRUE,nullptr);
    HANDLE worker=CreateThread(nullptr,0,Worker,nullptr,0,nullptr);
    assert(WaitForSingleObject(polled,1000)==WAIT_OBJECT_0);
    assert(WaitForInterval(60000));
    SetPollInterval(10);
    assert(WaitForSingleObject(polled,1000)==WAIT_OBJECT_0);
    assert(WaitForInterval(10000));
    ResetEvent(pollGate); SetEvent(g_refreshEvt);
    assert(WaitForSingleObject(polled,1000)==WAIT_OBJECT_0);
    int blocked=pollCalls.load();
    SetPollInterval(30); SetPollInterval(30);
    Sleep(20); assert(pollCalls.load()==blocked && maxActive.load()==1);
    SetEvent(pollGate);
    assert(WaitForSingleObject(polled,1000)==WAIT_OBJECT_0);
    assert(WaitForInterval(30000) && maxActive.load()==1);
    WndProc(nullptr,WM_POWERBROADCAST,PBT_APMRESUMEAUTOMATIC,0);
    assert(timerId==TIMER_DEBOUNCE && timerMs==5000);
    WndProc(nullptr,WM_TIMER,TIMER_DEBOUNCE,0);
    assert(WaitForSingleObject(polled,1000)==WAIT_OBJECT_0);
    SetEvent(g_stopEvt); assert(WaitForSingleObject(worker,1000)==WAIT_OBJECT_0);
    for (HANDLE h:{worker,polled,pollGate,g_refreshEvt,g_stopEvt}) CloseHandle(h);
    polled=pollGate=g_refreshEvt=g_stopEvt=nullptr;
    puts("settings menu: passed");
}
