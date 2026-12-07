$ErrorActionPreference = 'Stop'
Set-Location (Split-Path $PSScriptRoot -Parent)
$flags = @('/nologo', '/std:c++17', '/EHsc', '/MT', '/utf-8', '/DNOMINMAX', '/DUNICODE', '/D_UNICODE', '/D_WIN32_WINNT=0x0A00', '/DWINVER=0x0A00', '/D_CRT_SECURE_NO_WARNINGS', '/Isrc', '/Fo:build\')
$cases = Get-Content -Raw "$PSScriptRoot/msvc-test-cases.json" | ConvertFrom-Json
foreach ($name in @('percentage_color_test', 'tray_visibility_test', 'delux_m800_protocol_test', 'monitor_layout_test')) {
    $cases += [pscustomobject]@{name=$name; sources=@("tests/$name.cpp")}
}
foreach ($name in @('device_visibility_test', 'settings_menu_test', 'monitor_host_test')) {
    $cases += [pscustomobject]@{name=$name; sources=@("tests/$name.cpp"); libs=@('user32.lib', 'gdi32.lib', 'comctl32.lib', 'shell32.lib', 'advapi32.lib')}
}
$passed = 0
foreach ($case in $cases) {
    Write-Host "Testing $($case.name)"
    $arguments = @($flags) + @("/Fe:build\$($case.name).exe") + @($case.sources)
    if ($case.libs) { $arguments += @('/link', '/SUBSYSTEM:CONSOLE') + @($case.libs) }
    if ($case.name -eq 'monitor_host_test') {
        # Windows enables layered child windows only for apps with a supportedOS manifest.
        $arguments += @('/MANIFEST:EMBED', '/MANIFESTINPUT:res\app.manifest')
    }
    & cl @arguments
    if ($LASTEXITCODE -ne 0) { throw "Compilation failed: $($case.name)" }
    & ".\build\$($case.name).exe"
    if ($LASTEXITCODE -ne 0) { throw "Test failed: $($case.name)" }
    $passed++
}
foreach ($suite in @('tests/delux_m800_integration_test.py', 'tests/bluetooth_connection_test.py')) {
    & python $suite
    if ($LASTEXITCODE -ne 0) { throw "Integration suite failed: $suite" }
    $passed++
}
& .\tests\headsetcontrol-refresh-msvc.cmd
if ($LASTEXITCODE -ne 0) { throw 'HeadsetControl refresh test failed' }
$passed++
Write-Host "$passed test executables/suites passed"
