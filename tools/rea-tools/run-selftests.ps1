#requires -Version 5.1
[CmdletBinding()]
param(
    [string]$PortableRoot = "C:\APEX_WORK\rea-portable\root\kindria-rea-portable",
    [string]$SilverPlugin = "C:\Program Files\Common Files\VST3\uaudio_teletronix_la-2a_silver.vst3",
    [string]$EvidenceDir = "",
    [switch]$SkipReal
)

$ErrorActionPreference = "Stop"
$RepoRoot = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$Audio = Join-Path $PortableRoot "extensions\audio"
$Python = Join-Path $PortableRoot "runtime\python312\python.exe"
$Launcher = Join-Path $PortableRoot "bin\rea.exe"
if (-not $EvidenceDir) {
    $stamp = Get-Date -Format "yyyyMMdd-HHmmss"
    $EvidenceDir = Join-Path $RepoRoot "research\rea-tools\reruns\$stamp"
}
New-Item -ItemType Directory -Path $EvidenceDir -Force | Out-Null

if (-not (Test-Path -LiteralPath $Python)) { throw "Embedded Python missing: $Python" }
if (-not (Test-Path -LiteralPath $Launcher)) { throw "Launcher missing: $Launcher" }

$tests = @(
    "selftest-v01.py",
    "selftest-v02.py",
    "selftest-native-suite.py",
    "selftest-parameter-contract.py",
    "selftest-render.py",
    "selftest-probes.py",
    "selftest-response.py",
    "selftest-suite.py",
    "selftest-dynamics.py"
)
if (-not $SkipReal) {
    if (-not (Test-Path -LiteralPath $SilverPlugin)) { throw "Silver plugin missing: $SilverPlugin (use -SkipReal for synthetic-only)" }
    $tests += "selftest-host-check.py"
    $tests += "selftest-campaign.py"
}

$summary = @()
foreach ($test in $tests) {
    $script = Join-Path $Audio $test
    $log = Join-Path $EvidenceDir ($test + ".log")
    Write-Host "=== $test ==="
    if ($test -in @("selftest-native-suite.py", "selftest-parameter-contract.py")) {
        & $Python $script 2>&1 | Tee-Object -FilePath $log | Out-Host
    } else {
        & $Python $script $Launcher $SilverPlugin 2>&1 | Tee-Object -FilePath $log | Out-Host
    }
    $code = $LASTEXITCODE
    $summary += [pscustomobject]@{ test = $test; exit_code = $code; log = $log }
    if ($code -ne 0) { Write-Warning "$test failed with exit code $code" }
}
$summary | ConvertTo-Json -Depth 3 | Set-Content -LiteralPath (Join-Path $EvidenceDir "run-summary.json") -Encoding UTF8
$bad = @($summary | Where-Object exit_code -ne 0)
if ($bad.Count -gt 0) { throw "$($bad.Count) selftest(s) failed; see $EvidenceDir" }
Write-Host "All selftests passed. Evidence: $EvidenceDir"
