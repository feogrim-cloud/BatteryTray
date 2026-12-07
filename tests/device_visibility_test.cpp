#include <windows.h>
#include <shellapi.h>
#include <cstdio>
#include <cstdlib>
#include <vector>
struct TrayAction { DWORD message; UINT uid; };
std::vector<TrayAction> actions;
BOOL WINAPI CaptureNotifyIcon(DWORD message, PNOTIFYICONDATAW data) {
    actions.push_back({message, data->uID});
    return TRUE;
}
#include "../src/widget.cpp"
#define Shell_NotifyIconW CaptureNotifyIcon
#include "../src/main.cpp"
#undef Shell_NotifyIconW
std::vector<DeviceStatus> PollAllDevices() { return {}; }
std::wstring DumpHidCollections() { return {}; }
void Check(bool result, const char* message) {
    if (!result) { fprintf(stderr, "FAIL: %s\n", message); exit(1); }
}
DeviceStatus Device(const wchar_t* key, DeviceKind kind, const wchar_t* via=L"test") {
    DeviceStatus s; s.key=key; s.name=key; s.kind=kind; s.via=via; s.percent=66; s.graceSec=1800; return s;
}
bool Deleted(UINT uid) {
    for (const auto& a : actions) if (a.uid==uid && a.message==NIM_DELETE) return true;
    return false;
}
void Reset() {
    for (auto& p : g_entries) if (p.second.icon) DestroyIcon(p.second.icon);
    g_entries.clear(); actions.clear(); g_items.clear(); g_visibilityToggles.clear(); g_keyboardHidden.clear();
    g_placeholder=false; g_useWidget=false;
}
void RefreshTransitions(bool widgetMode) {
    Reset(); g_useWidget=widgetMode;
    auto headset=Device(L"hsc:headset",DeviceKind::Headset,L"HeadsetControl");
    auto mouse=Device(L"mouse",DeviceKind::Mouse);
    auto keyboard=Device(L"keyboard",DeviceKind::Keyboard,L"Bluetooth");
    std::vector<DeviceStatus> results{headset,mouse,keyboard};
    OnResults(results);
    Check(g_entries.size()==3,"normal poll keeps three devices");
    if (widgetMode) {
        Check(g_items.size()==3,"normal widget includes keyboard");
        Check(g_items[0].kind==DeviceKind::Headset && g_items[1].kind==DeviceKind::Mouse && g_items[2].kind==DeviceKind::Keyboard,"widget order");
        for (const auto& item:g_items) Check(item.percent==66 && !item.dim,"normal widget percentage");
        int width=0; auto pieces=Layout(width);
        Check(pieces.size()==6 && width>0,"normal widget layout includes three icons and percentages");
        Check(pieces[4].m.w>0 && pieces[4].m.h>0,"keyboard glyph rendered");
    } else {
        for (const auto& p:g_entries) Check(p.second.added,"all normal tray icons present");
    }
    // A still-reported sleeping device may show a clearly dimmed last reading.
    mouse.percent=-1; mouse.asleep=true;
    results={headset,mouse,keyboard}; OnResults(results);
    Check(g_entries[mouse.key].lastPct==66,"reported sleeping device keeps its last reading");
    if (widgetMode) Check(g_items[1].percent==66 && g_items[1].dim,"reported sleeping device is dimmed");
    actions.clear();
    // Missing despite graceSec: remove now; no asleep/last-value device icon.
    results={headset,keyboard}; OnResults(results);
    Check(!g_entries.count(mouse.key),"missing mouse must not stay in grace period");
    Check(widgetMode ? g_items.size()==2 : Deleted(StableId(mouse.key)),"missing individual icon removed");
    // A disconnected provider row must never preserve an individual device.
    actions.clear(); headset.connected=false; keyboard.connected=false;
    results={headset,keyboard}; OnResults(results);
    Check(g_entries.empty(),"HeadsetControl and Bluetooth disconnected rows removed");
    if (widgetMode) {
        Check(g_items.empty(),"no ghost widget items");
        int width=0; auto pieces=Layout(width);
        Check(pieces.size()==1,"empty widget is a single app placeholder");
    } else {
        Check(Deleted(StableId(headset.key)) && Deleted(StableId(keyboard.key)),"disconnected tray icons removed");
        Check(g_placeholder,"empty tray preserves app menu access");
    }
    results={mouse}; OnResults(results);
    Check(g_entries.size()==1 && g_entries.count(mouse.key),"reconnect recreates device");
    Check(widgetMode ? g_items.size()==1 : (!g_placeholder && g_entries[mouse.key].added),"reconnect replaces app placeholder");
}
int main() {
    RefreshTransitions(false); RefreshTransitions(true);
    Reset();
    auto keyboard=Device(L"keyboard",DeviceKind::Keyboard);
    Check(IsVisible(keyboard),"new keyboard defaults visible");
    g_visibilityToggles.insert(keyboard.key);
    Check(IsVisible(keyboard),"previous explicitly shown keyboard remains visible after upgrade");
    auto mouse=Device(L"mouse",DeviceKind::Mouse);
    g_visibilityToggles.insert(mouse.key);
    Check(!IsVisible(mouse),"previous hidden mouse remains hidden");
    // Upgrade migration must not stop a user from subsequently hiding that keyboard.
    ToggleVisibility(keyboard);
    Check(!IsVisible(keyboard),"upgraded shown keyboard can be hidden");
    Check(g_keyboardHidden.count(keyboard.key)==1,"new keyboard hide has a separate persistent setting");
    ToggleVisibility(keyboard);
    Check(IsVisible(keyboard),"hidden keyboard can be shown again");
    ToggleVisibility(mouse);
    Check(IsVisible(mouse),"legacy hidden mouse can be shown again");
    // Refresh never overrides an explicit new keyboard preference.
    ToggleVisibility(keyboard);
    std::vector<DeviceStatus> results{keyboard}; OnResults(results);
    Check(!g_entries[keyboard.key].added && g_placeholder,"explicit keyboard hide survives a refresh");
    Reset();
    // Normal widget rendering keeps the customized percentage colors for every kind.
    WidgetItem headset; headset.kind=DeviceKind::Headset; headset.percent=20;
    WidgetItem lowMouse; lowMouse.kind=DeviceKind::Mouse; lowMouse.percent=10; lowMouse.charging=true;
    WidgetItem neutralKeyboard; neutralKeyboard.kind=DeviceKind::Keyboard; neutralKeyboard.percent=66;
    g_items={headset,lowMouse,neutralKeyboard};
    int width=0; auto pieces=Layout(width);
    Check(pieces.size()==7,"charging widget has icons, percentages and bolt");
    Check(pieces[1].color.r==255 && pieces[1].color.g==179 && pieces[1].color.b==71,"headset percentage stays orange");
    Check(pieces[3].color.r==255 && pieces[3].color.g==119 && pieces[3].color.b==119,"charging mouse percentage stays red");
    Check(pieces[6].color.r==255 && pieces[6].color.g==255 && pieces[6].color.b==255,"keyboard percentage stays neutral");
    Canvas canvas(width,48);
    int x=Px(8), coloredPixels=0;
    for (const auto& piece:pieces) { canvas.Draw(piece.m,x,(48-piece.m.h)/2,piece.color,piece.alpha); x+=piece.m.w+piece.gapAfter; }
    for (DWORD pixel:canvas.px) if (((pixel>>16)&255) > (pixel&255)+20) ++coloredPixels;
    Check(coloredPixels>0,"normal renderer produces colored percentage pixels");
    Reset();
    if (g_placeholderIcon) DestroyIcon(g_placeholderIcon);
    puts("device visibility: normal render, missing/disconnected and reconnect transitions passed in both modes");
}

