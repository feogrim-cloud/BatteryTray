@echo off
setlocal
cd /d "%~dp0.."
if not defined VCToolsInstallDir (
    echo Run tests\monitor_tests.cmd from an x64 Visual Studio developer command prompt.
    exit /b 1
)
set "FLAGS=/nologo /std:c++17 /EHsc /MT /utf-8 /DNOMINMAX /DUNICODE /D_UNICODE /D_WIN32_WINNT=0x0A00 /D_CRT_SECURE_NO_WARNINGS /W4"
cl %FLAGS% /Fo:tests\monitor_layout_test.obj /Fe:tests\monitor_layout_test.exe tests\monitor_layout_test.cpp || exit /b 1
tests\monitor_layout_test.exe || exit /b 1
rem A Windows 8+ supportedOS manifest is required for actual layered child windows.
cl %FLAGS% /Fo:tests\monitor_host_test.obj /Fe:tests\monitor_host_test.exe tests\monitor_host_test.cpp ^
 /link /MANIFEST:EMBED /MANIFESTINPUT:res\app.manifest user32.lib gdi32.lib comctl32.lib || exit /b 1
tests\monitor_host_test.exe || exit /b 1
cl %FLAGS% /c /Fo:tests\monitor_widget.obj src\widget.cpp || exit /b 1
echo Monitor selection and real hidden-host widget tests passed.
exit /b 0
