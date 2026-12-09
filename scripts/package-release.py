"""Package the confirmed BatteryTray 1.1.4 binary and its current corresponding source."""
from pathlib import Path
import argparse
import ctypes
from ctypes import wintypes
import hashlib
import json
import shutil
import struct
import sys
import zipfile

VERSION = "1.1.4"
REPO = Path(__file__).resolve().parents[1]
SOURCE_NAME = "BatteryTray-" + VERSION + "-source.zip"
HELPER_SHA256 = "e371da043710ddb8fc70af77f2ccad1cd03f8c6f49ba423e08764ad7a94a3c40"
SOURCE_SHA256 = "918dcacf8aef347744b36b2d259d76880fa64b3869f0f8ef26b6576b873d28a7"
PAYLOAD = ["BatteryTray.exe", "headsetcontrol.exe", "README-RU.txt", "LICENSE.txt",
           "THIRD_PARTY_NOTICES.txt", SOURCE_NAME, "headsetcontrol-4.3.0.tar.gz", "SHA256SUMS.txt"]

def sha(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()

def file_version(path):
    api = ctypes.WinDLL("version", use_last_error=True)
    api.GetFileVersionInfoSizeW.argtypes = [wintypes.LPCWSTR, ctypes.POINTER(wintypes.DWORD)]
    api.GetFileVersionInfoW.argtypes = [wintypes.LPCWSTR, wintypes.DWORD, wintypes.DWORD, wintypes.LPVOID]
    api.VerQueryValueW.argtypes = [wintypes.LPCVOID, wintypes.LPCWSTR, ctypes.POINTER(ctypes.c_void_p), ctypes.POINTER(wintypes.UINT)]
    unused = wintypes.DWORD()
    size = api.GetFileVersionInfoSizeW(str(path), ctypes.byref(unused))
    if not size:
        raise ValueError("Missing executable version resource")
    data = ctypes.create_string_buffer(size)
    if not api.GetFileVersionInfoW(str(path), 0, size, data):
        raise ctypes.WinError(ctypes.get_last_error())
    pointer = ctypes.c_void_p()
    length = wintypes.UINT()
    if not api.VerQueryValueW(data, "\\", ctypes.byref(pointer), ctypes.byref(length)):
        raise ValueError("Missing fixed version resource")
    words = ctypes.cast(pointer, ctypes.POINTER(wintypes.DWORD))
    if words[0] != 0xFEEF04BD:
        raise ValueError("Invalid fixed version resource")
    return (words[2] >> 16, words[2] & 0xffff, words[3] >> 16, words[3] & 0xffff)

def source_files():
    excluded = {"build", ".git", ".vs", "__pycache__", ".pytest_cache"}
    generated = {".exe", ".obj", ".pdb", ".ilk", ".pch", ".idb", ".pyc", ".ipch"}
    return sorted(p for p in REPO.rglob("*") if p.is_file()
                  and not excluded.intersection(p.relative_to(REPO).parts)
                  and p.suffix.lower() not in generated)

def checked_zip(path):
    with zipfile.ZipFile(path) as archive:
        bad = archive.testzip()
        if bad:
            raise ValueError("ZIP CRC failed: " + bad)

def package(stage, output):
    binary = REPO / "BatteryTray.exe"
    if not binary.is_file():
        raise FileNotFoundError("Final BatteryTray.exe has not been built")
    if file_version(binary) != (1, 1, 4, 0):
        raise ValueError("Final executable must have version 1.1.4.0")
    data = binary.read_bytes()
    pe = struct.unpack_from("<I", data, 0x3c)[0]
    if data[pe:pe+4] != b"PE\0\0" or struct.unpack_from("<H", data, pe+4)[0] != 0x8664:
        raise ValueError("Final executable must be Windows x64 PE")
    if sha(stage / "headsetcontrol.exe") != HELPER_SHA256:
        raise ValueError("Unexpected HeadsetControl official binary")
    if sha(stage / "headsetcontrol-4.3.0.tar.gz") != SOURCE_SHA256:
        raise ValueError("Unexpected HeadsetControl corresponding source archive")
    for name in ["README-RU.txt", "LICENSE.txt", "THIRD_PARTY_NOTICES.txt"]:
        if not (stage/name).is_file():
            raise FileNotFoundError("Missing staged document " + name)
    files = source_files()
    required = ["build-msvc.cmd", "BUILD-MSVC.txt", "scripts/test-msvc.ps1",
                "scripts/msvc-test-cases.json", "installer/BatteryTray.iss", "res/app.manifest"]
    relative = {p.relative_to(REPO).as_posix() for p in files}
    if not set(required).issubset(relative):
        raise ValueError("Source tree is missing required build/installer dependencies")
    shutil.copy2(binary, stage/"BatteryTray.exe")
    sourcezip = stage/SOURCE_NAME
    prefix = "BatteryTray-" + VERSION + "/"
    with zipfile.ZipFile(sourcezip, "w", zipfile.ZIP_DEFLATED, compresslevel=9) as archive:
        for path in files:
            archive.write(path, prefix + path.relative_to(REPO).as_posix())
    checked_zip(sourcezip)
    with zipfile.ZipFile(sourcezip) as archive:
        for path in files:
            if archive.read(prefix + path.relative_to(REPO).as_posix()) != path.read_bytes():
                raise ValueError("Source changed during packaging: " + str(path))
    hashes = {name:sha(stage/name) for name in PAYLOAD if name != "SHA256SUMS.txt"}
    (stage/"SHA256SUMS.txt").write_text("".join(hashes[name]+"  "+name+"\n" for name in sorted(hashes)), encoding="ascii")
    with zipfile.ZipFile(output, "w", zipfile.ZIP_DEFLATED, compresslevel=9) as archive:
        for name in PAYLOAD:
            archive.write(stage/name, name)
    checked_zip(output)
    with zipfile.ZipFile(output) as archive:
        if sorted(archive.namelist()) != sorted(PAYLOAD):
            raise ValueError("Unexpected release ZIP contents")
        for name in PAYLOAD:
            if archive.read(name) != (stage/name).read_bytes():
                raise ValueError("Release ZIP byte mismatch: " + name)
    return {"version":"1.1.4.0", "zip":str(output), "zip_sha256":sha(output),
            "zip_bytes":output.stat().st_size, "source_files":len(files), "crc_ok":True,
            "source_matches_current_tree":True, "all_payload_bytes_match":True, "hashes":hashes}

def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--confirm-final-exe", action="store_true", help="Only after the release coordinator confirms the final executable")
    parser.add_argument("--stage", type=Path, default=REPO.parent/("BatteryTray-"+VERSION+"-release"))
    parser.add_argument("--report", type=Path, default=REPO.parent/"release-preparation/package-verification.json")
    args = parser.parse_args()
    if not args.confirm_final_exe:
        parser.error("Wait for final executable confirmation, then pass --confirm-final-exe")
    try:
        result = package(args.stage.resolve(), REPO.parent/("BatteryTray-Windows-x64-"+VERSION+".zip"))
        args.report.parent.mkdir(parents=True, exist_ok=True)
        args.report.write_text(json.dumps(result, indent=2), encoding="utf-8")
        print(json.dumps(result, indent=2))
        return 0
    except (OSError, ValueError, zipfile.BadZipFile) as error:
        print("RED: " + str(error), file=sys.stderr)
        return 1

if __name__ == "__main__":
    sys.exit(main())
