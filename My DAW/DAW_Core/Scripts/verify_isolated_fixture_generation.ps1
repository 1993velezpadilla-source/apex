[CmdletBinding()]
param(
    [Parameter(Mandatory)][string]$Projucer,
    [Parameter(Mandatory)][string]$OutputRoot
)
$ErrorActionPreference = 'Stop'
$core = Split-Path -Parent $PSScriptRoot
$fixtureRoot = Join-Path $core 'Tests/Fixtures/VST3'
$checkout = (Resolve-Path (Join-Path $core '../..')).Path
$root = [IO.Path]::GetFullPath($OutputRoot)
if ($root.Equals($checkout, [StringComparison]::OrdinalIgnoreCase) -or
    $root.StartsWith($checkout + [IO.Path]::DirectorySeparatorChar, [StringComparison]::OrdinalIgnoreCase)) {
    throw 'Isolated fixture evidence must live outside the source checkout.'
}
$root = Join-Path $root ([guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Path $root -Force | Out-Null
$fixtures = @(Get-ChildItem -LiteralPath $fixtureRoot -File -Filter '*.jucer' | Sort-Object Name)
if ($fixtures.Count -ne 5) { throw "Unexpected shared fixture count: $($fixtures.Count)" }
$records = @()
foreach ($fixture in $fixtures) {
    [xml]$xml = Get-Content -LiteralPath $fixture.FullName -Raw
    $spec = $xml.JUCERPROJECT
    $dir = Join-Path $root $fixture.BaseName
    New-Item -ItemType Directory -Path $dir -Force | Out-Null
    foreach ($file in $xml.SelectNodes('//FILE[@file]')) {
        $file.SetAttribute('file', [IO.Path]::GetFullPath((Join-Path $fixture.DirectoryName $file.GetAttribute('file'))))
    }
    foreach ($module in $xml.SelectNodes('//MODULEPATH[@path]')) {
        $module.SetAttribute('path', [IO.Path]::GetFullPath((Join-Path $fixture.DirectoryName $module.GetAttribute('path'))))
    }
    $spec.EXPORTFORMATS.VS2026.SetAttribute('targetFolder', 'Builds/VisualStudio2026')
    $projectPath = Join-Path $dir $fixture.Name
    $xml.Save($projectPath)
    $records += [pscustomobject]@{
        Name = $fixture.BaseName
        Project = $projectPath
        Header = Join-Path $dir 'JuceLibraryCode/JuceHeader.h'
        Defines = Join-Path $dir 'JuceLibraryCode/JucePluginDefines.h'
        Code = '0x' + (($spec.pluginCode.ToCharArray() | ForEach-Object { ([int]$_).ToString('x2') }) -join '')
        HeaderHash = ''
        DefinesHash = ''
    }
}
function Invoke-Generate([string]$Project) {
    $p = Start-Process -FilePath $Projucer -ArgumentList @('--resave', ('"' + $Project + '"')) -Wait -PassThru
    try { if ($p.ExitCode -ne 0) { throw "Isolated Projucer failed: $Project ($($p.ExitCode))" } }
    finally { $p.Dispose() }
}
foreach ($record in $records) {
    Invoke-Generate $record.Project
    $record.HeaderHash = (Get-FileHash -LiteralPath $record.Header -Algorithm SHA256).Hash
    $record.DefinesHash = (Get-FileHash -LiteralPath $record.Defines -Algorithm SHA256).Hash
    $defs = Get-Content -LiteralPath $record.Defines -Raw
    $match = [regex]::Match($defs, '(?m)^\s*#define\s+JucePlugin_PluginCode\s+(0x[0-9a-fA-F]+)')
    if (-not $match.Success -or $match.Groups[1].Value -ine $record.Code) {
        throw "Isolated header identity mismatch: $($record.Name)"
    }
}
# Reverse order makes accidental cross-project overwrites detectable.
for ($i = $records.Count - 1; $i -ge 0; $i--) { Invoke-Generate $records[$i].Project }
foreach ($record in $records) {
    if ((Get-FileHash -LiteralPath $record.Header -Algorithm SHA256).Hash -cne $record.HeaderHash -or
        (Get-FileHash -LiteralPath $record.Defines -Algorithm SHA256).Hash -cne $record.DefinesHash) {
        throw "Isolated generated header changed: $($record.Name)"
    }
    $build = Join-Path (Split-Path -Parent $record.Project) 'Builds/VisualStudio2026'
    foreach ($target in @('SharedCode','VST3')) {
        $projectFile = Join-Path $build ($record.Name + '_' + $target + '.vcxproj')
        [xml]$vcx = Get-Content -LiteralPath $projectFile -Raw
        $defs = @($vcx.SelectNodes("//*[local-name()='ClCompile' or local-name()='ResourceCompile']/*[local-name()='PreprocessorDefinitions']") | ForEach-Object { $_.InnerText } | Where-Object { $_ -match 'JucePlugin_PluginCode=' })
        if ($defs.Count -eq 0) { throw "Missing isolated compiler identity: $projectFile" }
        foreach ($line in $defs) {
            $codes = [regex]::Matches($line, '(?:^|;)JucePlugin_PluginCode=([^;]+)')
            if ($codes.Count -ne 1 -or $codes[0].Groups[1].Value -ine $record.Code) { throw "Isolated compiler identity mismatch: $projectFile" }
        }
    }
    Write-Host "[ISOLATED-FIXTURE] $($record.Name) code=$($record.Code) hash_match=True"
}
if (@($records.DefinesHash | Sort-Object -Unique).Count -ne $records.Count) { throw 'Duplicate generated fixture identity headers.' }
$records | ConvertTo-Json -Depth 4 | Set-Content -LiteralPath (Join-Path $root 'isolated-fixture-evidence.json') -Encoding UTF8
Write-Host "[PASS] Isolated fixture generation: $($records.Count) identities, ten stable headers. Diagnostic only."
