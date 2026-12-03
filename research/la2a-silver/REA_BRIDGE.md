# REA Bridge

Local exchange surface between APEX measurements and REA 6.10.1 + Ghidra 12.2.

## Paths

- Bridge root: `C:\APEX_WORK\apex-rea-bridge`.
- Manifests: `plugin.json`, `stage116.json`, `commands.json`.
- Evidence: `evidence/` (numeric JSON/Markdown only; includes `ar.json` attack/release and `rea_factory.json`).
- Raw REA Evidence: `analysis/` (keep local; do not publish wholesale).
- Generator: `tools/apex-rea-bridge/build-manifests.mjs`.
- Published sanitized evidence: `research/la2a-silver/evidence/stage116/`.
- Attack/release rows: `evidence/stage116/ar.json` (no raw curves).
- Factory/parameter summary: `evidence/stage116/rea_factory.json` (no pseudocode).
- Core calibration evidence: `evidence/stage116/opto_core_*.json` (header harness).
- Static manifest summary: automatable order `peak_reduct`, `gain`, `comp_limit`, `emphasis`, `mix`; `power` is bypass.

## Target

- DLL: `C:\Program Files\Common Files\VST3\uaudio_teletronix_la-2a_silver.vst3\Contents\x86_64-win\uaudio_teletronix_la-2a_silver.vst3`
- SHA-256: `34dc07f577e2aeb955578ce04966d885cc51745fda871d5df28311f572fc6783`
- Size: `11493672` bytes.
- PE exports: `ExitDll`, `GetPluginFactory`, `InitDll`.

## Environment

```powershell
$env:JAVA_HOME = 'C:\APEX_WORK\rea-tools\jdk-25.0.5.1+2'
$env:GHIDRA_INSTALL_DIR = 'C:\APEX_WORK\rea-portable\root\kindria-rea-portable\runtime\ghidra\ghidra_12.2_PUBLIC'
$env:PATH = "C:\APEX_WORK\rea-tools\node-v24.22.3-win-x64;$env:JAVA_HOME\bin;$env:PATH"
Set-Location 'C:\APEX_WORK\rea-portable\root\kindria-rea-portable\runtime\npm\node_modules\rea-agents'
```

## Run REA

```powershell
node .\scripts\rea.mjs inspect-native-exports "<target.dll>" --json
node .\scripts\rea.mjs analyze "<target.dll>" --provider ghidra --json
node .\scripts\rea.mjs search "<target.dll>" "Peak" --provider ghidra --json
```

## Rebuild manifests

```powershell
node C:\APEX_WORK\apex\tools\apex-rea-bridge\build-manifests.mjs `
  --plugin "C:\Program Files\Common Files\VST3\uaudio_teletronix_la-2a_silver.vst3\Contents\x86_64-win\uaudio_teletronix_la-2a_silver.vst3" `
  --evidence "C:\APEX_WORK\evidence\stage116" `
  --out "C:\APEX_WORK\apex-rea-bridge" `
  --publish "C:\APEX_WORK\apex\research\la2a-silver\evidence\stage116"
```

## Rules

- Never modify the installed plugin bundle.
- Never publish the DLL, proprietary disassembly/strings, plugin WAV renders, iLok data, or licenses.
- Publish only APEX-owned code, manifests, and numeric measurements.
