$ErrorActionPreference = 'Stop'
# All binaries stay outside the Arduino sketch and repository.
$gateBuild = Join-Path $env:TEMP 'parking-gate-flow-tests'
New-Item -ItemType Directory -Force -Path $gateBuild | Out-Null
if (-not (Get-Command cl.exe -ErrorAction SilentlyContinue)) {
    $vsWhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
    if (-not (Test-Path -LiteralPath $vsWhere)) { throw 'Can cai Visual Studio C++ Build Tools.' }
    $vsPath = & $vsWhere -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
    if (-not $vsPath) { throw 'Khong tim thay Visual Studio C++ Build Tools.' }
    & (Join-Path $vsPath 'Common7\Tools\Launch-VsDevShell.ps1') -Arch amd64 -SkipAutomaticLocation
}

function Invoke-GateTest([string]$source, [string]$name) {
    $binary = Join-Path $gateBuild "$name.exe"
    & cl.exe /nologo /std:c++17 /EHsc /W3 $source "/Fe:$binary" "/Fo:$gateBuild\$name.obj"
    if ($LASTEXITCODE -ne 0) { throw "Compile failed: $name" }
    & $binary
    if ($LASTEXITCODE -ne 0) { throw "Test failed: $name" }
}

Invoke-GateTest (Join-Path $PSScriptRoot 'gate_flow_test.cpp') 'gate_flow'
Invoke-GateTest (Join-Path $PSScriptRoot 'polling_test.cpp') 'gate_polling'
foreach ($kind in @('flow','lcd','cache','ai_upload','servo','camera')) {
    $generated = Join-Path $gateBuild "firmware_$kind.cpp"
    & python (Join-Path $PSScriptRoot "generate_host_${kind}_test.py") $generated
    if ($LASTEXITCODE -ne 0) { throw "Generate failed: $kind" }
    Invoke-GateTest $generated "firmware_$kind"
}
