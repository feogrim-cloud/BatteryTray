"""Verify release bytes through an isolated /PORTABLE=1 installation; never launch BatteryTray."""
from pathlib import Path
import argparse
import ctypes
from ctypes import wintypes
import hashlib
import json
import os
import subprocess
import sys
import tempfile
import winreg
import zipfile

REPO=Path(__file__).resolve().parents[1]
APP_GUID="{DA50178E-AF93-4C29-90AD-E12EF85CF2C0}"

def sha(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()

def registry_tree(path):
    try:
        with winreg.OpenKey(winreg.HKEY_CURRENT_USER,path,0,winreg.KEY_READ|winreg.KEY_WOW64_64KEY) as key:
            values={}
            i=0
            while True:
                try:
                    name,value,kind=winreg.EnumValue(key,i)
                    values[name] = [kind, value.hex() if isinstance(value,bytes) else value]
                    i+=1
                except OSError:break
            children={}
            i=0
            while True:
                try:
                    name=winreg.EnumKey(key,i)
                    children[name]=registry_tree(path+"\\"+name)
                    i+=1
                except OSError:break
            return {"values":values,"children":children}
    except FileNotFoundError:
        return None

def process_ids():
    # Read only the widget's PIDs, using the native process snapshot API.
    api=ctypes.WinDLL("kernel32",use_last_error=True)
    class Entry(ctypes.Structure):
        _fields_=[("dwSize",wintypes.DWORD),("cntUsage",wintypes.DWORD),
                  ("pid",wintypes.DWORD),("heap",ctypes.c_size_t),("module",wintypes.DWORD),
                  ("threads",wintypes.DWORD),("parent",wintypes.DWORD),("priority",wintypes.LONG),
                  ("flags",wintypes.DWORD),("exe",wintypes.WCHAR*260)]
    api.CreateToolhelp32Snapshot.argtypes=[wintypes.DWORD,wintypes.DWORD]
    api.CreateToolhelp32Snapshot.restype=wintypes.HANDLE
    api.Process32FirstW.argtypes=[wintypes.HANDLE,ctypes.POINTER(Entry)]
    api.Process32NextW.argtypes=[wintypes.HANDLE,ctypes.POINTER(Entry)]
    api.CloseHandle.argtypes=[wintypes.HANDLE]
    handle=api.CreateToolhelp32Snapshot(2,0)
    if handle==ctypes.c_void_p(-1).value:raise ctypes.WinError(ctypes.get_last_error())
    entry=Entry();entry.dwSize=ctypes.sizeof(entry)
    pids=[]
    try:
        success=api.Process32FirstW(handle,ctypes.byref(entry))
        while success:
            if entry.exe.lower()=="batterytray.exe":pids.append(entry.pid)
            success=api.Process32NextW(handle,ctypes.byref(entry))
    finally:api.CloseHandle(handle)
    return sorted(pids)

def environment_snapshot():
    run=r"Software\Microsoft\Windows\CurrentVersion\Run"
    try:
        with winreg.OpenKey(winreg.HKEY_CURRENT_USER,run) as key:
            value,kind=winreg.QueryValueEx(key,"BatteryTray")
            startup=[kind,value]
    except FileNotFoundError:startup=None
    shortcut=Path(os.environ["APPDATA"])/"Microsoft/Windows/Start Menu/Programs/BatteryTray.lnk"
    return {"settings":registry_tree(r"Software\BatteryTray"),"autostart":startup,
            "uninstall":registry_tree(r"Software\Microsoft\Windows\CurrentVersion\Uninstall"+"\\"+APP_GUID+"_is1"),
            "uninstall32":registry_tree(r"Software\WOW6432Node\Microsoft\Windows\CurrentVersion\Uninstall"+"\\"+APP_GUID+"_is1"),
            "shortcut_sha256":sha(shortcut) if shortcut.is_file() else None,"widget_pids":process_ids()}

def main():
    parser=argparse.ArgumentParser(description=__doc__)
    workspace=(REPO.parent/"release-verification").resolve()
    parser.add_argument("--root",type=Path,default=workspace)
    args=parser.parse_args()
    root=args.root.resolve()
    if not root.is_relative_to(workspace):parser.error("verification root must be inside the release-verification directory next to the repository")
    root.mkdir(parents=True,exist_ok=True)
    setup=REPO.parent/"BatteryTray-1.1.4-x64-Setup.exe"
    archive=REPO.parent/"BatteryTray-Windows-x64-1.1.4.zip"
    report={"passed":False,"setup":str(setup),"zip":str(archive)}
    try:
        if not setup.is_file() or not archive.is_file():raise FileNotFoundError("Release ZIP or Setup EXE is absent")
        report.update(setup_sha256=sha(setup),zip_sha256=sha(archive))
        with zipfile.ZipFile(archive) as z:
            if z.testzip():raise ValueError("Reference release ZIP failed CRC")
            names=z.namelist()
            if len(names)!=8 or any(Path(n).name!=n for n in names):raise ValueError("Unexpected reference ZIP layout")
            expected={name:z.read(name) for name in names}
        install=Path(tempfile.mkdtemp(prefix="portable-",dir=root))
        report["install_dir"]=str(install)
        before=environment_snapshot()
        result=subprocess.run([str(setup),"/VERYSILENT","/SUPPRESSMSGBOXES","/NORESTART","/SP-",
                               "/PORTABLE=1","/DIR="+str(install),"/LOG="+str(install/"setup.log")],
                              timeout=180,creationflags=subprocess.CREATE_NO_WINDOW)
        after=environment_snapshot()
        report.update(installer_exit=result.returncode,environment_before=before,environment_after=after,
                      environment_unchanged=before==after)
        if result.returncode!=0:raise ValueError("Portable installer exited "+str(result.returncode))
        checks=[]
        for name,data in sorted(expected.items()):
            installed=install/name
            checks.append({"name":name,"expected_sha256":hashlib.sha256(data).hexdigest(),
                           "actual_sha256":sha(installed) if installed.is_file() else None,
                           "exact_bytes_match":installed.is_file() and installed.read_bytes()==data})
        report["checks"]=checks
        report["uninstaller_absent"]=not any(install.glob("unins*"))
        report["passed"]=all(c["exact_bytes_match"] for c in checks) and before==after and report["uninstaller_absent"]
        if not report["passed"]:raise ValueError("Payload or isolation acceptance failed")
    except (OSError,ValueError,zipfile.BadZipFile,subprocess.TimeoutExpired) as error:
        report["error"]=str(error)
    (root/"verification.json").write_text(json.dumps(report,ensure_ascii=False,indent=2),encoding="utf-8")
    print(json.dumps(report,ensure_ascii=False,indent=2))
    return 0 if report["passed"] else 1

if __name__=="__main__":sys.exit(main())
