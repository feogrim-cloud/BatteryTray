#include <cassert>
#include <cstdio>
#include "../src/poll_diagnostics.h"
#include "../src/diagnostic_window.h"

static void TestReportRefresh() {
    using namespace diagnostic_window;
    HINSTANCE instance = GetModuleHandleW(nullptr);
    WNDCLASSW cls{};
    cls.hInstance = instance;
    cls.lpfnWndProc = Proc;
    cls.lpszClassName = L"BatteryTrayDiagnosticsTest";
    assert(RegisterClassW(&cls));
    snapshot = diagnostics::Text;
    HWND host = CreateWindowW(cls.lpszClassName, L"", WS_OVERLAPPEDWINDOW,
        0, 0, 320, 240, nullptr, nullptr, instance, nullptr);
    assert(host);
    HWND edit = GetDlgItem(host, editId);
    assert(edit && (GetWindowLongPtrW(edit, GWL_STYLE) & ES_READONLY));
    wchar_t text[1024]{};
    GetWindowTextW(edit, text, ARRAYSIZE(text));
    assert(std::wstring(text).find(L"Список пуст") != std::wstring::npos);
    diagnostics::Inventory({{L"test-path", 0x1234, 0xABCD, 1, 0xFF00, 1, L"Test receiver"}});
    SendMessageW(host, WM_COMMAND, MAKEWPARAM(refreshId, BN_CLICKED), 0);
    GetWindowTextW(edit, text, ARRAYSIZE(text));
    assert(std::wstring(text).find(L"1234:ABCD") != std::wstring::npos);
    SendMessageW(host, WM_COMMAND, IDCANCEL, 0);
    assert(!IsWindow(host));
    UnregisterClassW(cls.lpszClassName, instance);
}

int main() {
    using namespace diagnostics;
    Interface first{L"private-path-A", 0x3554, 0xFB40, 2, 0xFF02, 2, L"IO mouse"};
    Interface second{L"private-path-B", 0x3554, 0xFB40, 3, 0xFF60, 0x61, L"Keyboard"};
    Inventory({first, second});
    {
        DriverScope driver(L"Kysona");
        Opened(first.path, 0);
        DeviceStatus st;
        st.name = L"Mouse";
        st.percent = 67;
        Result(first.vid, first.pid, st);
    }
    {
        DriverScope driver(L"SONiX");
        Opened(second.path, 5);
    }
    auto report = Text();
    assert(report.find(L"3554:FB40") != report.npos && report.find(L"FF60:0061") != report.npos);
    assert(report.find(L"67%") != report.npos && report.find(L"Kysona") != report.npos);
    assert(report.find(L"SONiX") != report.npos && report.find(L"отказано") != report.npos);
    assert(report.find(L"private-path") == report.npos);
    {
        DriverScope driver(L"Xenta");
        UsingPath(first.path);
        DeviceStatus st; st.percent = 44;
        Result(first.vid, first.pid, st);
        assert(Text().find(L"44%") != std::wstring::npos);
        QueryFailed(first.path, 31);
        assert(Text().find(L"ошибка запроса Windows 31") != std::wstring::npos);
    }
    Inventory({second});
    assert(Text().find(L"67%") == report.npos);
    Inventory({});
    assert(Text().find(L"3554:FB40") == report.npos);
    TestReportRefresh();
    puts("Diagnostics inventory, readings, denied access, removal and privacy passed");
}
