# APEX Research — LA-2A Silver Native Capture

Continuity folder shared between OpenCode (local Windows) and ChatGPT.

## CURRENT_STATE

- **Stage:** 115 — COMPLETE (first real, verifiable audio capture of the licensed UA LA-2A Silver on the Lenovo Legion Go).
- **Date:** 2026-12-03
- **Host:** Lenovo Legion Go, Windows 11 Home x64 (build 10.0.26200), no VM.
- **Repository:** https://github.com/1993velezpadilla-source/apex
- **Branch:** `research/stage115-la2a-silver-native-capture` (this branch).
- **Base commit:** `1667dac` (`Persist clip Normalize state across project reload`).

### Verified facts (this session)

| Item | Result |
|---|---|
| UA LA-2A Silver VST3 path | `C:\Program Files\Common Files\VST3\uaudio_teletronix_la-2a_silver.vst3` |
| Plugin class | `UADx LA-2A Silver Compressor` |
| Manufacturer / version | `Universal Audio (UADx)` / `1.3.16` |
| Plugin UID | `VST3-UADx LA-2A Silver Compressor-87a40868-f6829d4b` |
| Main parameters exposed | `Peak Reduct`, `Gain`, `Comp/Limit`, `Emphasis`, `Meter`, `Mix`, `Power` (2088 total) |
| Bus layout | 2 in / 2 out (stereo) |
| iLok | 14 auth chains; `Teletronix LA-2A Leveler Collection` **Authorized**, `LA-2A Tube Compressor` **Authorized** |
| Headless instantiation | **PASS** (JUCE 8.0.6 `ApexVst3Lab` host) |
| Real audio render | **PASS** (44.1 kHz and 48 kHz) |

### Stage 115 measurements (48 kHz, 512-frame blocks, 1 kHz sine, −20 dBFS)

- **Bypass reference** (`Mix=0`): wet RMS `0.0707107` = dry RMS, THD `1.5e-8` (−156 dB) → true bypass.
- **Coloration, Peak Reduction = Min, Gain = 0.5:** wet/dry RMS ratio `5.31458` (+14.51 dB), THD `0.002324` (−52.68 dB ≈ 0.23 %). Identical at 44.1 kHz (ratio `5.31458`, THD `0.002324`).
- **Recovery with −40 dB probe after loud tone (Peak Reduction 0.5, Gain 0.5):**
  - 1 s tone: probe at +0.05 s = −1.65 dB, +0.25 s = −1.18 dB, +1 s = −0.54 dB, +5 s = −0.005 dB (relative to fully-recovered probe level).
  - 10 s tone: +0.05 s = −1.81 dB, +0.5 s = −0.98 dB, +1 s = −0.63 dB, +5 s = −0.02 dB.
  - Program dependence is mild but measurable: a longer preceding tone delays recovery slightly.

### Parameter notes

- `Peak Reduct` and `Gain` are normalized 0..1; low values display as `Min`.
- `Gain = 0` (normalized) mutes the output — do **not** use it as a neutral reference.
- `Mix = 0` is a clean bypass (RMS-identical to dry).

### Blockers / gaps

- **REA Portable is NOT present** on this machine or in any local backup located (`C:\`, `E:\`, user profile, OneDrive Desktop). No `REA Portable`, `Craft Anything Portable`, or Ghidra install was found. This must be supplied or re-obtained before REA-driven static analysis can continue. Its absence is recorded in `TOOL_REGISTRY.json`.
- Historical checkpoints `APEX-Opto2A-Silver-REA-Stage*.zip`, `APEX-Silver-Stage108-CaptureKit.zip` were **not found locally**; they may exist only in ChatGPT Library.
- Static function inventory from prior work (11,010 entries) is **not reproduced here** and must not be treated as verified DSP functions.
- A phase/correlation anomaly at `Mix=0` (correlation ≈ 0.383, RMS unchanged) suggests possible plugin latency; not yet quantified.

## NEXT_TASK

See `NEXT_TASK.md`. Immediate: quantize latency, sweep Peak Reduction/Emphasis/Comp-Limit, then reproduce the Stage 107/108 experiment matrix against the native plugin.
