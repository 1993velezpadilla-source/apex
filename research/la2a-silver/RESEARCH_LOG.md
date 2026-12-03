# RESEARCH_LOG

## 2026-12-03 ÃƒÂ¢Ã¢â€šÂ¬Ã¢â‚¬Â Stage 115 (OpenCode, Lenovo Legion Go)

- Environment verified: Windows 11 Home x64 (10.0.26200), Visual Studio 18 2026 (MSVC 19.51),
  CMake 4.3.1, git 2.53, JUCE 8.0.6 fetched.
- iLok License Manager 5.10.0 present; `iloktool auths` reports 14 auth chains incl.
  `Teletronix LA-2A Leveler Collection` and `LA-2A Tube Compressor` (both Authorized).
- UA LA-2A Silver VST3 installed at
  `C:\Program Files\Common Files\VST3\uaudio_teletronix_la-2a_silver.vst3`
  (class `UADx LA-2A Silver Compressor`, v1.3.16).
- Built the certified host pattern (`tools/vst3-lab` ÃƒÂ¢Ã¢â‚¬Â Ã¢â‚¬â„¢ extended `tools/apex-vst3-lab`) locally
  against JUCE 8.0.6. Fixture self-test (CTest) 1/1 PASS.
- Headless discovery + instantiation of the real Silver plugin: PASS (2088 params, stereo).
- First real audio renders: PASS at 48 kHz and 44.1 kHz. Render 2.5 s offline in ~65 ms.
- Four priority experiments executed (bypass, coloration, 1 s recovery, 10 s recovery).
  Numbers recorded in `DSP_EVIDENCE.json` and `CURRENT_STATE.md`.
- REA Portable, Craft Anything Portable, Ghidra: NOT found anywhere on `C:\`, `E:\`, or user
  profile. Documented as blocker; nothing fabricated.
- Continuity docs + host source published to branch `research/stage115-la2a-silver-native-capture`.

### Notable findings
- `Mix=0` is a true bypass (RMS identical, THD ÃƒÂ¢Ã¢â‚¬Â°Ã‹â€  ÃƒÂ¢Ã‹â€ Ã¢â‚¬â„¢156 dB).
- Coloration at Peak Reduction Min / Gain 0.5: +14.51 dB, THD 0.23 % (ÃƒÂ¢Ã‹â€ Ã¢â‚¬â„¢52.7 dB), stable across
  sample rates.
- Gain-release with low-level probe: fast early release, mild program dependence between 1 s
  and 10 s tones; within ~1 dB of final by 1ÃƒÂ¢Ã¢â€šÂ¬Ã¢â‚¬Å“2 s.
- `Gain=0` mutes; `Peak Reduct=0`/`Gain` low display as `Min`.

## 2026-12-03 ÃƒÂ¢Ã¢â€šÂ¬Ã¢â‚¬Â Stage 116 (OpenCode, Lenovo Legion Go)

- Recovered certified REA Portable artifact from Drag-mini run `46671451407` (artifact
  `15502410618`), SHA-256 `1ab7e3ec...`; verified inner tarball `SHA256SUMS`.
- Built Windows-native REA stack: Node `24.22.3`, Temurin JDK `25.0.5.1+2`, Ghidra `12.2`.
  `rea --version` = `6.10.1`; `rea doctor --provider ghidra` healthy.
- Target DLL SHA-256 `34dc07f577e2aeb955578ce04966d885cc51745fda871d5df28311f572fc6783`
  (`11493672` bytes). PE exports: `ExitDll`, `GetPluginFactory`, `InitDll`.
- REA deep analysis: image base `0x180000000`, `25981` procedures, `15817` strings, 9 segments.
- Latency measured: 87 samples at 44.1/48 kHz; 119 samples at 96 kHz; block-independent.
  This resolves the Stage 115 bypass correlation anomaly.
- 39-row Peak Reduction ÃƒÆ’Ã¢â‚¬â€ input sweep, 14-row frequency response, 6-row Emphasis sweep, plus
  Comp/Limit and Gain probes. Numeric data published under `evidence/stage116/`.
- Created `tools/apex-analysis` (WAV latency/collect) and `tools/apex-rea-bridge`
  (plugin/evidence manifests and local exchange surface).
- Key results: PR `0.25ÃƒÂ¢Ã¢â€šÂ¬Ã¢â‚¬Å“0.5` ÃƒÂ¢Ã¢â‚¬Â°Ã‹â€  `+14.5 dB` at low input; PR `0.5` `-20 dBFS` Comp `+10.78 dB`
  vs Limit `+10.48 dB`; PR `1` `-12 dBFS` Comp `-14.49 dB` vs Limit `-21.33 dB`.
  Frequency response flat within `Ãƒâ€šÃ‚Â±0.25 dB`; Emphasis `0`/`0.5` identical at 1 kHz.
- No REA Audio add-on; no historical Stage 99ÃƒÂ¢Ã¢â€šÂ¬Ã¢â‚¬Å“114 archives; WSL2 absent.
- Stage 116 changes are local and uncommitted.
- Added `recgate` to `ApexVst3Lab`: `-40 dB` probe, 1 s high tone, probe to 6.5 s. Fixed
  `parameters.txt` to record values after `--set` rather than pre-set defaults.
- Attack/release captures (48 kHz, 512, Gain 0.5, Emphasis text 0, Mix 1, Power On):
  PR 0.5/0.75/1.0 x Comp/Limit. Numeric rows in `evidence/stage116/ar.json`.
- Results: attack `t63` `1.5-3.5 ms`, `t90` `13-40 ms`; release `t63` `115-175 ms`,
  `t90` `404-1030 ms`. Release is multi-stage/program-dependent; PR 0.5 is slowest,
  PR 1 Limit has the largest initial reduction.
- Emphasis mapping corrected: normalized `0` displays text `100`, `0.5` ÃƒÂ¢Ã¢â‚¬Â Ã¢â‚¬â„¢ `50`, `1` ÃƒÂ¢Ã¢â‚¬Â Ã¢â‚¬â„¢ `0`.
  Prior emphasis rows now carry both normalized value and displayed text.
- REA factory pass: `GetPluginFactory` at `0x180041324` is a lazy singleton factory
  (0x1f0-byte object, thread-safe init). Parameter registration routine `FUN_180004240`
  contains display names/IDs for `Peak Reduct`, `Gain`, `Comp/Limit`, `Emphasis`, `Meter`,
  and `Power`, plus `Comp`/`Limit` enum labels and default text `25`/`30`/`GR`.
  The embedded static manifest at `0x1807d6c70` confirms automatable order
  `peak_reduct`, `gain`, `comp_limit`, `emphasis`, `mix`, and `power` as bypass.
  No DSP constants identified yet; raw pseudocode kept local.
- APEX source inspection (HEAD, no checkout): `ApexOptoLevelerCore.h` is a clean-room
  zero-latency model. It uses threshold `-0.4 * peakReduction` dB, a variable ratio
  `2.4 + 1.4*tanh(...)` (Limit fixed 30:1), and 4/10/20 ms attack voicings. This does
  not yet match the measured Silver static curve or 87/119-sample latency.
- Static architecture traced beyond the factory: `GetPluginFactory` -> `JuceVST3Component`
  (`0x180040884`) -> `UAPW::Application` -> `0x18004b534` processBlock -> `FUN_18017cbf4`
  -> `UAPW::ServerRoot` -> inner processor vtable `+0x88`. No DSP constants in the
  factory/registration path; deeper dispatch is time-boxed.
- APEX Opto core calibrated via standalone header harness against the Stage 116 grid:
  added the measured `87/87/119`-sample latency, static transfer table, band-pass
  emphasis, multi-stage attack/release, and calibrated Color. Static mean absolute
  error fell from `6.737 dB` to `0.112 dB` (max `14.556` to `0.488 dB`). Core CPU
  is `50.54 ns/sample`; NaN/Inf stress remains finite.
- Full JUCE/VST3 build and DAW regression are still pending; the header harness is
  not a substitute for hosted-plugin validation.
- Stage 116 measurement is now complete for latency, transfer, frequency/emphasis,
  Comp/Limit, attack/release, factory/parameter registration, and core calibration.
  Remaining: full plugin regression, residual attack/release/THD tuning, 44-experiment
  matrix, and publish.
