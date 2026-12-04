# APEX Research - LA-2A Silver Native Capture + REA

Continuity folder shared between OpenCode (local Windows) and ChatGPT.

## CURRENT_STATE

- **Stage:** 126 - REA string/xref research, zero-latency experiment, CI green, feature inventory.
- **Date:** 2026-12-03
- **Host:** Lenovo Legion Go, Windows 11 Home x64 (build 10.0.26200), no VM.
- **Repository:** https://github.com/1993velezpadilla-source/apex
- **Base commit:** `9a0d609` (Stage 126 Color bias publish).
- **Working tree:** Stage 126 published. Core CI `47279565868` and Windows integration `47279569552` queued on the final Color-bias commit. One unrelated newline-only diff remains in `VST3EnumerationDiagnosticCore.h`.
- **Publish target:** `research/stage116-la2a-silver-rea-bridge` (verified branch).

### Verified facts

| Item | Result |
|---|---|
| UA LA-2A Silver VST3 path | `C:\Program Files\Common Files\VST3\uaudio_teletronix_la-2a_silver.vst3` |
| Target DLL | `...\Contents\x86_64-win\uaudio_teletronix_la-2a_silver.vst3` |
| Target size / SHA-256 | `11493672` bytes / `34dc07f577e2aeb955578ce04966d885cc51745fda871d5df28311f572fc6783` |
| Format / architecture | PE / x86_64, image base `0x180000000` |
| PE exports | `ExitDll`, `GetPluginFactory`, `InitDll` |
| Plugin class | `UADx LA-2A Silver Compressor` |
| Manufacturer / version | `Universal Audio (UADx)` / `1.3.16` |
| Plugin UID | `VST3-UADx LA-2A Silver Compressor-87a40868-f6829d4b` |
| Main parameters | `Peak Reduct`, `Gain`, `Comp/Limit`, `Emphasis`, `Meter`, `Mix`, `Power` (2088 total) |
| Bus layout | 2 in / 2 out (stereo) |
| iLok | `Teletronix LA-2A Leveler Collection` and `LA-2A Tube Compressor` authorized |
| REA | `6.10.1`, Windows-native, functional |
| Ghidra | `12.2`; analysis recovered `25981` procedures, `15817` strings, 9 segments |

### REA Windows-native stack

- Portable root: `C:\APEX_WORK\rea-portable\root\kindria-rea-portable`.
- Node: `C:\APEX_WORK\rea-tools\node-v24.22.3-win-x64\node.exe`.
- JDK: `C:\APEX_WORK\rea-tools\jdk-25.0.5.1+2`.
- Ghidra: `...\runtime\ghidra\ghidra_12.2_PUBLIC`.
- REA agents: `...\runtime\npm\node_modules\rea-agents`.
- `rea doctor --provider ghidra --json`: `healthy: true`; `environment_healthy: false` only because optional Hopper/IDA/JadX registrations are absent.
- REA bridge: `C:\APEX_WORK\apex-rea-bridge` (`plugin.json`, `stage116.json`, `commands.json`).
- Sanitized published evidence: `research/la2a-silver/evidence/stage116` through `stage122`.

### REA architecture findings

- `GetPluginFactory` is a lazy singleton factory at `0x180041324`.
- Runtime path: `JuceVST3Component` -> `UAPW::Application::processBlock` (`0x18004b534`) -> `UAPW::ServerRoot` -> inner vtable `+0x88`.
- Embedded manifest confirms automatable order `peak_reduct`, `gain`, `comp_limit`, `emphasis`, `mix`; `power` is bypass (`bypass_value 0.0`).
- Stage 122: `UASrv` classes are a property/network server, not audio DSP. The `UAPW` wrapper optionally loads a separate UAD2Lib DLL for UAD2 hardware mode. No actionable DSP constants recovered from the string-level pass; behavioral calibration remains primary.

### Accepted APEX DSP (Stage 118-121)

- Static transfer table: mean absolute error `0.112 dB`, max `0.492 dB`.
- Reference latency `87/87/119` samples; zero-latency monitoring mode `0`.
- PR-dependent detector lookahead: `round(86 - 36 * peak_reduction)` samples at 48 kHz, time-scaled and clamped (PR 1.0 = 50, PR 0.5 = 68).
- Attack: 1.5 ms Comp / 1.5-2 ms Limit; zero-latency 0.3 ms fallback.
- Limit PR 1.0 release row plus a 4 s, 3% optical tail.
- Voicing scaling: attack 0.60/1.0/1.40, release 0.80/1.0/1.20.
- Default sidechain Emphasis is flat (normalized 1).

### Stage 122 results

- REA string/xref pass completed and sanitized in `evidence/stage122/rea_summary.json`.
- Zero-latency instantaneous static-table fast target was tested and rejected (PR 1.0 Limit `-11.46/-10.62`, PR 0.5 Comp `-21.12`); Stage 121 zero behavior retained.
- Hosted `apex-compressor-core` workflow is green: push `47217630564`, dispatch `47217653954`.
- Silver offline host render `29.7-32.0x` realtime; APEX core `~393x` realtime (`52.97 ns/sample`, core-only; not directly comparable).
- Feature inventory: `research/la2a-silver/APEX_VS_SILVER.md`.

### Key measurement results

- PR 1.0 Limit recgate: `-20.13 dB` Color off, correlation `0.9952`; attack `-13.5`, sustained `-29.8`, release `-26.3`, probe `-31.5 dB`. Peak `0.3609` vs reference `0.3435`.
- PR 0.5 Comp recgate `-26.51 dB`; PR 0.75 Comp `-24.19`; PR 0.75 Limit `-20.25`; PR 1.0 Comp `-22.30`.
- Zero-latency: PR 1.0 Limit `-11.31/-13.19`; PR 0.5 Comp `-26.26/-26.77`.
- Static grid: mean `0.112 dB`, max `0.492 dB`.
- Harness `53.03 ns/sample`; benchmark mean `52.97 ns/sample`, zero overruns.
- Standalone MSVC `ApexOptoLevelerCoreTests`: 11/11 suites PASS.

### Stage 123 analog character and integration

- Color gain-trim sweep: universal trim rejected; accepted PR-dependent makeup
  (0 dB at PR 0.5, +0.5 dB at PR 1.0). Color-on PR 1.0 Limit `-13.59` -> `-13.73 dB`;
  Color off unchanged `-20.13`; PR 0.5 Color on unchanged `-26.86`.
- Zero-latency candidates rejected: instantaneous table target and slower 1.5 ms
  fast stage. Stage 121 zero-latency fallback retained (`-11.31/-13.19`).
- Integration dry/latency test fixed to prime the 87-sample delay; standalone MSVC
  tests 11/11 PASS. Core CI runs `47217630564`/`47217653954` PASS; Windows
  integration re-triggered.
- Evidence: `research/la2a-silver/evidence/stage123/`.

### Stage 124 production integration

- Full APEX Windows Debug + Release integration PASSED (run `47242349675`, both jobs).
- Audited the actual production signal path; see `SIGNAL_PATH_AUDIT.md`.
- Added host-automatable `opto.monitor` (Zero-Latency Monitoring) plus an editor
  toggle. Reference mode keeps `87/87/119`; monitoring reports `0`.
- Accepted DSP unchanged: static `0.112/0.492`; reference null `-20.13`; Color-on
  `-13.73`; PR 0.5 Color-on `-26.86`; zero-latency PR1 Limit `-11.31/-13.19`.
- Full broad DAW regression, Android ARM64, real-vocal ABX, and like-for-like UAD
  plugin CPU benchmarking remain open.

### Stage 125 production qualification

- Added safe deferred Reference/Monitoring switching: while the host reports
  playback/recording, the change is queued and applied after stop; pending state is
  exposed via `isMonitoringModePendingStop()`.
- Monitoring is a host-automatable parameter and editor toggle; reference latency
  `87/87/119`, monitoring `0`.
- Windows Debug+Release integration previously PASSED (run `47242349675`); core CI
  passes `47269979191`. The integration run validating the new parameter is still in
  progress.
- Full broad DAW regression, Android ARM64, real-vocal ABX, and like-for-like UAD CPU
  benchmarking remain open.

### Stage 126 final analog campaign

- Built a phase-aware H2-H15 fingerprint tool and captured fresh Silver PR-minimum
  and PR 1.0 Limit sines (100/1k/5k, -20/-12/-6 dBFS).
- Accepted level-dependent Color bias: H2 at PR minimum -12 dBFS now -76.7 vs
  Silver -77.9 (1.2 dB); H3 within 1 dB. PR0.5 Color-on -26.99; PR1 Limit -13.73.
  Color off remains the production-calibrated default.
- Windows integration with the Monitoring parameter PASSED: run `47273456478`
  (Debug + Release). Broad Windows regression `47273632683` is in progress.
- Final report: `research/la2a-silver/FINAL_SONIC_QUALIFICATION.md`.
- Evidence: `research/la2a-silver/evidence/stage126/`.

### Blockers / gaps





- No official REA Audio add-on found; audio-specific add-on remains absent.
- Historical archives `APEX-Opto2A-Silver-REA-Stage*.zip` and `APEX-Silver-Stage108-CaptureKit.zip` still not found locally.
- Full JUCE/VST3 build and DAW regression remain blocked locally: endpoint protection flags `Scripts/verify_dependencies.ps1` as `ScriptContainedMaliciousContent`, and JUCE is not materialized in the sparse checkout.
- The 44-experiment matrix remains pending.
- No authorized vocal/drum/bass corpus was found locally.
- Prior 11,010-entry function inventory is still unverified and must not be treated as DSP ground truth.

## NEXT_TASK

See `NEXT_TASK.md`. Immediate: zero-latency engine below `-15 dB`, attack segment below `-15 dB`, Color-on recalibration, and full JUCE/VST3 build + DAW regression.
