// Actual PollBluetooth, synthetic Windows properties; no hardware enumeration or writes.
#include <windows.h>
#include <setupapi.h>
#include <cfgmgr32.h>
#include <devpkey.h>
#include <cassert>
#include <cstring>
#include <cwchar>
#include <string>
bool connected = true, audio = true, batteryKnown = true;
bool audioUuid = false, unrelatedUuid = false;
std::wstring localizedService;
BYTE level = 73;
HDEVINFO WINAPI FixtureList(const GUID*, PCWSTR, HWND, DWORD) { return (HDEVINFO)1; }
BOOL WINAPI FixtureEnum(HDEVINFO, DWORD index, PSP_DEVINFO_DATA dd) {
    if(index > 1) return FALSE;
    dd->DevInst = index; return TRUE;
}
BOOL WINAPI FixtureInstance(HDEVINFO, PSP_DEVINFO_DATA dd, PWSTR out, DWORD n, PDWORD) {
    if(dd->DevInst && audioUuid) {
        wcscpy_s(out,n,L"bthenum\\{0000110B-0000-1000-8000-00805f9b34fb}_VID&00010001\\node"); return TRUE;
    }
    if(dd->DevInst && unrelatedUuid) {
        wcscpy_s(out,n,L"BTHENUM\\{00001124-0000-1000-8000-00805f9b34fb}\\node"); return TRUE;
    }
    wcscpy_s(out, n, dd->DevInst ? L"BTHENUM\\{service}\\node" : L"BTHENUM\\DEV_bad\\node"); return TRUE;
}
BOOL WINAPI FixtureProperty(HDEVINFO, PSP_DEVINFO_DATA dd, const DEVPROPKEY* key, DEVPROPTYPE* type,
                            PBYTE data, DWORD size, PDWORD, DWORD) {
    auto copy = [&](const void* src, DWORD bytes, DEVPROPTYPE t) -> BOOL {
        if(size < bytes) return FALSE; memcpy(data,src,bytes); *type=t; return TRUE;
    };
    if(IsEqualGUID(key->fmtid,DEVPKEY_Device_ContainerId.fmtid) && key->pid==DEVPKEY_Device_ContainerId.pid) {
        GUID id{42}; return copy(&id,sizeof(id),DEVPROP_TYPE_GUID);
    }
    if(IsEqualGUID(key->fmtid,DEVPKEY_Device_FriendlyName.fmtid) && key->pid==DEVPKEY_Device_FriendlyName.pid) {
        const wchar_t* name=dd->DevInst && audio ? L"Vault Hands-Free" : L"Vault";
        if(dd->DevInst && (audioUuid || unrelatedUuid)) name=localizedService.c_str();
        return copy(name,(DWORD)((wcslen(name)+1)*2),DEVPROP_TYPE_STRING);
    }
    if(key->fmtid.Data1==0x104EA319 && dd->DevInst && batteryKnown)
        return copy(&level,1,DEVPROP_TYPE_BYTE);
    if(key->fmtid.Data1==0x83DA6326 && key->pid==15) {
        DEVPROP_BOOLEAN b=connected?DEVPROP_TRUE:DEVPROP_FALSE;
        return copy(&b,sizeof(b),DEVPROP_TYPE_BOOLEAN);
    }
    return FALSE;
}
BOOL WINAPI FixtureDestroy(HDEVINFO) { return TRUE; }
CONFIGRET WINAPI FixtureStatus(PULONG status, PULONG problem, DEVINST, ULONG) { *status=DN_STARTED;*problem=0;return CR_SUCCESS; }
#define SetupDiGetClassDevsW FixtureList
#define SetupDiEnumDeviceInfo FixtureEnum
#define SetupDiGetDeviceInstanceIdW FixtureInstance
#define SetupDiGetDevicePropertyW FixtureProperty
#define SetupDiDestroyDeviceInfoList FixtureDestroy
#define CM_Get_DevNode_Status FixtureStatus
#include "../src/drivers/generic.cpp"
bool EnsureBleWatcher() { assert(false); return false; }
bool FastPairLookup(UINT64, FastPairBattery&) { assert(false); return false; }
int main() {
    PollContext ctx;
    PollBluetooth(ctx);
    assert(ctx.out.size()==1 && ctx.out[0].kind==DeviceKind::Headset && ctx.out[0].percent==73);
    assert(ctx.out[0].via==L"Bluetooth" && ctx.out[0].key.rfind(L"bt:",0)==0);
    connected=false; ctx={}; PollBluetooth(ctx); assert(ctx.out.empty());
    connected=true; batteryKnown=false; ctx={}; PollBluetooth(ctx); assert(ctx.out.empty());
    batteryKnown=true; level=101; ctx={}; PollBluetooth(ctx); assert(ctx.out.empty());
    level=0; ctx={}; PollBluetooth(ctx); assert(ctx.out.size()==1 && ctx.out[0].percent==0);
    level=100; ctx={}; PollBluetooth(ctx); assert(ctx.out.size()==1 && ctx.out[0].percent==100);
    audio=false; ctx={}; PollBluetooth(ctx); assert(ctx.out.size()==1 && ctx.out[0].kind==DeviceKind::Other);
    audioUuid=true; localizedService=L"Аудиоприёмник"; ctx={}; PollBluetooth(ctx);
    assert(ctx.out.size()==1 && ctx.out[0].kind==DeviceKind::Headset && ctx.out[0].percent==100);
    localizedService=L""; ctx={}; PollBluetooth(ctx);
    assert(ctx.out.size()==1 && ctx.out[0].kind==DeviceKind::Headset);
    audioUuid=false; unrelatedUuid=true; ctx={}; PollBluetooth(ctx);
    assert(ctx.out.size()==1 && ctx.out[0].kind==DeviceKind::Other);
    localizedService=L"Аудиоприёмник"; ctx={}; PollBluetooth(ctx);
    assert(ctx.out.size()==1 && ctx.out[0].kind==DeviceKind::Other);
    puts("Vault actual PollBluetooth: percent, audio identity, disconnected, unknown and bounds passed");
}
