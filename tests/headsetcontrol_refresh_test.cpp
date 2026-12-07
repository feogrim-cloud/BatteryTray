#include "../src/drivers/drivers.h"
#include <algorithm>
#include <cassert>
#include <cstdio>
#include <future>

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
        wchar_t fixture[96]{};
        if (GetEnvironmentVariableW(L"BATTERYTRAY_FIXTURE_STALL", fixture, ARRAYSIZE(fixture))) {
            std::wstring readyName = std::wstring(fixture) + L"-ready";
            HANDLE ready = OpenEventW(EVENT_MODIFY_STATE, FALSE, readyName.c_str());
            HANDLE mapping = OpenFileMappingW(FILE_MAP_WRITE, FALSE, fixture);
            assert(ready && mapping);
            auto* pid = static_cast<DWORD*>(MapViewOfFile(mapping, FILE_MAP_WRITE, 0, 0, sizeof(DWORD)));
            assert(pid);
            *pid = GetCurrentProcessId();
            UnmapViewOfFile(pid);
            CloseHandle(mapping);
            SetEvent(ready);
            CloseHandle(ready);
            Sleep(4000); // bound the fixture's runtime even against an old build
            return 0;
        }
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

    std::wstring fixture = L"Local\\BatteryTray-headsetcontrol-test-" + std::to_wstring(GetCurrentProcessId());
    std::wstring readyName = fixture + L"-ready";
    HANDLE ready = CreateEventW(nullptr, TRUE, FALSE, readyName.c_str());
    HANDLE mapping = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, sizeof(DWORD), fixture.c_str());
    assert(ready && mapping);
    auto* pid = static_cast<DWORD*>(MapViewOfFile(mapping, FILE_MAP_READ, 0, 0, sizeof(DWORD)));
    assert(pid);
    SetEnvironmentVariableW(L"BATTERYTRAY_FIXTURE_STALL", fixture.c_str());
    std::atomic<bool> stop{false};
    auto poll = std::async(std::launch::async, [&] {
        PollContext third;
        third.stop = &stop;
        PollHeadsetControl(third);
        return third.out.empty();
    });
    assert(WaitForSingleObject(ready, 2000) == WAIT_OBJECT_0);
    HANDLE helper = OpenProcess(SYNCHRONIZE, FALSE, *pid);
    assert(helper);
    stop = true;
    const bool terminated = WaitForSingleObject(helper, 1250) == WAIT_OBJECT_0;
    const bool stopped = poll.wait_for(std::chrono::milliseconds(1250)) == std::future_status::ready;
    assert(poll.get());
    CloseHandle(helper);
    UnmapViewOfFile(pid);
    CloseHandle(mapping);
    CloseHandle(ready);
    SetEnvironmentVariableW(L"BATTERYTRAY_FIXTURE_STALL", nullptr);
    if (!terminated || !stopped) { std::puts("FAIL: shutdown left the HeadsetControl helper running"); return 1; }
    std::puts("HeadsetControl refresh and child shutdown passed.");
}
