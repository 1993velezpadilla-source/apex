[CmdletBinding()]
param([switch]$VerifyGeneratedReproducibility, [switch]$IsolateSharedFixtures)
$ErrorActionPreference = 'Stop'
$core = Split-Path -Parent $PSScriptRoot
$contract = Get-Content -LiteralPath (Join-Path $core 'Dependencies/apex-windows-dependencies.json') -Raw | ConvertFrom-Json
$sdkDirectory = [IO.Path]::GetFullPath((Join-Path $core '../Sdk setups'))
$archive = Join-Path $sdkDirectory $contract.juce.archiveFileName
$downloadUrl = 'https://github.com/juce-framework/JUCE/releases/download/8.0.12/juce-8.0.12-windows.zip'
New-Item -ItemType Directory -Path $sdkDirectory -Force | Out-Null
if (-not (Test-Path -LiteralPath $archive -PathType Leaf)) {
    $temporary = $archive + '.' + [guid]::NewGuid().ToString('N') + '.tmp'
    $previousProgress = $ProgressPreference
    try {
        $ProgressPreference = 'SilentlyContinue'
        [Net.ServicePointManager]::SecurityProtocol = [Net.SecurityProtocolType]::Tls12
        Invoke-WebRequest -Uri $downloadUrl -OutFile $temporary -UseBasicParsing
        $hash = (Get-FileHash -LiteralPath $temporary -Algorithm SHA256).Hash
        if ($hash -cne [string]$contract.juce.archiveSha256) { throw 'Downloaded JUCE archive does not match the locked SHA-256.' }
        Move-Item -LiteralPath $temporary -Destination $archive
    }
    finally {
        $ProgressPreference = $previousProgress
        if (Test-Path -LiteralPath $temporary) { Remove-Item -LiteralPath $temporary }
    }
}
if ((Get-FileHash -LiteralPath $archive -Algorithm SHA256).Hash -cne [string]$contract.juce.archiveSha256) {
    throw 'JUCE archive does not match the locked SHA-256.'
}
& powershell.exe -NoProfile -ExecutionPolicy Bypass -File (Join-Path $PSScriptRoot 'materialize_dependencies.ps1') -JuceArchive $archive
if ($LASTEXITCODE -ne 0) { throw "Dependency materialization failed with exit code $LASTEXITCODE." }
& powershell.exe -NoProfile -ExecutionPolicy Bypass -File (Join-Path $PSScriptRoot 'verify_dependencies.ps1')
if ($LASTEXITCODE -ne 0) { throw "Dependency verification failed with exit code $LASTEXITCODE." }
$juceRoot = [IO.Path]::GetFullPath((Join-Path $core $contract.juce.rootRelativeToRepository))
$projucer = Join-Path $juceRoot 'Projucer.exe'
# Regenerate test projects using their explicit pinned module paths, not a
# developer's global Projucer settings or stale machine-relative paths.
$projects = @(Get-ChildItem -LiteralPath (Join-Path $core 'Tests') -Recurse -Filter '*.jucer' -File | Sort-Object FullName -CaseSensitive)
if ($IsolateSharedFixtures) {
    $sharedRoot = [IO.Path]::GetFullPath((Join-Path $core 'Tests/Fixtures/VST3'))
    $sharedProjects = @($projects | Where-Object { $_.DirectoryName -ieq $sharedRoot })
    if ($sharedProjects.Count -ne 5) { throw 'Unexpected shared fixture inventory.' }
    $projects = @($projects | Where-Object { $_.DirectoryName -ine $sharedRoot })
    Write-Host '[FIXTURE-ISOLATION] Shared fixture generation delegated to independent trees.'
}
function Invoke-ResaveProjects {
    foreach ($project in $projects) {
        $proc = Start-Process -FilePath $projucer -ArgumentList @('--resave', ('"' + $project.FullName + '"')) -PassThru -Wait
        try {
            if ($proc.ExitCode -ne 0) { throw "Projucer failed for $($project.FullName): $($proc.ExitCode)." }
        } finally { $proc.Dispose() }
    }
}
Invoke-ResaveProjects
if ($VerifyGeneratedReproducibility) {
    & (Join-Path $PSScriptRoot 'audit_generated_build_inputs.ps1') -Stage generated-first
    Invoke-ResaveProjects
    & (Join-Path $PSScriptRoot 'audit_generated_build_inputs.ps1') -Stage generated-second
}
# Verify the compiler-level identity of each fixture independently of the
# shared Projucer header. Do not accept a matching fallback header as proof.
$fixtureRoot = Join-Path $core 'Tests/Fixtures/VST3'
$seenCodes = @{}
foreach ($project in ($projects | Where-Object { $_.FullName.StartsWith($fixtureRoot, [StringComparison]::OrdinalIgnoreCase) })) {
    [xml]$definition = Get-Content -LiteralPath $project.FullName -Raw
    $spec = $definition.JUCERPROJECT
    $code = [string]$spec.pluginCode
    if ($code -cnotmatch ('^[A-Za-z0-9]{4}' + [char]36)) { throw "Invalid fixture code: $($project.Name)" }
    if ($seenCodes.ContainsKey($code)) { throw "Duplicate fixture code: $code" }
    $seenCodes[$code] = $project.Name
    $hex = '0x' + (($code.ToCharArray() | ForEach-Object { ([int]$_).ToString('x2') }) -join '')
    $export = $spec.EXPORTFORMATS.VS2026
    $folder = Join-Path $project.DirectoryName ([string]$export.targetFolder)
    $files = @(Get-ChildItem -LiteralPath $folder -Filter '*.vcxproj' -File | Where-Object { $_.BaseName -match ('_(SharedCode|VST3)' + [char]36) })
    if ($files.Count -ne 2) { throw "Expected two identity-bearing targets: $($project.Name)" }
    foreach ($file in $files) {
        [xml]$vcx = Get-Content -LiteralPath $file.FullName -Raw
        $defs = @($vcx.SelectNodes("//*[local-name()='ClCompile' or local-name()='ResourceCompile']/*[local-name()='PreprocessorDefinitions']") | ForEach-Object { $_.InnerText } | Where-Object { $_ -match 'JucePlugin_PluginCode=' })
        if ($defs.Count -eq 0) { throw "Missing compiler identity: $($file.Name)" }
        foreach ($line in $defs) {
            $matchesCode = [regex]::Matches($line, '(?:^|;)JucePlugin_PluginCode=([^;]+)')
            if ($matchesCode.Count -ne 1 -or $matchesCode[0].Groups[1].Value -ine $hex) { throw "Compiler fixture identity mismatch: $($file.Name) expected $hex" }
        }
        Write-Host "[FIXTURE-IDENTITY] project=$($project.Name) target=$($file.Name) code=$hex definitions=$($defs.Count)"
    }
}
Write-Host '[PASS] CI dependencies match the desktop dependency contract.'
