[CmdletBinding()]
param(
    [Parameter(Mandatory=$true)][ValidatePattern('^[a-z0-9-]+$')][string]$Stage
)
$ErrorActionPreference = 'Stop'
$root = (@(git rev-parse --show-toplevel) -join '').Trim()
if ($LASTEXITCODE -ne 0 -or !$root) { throw 'Cannot resolve checkout root' }
$commit = (@(git -C $root rev-parse HEAD) -join '').Trim()
if ($LASTEXITCODE -ne 0 -or $commit -notmatch '^[0-9a-f]{40}$') { throw 'Cannot resolve checkout SHA' }
$status = @(git -C $root -c core.quotepath=true status --porcelain=v1 --untracked-files=all)
if ($LASTEXITCODE -ne 0) { throw 'Cannot inspect checkout status' }
$tracked = @(git -C $root diff --name-status HEAD --)
if ($LASTEXITCODE -ne 0) { throw 'Cannot inspect tracked changes' }
$record = [ordered]@{
    stage=$Stage; commit=$commit; dirty=($status.Count -ne 0)
    status=$status; trackedChanges=$tracked
}
$dest = Join-Path $env:RUNNER_TEMP 'apex-source-audit'
if (!$env:RUNNER_TEMP) { throw 'Source audit is CI-only' }
New-Item -ItemType Directory -Force -Path $dest | Out-Null
$record | ConvertTo-Json -Depth 5 | Set-Content -Encoding UTF8 -LiteralPath (Join-Path $dest "$Stage.json")
Write-Host "[SOURCE-AUDIT] stage=$Stage commit=$commit dirty=$($record.dirty) entries=$($status.Count) tracked=$($tracked.Count)"
$status | Select-Object -First 100 | ForEach-Object { Write-Host "[SOURCE-STATUS] $_" }
