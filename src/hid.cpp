// The Windows HID backend. Linux uses hid_linux.cpp instead; this file is compiled only when
// _WIN32 is defined so the existing Windows behaviour is byte-for-byte unchanged.
#ifdef _WIN32

#include "hid.h"
#include "poll_diagnostics.h"

#include <setupapi.h>
#include <cfgmgr32.h>
#include <hidclass.h>
#include <initguid.h>
#include <devpkey.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <cwctype>

namespace {
bool IsBluetoothNode(DEVINST node) {
    wchar_t instance[MAX_DEVICE_ID_LEN]{};
    for (unsigned depth = 0; depth < 8; ++depth) {
        if (CM_Get_Device_IDW(node, instance, ARRAYSIZE(instance), 0) != CR_SUCCESS) return false;
        if (!_wcsnicmp(instance, L"BTH", 3)) return true;
        if (!_wcsnicmp(instance, L"USB\\", 4) || !_wcsnicmp(instance, L"PCI\\", 4)) return false;
        DEVINST parent;
        if (CM_Get_Parent(&parent, node, 0) != CR_SUCCESS) return false;
        node = parent;
    }
    return false;
}
}  // namespace

bool EnumHidPaths(std::vector<HidColl>& out) {
    GUID hidGuid;
    HidD_GetHidGuid(&hidGuid);
    HDEVINFO di = SetupDiGetClassDevsW(&hidGuid, nullptr, nullptr, DIGCF_PRESENT | DIGCF_DEVICEINTERFACE);
    if (di == INVALID_HANDLE_VALUE) return false;
    std::vector<HidColl> found;
    std::vector<diagnostics::Interface> inventory;
    SP_DEVICE_INTERFACE_DATA ifd{ sizeof(ifd) };
    for (DWORD i = 0; SetupDiEnumDeviceInterfaces(di, nullptr, &hidGuid, i, &ifd); i++) {
        DWORD need = 0;
        SetupDiGetDeviceInterfaceDetailW(di, &ifd, nullptr, 0, &need, nullptr);
        if (!need) continue;
        std::vector<BYTE> buf(need);
        auto det = reinterpret_cast<SP_DEVICE_INTERFACE_DETAIL_DATA_W*>(buf.data());
        det->cbSize = sizeof(SP_DEVICE_INTERFACE_DETAIL_DATA_W);
        SP_DEVINFO_DATA dd{ sizeof(dd) };
        if (!SetupDiGetDeviceInterfaceDetailW(di, &ifd, det, need, nullptr, &dd)) continue;
        HidColl c;
        c.path = det->DevicePath;
        wchar_t instance[512]{};
        SetupDiGetDeviceInstanceIdW(di, &dd, instance, ARRAYSIZE(instance), nullptr);
        std::wstring lower = instance;
        for (auto& ch : lower) ch = towlower(ch);
        c.vid = static_cast<USHORT>(diagnostics::HardwareId(lower, L"vid_"));
        c.pid = static_cast<USHORT>(diagnostics::HardwareId(lower, L"pid_"));
        if (!c.vid || !c.pid) {
            c.vid = static_cast<USHORT>(diagnostics::HardwareId(c.path, L"vid_"));
            c.pid = static_cast<USHORT>(diagnostics::HardwareId(c.path, L"pid_"));
        }
        size_t mi = lower.find(L"&mi_");
        if (mi != std::wstring::npos) c.iface = (int)wcstol(lower.c_str() + mi + 4, nullptr, 16);
        DEVPROPTYPE type = 0;
        GUID container{};
        if (SetupDiGetDevicePropertyW(di, &dd, &DEVPKEY_Device_ContainerId, &type,
                                     reinterpret_cast<PBYTE>(&container), sizeof(container), nullptr, 0) &&
            type == DEVPROP_TYPE_GUID && container != GUID{}) {
            wchar_t id[40]{};
            if (StringFromGUID2(container, id, ARRAYSIZE(id)) &&
                _wcsicmp(id, L"{00000000-0000-0000-FFFF-FFFFFFFFFFFF}"))
                c.container = id;
        }
        wchar_t name[256]{};
        if (SetupDiGetDevicePropertyW(di, &dd, &DEVPKEY_Device_FriendlyName, &type,
                                     reinterpret_cast<PBYTE>(name), sizeof(name), nullptr, 0) &&
            type == DEVPROP_TYPE_STRING) c.pnpName = name;
        if (c.pnpName.empty() &&
            SetupDiGetDevicePropertyW(di, &dd, &DEVPKEY_Device_DeviceDesc, &type,
                                      reinterpret_cast<PBYTE>(name), sizeof(name), nullptr, 0) &&
            type == DEVPROP_TYPE_STRING) c.pnpName = name;
        c.bluetooth = IsBluetoothNode(dd.DevInst);
        inventory.push_back({c.path, c.vid, c.pid, c.iface, 0, 0, c.pnpName});
        found.push_back(std::move(c));
    }
    const DWORD error = GetLastError();
    SetupDiDestroyDeviceInfoList(di);
    if (error != ERROR_NO_MORE_ITEMS) return false;
    diagnostics::Inventory(inventory);
    out = std::move(found);
    return true;
}

bool ProbeHid(HidColl& c) {
    HANDLE h = CreateFileW(c.path.c_str(), 0, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        diagnostics::Describe({c.path, c.vid, c.pid, c.iface, 0, 0, c.pnpName, GetLastError()});
        return false;
    }
    HIDD_ATTRIBUTES a{ sizeof(a) };
    if (HidD_GetAttributes(h, &a)) { c.vid = a.VendorID; c.pid = a.ProductID; }
    PHIDP_PREPARSED_DATA pp;
    if (HidD_GetPreparsedData(h, &pp)) { HidP_GetCaps(pp, &c.caps); HidD_FreePreparsedData(pp); }
    CloseHandle(h);
    diagnostics::Describe({c.path, c.vid, c.pid, c.iface, c.page(), c.usage(), c.pnpName});
    return true;
}

std::vector<HidColl> EnumHid() {
    std::vector<HidColl> out;
    if (!EnumHidPaths(out)) return out;
    out.erase(std::remove_if(out.begin(), out.end(), [](HidColl& c) { return !ProbeHid(c); }), out.end());
    return out;
}

// ---- HidDev -----------------------------------------------------------------------------------

bool HidDev::Open(const HidColl& c) {
    Close();
    c_ = c;
    h_ = CreateFileW(c.path.c_str(), GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
                     FILE_FLAG_OVERLAPPED, nullptr);
    overlapped_ = true;
    diagnostics::Opened(c.path, ok() ? ERROR_SUCCESS : GetLastError());
    return ok();
}

bool HidDev::OpenReadOnly(const HidColl& c) {
    Close();
    c_ = c;
    h_ = CreateFileW(c.path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, FILE_FLAG_OVERLAPPED, nullptr);
    overlapped_ = true;
    diagnostics::Opened(c.path, ok() ? ERROR_SUCCESS : GetLastError());
    return ok();
}

bool HidDev::OpenFeatureOnly(const HidColl& c) {
    Close();
    c_ = c;
    h_ = CreateFileW(c.path.c_str(), 0, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
    overlapped_ = false;
    diagnostics::Opened(c.path, ok() ? ERROR_SUCCESS : GetLastError());
    return ok();
}

void HidDev::Close() {
    if (h_ != INVALID_HANDLE_VALUE) CloseHandle(h_);
    h_ = INVALID_HANDLE_VALUE;
}

bool HidDev::Write(const std::vector<BYTE>& data, int timeoutMs) {
    diagnostics::UsingPath(c_.path);
    if (!ok() || !overlapped_ || !c_.outLen() || data.empty()) return false;
    std::vector<BYTE> buf(c_.outLen(), 0);
    memcpy(buf.data(), data.data(), std::min(buf.size(), data.size()));
    OVERLAPPED ov{};
    ov.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    DWORD n = 0;
    bool done = false;
    if (WriteFile(h_, buf.data(), (DWORD)buf.size(), nullptr, &ov) || GetLastError() == ERROR_IO_PENDING) {
        if (WaitForSingleObject(ov.hEvent, (DWORD)timeoutMs) == WAIT_OBJECT_0) {
            done = GetOverlappedResult(h_, &ov, &n, FALSE) != FALSE;
        } else {
            CancelIo(h_);
            done = GetOverlappedResult(h_, &ov, &n, TRUE) != FALSE;
        }
    }
    CloseHandle(ov.hEvent);
    return done;
}

int HidDev::Read(std::vector<BYTE>& buf, int timeoutMs) {
    diagnostics::UsingPath(c_.path);
    if (!ok() || !overlapped_ || !c_.inLen()) return -1;
    std::vector<BYTE> tmp(c_.inLen(), 0);
    OVERLAPPED ov{};
    ov.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    DWORD got = 0;
    bool done = false;
    if (ReadFile(h_, tmp.data(), (DWORD)tmp.size(), nullptr, &ov) || GetLastError() == ERROR_IO_PENDING) {
        DWORD wait = timeoutMs > 0 ? WaitForSingleObject(ov.hEvent, (DWORD)timeoutMs) : WAIT_TIMEOUT;
        if (wait == WAIT_OBJECT_0) {
            done = GetOverlappedResult(h_, &ov, &got, FALSE) != FALSE;
        } else {
            CancelIo(h_);
            done = GetOverlappedResult(h_, &ov, &got, TRUE) != FALSE;  // it may have completed meanwhile
            if (!done && wait == WAIT_TIMEOUT && timeoutMs > 0) diagnostics::TimedOut(c_.path);
        }
    }
    CloseHandle(ov.hEvent);
    if (!done || got == 0) return -1;
    size_t off = tmp[0] == 0 ? 1 : 0;  // hidapi semantics: drop the "no report ID" byte
    buf.assign(tmp.begin() + off, tmp.begin() + got);
    return (int)buf.size();
}

int HidDev::SetOutputAndRead(const std::vector<BYTE>& data, std::vector<BYTE>& buf, int timeoutMs) {
    diagnostics::UsingPath(c_.path);
    if (!ok() || !overlapped_ || !c_.inLen() || !c_.outLen() || data.empty()) return -1;
    std::vector<BYTE> out(c_.outLen(), 0);
    memcpy(out.data(), data.data(), std::min(out.size(), data.size()));
    std::vector<BYTE> tmp(c_.inLen(), 0);
    OVERLAPPED ov{};
    ov.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    DWORD got = 0;
    bool done = false;
    if (ReadFile(h_, tmp.data(), (DWORD)tmp.size(), nullptr, &ov) || GetLastError() == ERROR_IO_PENDING) {
        bool sent = HidD_SetOutputReport(h_, out.data(), (ULONG)out.size()) != FALSE;
        DWORD sendError = sent ? ERROR_SUCCESS : GetLastError();
        DWORD wait = sent && timeoutMs > 0 ? WaitForSingleObject(ov.hEvent, (DWORD)timeoutMs) : WAIT_TIMEOUT;
        if (wait == WAIT_OBJECT_0) {
            done = GetOverlappedResult(h_, &ov, &got, FALSE) != FALSE;
        } else {
            CancelIo(h_);
            done = GetOverlappedResult(h_, &ov, &got, TRUE) != FALSE && sent;
            if (!sent) diagnostics::QueryFailed(c_.path, sendError);
            else if (!done && wait == WAIT_TIMEOUT && timeoutMs > 0) diagnostics::TimedOut(c_.path);
        }
    }
    CloseHandle(ov.hEvent);
    if (!done || got == 0) return -1;
    size_t off = tmp[0] == 0 ? 1 : 0;
    buf.assign(tmp.begin() + off, tmp.begin() + got);
    return (int)buf.size();
}

void HidDev::Flush() {
    if (ok()) HidD_FlushQueue(h_);
}

bool HidDev::SetFeature(const std::vector<BYTE>& data) {
    diagnostics::UsingPath(c_.path);
    if (!ok() || !c_.featLen()) return false;
    std::vector<BYTE> buf(c_.featLen(), 0);
    memcpy(buf.data(), data.data(), std::min(buf.size(), data.size()));
    bool done = HidD_SetFeature(h_, buf.data(), (ULONG)buf.size()) != FALSE;
    if (!done) diagnostics::QueryFailed(c_.path, GetLastError());
    return done;
}

bool HidDev::GetFeature(BYTE reportId, std::vector<BYTE>& out) {
    diagnostics::UsingPath(c_.path);
    if (!ok() || !c_.featLen()) return false;
    out.assign(c_.featLen(), 0);
    out[0] = reportId;
    bool done = HidD_GetFeature(h_, out.data(), (ULONG)out.size()) != FALSE;
    if (!done) diagnostics::QueryFailed(c_.path, GetLastError());
    return done;
}

bool HidDev::GetInputReport(BYTE reportId, std::vector<BYTE>& out) {
    diagnostics::UsingPath(c_.path);
    if (!ok() || !c_.inLen()) return false;
    out.assign(c_.inLen(), 0);
    out[0] = reportId;
    bool done = HidD_GetInputReport(h_, out.data(), (ULONG)out.size()) != FALSE;
    if (!done) diagnostics::QueryFailed(c_.path, GetLastError());
    return done;
}

bool HidDev::GetFeatureByte(BYTE reportId, BYTE& value) {
    diagnostics::UsingPath(c_.path);
    if (!ok() || !overlapped_ || !reportId || c_.featLen() < 2) return false;
    BYTE report[] = {reportId, 0xff};
    OVERLAPPED ov{};
    ov.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!ov.hEvent) return false;
    DWORD received = 0;
    BOOL done = DeviceIoControl(h_, IOCTL_HID_GET_FEATURE, report, sizeof(report),
                                report, sizeof(report), &received, &ov);
    if (!done && GetLastError() == ERROR_IO_PENDING) {
        DWORD wait = WaitForSingleObject(ov.hEvent, 200);
        if (wait != WAIT_OBJECT_0) CancelIoEx(h_, &ov);
        done = GetOverlappedResult(h_, &ov, &received, TRUE);
        if (!done && wait == WAIT_TIMEOUT) diagnostics::TimedOut(c_.path);
        else if (!done) diagnostics::QueryFailed(c_.path, GetLastError());
    }
    CloseHandle(ov.hEvent);
    if (!done || received != sizeof(report) || report[0] != reportId) return false;
    value = report[1];
    return true;
}

// ---- helpers ----------------------------------------------------------------------------------

std::wstring HidProduct(const HidColl& c) {
    HANDLE h = CreateFileW(c.path.c_str(), 0, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return L"";
    wchar_t name[128] = {};
    if (!HidD_GetProductString(h, name, sizeof(name) - sizeof(wchar_t))) name[0] = 0;
    CloseHandle(h);
    std::wstring s = name;
    while (!s.empty() && iswspace(s.back())) s.pop_back();
    return s;
}

std::wstring Hex4(USHORT v) {
    wchar_t b[8];
    swprintf(b, 8, L"%04X", v);
    return b;
}

int Clamp100(int v) { return v < 0 ? 0 : (v > 100 ? 100 : v); }

int MapTo100(int v, int lo, int hi) {
    if (hi <= lo) return Clamp100(v);
    return Clamp100((v - lo) * 100 / (hi - lo));
}

int Interpolate(int mv, const int* mvTable, const int* pctTable, int n) {
    if (mv >= mvTable[0]) return pctTable[0];
    for (int i = 1; i < n; i++) {
        if (mv >= mvTable[i]) {
            int span = mvTable[i - 1] - mvTable[i];
            return pctTable[i] + (pctTable[i - 1] - pctTable[i]) * (mv - mvTable[i]) / (span ? span : 1);
        }
    }
    return pctTable[n - 1];
}

DeviceKind GuessKind(const std::wstring& name) {
    std::wstring n = name;
    for (auto& ch : n) ch = towlower(ch);
    auto has = [&](const wchar_t* s) { return n.find(s) != std::wstring::npos; };
    if (has(L"mouse") || has(L"mice") || has(L"trackball")) return DeviceKind::Mouse;
    if (has(L"keyboard") || has(L"keys")) return DeviceKind::Keyboard;
    if (has(L"controller") || has(L"gamepad") || has(L"xbox") || has(L"dualsense") || has(L"dualshock") || has(L"joy-con"))
        return DeviceKind::Gamepad;
    if (has(L"head") || has(L"buds") || has(L"pods") || has(L"ear") || has(L"wh-") || has(L"wf-") || has(L"audio") ||
        has(L"speaker") || has(L"arctis") || has(L"cloud") || has(L"void") || has(L"virtuoso"))
        return DeviceKind::Headset;
    return DeviceKind::Other;
}

DeviceKind KindFromCollections(const std::vector<HidColl>& all, USHORT vid, USHORT pid) {
    bool mouse = false, pad = false, kbd = false;
    for (const auto& c : all) {
        if (c.vid != vid || c.pid != pid || c.page() != 0x01) continue;
        mouse |= c.usage() == 0x02;
        pad |= c.usage() == 0x04 || c.usage() == 0x05;
        kbd |= c.usage() == 0x06;
    }
    if (mouse) return DeviceKind::Mouse;
    if (pad) return DeviceKind::Gamepad;
    if (kbd) return DeviceKind::Keyboard;
    return DeviceKind::Other;
}

#endif  // _WIN32
