[CmdletBinding()]
param(
    [switch]$Core,
    [switch]$Release,
    [switch]$Run
)

$ErrorActionPreference = 'Stop'
$rustDir = $PSScriptRoot
$root = Split-Path $rustDir -Parent

$vcvars = @(
    'C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat',
    'C:\Program Files\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat',
    'C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat'
) | Where-Object { Test-Path $_ } | Select-Object -First 1
if (-not $vcvars) {
    throw 'vcvars64.bat not found. Install Visual Studio 2022 Build Tools with the C++ workload.'
}

$cmake = @(
    'C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin',
    'C:\Program Files\Microsoft Visual Studio\2022\BuildTools\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin',
    'C:\Program Files\Microsoft Visual Studio\2022\Community\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin'
) | Where-Object { Test-Path $_ } | Select-Object -First 1

$jom = @('C:\BuildTools\bin\jom.exe', (Join-Path $root 'Tools\jom.exe')) |
    Where-Object { Test-Path $_ } | Select-Object -First 1
if (-not $jom) {
    $found = Get-Command jom.exe -ErrorAction SilentlyContinue
    if ($found) { $jom = $found.Source }
}
if ($Core -and -not $jom) {
    throw 'jom.exe not found. Put it in C:\BuildTools\bin or add it to PATH.'
}

$perl = @('C:\BuildTools\bin\perl.exe') | Where-Object { Test-Path $_ } | Select-Object -First 1
if (-not $perl) {
    $found = Get-Command perl.exe -ErrorAction SilentlyContinue
    if ($found) { $perl = $found.Source }
}
if ($Core -and -not $perl) {
    throw 'perl.exe not found. Put it in C:\BuildTools\bin or add it to PATH.'
}

# Import the MSVC environment into this process once, then run the tools
# directly. This avoids cmd.exe quoting problems with paths that contain
# spaces (and keeps the script usable from any shell).
$envArg = '"' + $vcvars + '" >nul && set'
foreach ($line in (cmd /c $envArg)) {
    $eq = $line.IndexOf('=')
    if ($eq -gt 0) {
        $name = $line.Substring(0, $eq)
        $value = $line.Substring($eq + 1)
        [Environment]::SetEnvironmentVariable($name, $value, 'Process')
    }
}
if ($cmake) {
    $env:PATH = $cmake + ';' + $env:PATH
}

$profileName = if ($Release) { 'release' } else { 'debug' }
$started = Get-Date

Write-Host "==> build ($profileName)$(if ($Core) { ', C++ core' } else { '' })" -ForegroundColor Cyan

if ($Core) {
    $coreDir = Join-Path $root 'Core'
    $objDir = Join-Path $root 'obj'
    $makeFile = Join-Path $objDir 'umodel_core-vc-win64.mak'
    New-Item -ItemType Directory -Force -Path $objDir | Out-Null

    Push-Location $coreDir
    try {
        & $perl (Join-Path $root 'Tools\genmake') umodel_core.project TARGET=vc-win64 VC_VER=2022 |
            Set-Content -Path $makeFile -Encoding ascii
        if ($LASTEXITCODE -ne 0) { throw "genmake failed with exit code $LASTEXITCODE" }
        & $jom -nologo -f '..\obj\umodel_core-vc-win64.mak'
        if ($LASTEXITCODE -ne 0) { throw "jom failed with exit code $LASTEXITCODE" }
    }
    finally {
        Pop-Location
    }
}

$cargoArgs = @('build', '-p', 'umodel-gpui')
if ($Release) { $cargoArgs += '--release' }
Push-Location $rustDir
try {
    & cargo @cargoArgs
    if ($LASTEXITCODE -ne 0) { throw "cargo build failed with exit code $LASTEXITCODE" }
}
finally {
    Pop-Location
}

$targetDir = Join-Path $rustDir ('target\' + $profileName)
$oodle = Join-Path $root 'oo2core_9_win64.dll'
if (Test-Path $oodle) {
    Copy-Item $oodle (Join-Path $targetDir 'oo2core_9_win64.dll') -Force
}

$elapsed = [int]((Get-Date) - $started).TotalSeconds
Write-Host ("==> done in " + $elapsed + "s") -ForegroundColor Green

if ($Run) {
    $exe = Join-Path $targetDir 'umodel-gpui.exe'
    Write-Host "==> run $exe" -ForegroundColor Cyan
    Start-Process -FilePath $exe -WorkingDirectory $root
}
