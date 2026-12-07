#pragma once
// A small transparent strip on the taskbar, just left of the notification area, showing
// "[icon] 30%  [icon] 93%". Implemented as a layered child window of the taskbar (Shell_TrayWnd).
#include <windows.h>
#include <string>
#include <vector>
#include "devices.h"

struct WidgetItem {
    DeviceKind kind = DeviceKind::Other;
    int  percent  = -1;     // -1 = unknown
    std::wstring text;      // shown instead of the percentage when set (coarse levels like "Low")
    bool charging = false;
    bool dim      = false;  // asleep / stale value
    bool bluetooth = false;  // picks the Bluetooth icon when the device type is unknown
};

namespace widget {
struct MonitorChoice { std::wstring id, label; bool primary = false; };
std::vector<MonitorChoice> Monitors();
// Empty id follows the primary monitor. A disconnected selection falls back to primary;
// the selection is retained so it comes back when its taskbar is available again.
void SetMonitor(const std::wstring& id);
// Creates the widget on the selected taskbar. Clicks are posted to notifyWnd.
bool Create(HINSTANCE inst, HWND notifyWnd, UINT clickMsg, bool lightTheme);
void Destroy();
bool Alive();
void SetItems(const std::vector<WidgetItem>& items, const std::wstring& tooltip);
void SetLightTheme(bool light);
// Re-checks the taskbar layout and moves the widget if needed; call about once a second.
// Returns false when the taskbar it was attached to is gone.
bool Reposition();
}
