// Wireless Battery - tray app showing the battery level of wireless mice, headsets and Bluetooth devices.
#include <windows.h>
#include <shellapi.h>
#include <dbt.h>
#include <initguid.h>
#include <hidclass.h>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "devices.h"
#include "poll_scheduler.h"
#include "poll_diagnostics.h"
#include "diagnostic_window.h"
#include "percentage_color.h"
#include "tray_visibility.h"
#include "widget.h"

namespace {

constexpr UINT WM_TRAY = WM_APP + 1;
constexpr UINT WM_RESULTS = WM_APP + 2;
constexpr UINT WM_WIDGET_CLICK = WM_APP + 3;
constexpr UINT_PTR TIMER_DEBOUNCE = 1;
constexpr UINT_PTR TIMER_WIDGET = 2;
constexpr DWORD DEFAULT_POLL_INTERVAL_SECONDS = 60;
constexpr int LOW_BATTERY = 15;
constexpr UINT PLACEHOLDER_ID = 1;
constexpr ULONGLONG MAX_UNCERTAIN_MS = 180000;

enum MenuId : UINT {
    ID_REFRESH = 100, ID_AUTOSTART, ID_EXIT, ID_MODE_WIDGET, ID_MODE_TRAY, ID_DIAGNOSTICS,
    ID_INTERVAL_10 = 110, ID_INTERVAL_30, ID_INTERVAL_60,
    ID_MONITOR_AUTO = 200, ID_MONITOR_FIRST, ID_MONITOR_LAST = 999,
    ID_DEVICE_FIRST = 1000, ID_DEVICE_LAST = 0xEFFF
};
static_assert(ID_INTERVAL_60 < ID_MONITOR_AUTO && ID_MONITOR_LAST < ID_DEVICE_FIRST);

const wchar_t* kAppName = L"Заряд устройств";
const wchar_t* kWindowClass = L"BatteryTrayWindow";
const wchar_t* kNoDevices = L"Нет устройств с данными о заряде";
const wchar_t* kRunKey = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
const wchar_t* kRunValue = L"BatteryTray";

const wchar_t* kSettingsKey = L"Software\\BatteryTray";

HINSTANCE g_inst;
HWND g_hwnd;
HANDLE g_refreshEvt, g_stopEvt, g_worker;
bool g_pollShutdownTimedOut = false;
UINT g_taskbarCreatedMsg;
bool g_lightTaskbar;
bool g_wantWidget = true;  // user's choice: taskbar widget (default) or tray icons
bool g_useWidget = false;  // what is actually shown right now
// Only the interval crosses the UI/worker boundary. Device polls stay on one worker.
std::atomic<DWORD> g_pollIntervalMs{DEFAULT_POLL_INTERVAL_SECONDS * 1000};
std::wstring g_monitorId;  // UI thread only; empty follows the primary display

struct TrayEntry {
    UINT uid = 0;
    DeviceStatus st;
    int lastPct = -1;        // last known percentage, kept while the device sleeps
    ULONGLONG lastMeasurementAt = 0;
    ULONGLONG confirmedAt = 0;
    bool pollPending = false;
    bool added = false;
    bool lowWarned = false;
    std::wstring iconSig;    // what the current icon shows, to avoid needless redraws
    HICON icon = nullptr;
};
std::map<std::wstring, TrayEntry> g_entries;
bool g_placeholder = false;
HICON g_placeholderIcon = nullptr;

// ---- helpers ----------------------------------------------------------------------------------

UINT StableId(const std::wstring& key) {
    UINT h = 2166136261u;
    for (wchar_t c : key) { h ^= c; h *= 16777619u; }
    return (h & 0x7FFFFFFF) | 0x100;
}

bool ReadLightTaskbar() {
    DWORD v = 0, sz = sizeof(v);
    if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                     L"SystemUsesLightTheme", RRF_RT_REG_DWORD, nullptr, &v, &sz) == ERROR_SUCCESS)
        return v != 0;
    return false;
}

std::wstring ExePath() {
    wchar_t p[MAX_PATH];
    GetModuleFileNameW(nullptr, p, MAX_PATH);
    return p;
}

// Legacy toggles keep their original meaning for mouse/headset and optional device kinds.
// Keyboards used to be hidden by default: a legacy toggle means "shown", so it must
// never become "hidden" when upgrading. New keyboard hides have their own setting.
std::set<std::wstring> g_visibilityToggles;
std::set<std::wstring> g_keyboardHidden;

void LoadDeviceSet(const wchar_t* name, std::set<std::wstring>& keys) {
    DWORD size = 0;
    if (RegGetValueW(HKEY_CURRENT_USER, kSettingsKey, name, RRF_RT_REG_MULTI_SZ, nullptr, nullptr, &size) != ERROR_SUCCESS || !size)
        return;
    std::vector<wchar_t> buf(size / sizeof(wchar_t) + 2, 0);
    if (RegGetValueW(HKEY_CURRENT_USER, kSettingsKey, name, RRF_RT_REG_MULTI_SZ, nullptr, buf.data(), &size) != ERROR_SUCCESS)
        return;
    for (const wchar_t* p = buf.data(); *p; p += wcslen(p) + 1) keys.insert(p);
}

void LoadVisibilityToggles() {
    LoadDeviceSet(L"VisibilityToggles", g_visibilityToggles);
    LoadDeviceSet(L"KeyboardHiddenDevices", g_keyboardHidden);
}

void SaveDeviceSet(const wchar_t* name, const std::set<std::wstring>& keys) {
    std::wstring multi;
    for (const auto& k : keys) { multi += k; multi.push_back(L'\0'); }
    multi.push_back(L'\0');
    if (keys.empty()) multi.push_back(L'\0');
    RegSetKeyValueW(HKEY_CURRENT_USER, kSettingsKey, name, REG_MULTI_SZ, multi.data(), (DWORD)(multi.size() * sizeof(wchar_t)));
}

void SaveVisibilityToggles() {
    SaveDeviceSet(L"VisibilityToggles", g_visibilityToggles);
    SaveDeviceSet(L"KeyboardHiddenDevices", g_keyboardHidden);
}

std::wstring VisibilitySettingKey(const DeviceStatus& device) {
    // The old Other default used the legacy toggle to mean "shown". Only
    // Vault entries promoted by the new classifier need a separate hide bit.
    return device.promotedVaultHeadset ? L"vault-hidden:" + device.key : device.key;
}

bool IsVisible(const DeviceStatus& device) {
    const auto& toggles = device.kind == DeviceKind::Keyboard ? g_keyboardHidden : g_visibilityToggles;
    return ShowInTray(device.kind, toggles.count(VisibilitySettingKey(device)) != 0);
}

void ToggleVisibility(const DeviceStatus& device) {
    auto& toggles = device.kind == DeviceKind::Keyboard ? g_keyboardHidden : g_visibilityToggles;
    const auto key = VisibilitySettingKey(device);
    if (!toggles.erase(key)) toggles.insert(key);
}

bool LoadWidgetMode() {
    DWORD v = 1, sz = sizeof(v);
    RegGetValueW(HKEY_CURRENT_USER, kSettingsKey, L"TaskbarWidget", RRF_RT_REG_DWORD, nullptr, &v, &sz);
    return v != 0;
}

void SaveWidgetMode(bool on) {
    DWORD v = on ? 1 : 0;
    RegSetKeyValueW(HKEY_CURRENT_USER, kSettingsKey, L"TaskbarWidget", REG_DWORD, &v, sizeof(v));
}

DWORD ValidPollSeconds(DWORD seconds) {
    return seconds == 10 || seconds == 30 || seconds == 60 ? seconds : DEFAULT_POLL_INTERVAL_SECONDS;
}

void LoadPollingSettings() {
    DWORD seconds = DEFAULT_POLL_INTERVAL_SECONDS, size = sizeof(seconds);
    if (RegGetValueW(HKEY_CURRENT_USER, kSettingsKey, L"PollIntervalSeconds", RRF_RT_REG_DWORD,
                     nullptr, &seconds, &size) != ERROR_SUCCESS || size != sizeof(seconds))
        seconds = DEFAULT_POLL_INTERVAL_SECONDS;
    g_pollIntervalMs.store(ValidPollSeconds(seconds) * 1000);

    wchar_t id[512]{};
    size = sizeof(id);
    g_monitorId.clear();
    if (RegGetValueW(HKEY_CURRENT_USER, kSettingsKey, L"WidgetMonitor", RRF_RT_REG_SZ,
                     nullptr, id, &size) == ERROR_SUCCESS && size >= sizeof(wchar_t) &&
        size <= sizeof(id) && size % sizeof(wchar_t) == 0 && id[size / sizeof(wchar_t) - 1] == 0) {
        std::wstring saved(id, size / sizeof(wchar_t) - 1);
        if (saved.find(L'\0') == std::wstring::npos) g_monitorId = saved;
    }
    widget::SetMonitor(g_monitorId);
}

void SetPollInterval(DWORD seconds) {
    seconds = ValidPollSeconds(seconds);
    g_pollIntervalMs.store(seconds * 1000);
    RegSetKeyValueW(HKEY_CURRENT_USER, kSettingsKey, L"PollIntervalSeconds", REG_DWORD, &seconds, sizeof(seconds));
    // Auto-reset event also queues one refresh if a poll is already in progress.
    if (g_refreshEvt) SetEvent(g_refreshEvt);
}

void SaveMonitorSetting(const std::wstring& id) {
    g_monitorId = id;
    RegSetKeyValueW(HKEY_CURRENT_USER, kSettingsKey, L"WidgetMonitor", REG_SZ,
                   id.c_str(), static_cast<DWORD>((id.size() + 1) * sizeof(wchar_t)));
    widget::SetMonitor(id);
}

bool AutostartEnabled() {
    wchar_t buf[MAX_PATH * 2];
    DWORD sz = sizeof(buf);
    if (RegGetValueW(HKEY_CURRENT_USER, kRunKey, kRunValue, RRF_RT_REG_SZ, nullptr, buf, &sz) != ERROR_SUCCESS) return false;
    return _wcsicmp(buf, (L"\"" + ExePath() + L"\"").c_str()) == 0;
}

void SetAutostart(bool on) {
    HKEY k;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, kRunKey, 0, KEY_SET_VALUE, &k) != ERROR_SUCCESS) return;
    if (on) {
        std::wstring v = L"\"" + ExePath() + L"\"";
        RegSetValueExW(k, kRunValue, 0, REG_SZ, (const BYTE*)v.c_str(), (DWORD)((v.size() + 1) * sizeof(wchar_t)));
    } else {
        RegDeleteValueW(k, kRunValue);
    }
    RegCloseKey(k);
}

// ---- icon rendering ---------------------------------------------------------------------------
// Draws the percentage as large digits with a small level bar underneath. GDI text is rendered
// white-on-black into a scratch bitmap and its brightness is used as the alpha channel, which
// gives smooth edges on the transparent icon.


HICON RenderIcon(const std::wstring& text, int barPct, Rgb textColor, Rgb barColor, bool dim) {
    HWND taskbar = FindWindowW(L"Shell_TrayWnd", nullptr);
    UINT dpi = taskbar ? GetDpiForWindow(taskbar) : 0;
    const int S = GetSystemMetricsForDpi(SM_CXSMICON, dpi ? dpi : GetDpiForSystem());
    const int barH = std::max(2, S / 8);
    const int textH = S - barH - 1;

    HDC dc = CreateCompatibleDC(nullptr);
    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;

    // scratch bitmap for the glyphs
    const int W = S * 3, H = S * 2;
    bi.bmiHeader.biWidth = W;
    bi.bmiHeader.biHeight = -H;
    void* sbits = nullptr;
    HBITMAP scratch = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &sbits, nullptr, 0);
    HGDIOBJ oldBmp = SelectObject(dc, scratch);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, RGB(255, 255, 255));
    auto* sp = static_cast<DWORD*>(sbits);

    int bx0 = 0, by0 = 0, bx1 = -1, by1 = -1;
    for (int fh = textH * 2; fh >= 6; fh--) {
        HFONT f = CreateFontW(-fh, 0, 0, 0, FW_BOLD, 0, 0, 0, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                              ANTIALIASED_QUALITY, DEFAULT_PITCH, L"Segoe UI");
        HGDIOBJ oldF = SelectObject(dc, f);
        SetTextCharacterExtra(dc, text.size() >= 3 ? -1 : 0);
        memset(sbits, 0, (size_t)W * H * 4);
        TextOutW(dc, 2, 0, text.c_str(), (int)text.size());
        GdiFlush();
        SelectObject(dc, oldF);
        DeleteObject(f);
        bx0 = W; by0 = H; bx1 = -1; by1 = -1;
        for (int y = 0; y < H; y++)
            for (int x = 0; x < W; x++)
                if (sp[y * W + x] & 0xFF) { bx0 = std::min(bx0, x); bx1 = std::max(bx1, x); by0 = std::min(by0, y); by1 = std::max(by1, y); }
        if (bx1 < 0) break;
        if (bx1 - bx0 + 1 <= S && by1 - by0 + 1 <= textH) break;
    }

    // final icon bitmap
    bi.bmiHeader.biWidth = S;
    bi.bmiHeader.biHeight = -S;
    void* ibits = nullptr;
    HBITMAP color = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &ibits, nullptr, 0);
    auto* ip = static_cast<DWORD*>(ibits);
    memset(ip, 0, (size_t)S * S * 4);
    const int alphaScale = dim ? 140 : 255;
    auto put = [&](int x, int y, Rgb c, int a) {
        if (x < 0 || y < 0 || x >= S || y >= S || a <= 0) return;
        a = a * alphaScale / 255;
        ip[y * S + x] = ((DWORD)a << 24) | ((DWORD)c.r << 16) | ((DWORD)c.g << 8) | c.b;  // straight alpha
    };
    if (bx1 >= 0) {
        int gw = bx1 - bx0 + 1, gh = by1 - by0 + 1;
        int ox = (S - gw) / 2, oy = (textH - gh) / 2;
        for (int y = 0; y < gh; y++)
            for (int x = 0; x < gw; x++)
                put(ox + x, oy + y, textColor, sp[(by0 + y) * W + (bx0 + x)] & 0xFF);
    }
    // level bar: faint track + filled part
    int fill = barPct < 0 ? 0 : std::max(barPct > 0 ? 1 : 0, (barPct * S + 50) / 100);
    for (int y = S - barH; y < S; y++)
        for (int x = 0; x < S; x++) {
            if (x < fill) put(x, y, barColor, 255);
            else put(x, y, g_lightTaskbar ? Rgb{ 0, 0, 0 } : Rgb{ 255, 255, 255 }, 70);
        }

    SelectObject(dc, oldBmp);
    DeleteObject(scratch);
    DeleteDC(dc);

    HBITMAP mask = CreateBitmap(S, S, 1, 1, nullptr);
    {
        HDC mdc = CreateCompatibleDC(nullptr);
        HGDIOBJ o = SelectObject(mdc, mask);
        PatBlt(mdc, 0, 0, S, S, BLACKNESS);
        SelectObject(mdc, o);
        DeleteDC(mdc);
    }
    ICONINFO ii{ TRUE, 0, 0, mask, color };
    HICON icon = CreateIconIndirect(&ii);
    DeleteObject(mask);
    DeleteObject(color);
    return icon;
}

Rgb Foreground() { return g_lightTaskbar ? Rgb{ 0, 0, 0 } : Rgb{ 255, 255, 255 }; }

HICON IconFor(int pct, bool charging, bool dim) {
    const Rgb text = PercentageColor(pct, g_lightTaskbar);
    const Rgb bar = charging ? Rgb{0, 170, 255} : pct > 20 ? Rgb{30, 190, 90} : text;
    std::wstring t = pct < 0 ? L"?" : std::to_wstring(pct);
    return RenderIcon(t, pct, text, bar, dim);
}

// ---- tray management --------------------------------------------------------------------------

void CopyTip(wchar_t* dst, size_t cap, const std::wstring& s) {
    wcsncpy(dst, s.c_str(), cap - 1);
    dst[cap - 1] = 0;
}

std::wstring StatusText(const TrayEntry& e) {
    const auto& s = e.st;
    if (!s.connected) return L"выключено или не подключено";
    std::wstring t;
    if (!s.levelText.empty() && s.percent >= 0) t = s.levelText;
    else if (s.percent >= 0) t = std::to_wstring(s.percent) + L"%";
    else if (e.lastPct >= 0) t = std::to_wstring(e.lastPct) + L"% (последнее показание)";
    else t = L"заряд неизвестен";
    if (s.temporaryMiss) t += L", временно недоступно";
    if (s.charging) t += L", заряжается";
    if (s.asleep) t += L", спит";
    return t;
}

bool TrayCall(DWORD msg, UINT uid, HICON icon, const std::wstring& tip, const wchar_t* infoTitle = nullptr,
              const std::wstring& info = L"") {
    NOTIFYICONDATAW nid{ sizeof(nid) };
    nid.hWnd = g_hwnd;
    nid.uID = uid;
    nid.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP | NIF_SHOWTIP;
    nid.uCallbackMessage = WM_TRAY;
    nid.hIcon = icon;
    CopyTip(nid.szTip, ARRAYSIZE(nid.szTip), tip);
    if (infoTitle) {
        nid.uFlags |= NIF_INFO;
        CopyTip(nid.szInfoTitle, ARRAYSIZE(nid.szInfoTitle), infoTitle);
        CopyTip(nid.szInfo, ARRAYSIZE(nid.szInfo), info);
        nid.dwInfoFlags = NIIF_WARNING;
    }
    if (!Shell_NotifyIconW(msg, &nid)) return false;
    if (msg == NIM_ADD) {
        nid.uVersion = NOTIFYICON_VERSION_4;
        Shell_NotifyIconW(NIM_SETVERSION, &nid);
    }
    return true;
}

void TrayDelete(UINT uid) {
    NOTIFYICONDATAW nid{ sizeof(nid) };
    nid.hWnd = g_hwnd;
    nid.uID = uid;
    Shell_NotifyIconW(NIM_DELETE, &nid);
}

void UpdatePlaceholder() {
    if (g_useWidget) {
        if (g_placeholder) { TrayDelete(PLACEHOLDER_ID); g_placeholder = false; }
        return;
    }
    bool any = false;
    for (auto& [k, e] : g_entries) any |= e.added;
    if (!any && !g_placeholder) {
        if (!g_placeholderIcon) g_placeholderIcon = RenderIcon(L"-", -1, Foreground(), Foreground(), true);
        g_placeholder = TrayCall(NIM_ADD, PLACEHOLDER_ID, g_placeholderIcon, std::wstring(kAppName) + L"\n" + kNoDevices);
    } else if (any && g_placeholder) {
        TrayDelete(PLACEHOLDER_ID);
        g_placeholder = false;
    }
}

void ApplyEntry(TrayEntry& e) {
    const auto& s = e.st;
    bool visible = s.connected && !g_useWidget && IsVisible(s);
    if (!visible) {
        if (e.added) { TrayDelete(e.uid); e.added = false; }
        return;
    }
    int shown = s.percent >= 0 ? s.percent : e.lastPct;
    bool dim = s.percent < 0;
    std::wstring sig = std::to_wstring(shown) + (s.charging ? L"c" : L"") + (dim ? L"d" : L"") + (g_lightTaskbar ? L"l" : L"k");
    if (sig != e.iconSig || !e.icon) {
        if (e.icon) DestroyIcon(e.icon);
        e.icon = IconFor(shown, s.charging, dim);
        e.iconSig = sig;
    }
    std::wstring tip = s.name + L"\n" + StatusText(e);

    const wchar_t* infoTitle = nullptr;
    std::wstring info;
    if (s.charging || shown > LOW_BATTERY + 10) e.lowWarned = false;
    if (!s.charging && s.percent >= 0 && s.percent <= LOW_BATTERY && !e.lowWarned) {
        infoTitle = L"Низкий заряд";
        info = s.name + L": " + std::to_wstring(s.percent) + L"%";
    }
    bool wasAdded = e.added;
    e.added = TrayCall(wasAdded ? NIM_MODIFY : NIM_ADD, e.uid, e.icon, tip, infoTitle, info);
    // A failed modify leaves the shell's state uncertain. Clear a possible stale
    // registration so the next timer can add it again with the same stable id.
    if (wasAdded && !e.added) TrayDelete(e.uid);
    if (e.added && infoTitle) e.lowWarned = true;
}

int KindOrder(DeviceKind k) {  // headset first, then mouse, ... (matches the left-to-right layout)
    switch (k) {
        case DeviceKind::Headset:  return 0;
        case DeviceKind::Mouse:    return 1;
        case DeviceKind::Keyboard: return 2;
        case DeviceKind::Gamepad:  return 3;
        default:                   return 4;
    }
}

void UpdateWidget() {
    if (!g_useWidget) return;
    std::vector<const TrayEntry*> list;
    for (auto& [k, e] : g_entries)
        if (e.st.connected && IsVisible(e.st)) list.push_back(&e);
    std::sort(list.begin(), list.end(), [](const TrayEntry* a, const TrayEntry* b) {
        int ka = KindOrder(a->st.kind), kb = KindOrder(b->st.kind);
        return ka != kb ? ka < kb : a->st.name < b->st.name;
    });
    std::vector<WidgetItem> items;
    std::wstring tip;
    for (auto* e : list) {
        WidgetItem it;
        it.kind = e->st.kind;
        it.percent = e->st.percent >= 0 ? e->st.percent : e->lastPct;
        if (e->st.percent >= 0) it.text = e->st.levelText;
        it.charging = e->st.charging;
        it.dim = e->st.percent < 0;
        it.bluetooth = e->st.via == L"Bluetooth";
        items.push_back(it);
        if (!tip.empty()) tip += L"\n";
        tip += e->st.name + L": " + StatusText(*e);
    }
    if (tip.empty()) tip = kNoDevices;
    widget::SetItems(items, tip);
}

ULONGLONG MissGraceMs(const DeviceStatus& s) {
    return s.graceSec > 0 ? std::min(MAX_UNCERTAIN_MS, static_cast<ULONGLONG>(s.graceSec) * 1000) : MAX_UNCERTAIN_MS;
}

bool UncertaintyExpired(const TrayEntry& e, ULONGLONG now) {
    return (e.pollPending && now - e.confirmedAt >= MAX_UNCERTAIN_MS) ||
           (e.st.temporaryMiss && now - e.lastMeasurementAt >= MissGraceMs(e.st));
}

bool RemoveExpiredEntries(ULONGLONG now) {
    bool removed = false;
    for (auto it = g_entries.begin(); it != g_entries.end();) {
        if (UncertaintyExpired(it->second, now)) {
            if (it->second.added) TrayDelete(it->second.uid);
            if (it->second.icon) DestroyIcon(it->second.icon);
            it = g_entries.erase(it);
            removed = true;
        } else ++it;
    }
    return removed;
}

void OnResults(std::vector<DeviceStatus>& results) {
    const ULONGLONG now = GetTickCount64();
    RemoveExpiredEntries(now);
    std::map<std::wstring, bool> seen;
    std::set<std::wstring> explicitlyOff;
    for (const auto& s : results) if (!s.connected) explicitlyOff.insert(s.key);
    for (auto& s : results) {
        // Off-device rows are diagnostic information, never displayed devices.
        if (explicitlyOff.count(s.key)) continue;
        auto prior = g_entries.find(s.key);
        if (s.pollPending) {
            // Partial snapshots cannot create a device, renew its observation age,
            // or borrow a reading from a replacement receiver.
            if (prior != g_entries.end() && prior->second.st.receiverIdentity == s.receiverIdentity &&
                now - prior->second.confirmedAt < MAX_UNCERTAIN_MS) {
                prior->second.pollPending = true;
                seen[s.key] = true;
            }
            continue;
        }
        if (s.temporaryMiss && (prior == g_entries.end() || s.receiverIdentity.empty() ||
            prior->second.st.receiverIdentity != s.receiverIdentity || prior->second.lastPct < 0 ||
            now - prior->second.lastMeasurementAt >= MissGraceMs(s))) continue;
        auto& e = g_entries[s.key];
        if (!e.uid) e.uid = StableId(s.key);
        if (e.st.receiverIdentity != s.receiverIdentity) e.lastPct = -1;
        e.st = s;
        e.pollPending = false;
        if (s.temporaryMiss) {
            // A transport miss provides no sample, charge state or sleep proof.
            e.st.percent = -1;
            e.st.charging = e.st.full = e.st.asleep = false;
            e.st.levelText.clear();
            e.st.detail.clear();
        } else {
            e.confirmedAt = now;
            if (s.percent >= 0) { e.lastPct = s.percent; e.lastMeasurementAt = now; }
            else if (!s.asleep) e.lastPct = -1;
        }
        seen[s.key] = true;
        ApplyEntry(e);
    }
    for (auto it = g_entries.begin(); it != g_entries.end();) {
        // Only explicit receiver evidence can request a bounded temporary miss.
        // Absent rows (including unplugged receivers) are removed immediately.
        if (!seen.count(it->first)) {
            if (it->second.added) TrayDelete(it->second.uid);
            if (it->second.icon) DestroyIcon(it->second.icon);
            it = g_entries.erase(it);
        } else {
            ++it;
        }
    }
    UpdatePlaceholder();
    UpdateWidget();
}

// Makes the actual display match the chosen mode; falls back to tray icons if the taskbar
// widget cannot be created (e.g. Explorer not ready yet). Called once a second.
void Reconcile() {
    if (RemoveExpiredEntries(GetTickCount64())) UpdateWidget();
    bool alive = g_wantWidget && widget::Alive();
    if (g_wantWidget && !alive) alive = widget::Create(g_inst, g_hwnd, WM_WIDGET_CLICK, g_lightTaskbar);
    if (!g_wantWidget) widget::Destroy();
    bool changed = alive != g_useWidget;
    g_useWidget = alive;
    if (changed) {
        for (auto& [k, e] : g_entries) ApplyEntry(e);
        UpdatePlaceholder();
        UpdateWidget();
    } else if (g_useWidget) {
        widget::Reposition();
    } else {
        for (auto& [k, e] : g_entries) if (!e.added) ApplyEntry(e);
        UpdatePlaceholder();
    }
}

void SetMode(bool useWidget) {
    g_wantWidget = useWidget;
    SaveWidgetMode(useWidget);
    Reconcile();
}

void ReAddAll() {
    g_placeholder = false;
    for (auto& [k, e] : g_entries) { e.added = false; ApplyEntry(e); }
    UpdatePlaceholder();
}

void RedrawAll() {
    if (g_placeholderIcon) {
        DestroyIcon(g_placeholderIcon);
        g_placeholderIcon = nullptr;
        if (g_placeholder) { TrayDelete(PLACEHOLDER_ID); g_placeholder = false; }
    }
    for (auto& [k, e] : g_entries) { e.iconSig.clear(); ApplyEntry(e); }
    UpdatePlaceholder();
}

std::wstring DiagnosticText() {
    std::wstring text = L"BatteryTray 1.1.3 · Опрос каждые " + std::to_wstring(g_pollIntervalMs.load() / 1000)
        + L" с\r\n\r\nУстройства в последнем опросе\r\n";
    if (g_entries.empty()) text += std::wstring(kNoDevices) + L"\r\n";
    for (const auto& pair : g_entries) {
        const auto& e = pair.second;
        text += e.st.name + L" [" + e.st.via + L"] — " + StatusText(e);
        if (!IsVisible(e.st)) text += L" (скрыто в меню)";
        text += L"\r\n";
    }
    return text + L"\r\n" + diagnostics::Text();
}

void ShowMenu() {
    HMENU m = CreatePopupMenu();
    std::vector<std::wstring> keys;  // menu id ID_DEVICE_FIRST + i -> device key
    if (g_entries.empty()) AppendMenuW(m, MF_STRING | MF_GRAYED, 0, kNoDevices);
    else AppendMenuW(m, MF_STRING | MF_GRAYED, 0, L"Выберите устройство, чтобы показать или скрыть его");
    for (auto& [k, e] : g_entries) {
        if (keys.size() >= ID_DEVICE_LAST - ID_DEVICE_FIRST + 1) break;
        std::wstring line = e.st.name + L":  " + StatusText(e) + L"   [" + e.st.via + L"]";
        AppendMenuW(m, MF_STRING | (IsVisible(e.st) ? MF_CHECKED : 0), ID_DEVICE_FIRST + (UINT)keys.size(), line.c_str());
        keys.push_back(k);
    }
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, MF_STRING | (g_wantWidget ? MF_CHECKED : 0), ID_MODE_WIDGET, L"Значки и проценты на панели задач");
    AppendMenuW(m, MF_STRING | (!g_wantWidget ? MF_CHECKED : 0), ID_MODE_TRAY, L"Значки в области уведомлений");
    CheckMenuRadioItem(m, ID_MODE_WIDGET, ID_MODE_TRAY, g_wantWidget ? ID_MODE_WIDGET : ID_MODE_TRAY, MF_BYCOMMAND);

    HMENU intervals = CreatePopupMenu();
    AppendMenuW(intervals, MF_STRING, ID_INTERVAL_10, L"10 секунд");
    AppendMenuW(intervals, MF_STRING, ID_INTERVAL_30, L"30 секунд");
    AppendMenuW(intervals, MF_STRING, ID_INTERVAL_60, L"60 секунд");
    DWORD seconds = g_pollIntervalMs.load() / 1000;
    UINT intervalId = seconds == 10 ? ID_INTERVAL_10 : seconds == 30 ? ID_INTERVAL_30 : ID_INTERVAL_60;
    CheckMenuRadioItem(intervals, ID_INTERVAL_10, ID_INTERVAL_60, intervalId, MF_BYCOMMAND);
    AppendMenuW(m, MF_POPUP, reinterpret_cast<UINT_PTR>(intervals), L"Интервал обновления");

    std::vector<std::wstring> monitorIds;
    const auto monitors = g_wantWidget ? widget::Monitors() : std::vector<widget::MonitorChoice>{};
    if (g_wantWidget && monitors.size() > 1) {
        HMENU monitorMenu = CreatePopupMenu();
        AppendMenuW(monitorMenu, MF_STRING, ID_MONITOR_AUTO, L"Основной монитор (авто)");
        UINT selected = ID_MONITOR_AUTO;
        for (const auto& monitor : monitors) {
            if (monitorIds.size() >= ID_MONITOR_LAST - ID_MONITOR_FIRST + 1) break;
            UINT id = ID_MONITOR_FIRST + static_cast<UINT>(monitorIds.size());
            AppendMenuW(monitorMenu, MF_STRING, id, monitor.label.c_str());
            if (g_monitorId == monitor.id) selected = id;
            monitorIds.push_back(monitor.id);
        }
        CheckMenuRadioItem(monitorMenu, ID_MONITOR_AUTO, ID_MONITOR_FIRST + static_cast<UINT>(monitorIds.size()) - 1,
                           selected, MF_BYCOMMAND);
        AppendMenuW(m, MF_POPUP, reinterpret_cast<UINT_PTR>(monitorMenu), L"Монитор");
    }
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, MF_STRING, ID_REFRESH, L"Обновить заряд");
    AppendMenuW(m, MF_STRING, ID_DIAGNOSTICS, L"Диагностика устройств");
    AppendMenuW(m, MF_STRING | (AutostartEnabled() ? MF_CHECKED : 0), ID_AUTOSTART, L"Запускать вместе с Windows");
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, MF_STRING, ID_EXIT, L"Выход");
    POINT pt;
    GetCursorPos(&pt);
    SetForegroundWindow(g_hwnd);
    UINT cmd = TrackPopupMenu(m, TPM_RETURNCMD | TPM_NONOTIFY | TPM_RIGHTBUTTON, pt.x, pt.y, 0, g_hwnd, nullptr);
    PostMessageW(g_hwnd, WM_NULL, 0, 0);
    DestroyMenu(m);
    switch (cmd) {
        case ID_REFRESH: SetEvent(g_refreshEvt); break;
        case ID_DIAGNOSTICS: diagnostic_window::Show(g_inst, g_hwnd, DiagnosticText); break;
        case ID_AUTOSTART: SetAutostart(!AutostartEnabled()); break;
        case ID_MODE_WIDGET: SetMode(true); break;
        case ID_MODE_TRAY: SetMode(false); break;
        case ID_INTERVAL_10: SetPollInterval(10); break;
        case ID_INTERVAL_30: SetPollInterval(30); break;
        case ID_INTERVAL_60: SetPollInterval(60); break;
        case ID_EXIT: DestroyWindow(g_hwnd); break;
        default:
            if (!monitorIds.empty() && cmd >= ID_MONITOR_AUTO && cmd < ID_MONITOR_FIRST + monitorIds.size()) {
                SaveMonitorSetting(cmd == ID_MONITOR_AUTO ? L"" : monitorIds[cmd - ID_MONITOR_FIRST]);
                Reconcile();
                UpdateWidget();
                break;
            }
            if (cmd >= ID_DEVICE_FIRST && cmd < ID_DEVICE_FIRST + keys.size()) {
                const std::wstring& key = keys[cmd - ID_DEVICE_FIRST];
                auto it = g_entries.find(key);
                if (it != g_entries.end()) {
                    ToggleVisibility(it->second.st);
                    SaveVisibilityToggles();
                    ApplyEntry(it->second);
                }
                UpdatePlaceholder();
                UpdateWidget();
            }
    }
}

// ---- worker thread ----------------------------------------------------------------------------

DWORD WINAPI Worker(LPVOID) {
    RunDevicePolling(g_stopEvt, g_refreshEvt, g_pollIntervalMs, [](std::vector<DeviceStatus> snapshot) {
        if (WaitForSingleObject(g_stopEvt, 0) != WAIT_TIMEOUT) return;
        auto* v = new std::vector<DeviceStatus>(std::move(snapshot));
        if (!PostMessageW(g_hwnd, WM_RESULTS, 0, (LPARAM)v)) delete v;
    });
    return 0;
}

void RefreshSoon(UINT ms) { SetTimer(g_hwnd, TIMER_DEBOUNCE, ms, nullptr); }

LRESULT CALLBACK WndProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == g_taskbarCreatedMsg && msg != 0) {  // Explorer restarted
        widget::Destroy();
        g_useWidget = false;
        ReAddAll();
        Reconcile();
        return 0;
    }
    switch (msg) {
        case WM_RESULTS: {
            auto* v = reinterpret_cast<std::vector<DeviceStatus>*>(lp);
            OnResults(*v);
            delete v;
            return 0;
        }
        case WM_TRAY:
            switch (LOWORD(lp)) {
                case WM_CONTEXTMENU:
                case NIN_SELECT:
                case NIN_KEYSELECT: ShowMenu(); break;
            }
            return 0;
        case WM_WIDGET_CLICK:
            ShowMenu();
            return 0;
        case WM_ENDSESSION:  // sign-out / shutdown / installer restart manager
            if (wp) DestroyWindow(h);
            return 0;
        case WM_DEVICECHANGE:
            if (wp == DBT_DEVICEARRIVAL || wp == DBT_DEVICEREMOVECOMPLETE) RefreshSoon(2500);
            return TRUE;
        case WM_POWERBROADCAST:
            if (wp == PBT_APMRESUMEAUTOMATIC) RefreshSoon(5000);
            return TRUE;
        case WM_TIMER:
            if (wp == TIMER_DEBOUNCE) { KillTimer(h, TIMER_DEBOUNCE); SetEvent(g_refreshEvt); }
            if (wp == TIMER_WIDGET) Reconcile();
            return 0;
        case WM_SETTINGCHANGE:
            if (lp && !lstrcmpW((LPCWSTR)lp, L"ImmersiveColorSet")) {
                bool light = ReadLightTaskbar();
                if (light != g_lightTaskbar) { g_lightTaskbar = light; RedrawAll(); widget::SetLightTheme(light); }
            }
            return 0;
        case WM_DESTROY:
            KillTimer(h, TIMER_WIDGET);
            widget::Destroy();
            SetEvent(g_stopEvt);
            if (g_worker) g_pollShutdownTimedOut = WaitForSingleObject(g_worker, 3000) != WAIT_OBJECT_0;
            for (auto& [k, e] : g_entries) {
                if (e.added) TrayDelete(e.uid);
                if (e.icon) DestroyIcon(e.icon);
            }
            if (g_placeholder) TrayDelete(PLACEHOLDER_ID);
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcW(h, msg, wp, lp);
}

// `WirelessBattery.exe --list` prints what it finds, `--dump` every HID collection.
int ListToConsole(bool dump) {
    HANDLE out = GetStdHandle(STD_OUTPUT_HANDLE);
    if (!out || out == INVALID_HANDLE_VALUE) {
        if (AttachConsole(ATTACH_PARENT_PROCESS)) out = CreateFileW(L"CONOUT$", GENERIC_WRITE, FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
    }
    auto write = [&](const std::wstring& s) {
        int n = WideCharToMultiByte(CP_UTF8, 0, s.c_str(), (int)s.size(), nullptr, 0, nullptr, nullptr);
        std::string u(n, 0);
        WideCharToMultiByte(CP_UTF8, 0, s.c_str(), (int)s.size(), u.data(), n, nullptr, nullptr);
        DWORD w;
        WriteFile(out, u.data(), (DWORD)u.size(), &w, nullptr);
    };
    if (dump) {
        write(DumpHidCollections());
        return 0;
    }
    auto list = PollAllDevices();
    if (list.empty()) write(L"No devices with battery info found.\n");
    for (auto& s : list) {
        std::wstring line = s.name + L"  [" + s.via + L"]  ";
        if (!s.connected) line += L"off / not connected";
        else if (s.asleep) line += L"asleep";
        else if (!s.levelText.empty()) line += s.levelText;
        else if (s.percent >= 0) line += std::to_wstring(s.percent) + L"%";
        else line += L"unknown";
        if (s.charging) line += L", charging";
        if (s.millivolts) line += L", " + std::to_wstring(s.millivolts) + L" mV";
        write(line + L"   (" + s.key + L")\n");
    }
    return 0;
}

}  // namespace

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, PWSTR cmdLine, int) {
    if (cmdLine && wcsstr(cmdLine, L"--list")) {
        const int result = ListToConsole(false);
        if (HasStalledPollWorkers()) ExitProcess(result);
        return result;
    }
    if (cmdLine && wcsstr(cmdLine, L"--dump")) return ListToConsole(true);
    if (cmdLine && wcsstr(cmdLine, L"--quit")) {  // used by the installer before upgrading/uninstalling
        if (HWND w = FindWindowW(kWindowClass, nullptr)) {
            PostMessageW(w, WM_CLOSE, 0, 0);
            for (int i = 0; i < 50 && FindWindowW(kWindowClass, nullptr); i++) Sleep(100);
        }
        return 0;
    }
    g_inst = inst;

    HANDLE mutex = CreateMutexW(nullptr, TRUE, L"Local\\BatteryTray");
    if (GetLastError() == ERROR_ALREADY_EXISTS) return 0;

    g_lightTaskbar = ReadLightTaskbar();
    g_taskbarCreatedMsg = RegisterWindowMessageW(L"TaskbarCreated");

    WNDCLASSEXW wc{ sizeof(wc) };
    wc.lpfnWndProc = WndProc;
    wc.hInstance = inst;
    wc.lpszClassName = kWindowClass;
    RegisterClassExW(&wc);
    // A hidden top-level window (not message-only) so it receives the TaskbarCreated broadcast.
    g_hwnd = CreateWindowExW(WS_EX_TOOLWINDOW, wc.lpszClassName, kAppName, WS_POPUP, 0, 0, 0, 0, nullptr, nullptr, inst, nullptr);
    if (!g_hwnd) return 1;

    DEV_BROADCAST_DEVICEINTERFACE_W filter{ sizeof(filter) };
    filter.dbcc_devicetype = DBT_DEVTYP_DEVICEINTERFACE;
    filter.dbcc_classguid = GUID_DEVINTERFACE_HID;
    HDEVNOTIFY notify = RegisterDeviceNotificationW(g_hwnd, &filter, DEVICE_NOTIFY_WINDOW_HANDLE);

    g_refreshEvt = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    g_stopEvt = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    g_wantWidget = LoadWidgetMode();
    LoadPollingSettings();
    LoadVisibilityToggles();
    Reconcile();
    UpdatePlaceholder();  // something to click on until the first poll finishes
    SetTimer(g_hwnd, TIMER_WIDGET, 1000, nullptr);
    g_worker = CreateThread(nullptr, 0, Worker, nullptr, 0, nullptr);

    MSG m;
    while (GetMessageW(&m, nullptr, 0, 0) > 0) {
        if (diagnostic_window::window && IsDialogMessageW(diagnostic_window::window, &m)) continue;
        TranslateMessage(&m);
        DispatchMessageW(&m);
    }
    // drain results posted after shutdown started
    while (PeekMessageW(&m, nullptr, WM_RESULTS, WM_RESULTS, PM_REMOVE)) delete reinterpret_cast<std::vector<DeviceStatus>*>(m.lParam);
    if (notify) UnregisterDeviceNotification(notify);
    if (g_worker) CloseHandle(g_worker);
    ReleaseMutex(mutex);
    CloseHandle(mutex);
    // A kernel driver may refuse to cancel a synchronous request. Skip CRT
    // teardown in that case so the waiter cannot race destruction of globals.
    if (g_pollShutdownTimedOut || HasStalledPollWorkers()) ExitProcess(0);
    if (g_refreshEvt) CloseHandle(g_refreshEvt);
    if (g_stopEvt) CloseHandle(g_stopEvt);
    return 0;
}

