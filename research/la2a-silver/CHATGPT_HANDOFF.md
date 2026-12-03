# CHATGPT_HANDOFF

Read this first when resuming in ChatGPT.

## Where we are
Stage 115 is **complete**: the licensed UA LA-2A Silver has been executed natively and
headlessly on the Lenovo Legion Go, and real audio has been rendered and measured. See
`CURRENT_STATE.md`, `DSP_EVIDENCE.json`, `BENCHMARKS.json`.

## What changed vs prior ChatGPT work
- Previous blocker: the plugin could not run (Linux/CI had no licensed Windows host).
- Now solved locally with a JUCE 8.0.6 VST3 console host (`tools/apex-vst3-lab`).
- Do not redo the static inventing of "DSP functions" from the 11,010-entry inventory; it is
  unverified and may contain invalid instructions.

## Hard facts to reuse (do not re-derive)
- Plugin: `UADx LA-2A Silver Compressor` v1.3.16, UID
  `VST3-UADx LA-2A Silver Compressor-87a40868-f6829d4b`, stereo 2/2, 2088 parameters.
- Key params: `Peak Reduct`, `Gain`, `Comp/Limit`, `Emphasis`, `Meter`, `Mix`, `Power`.
- `Mix=0` = true bypass. `Gain=0` = muted. `Peak Reduct=0`/low `Gain` show as `Min`.
- Measured: coloration (+14.51 dB, THD 0.23%) at Peak Reduct Min / Gain 0.5; identical at
  44.1 and 48 kHz. Release data in `DSP_EVIDENCE.json`.
- iLok: `Teletronix LA-2A Leveler Collection` and `LA-2A Tube Compressor` are authorized.

## What is still missing (ask the user)
- **REA Portable** and its add-ons are NOT on the machine. Without it, REA-based static/audio
  tooling cannot proceed. Do not pretend it exists.
- Historical archives `APEX-Opto2A-Silver-REA-Stage*.zip` and
  `APEX-Silver-Stage108-CaptureKit.zip` were not found locally. If they exist only in ChatGPT
  Library, list exactly which are missing.
- Ghidra 12.2 is not installed.

## Next executable step
Stage 116 item 1: quantify plugin latency (impulse + `Mix=100`), then run the Peak
Reduction × input-level sweep. Keep all outputs numeric and reproducible; never commit
proprietary binaries, licenses, or plugin audio renders.
