#include <windows.h>
#include <shellapi.h>
#include <cstdio>
#include <cstdlib>
#include <vector>
struct TrayAction { DWORD message; UINT uid; };
std::vector<TrayAction> actions;
DWORD failMessage = 0xFFFFFFFF;
UINT failUid = 0;
int failuresRemaining = 0;
BOOL WINAPI CaptureNotifyIcon(DWORD message, PNOTIFYICONDATAW data) {
    actions.push_back({message, data->uID});
    if (message == failMessage && data->uID == failUid && failuresRemaining > 0) {
        --failuresRemaining;
        return FALSE;
    }
    return TRUE;
}
#include "../src/widget.cpp"
ULONGLONG testTicks=1000000;
ULONGLONG TestTicks() { return testTicks; }
#define GetTickCount64 TestTicks
#define Shell_NotifyIconW CaptureNotifyIcon
#include "../src/main.cpp"
#undef Shell_NotifyIconW
#undef GetTickCount64
std::vector<DeviceStatus> PollAllDevices() { return {}; }
void RunDevicePolling(HANDLE, HANDLE, const std::atomic<DWORD>&, const polling::Publish&) {}
bool HasStalledPollWorkers() { return false; }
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
    failuresRemaining=0; failMessage=0xFFFFFFFF; g_wantWidget=false;
    testTicks=1000000;
}
int CountAction(DWORD message, UINT uid) {
    int count=0;
    for (const auto& action:actions) if (action.message==message && action.uid==uid) ++count;
    return count;
}
void RegistrationRetry() {
    Reset();
    auto mouse=Device(L"retry-mouse",DeviceKind::Mouse);
    failMessage=NIM_ADD; failUid=StableId(mouse.key); failuresRemaining=1;
    std::vector<DeviceStatus> results{mouse}; OnResults(results);
    Check(!g_entries[mouse.key].added,"failed add must not claim device registered");
    Check(CountAction(NIM_SETVERSION,failUid)==0,"failed add must not set icon version");
    Check(g_placeholder,"failed device registration keeps app placeholder");
    Reconcile();
    Check(g_entries[mouse.key].added,"timer retries device registration without another poll");
    Check(CountAction(NIM_ADD,failUid)==2,"failed registration retried exactly once on timer");
    Check(!g_placeholder,"successful retry removes fallback placeholder");
    failMessage=NIM_MODIFY; failuresRemaining=1; actions.clear();
    OnResults(results);
    Check(!g_entries[mouse.key].added,"failed modify invalidates registration");
    Reconcile();
    Check(g_entries[mouse.key].added && CountAction(NIM_ADD,failUid)==1,"failed modify is recovered by add on timer");
    Reset();
    failMessage=NIM_ADD; failUid=PLACEHOLDER_ID; failuresRemaining=1;
    std::vector<DeviceStatus> none; OnResults(none);
    Check(!g_placeholder,"failed placeholder add must not claim registration");
    Check(CountAction(NIM_SETVERSION,PLACEHOLDER_ID)==0,"failed placeholder add must not set version");
    Reconcile();
    Check(g_placeholder && CountAction(NIM_ADD,PLACEHOLDER_ID)==2,"timer retries placeholder registration");
    actions.clear(); ReAddAll();
    Check(g_placeholder && CountAction(NIM_ADD,PLACEHOLDER_ID)==1,"Explorer restart re-registers placeholder");
}
void TemporaryMissTransitions(bool widgetMode) {
    Reset(); g_useWidget=widgetMode;
    auto mouse=Device(L"delux:m800",DeviceKind::Mouse);
    mouse.receiverIdentity=L"receiver-path-A";
    std::vector<DeviceStatus> results{mouse}; OnResults(results);
    mouse.percent=-1; mouse.temporaryMiss=true; mouse.charging=true;
    testTicks+=1000; results={mouse}; OnResults(results);
    Check(g_entries.count(mouse.key)==1,"matching receiver miss retains existing entry");
    Check(g_entries.at(mouse.key).lastPct==66,"matching receiver miss keeps last percentage");
    Check(!g_entries.at(mouse.key).st.charging,"temporary miss cannot retain charging assertion");
    Check(StatusText(g_entries.at(mouse.key)).find(L"временно недоступно")!=std::wstring::npos,"temporary miss tooltip states uncertainty");
    if (widgetMode) Check(g_items.size()==1 && g_items[0].dim && g_items[0].percent==66 && !g_items[0].charging,"temporary receiver miss is dimmed in widget");
    else Check(g_entries.at(mouse.key).iconSig.find(L"d")!=std::wstring::npos,"temporary receiver miss is dimmed in tray");
    // Repeated misses cannot extend the age of the last real measurement.
    testTicks+=178999; results={mouse}; OnResults(results);
    Check(g_entries.count(mouse.key)==1,"temporary miss remains just before cap");
    testTicks+=1; results={mouse}; OnResults(results);
    Check(!g_entries.count(mouse.key),"temporary miss expires at fixed 180-second cap despite driver grace");
    results={mouse}; OnResults(results);
    Check(!g_entries.count(mouse.key),"miss metadata cannot resurrect expired device");
    mouse.temporaryMiss=false; mouse.percent=66; results={mouse}; OnResults(results);
    mouse.temporaryMiss=true; mouse.percent=-1; mouse.receiverIdentity=L"receiver-path-B";
    results={mouse}; OnResults(results);
    Check(!g_entries.count(mouse.key),"replacement receiver cannot borrow previous battery");
    mouse.temporaryMiss=false; mouse.percent=66; mouse.receiverIdentity=L"receiver-path-A";
    results={mouse}; OnResults(results);
    mouse.temporaryMiss=true; mouse.percent=-1; mouse.connected=false;
    results={mouse}; OnResults(results);
    Check(!g_entries.count(mouse.key),"explicit off overrides temporary miss immediately");
    mouse.connected=true; mouse.temporaryMiss=false; mouse.percent=66; results={mouse}; OnResults(results);
    results.clear(); OnResults(results);
    Check(!g_entries.count(mouse.key),"unplugged receiver removes entry without grace");
    mouse.temporaryMiss=true; mouse.percent=-1; mouse.receiverIdentity.clear(); results={mouse}; OnResults(results);
    Check(!g_entries.count(mouse.key),"unidentified receiver miss cannot create fallback");
}
void PendingTransitions() {
    Reset();
    auto headset=Device(L"hsc:headset",DeviceKind::Headset,L"HeadsetControl");
    std::vector<DeviceStatus> results{headset}; OnResults(results);
    headset.pollPending=true; headset.percent=-1; results={headset};
    testTicks+=1000; OnResults(results);
    Check(g_entries.at(headset.key).st.percent==66,"partial pending marker preserves existing confirmed row");
    testTicks+=178999; OnResults(results);
    Check(g_entries.count(headset.key)==1,"pending marker preserves row just before deadline");
    testTicks+=1; OnResults(results);
    Check(!g_entries.count(headset.key),"repeated pending markers cannot extend confirmation deadline");
    OnResults(results);
    Check(!g_entries.count(headset.key),"pending marker cannot resurrect expired row");
    headset.pollPending=false; headset.percent=66; results={headset}; OnResults(results);
    headset.pollPending=true; results={headset}; OnResults(results);
    testTicks+=180000; Reconcile();
    Check(!g_entries.count(headset.key),"timer removes expired pending entry without a poll completion");
}
void UnprovenReadingTransitions() {
    Reset();
    auto mouse=Device(L"unknown",DeviceKind::Mouse);
    std::vector<DeviceStatus> results{mouse}; OnResults(results);
    mouse.percent=-1; results={mouse}; OnResults(results);
    Check(g_entries.at(mouse.key).lastPct==-1,"unknown row without sleep or receiver evidence cannot borrow old battery");
    mouse.percent=66; results={mouse}; OnResults(results);
    auto off=mouse; off.connected=false;
    auto pending=mouse; pending.pollPending=true;
    results={off,pending}; OnResults(results);
    Check(!g_entries.count(mouse.key),"explicit off dominates pending metadata in same snapshot");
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
    Reset();
    auto oldVault=Device(L"bt:vault-container",DeviceKind::Other,L"Bluetooth");
    g_visibilityToggles.insert(oldVault.key); // Explicitly shown in 1.1.2.
    Check(IsVisible(oldVault),"legacy Other Vault explicitly shown");
    auto promotedVault=oldVault;
    promotedVault.kind=DeviceKind::Headset;
    promotedVault.promotedVaultHeadset=true;
    Check(IsVisible(promotedVault),"promoted Vault retains explicit legacy show preference");
    ToggleVisibility(promotedVault);
    Check(!IsVisible(promotedVault),"promoted Vault can be explicitly hidden after upgrade");
    Check(g_visibilityToggles.count(oldVault.key)==1,"promoted hide leaves legacy preference intact");
    std::vector<DeviceStatus> vaultResults{promotedVault}; OnResults(vaultResults);
    Check(!g_entries.at(promotedVault.key).added,"promoted Vault hide survives poll refresh");
    ToggleVisibility(promotedVault);
    Check(IsVisible(promotedVault),"promoted Vault can be shown again");
    auto knownHeadset=promotedVault;
    knownHeadset.promotedVaultHeadset=false;
    Check(!IsVisible(knownHeadset),"already classified Headset preserves its legacy hide");
    Reset();
    Check(IsVisible(promotedVault),"new promoted Vault defaults shown without legacy toggle");
    ToggleVisibility(promotedVault);
    Check(!IsVisible(promotedVault),"new promoted Vault can be hidden");
    Check(IsVisible(knownHeadset),"new promoted hide does not change ordinary headset preference");
    auto unrelated=Device(L"bt:other",DeviceKind::Other,L"Bluetooth");
    Check(!IsVisible(unrelated),"unrelated Other remains hidden by default");
    RegistrationRetry();
    TemporaryMissTransitions(false); TemporaryMissTransitions(true); PendingTransitions();
    UnprovenReadingTransitions();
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

