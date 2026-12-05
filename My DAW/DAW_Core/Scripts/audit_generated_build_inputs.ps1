[CmdletBinding()]
param([Parameter(Mandatory=$true)][ValidateSet('generated-first','generated-second','before-tests','after-tests')][string]$Stage)
$ErrorActionPreference = 'Stop'
if (!$env:RUNNER_TEMP) { throw 'CI-only generated input audit' }
$core = Split-Path -Parent $PSScriptRoot
$root = (@(git -C $core rev-parse --show-toplevel) -join '').Trim()
if ($LASTEXITCODE -ne 0 -or !$root) { throw 'Cannot resolve Git root' }
$commit = (@(git -C $root rev-parse HEAD) -join '').Trim()
if ($LASTEXITCODE -ne 0 -or $commit -notmatch '^[0-9a-f]{40}$') { throw 'Invalid source identity' }
$tracked = @(git -C $root -c core.quotePath=false ls-files -- 'My DAW/DAW_Core')
if ($LASTEXITCODE -ne 0) { throw 'Cannot enumerate tracked inputs' }
$paths = @($tracked | Where-Object {
    $_ -match '/(Builds|JuceLibraryCode)/' -and $_ -match '\.(vcxproj|filters|sln|props|targets|rc|h|hpp|cpp|c|mm|xml)$'
} | Sort-Object -CaseSensitive)
if ($paths.Count -eq 0) { throw 'No tracked generated inputs' }
$files = @()
foreach ($path in $paths) {
    $absolute = Join-Path $root $path
    if (!(Test-Path -LiteralPath $absolute -PathType Leaf)) { throw "Missing generated input: $path" }
    $files += [ordered]@{ path=$path; sha256=(Get-FileHash -LiteralPath $absolute -Algorithm SHA256).Hash.ToLowerInvariant(); bytes=(Get-Item -LiteralPath $absolute).Length }
}
$changed = @(git -C $root -c core.quotePath=false diff --name-only HEAD --)
if ($LASTEXITCODE -ne 0) { throw 'Cannot enumerate tracked changes' }
$untracked = @(git -C $root -c core.quotePath=false ls-files --others --exclude-standard)
if ($LASTEXITCODE -ne 0) { throw 'Cannot enumerate untracked files' }
$outside = @($changed | Where-Object { $_ -cnotin $paths })
# Do not treat generated build inputs as clean source. Record exact input
# bytes and all other tracked/untracked changes, separately from the strict gate.
$report = [ordered]@{
    schema=1; stage=$Stage; commit=$commit; scope='tracked-generated-inputs';
    files=$files; trackedChanges=$changed; outsideGenerated=$outside;
    untracked=$untracked; runtimeAuthorized=$false
}
$dir = Join-Path $env:RUNNER_TEMP 'apex-generated-input-audit'
New-Item -ItemType Directory -Force -Path $dir | Out-Null

# Preserve exact generated deltas for review; never restore or ignore source changes.
$generatedChanges = @($changed | Where-Object { $_ -cin $paths })
$patchPath = Join-Path $dir "$Stage.generated.patch"
if ($generatedChanges.Count -gt 0) {
    & git -C $root diff --no-ext-diff --no-textconv --binary --full-index "--output=$patchPath" HEAD -- @generatedChanges
    if ($LASTEXITCODE -ne 0) { throw 'Cannot preserve generated input diff' }
} else {
    [IO.File]::WriteAllText($patchPath, '')
}
$report['generatedPatchSha256'] = (Get-FileHash -LiteralPath $patchPath -Algorithm SHA256).Hash.ToLowerInvariant()
$report['generatedChangedPaths'] = $generatedChanges
$report | ConvertTo-Json -Depth 6 | Set-Content -Encoding UTF8 -LiteralPath (Join-Path $dir "$Stage.json")
Write-Host "[GENERATED-INPUTS] stage=$Stage count=$($files.Count) changed=$($changed.Count) outside=$($outside.Count) untracked=$($untracked.Count)"
if ($Stage -ne 'after-tests' -and ($outside.Count -or $untracked.Count)) {
    throw 'Unexpected tracked or untracked change before tests; inspect audit artifact'
}
if ($Stage -ne 'generated-first') {
    $baseline = Get-Content -Raw -LiteralPath (Join-Path $dir 'generated-first.json') | ConvertFrom-Json
    if ($baseline.commit -cne $commit -or $baseline.files.Count -ne $files.Count) { throw 'Generated input identity changed' }
    for ($i=0;$i -lt $files.Count;$i++) {
        $a=$baseline.files[$i]; $b=$files[$i]
        if ($a.path -cne $b.path -or $a.sha256 -cne $b.sha256 -or $a.bytes -ne $b.bytes) {
            throw "Generated input changed between stages: $($b.path)"
        }
    }
    Write-Host "[GENERATED-INPUTS] stage=$Stage exact_hash_match=true"
}
