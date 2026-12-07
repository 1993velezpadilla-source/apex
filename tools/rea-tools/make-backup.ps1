#requires -Version 5.1
[CmdletBinding()]
param(
    [string]$PortableRoot = "C:\APEX_WORK\rea-portable\root\kindria-rea-portable",
    [string]$RepoRoot = "",
    [string]$Output = ""
)

$ErrorActionPreference = "Stop"
if (-not $RepoRoot) { $RepoRoot = Split-Path -Parent (Split-Path -Parent $PSScriptRoot) }
if (-not $Output) {
    $stamp = Get-Date -Format "yyyyMMdd-HHmmss"
    $Output = Join-Path (Split-Path -Parent $PortableRoot) ("backups\kindria-rea-portable-rea-tools-" + $stamp + ".zip")
}
$Python = Join-Path $PortableRoot "runtime\python312\python.exe"
if (-not (Test-Path -LiteralPath $Python)) { throw "Embedded Python missing: $Python" }
$Helper = Join-Path $PSScriptRoot "make-backup.py"
& $Python $Helper --portable $PortableRoot --repo $RepoRoot --output $Output
if ($LASTEXITCODE -ne 0) { throw "Backup failed with exit code $LASTEXITCODE" }
Write-Host "Backup: $Output"
Write-Host "SHA256: $Output.sha256"
