#requires -Version 5.1
[CmdletBinding()]
param(
    [string]$PortableRoot = "C:\APEX_WORK\rea-portable\root\kindria-rea-portable",
    [string]$V09Source = "C:\APEX_WORK\rea-audio-universal-host\REA-Audio-Universal-v0.9 (8)",
    [string]$V010Source = "C:\APEX_WORK\rea-audio-universal-host\REA_Audio_Native_Capture_v0.10_candidate (1)",
    [string]$NativeHostDir = "C:\APEX_WORK\rea-audio-universal-host\native-host-46973362720",
    [switch]$Force,
    [switch]$BuildLauncher,
    [switch]$AllowLauncherMismatch,
    [switch]$RunSmoke
)

$ErrorActionPreference = "Stop"
$RepoRoot = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$PatchDir = Join-Path $PSScriptRoot "patched"
$Audio = Join-Path $PortableRoot "extensions\audio"
$Bin = Join-Path $PortableRoot "bin"
$Runtime = Join-Path $PortableRoot "runtime"
$Python = Join-Path $Runtime "python312\python.exe"
$Node = Join-Path $Runtime "node-win-x64\node.exe"
$Launcher = Join-Path $Bin "rea.exe"
$ExpectedLauncherSha = "e82494eaa5011435df048d7282a868b798794eb815c11108f98205e2673439d6"

function Get-Sha256([string]$Path) {
    (Get-FileHash -LiteralPath $Path -Algorithm SHA256).Hash.ToLowerInvariant()
}

function Assert-Hash([string]$Path, [string]$Expected, [string]$Label) {
    if (-not (Test-Path -LiteralPath $Path -PathType Leaf)) {
        throw "$Label missing: $Path"
    }
    $actual = Get-Sha256 $Path
    if ($actual -ne $Expected.ToLowerInvariant()) {
        throw "$Label hash mismatch. expected=$Expected actual=$actual path=$Path"
    }
}

function Assert-Manifest([string]$SourceDir) {
    $manifest = Join-Path $SourceDir "SHA256SUMS.txt"
    if (-not (Test-Path -LiteralPath $manifest)) {
        throw "Missing SHA256SUMS.txt in $SourceDir"
    }
    $checked = 0
    foreach ($line in Get-Content -LiteralPath $manifest) {
        if ($line -match '^\s*([0-9a-fA-F]{64})\s+\*?\.?/?(.+?)\s*$') {
            $expected = $Matches[1].ToLowerInvariant()
            $rel = $Matches[2].Replace('/', '\')
            $file = Join-Path $SourceDir $rel
            if (-not (Test-Path -LiteralPath $file -PathType Leaf)) {
                throw "Manifest file missing: $file"
            }
            $actual = Get-Sha256 $file
            if ($actual -ne $expected) {
                throw "Manifest hash mismatch: $file"
            }
            $checked++
        }
    }
    if ($checked -eq 0) { throw "No hashes parsed from $manifest" }
    Write-Host "Verified $checked source entries in $SourceDir"
}

foreach ($p in @($PortableRoot, $V09Source, $V010Source, $NativeHostDir)) {
    if (-not (Test-Path -LiteralPath $p)) { throw "Required path missing: $p" }
}
New-Item -ItemType Directory -Path $Audio, $Bin -Force | Out-Null

Assert-Manifest $V09Source
$v010Hashes = @{
    "audio-native-suite.py" = "155d7514926d609c85d629af41830db5ce87cf7c61790198f2ea914889643ec4"
    "parameter_contract.py" = "6b6657999fc8d49279c5d8d94a4188543b70978c449576ab0a5158b3327b82f6"
    "README.md" = "2ca9b28f14522eb466894d53c981936180d8b831ce4ded6dddd6bc609e538aa8"
    "selftest-native-suite.py" = "b84751bbac926bf803c81f843c1c3c7128b9887ad0e1cbc8edacd9499de2befa"
    "selftest-parameter-contract.py" = "32f894835d6af3c69f9237e7ba461588a6b71ea8558168a9659ff686cb07c983"
}
if (Test-Path -LiteralPath (Join-Path $V010Source "SHA256SUMS.txt")) {
    Assert-Manifest $V010Source
} else {
    Write-Warning "v0.10 candidate has no SHA256SUMS.txt; checking pinned file hashes"
    foreach ($name in $v010Hashes.Keys) {
        Assert-Hash (Join-Path $V010Source $name) $v010Hashes[$name] "v0.10 $name"
    }
}

$hostManifest = Join-Path $NativeHostDir "manifest.json"
$hostExe = Join-Path $NativeHostDir "rea-native-host.exe"
if (-not (Test-Path -LiteralPath $hostManifest)) { throw "Native host manifest missing: $hostManifest" }
$hostMeta = Get-Content -LiteralPath $hostManifest -Raw | ConvertFrom-Json
Assert-Hash $hostExe $hostMeta.sha256 "native host"

Write-Host "Installing pristine sources"
$destV09 = Join-Path $Audio "source-v0.9"
$destV010 = Join-Path $Audio "source-v0.10-candidate"
if ($Force -or -not (Test-Path -LiteralPath $destV09)) {
    New-Item -ItemType Directory -Path $destV09 -Force | Out-Null
    Copy-Item -Path (Join-Path $V09Source "*") -Destination $destV09 -Recurse -Force
}
if ($Force -or -not (Test-Path -LiteralPath $destV010)) {
    New-Item -ItemType Directory -Path $destV010 -Force | Out-Null
    Copy-Item -Path (Join-Path $V010Source "*") -Destination $destV010 -Recurse -Force
}

Write-Host "Staging v0.9 active files"
Copy-Item -Path (Join-Path $V09Source "*") -Destination $Audio -Recurse -Force
Copy-Item -LiteralPath (Join-Path $V09Source "audio-native-suite.py") -Destination (Join-Path $Audio "audio-native-suite-v0.9.py") -Force

Write-Host "Overlaying v0.10 candidate files"
foreach ($f in @("audio-native-suite.py", "parameter_contract.py", "selftest-native-suite.py", "selftest-parameter-contract.py")) {
    Copy-Item -LiteralPath (Join-Path $V010Source $f) -Destination (Join-Path $Audio $f) -Force
}
Copy-Item -LiteralPath (Join-Path $V010Source "README.md") -Destination (Join-Path $Audio "README-native-v0.10-candidate.md") -Force
Copy-Item -LiteralPath (Join-Path $V010Source "selftest-native-suite.py") -Destination (Join-Path $Audio "selftest-native-suite-v0.10.py") -Force

Write-Host "Applying compatibility patches"
$patchManifest = Join-Path $PatchDir "SHA256SUMS.txt"
if (-not (Test-Path -LiteralPath $patchManifest)) { throw "Patch manifest missing: $patchManifest" }
foreach ($line in Get-Content -LiteralPath $patchManifest) {
    if ($line -match '^\s*([0-9a-fA-F]{64})\s+\*?(.+?)\s*$') {
        $expected = $Matches[1].ToLowerInvariant()
        $name = $Matches[2].Trim()
        $src = Join-Path $PatchDir $name
        Assert-Hash $src $expected "patch $name"
        Copy-Item -LiteralPath $src -Destination (Join-Path $Audio $name) -Force
        Write-Host "  patched $name"
    }
}

Write-Host "Installing native host"
$hostDest = Join-Path $Audio "native-host"
New-Item -ItemType Directory -Path $hostDest -Force | Out-Null
Copy-Item -LiteralPath $hostExe -Destination (Join-Path $hostDest "rea-native-host.exe") -Force
Copy-Item -LiteralPath $hostManifest -Destination (Join-Path $hostDest "manifest.json") -Force

if (-not (Test-Path -LiteralPath $Python -PathType Leaf)) {
    throw "Embedded Python missing: $Python. Restore the runtime from the functional backup or rebuild it."
}
if (-not (Test-Path -LiteralPath $Node -PathType Leaf)) {
    throw "Embedded Node missing: $Node. Restore the runtime from the functional backup or rebuild it."
}
Assert-Hash $Node "86fc4785327db5f5c7558dc6156c543b433c313e813a222e088086222ab4afa6" "node.exe"
Assert-Hash $Python "cfd05f0ad320310c4891a5fd297ec96e25f4a23fe64f3fb06df67004198c4ab5" "python.exe"
$pip = Join-Path $Audio "bootstrap\pip.pyz"
if (Test-Path -LiteralPath $pip) {
    Assert-Hash $pip "be510f6d23d345eeabdd3eec2599a3ca2df3cbc98c4afbe2631561ca12e744d7" "pip.pyz"
}

$pth = Join-Path $Runtime "python312\python312._pth"
$pthText = Get-Content -LiteralPath $pth -Raw
if ($pthText -notmatch 'Lib\\site-packages' -or $pthText -notmatch 'extensions\\audio') {
    throw "python312._pth does not expose Lib\site-packages and ..\..\extensions\audio"
}

if (-not (Test-Path -LiteralPath $Launcher -PathType Leaf)) {
    if ($BuildLauncher) {
        & (Join-Path $PSScriptRoot "build-launcher.ps1") -Destination $Launcher
    } else {
        throw "Launcher missing: $Launcher (rerun with -BuildLauncher or restore the backup)"
    }
}
$launcherSha = Get-Sha256 $Launcher
if ($launcherSha -ne $ExpectedLauncherSha) {
    if ($BuildLauncher -or $AllowLauncherMismatch) {
        Write-Warning "Launcher hash differs from the certified binary. expected=$ExpectedLauncherSha actual=$launcherSha"
        Write-Warning "The certified byte-identical launcher is included in the functional backup."
    } else {
        throw "Launcher hash mismatch. expected=$ExpectedLauncherSha actual=$launcherSha. Use -AllowLauncherMismatch or restore the backup."
    }
}

if ($RunSmoke) {
    Write-Host "Running runtime smoke checks"
    & $Node --version | Out-Host
    & $Python -c "import numpy, soundfile, pedalboard, sys; print(sys.version.split()[0], numpy.__version__, soundfile.__version__, pedalboard.__version__)" | Out-Host
    & $Python (Join-Path $Audio "selftest-native-suite.py") | Out-Host
    if ($LASTEXITCODE -ne 0) { throw "native-suite smoke test failed" }
    & $Python (Join-Path $Audio "selftest-parameter-contract.py") | Out-Host
    if ($LASTEXITCODE -ne 0) { throw "parameter-contract smoke test failed" }
}

$pipSha = $null
if (Test-Path -LiteralPath $pip) { $pipSha = Get-Sha256 $pip }
$v010Manifest = Join-Path $V010Source "SHA256SUMS.txt"
$v010ManifestSha = $null
if (Test-Path -LiteralPath $v010Manifest) { $v010ManifestSha = Get-Sha256 $v010Manifest }
$manifestOut = [ordered]@{
    schema = "apex.rea-tools.integration.v1"
    generated_utc = [DateTime]::UtcNow.ToString("o")
    portable_root = $PortableRoot
    launcher = @{ path = $Launcher; sha256 = Get-Sha256 $Launcher }
    native_host = @{ path = (Join-Path $hostDest "rea-native-host.exe"); sha256 = Get-Sha256 (Join-Path $hostDest "rea-native-host.exe") }
    runtime = @{
        node = @{ path = $Node; sha256 = Get-Sha256 $Node }
        python = @{ path = $Python; sha256 = Get-Sha256 $Python }
        pip = @{ path = $pip; sha256 = $pipSha }
    }
    sources = @{
        v09_sha256sums = (Get-Sha256 (Join-Path $V09Source "SHA256SUMS.txt"))
        v010_sha256sums = $v010ManifestSha
    }
    patches = @{}
}
foreach ($line in Get-Content -LiteralPath $patchManifest) {
    if ($line -match '^\s*([0-9a-fA-F]{64})\s+\*?(.+?)\s*$') {
        $manifestOut.patches[$Matches[2].Trim()] = $Matches[1].ToLowerInvariant()
    }
}
$json = $manifestOut | ConvertTo-Json -Depth 6
[System.IO.File]::WriteAllText((Join-Path $Audio "INTEGRATION_MANIFEST.json"), $json + "`n", (New-Object System.Text.UTF8Encoding($false)))
Write-Host "Integration manifest: $(Join-Path $Audio 'INTEGRATION_MANIFEST.json')"
Write-Host "REA Tools integration complete."
