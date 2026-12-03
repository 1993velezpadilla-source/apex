# CHATGPT_HANDOFF

Read this first when resuming in ChatGPT.

## Where we are
Stage 116 is **measurement complete** for latency, Peak Reduction × input, Emphasis,
Comp/Limit, frequency response, and attack/release. REA `6.10.1` + Ghidra `12.2` is now
**online on Windows** and has analyzed the real target DLL. Stage 115 native audio capture
remains valid.

## What changed vs Stage 115
- REA Portable is no longer missing. Certified artifact was recovered and hash-verified.
- Windows-native stack: portable Node `24.22.3`, Temurin JDK `25.0.5.1+2`, Ghidra `12.2`.
- REA analyzed the licensed DLL: `25981` procedures, `15817` strings, image base
  `0x180000000`; PE exports `ExitDll`, `GetPluginFactory`, `InitDll`.
- Stage 116 numeric sweeps and a REA exchange bridge were created.
- `GetPluginFactory` is a lazy singleton factory; a separate registration routine contains
  public parameter names/IDs and the `Comp`/`Limit` enum labels. The embedded manifest
  confirms automatable order `peak_reduct`, `gain`, `comp_limit`, `emphasis`, `mix`;
  `power` is bypass. No DSP constants yet.
- APEX source at HEAD is still a clean-room zero-latency model; measured target latency is
  87 samples at 44.1/48 kHz and 119 at 96 kHz. DSP calibration is the remaining work.

## Hard facts to reuse (do not re-derive)
- Plugin: `UADx LA-2A Silver Compressor` v1.3.16, UID
  `VST3-UADx LA-2A Silver Compressor-87a40868-f6829d4b`, stereo 2/2, 2088 params.
- Target DLL SHA-256: `34dc07f577e2aeb955578ce04966d885cc51745fda871d5df28311f572fc6783`
  (`11493672` bytes).
- Latency: `87 samples` at 44.1/48 kHz; `119 samples` at 96 kHz. Block-independent.
  This explains the old bypass correlation `≈0.383`.
- `Mix=0` = true bypass. `Gain=0` = muted. `Peak Reduct=0`/low `Gain` show as `Min`.
- PR `0.25–0.5` ≈ `+14.5 dB` at low input. PR `0.5` at `-20 dBFS`: Comp `+10.78 dB`,
  Limit `+10.48 dB`. PR `1` at `-12 dBFS`: Comp `-14.49 dB`, Limit `-21.33 dB`.
- Frequency response is flat within `±0.25 dB` (50 Hz–10 kHz); `+0.24 dB` lift at 10 kHz.
- Emphasis text is inverted: normalized `0` → text `100`, `0.5` → `50`, `1` → `0`.
  Normalized `0` and `0.5` are identical at 1 kHz; normalized `1` increases 1 kHz reduction.
- Attack `t63` about `1.5-3.5 ms`, `t90` about `13-40 ms`. Release `t63` about
  `115-175 ms`, `t90` about `404-1030 ms`; multi-stage/program-dependent.
- iLok: `Teletronix LA-2A Leveler Collection` and `LA-2A Tube Compressor` are authorized.

## What is still missing (ask the user)
- **REA Audio add-on** — REA CLI/Ghidra works, but the audio-domain add-on is absent.
- Historical archives `APEX-Opto2A-Silver-REA-Stage*.zip` and
  `APEX-Silver-Stage108-CaptureKit.zip`.
- The full 44-experiment matrix.

## Next executable step
Stage 116 item 5 and the factory/parameter-registration pass are complete. Next: follow
parameter storage into the DSP processing code for constants, then fit the static curve +
attack/release + emphasis model. Keep raw code/strings local.
