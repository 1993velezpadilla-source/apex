#requires -Version 5.1
[CmdletBinding()]
param(
    [string]$PortableRoot = "C:\APEX_WORK\rea-portable\root\kindria-rea-portable",
    [string]$Probes = "C:\APEX_WORK\rea-tools-evidence\probes-native-48000",
    [string]$ParameterPlan = "C:\APEX_WORK\rea-tools-evidence\silver-plan-peak25-gain50.json",
    [string]$SilverPlugin = "C:\Program Files\Common Files\VST3\uaudio_teletronix_la-2a_silver.vst3",
    [string]$Output = "C:\APEX_WORK\rea-tools-evidence\native-silver-rerun",
    [string]$ClassName = "UADx LA-2A Silver Compressor",
    [int]$BlockSize = 512,
    [int]$TimeoutSeconds = 240
)

$ErrorActionPreference = "Stop"
$Audio = Join-Path $PortableRoot "extensions\audio"
$Python = Join-Path $PortableRoot "runtime\python312\python.exe"
$HostExe = Join-Path $Audio "native-host\rea-native-host.exe"
$Suite = Join-Path $Audio "audio-native-suite.py"

foreach ($p in @($Python, $HostExe, $Suite, $Probes, $ParameterPlan, $SilverPlugin)) {
    if (-not (Test-Path -LiteralPath $p)) { throw "Required path missing: $p" }
}
New-Item -ItemType Directory -Path $Output -Force | Out-Null
$args = @(
    $Suite,
    "--host", $HostExe,
    "--plugin", $SilverPlugin,
    "--class-name", $ClassName,
    "--probes", $Probes,
    "--directory", $Output,
    "--block-size", $BlockSize,
    "--timeout", $TimeoutSeconds,
    "--parameter-plan", $ParameterPlan
)
& $Python @args 2>&1 | Tee-Object -FilePath (Join-Path $Output "native-suite.log") | Out-Host
if ($LASTEXITCODE -ne 0) { throw "Native campaign failed with exit code $LASTEXITCODE" }
Write-Host "Native campaign complete: $Output"
