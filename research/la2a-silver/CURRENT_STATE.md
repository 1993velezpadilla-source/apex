# APEX Research ÃƒÂ¢Ã¢â€šÂ¬Ã¢â‚¬Â LA-2A Silver Native Capture + REA

Continuity folder shared between OpenCode (local Windows) and ChatGPT.

## CURRENT_STATE

- **Stage:** 116 ÃƒÂ¢Ã¢â€šÂ¬Ã¢â‚¬Â measurement complete for latency, transfer, frequency/emphasis, Comp/Limit, and attack/release; factory/parameter registration pass and APEX core calibration complete; REA 6.10.1 + Ghidra 12.2 online for this target.
- **Date:** 2026-12-03
- **Host:** Lenovo Legion Go, Windows 11 Home x64 (build 10.0.26200), no VM.
- **Repository:** https://github.com/1993velezpadilla-source/apex
- **Base commit:** `6dbeec7` (Stage 115 publish).
- **Working tree:** Stage 116 changes are local and **not committed**.
- **Publish target:** `research/stage116-la2a-silver-rea-bridge` (create on commit).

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
- `rea doctor --provider ghidra --json`: `healthy: true`; `environment_healthy: false` only because optional Hopper/IDA/JadX registrations are absent. Ghidra is fully usable.
- REA bridge: `C:\APEX_WORK\apex-rea-bridge` (`plugin.json`, `stage116.json`, `commands.json`).
- Sanitized published evidence: `research/la2a-silver/evidence/stage116/`.
- REA factory/parameter pass: `GetPluginFactory` is a lazy singleton factory at `0x180041324`. A separate registration routine contains the public parameter names/IDs (`Peak Reduct`, `Gain`, `Comp/Limit`, `Emphasis`, `Meter`, `Power`) and the `Comp`/`Limit` enum labels. The embedded static manifest confirms the automatable order `peak_reduct`, `gain`, `comp_limit`, `emphasis`, `mix`; `power` is the bypass parameter (`bypass_value 0.0`). The runtime path resolves to `JuceVST3Component` -> `UAPW::Application::processBlock` (`0x18004b534`) -> `UAPW::ServerRoot` -> inner vtable `+0x88`; no DSP constants were found in the factory/registration path.

### Stage 116 measurements (48 kHz unless noted)

- **Latency (impulse, Mix=100, Power=On, block-independent):**
  - `44100/512`: `87 samples` = `1.972789 ms`.
  - `48000/64/512/2048`: `87 samples` = `1.8125 ms`.
  - `96000/512`: `119 samples` = `1.239583 ms`.
  - The Stage 115 bypass correlation anomaly (`ÃƒÂ¢Ã¢â‚¬Â°Ã‹â€ 0.383`) is latency, not phase inversion.
- **Peak Reduction ÃƒÆ’Ã¢â‚¬â€ input:** 39 rows, `-40` to `-6 dBFS`.
  - PR `0.25ÃƒÂ¢Ã¢â€šÂ¬Ã¢â‚¬Å“0.5` at low level: `+14.50 dB` applied gain.
  - PR `0.5` at `-20 dBFS`: `+10.78 dB` (Comp) vs `+10.48 dB` (Limit).
  - PR `0.75` at `-20 dBFS`: `-2.48 dB`; PR `1`: Comp `-8.55 dB`, Limit `-12.33 dB`.
  - PR `0` at `-6 dBFS` clips: out `+2.38 dBFS`, THD `-15.02 dB`. Do not use that point as linear.
- **Frequency response, PR Min, `-30 dBFS`:** essentially flat `+14.50 dB` from `50 Hz` to `2 kHz`; `+14.56 dB` at `5 kHz`; `+14.74 dB` at `10 kHz`. PR `0.5` gives slight low-end reduction (`+14.38 dB` at `50 Hz`, `+14.33 dB` at `100 Hz`).
- **Emphasis, PR `0.5`, `-20 dBFS`:** normalized `0` (text `100`) and normalized `0.5` (text `50`) are identical at `1 kHz` (`+14.48 dB`); normalized `1` (text `0`) increases reduction (`+10.78 dB`). At `10 kHz`: `+13.78`, `+13.81`, `+13.41 dB` respectively. UI text is inverted relative to normalized value.
- **Comp vs Limit:** Limit generally produces more reduction at high PR (e.g. PR `1`, `-12 dBFS`: Comp `-14.49 dB`, Limit `-21.33 dB`).
- **Attack/release (1 kHz `recgate`, 48 kHz, block 512, 1 s high tone, `-40 dB` probe):**
  - Attack `t63`: `1.5-3.5 ms`; `t90`: `13-40 ms`.
  - Release `t63`: `115-175 ms`; `t90`: `404-1030 ms`.
  - PR `0.5` Comp: `t63 175.25 ms`, `t90 1030 ms`; PR `1` Limit: `t63 119 ms`, `t90 404.25 ms`.
  - Release is multi-stage/program-dependent; `t50` uses a 50 ms guard after gate-off.

### Parameter notes

- `Peak Reduct` and `Gain` are normalized 0..1; low values display as `Min`.
- `Gain = 0` mutes output; do not use it as a neutral reference.
- `Mix = 0` is clean bypass; `Mix = 1` is fully processed.
- `Emphasis` text is inverted: normalized `0` ÃƒÂ¢Ã¢â‚¬Â Ã¢â‚¬â„¢ text `100`, `0.5` ÃƒÂ¢Ã¢â‚¬Â Ã¢â‚¬â„¢ `50`, `1` ÃƒÂ¢Ã¢â‚¬Â Ã¢â‚¬â„¢ `0`.
- `Emphasis` appears stepped/quantized: normalized `0` and `0.5` produce identical 1 kHz results in the tested state.

### APEX core calibration (Stage 116, header harness)

- Measured target and APEX core were rendered with the same `1 kHz`, `-40..-6 dBFS`,
  PR/Comp/Limit grid. Static applied-gain error improved from mean `6.737 dB` / max
  `14.556 dB` to mean `0.112 dB` / max `0.488 dB`.
- Latency now matches `87` samples at `44.1/48 kHz` and `119` at `96 kHz`.
- Envelope: PR `0.5` Comp attack `a63 4.19 ms`, `a90 41.23 ms`; release
  `t50 98.21 ms`, `t63 181.69 ms`, `t90 1042.98 ms` (target `88.25/175.25/1030 ms`).
- Emphasis error is within `0.42 dB` across `1/10 kHz`, normalized `0/0.5/1`.
- Optional Color THD at PR `0.5`, `1 kHz`: `-53.3/-50.1/-48.1 dB` at `-20/-12/-6 dBFS`
  (target about `-49 dB`); Color-off remains clean.
- Core CPU is `50.54 ns/sample` at 48 kHz (about `385x` realtime); NaN/Inf/overload
  stress test remains finite.
- Evidence: `research/la2a-silver/evidence/stage116/opto_core_*.json`.

### Blockers / gaps

- No official **REA Audio add-on** found. REA itself works, but the audio-specific add-on is absent; private Drive folder is inaccessible without user access.
- Historical `APEX-Opto2A-Silver-REA-Stage*.zip` and `APEX-Silver-Stage108-CaptureKit.zip` still not found locally.
- WSL2 is not installed; not needed for the working Windows-native path.
- The full 44-experiment matrix remains.
- The calibrated APEX core was tested through the standalone header harness; the full JUCE/VST3 build and DAW regression suite have not been rebuilt yet.
- Prior 11,010-entry function inventory is still unverified and must not be treated as DSP ground truth.

## NEXT_TASK

See `NEXT_TASK.md`. Immediate: build the full APEX plugin against the calibrated core, run the DAW regression suite, and tune residual attack/release/THD differences.
