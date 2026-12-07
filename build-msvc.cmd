@echo off
setlocal EnableDelayedExpansion
cd /d "%~dp0"

if not defined VCToolsInstallDir (
    set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
    if not exist "!VSWHERE!" (
        echo Visual Studio Build Tools with the Desktop development with C++ workload is required.
        exit /b 1
    )
    for /f "usebackq delims=" %%V in (`"!VSWHERE!" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VSROOT=%%V"
    if not defined VSROOT (
        echo Visual Studio C++ build tools were not found.
        exit /b 1
    )
    call "!VSROOT!\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1
)
if /i not "%VSCMD_ARG_TGT_ARCH%"=="x64" (
    echo Run this script from a regular command prompt or an x64 developer command prompt.
    exit /b 1
)
if not exist build mkdir build
set "FLAGS=/nologo /std:c++17 /EHsc /MT /utf-8 /DNOMINMAX /DUNICODE /D_UNICODE /D_WIN32_WINNT=0x0A00 /DWINVER=0x0A00 /D_CRT_SECURE_NO_WARNINGS /Fo:build\"
if /i "%~1"=="test" goto tests
rc /nologo /I res /fo build\app_res.res res\app.rc || exit /b 1
set "SOURCES=src\main.cpp src\widget.cpp src\devices.cpp src\hid.cpp src\report.cpp src\i18n.cpp"
for %%F in (src\drivers\*.cpp) do set SOURCES=!SOURCES! %%F
cl %FLAGS% /MP4 /O1 /Fe:BatteryTray.exe !SOURCES! build\app_res.res ^
    /link /SUBSYSTEM:WINDOWS /MANIFEST:NO /OPT:REF /OPT:ICF ^
    hid.lib setupapi.lib cfgmgr32.lib ole32.lib comctl32.lib gdi32.lib runtimeobject.lib ^
    user32.lib shell32.lib advapi32.lib oleaut32.lib ws2_32.lib winhttp.lib bcrypt.lib version.lib bluetoothapis.lib || exit /b 1
echo Built BatteryTray.exe
exit /b 0

:tests
powershell -NoProfile -ExecutionPolicy Bypass -File scripts\test-msvc.ps1
exit /b %ERRORLEVEL%

