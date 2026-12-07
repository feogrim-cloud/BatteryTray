#include "../src/drivers/drivers.h"
#include <algorithm>
#include <cassert>
#include <cstdio>

std::wstring Hex4(USHORT v) {
    wchar_t text[5]{};
    swprintf(text, 5, L"%04X", v);
    return text;
}
int Clamp100(int v) { return std::clamp(v, 0, 100); }

// Build as build/hsc-test/headsetcontrol.exe. During the poll this executable
// doubles as the helper, returning controlled snapshots without touching HID.
int main(int argc, char**) {
    if (argc > 1) {
        if (GetEnvironmentVariableW(L"BATTERYTRAY_FIXTURE_ON", nullptr, 0)) {
            std::puts(R"({"devices":[{"id_vendor":"0xFEFD","id_product":"0x0102","device":"Fixture","battery":{"status":"BATTERY_AVAILABLE","level":58}}]})");
        } else {
            std::puts(R"({"devices":[]})");
        }
        return 0;
    }
    SetEnvironmentVariableW(L"BATTERYTRAY_FIXTURE_ON", L"1");
    PollContext first;
    PollHeadsetControl(first);
    assert(first.out.size() == 1 && first.out.front().connected && first.out.front().percent == 58);
    SetEnvironmentVariableW(L"BATTERYTRAY_FIXTURE_ON", nullptr);
    PollContext second;
    PollHeadsetControl(second);
    if (!second.out.empty()) { std::puts("FAIL: disconnected headset was cached"); return 1; }
    std::puts("HeadsetControl disconnect / refresh passed.");
}
