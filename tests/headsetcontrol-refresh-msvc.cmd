@echo off
setlocal
cd /d "%~dp0.."
if not exist build\hsc-test mkdir build\hsc-test
cl /nologo /std:c++17 /MT /EHsc /utf-8 /DNOMINMAX /Fo:build\hsc-test\ /Fe:build\hsc-test\headsetcontrol.exe tests\headsetcontrol_refresh_test.cpp src\drivers\headsetcontrol.cpp || exit /b 1
build\hsc-test\headsetcontrol.exe
exit /b %errorlevel%
