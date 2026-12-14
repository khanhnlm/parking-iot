$ErrorActionPreference = 'Stop'
$motorBuild = Join-Path $env:TEMP 'parking-motor-flow-tests'
New-Item -ItemType Directory -Force -Path $motorBuild | Out-Null
if (-not (Get-Command cl.exe -ErrorAction SilentlyContinue)) {
    $vsWhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
    $vsPath = & $vsWhere -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
    if (-not $vsPath) { throw 'Can cai Visual Studio C++ Build Tools.' }
    & (Join-Path $vsPath 'Common7\Tools\Launch-VsDevShell.ps1') -Arch amd64 -SkipAutomaticLocation
}
$generated = Join-Path $motorBuild 'motor_flow.cpp'
& python (Join-Path $PSScriptRoot 'generate_host_motor_test.py') $generated
if ($LASTEXITCODE -ne 0) { throw 'Generate motor flow test failed.' }
& cl.exe /nologo /std:c++17 /EHsc /W3 $generated "/Fe:$motorBuild\motor_flow.exe" "/Fo:$motorBuild\motor_flow.obj"
if ($LASTEXITCODE -ne 0) { throw 'Compile motor flow test failed.' }
& "$motorBuild\motor_flow.exe"
if ($LASTEXITCODE -ne 0) { throw 'Motor flow test failed.' }
$startupGenerated = Join-Path $motorBuild 'startup_queue.cpp'
& python (Join-Path $PSScriptRoot 'generate_host_startup_test.py') $startupGenerated
if ($LASTEXITCODE -ne 0) { throw 'Generate startup queue test failed.' }
$jsonInclude = Join-Path $PSScriptRoot '..\.pio\libdeps\esp32dev\ArduinoJson\src'
& cl.exe /nologo /std:c++17 /EHsc /W3 "/I$jsonInclude" $startupGenerated "/Fe:$motorBuild\startup_queue.exe" "/Fo:$motorBuild\startup_queue.obj"
if ($LASTEXITCODE -ne 0) { throw 'Compile startup queue test failed.' }
& "$motorBuild\startup_queue.exe"
if ($LASTEXITCODE -ne 0) { throw 'Startup queue test failed.' }
