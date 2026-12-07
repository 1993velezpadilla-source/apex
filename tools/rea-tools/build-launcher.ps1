#requires -Version 5.1
[CmdletBinding()]
param(
    [string]$Destination = ""
)

$ErrorActionPreference = "Stop"
$RepoRoot = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$Source = Join-Path $PSScriptRoot "rea-launcher.c"
if (-not $Destination) {
    $Destination = Join-Path $RepoRoot "tools\rea-tools\out\rea.exe"
}
New-Item -ItemType Directory -Path (Split-Path -Parent $Destination) -Force | Out-Null

$vswhere = Join-Path ${env:ProgramFiles(x86)} "Microsoft Visual Studio\Installer\vswhere.exe"
if (-not (Test-Path -LiteralPath $vswhere)) { throw "vswhere.exe not found: $vswhere" }
$vsPath = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if (-not $vsPath) { throw "No Visual Studio installation with MSVC tools found" }
$vcvars = Join-Path $vsPath "VC\Auxiliary\Build\vcvars64.bat"
if (-not (Test-Path -LiteralPath $vcvars)) { throw "vcvars64.bat not found: $vcvars" }

$tmp = Join-Path $env:TEMP ("rea-launcher-" + [Guid]::NewGuid().ToString("N"))
New-Item -ItemType Directory -Path $tmp | Out-Null
try {
    $obj = Join-Path $tmp "rea-launcher.obj"
    $exe = Join-Path $tmp "rea.exe"
    $log = Join-Path $tmp "build.log"
    $cmd = 'call "' + $vcvars + '" >nul && cl /nologo /O2 /W4 /Fo:"' + $obj + '" /Fe:"' + $exe + '" "' + $Source + '" /link shell32.lib > "' + $log + '" 2>&1'
    & cmd.exe /c $cmd
    if ($LASTEXITCODE -ne 0) {
        Get-Content -LiteralPath $log | Out-Host
        throw "cl.exe failed with exit code $LASTEXITCODE"
    }
    Copy-Item -LiteralPath $exe -Destination $Destination -Force
    Write-Host ("Built {0} sha256={1}" -f $Destination, (Get-FileHash -LiteralPath $Destination -Algorithm SHA256).Hash.ToLowerInvariant())
} finally {
    Remove-Item -LiteralPath $tmp -Recurse -Force -ErrorAction SilentlyContinue
}
