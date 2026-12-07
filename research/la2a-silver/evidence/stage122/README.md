# Stage 122 Evidence

Sanitized REA research, zero-latency experiment, and performance evidence. Raw
disassembly and proprietary strings remain local.

## Contents

- `rea_summary.json` - REA 6.10.1 / Ghidra 12.2 searches, xrefs, decompile, and findings.
- `zero_latency_experiment.json` - rejected instantaneous-detector experiment.
- `performance_compare.json` - Silver host render vs APEX core timing.

## Key results

- REA string pass: `UASrv` is a property/network server (97 hits), not audio DSP.
  `UAPW` has 523 wrapper hits. The wrapper optionally loads a separate UAD2Lib DLL
  for hardware mode. No actionable DSP constants recovered; behavioral calibration
  remains primary.
- Zero-latency instantaneous static-table fast target was tested and rejected: it
  worsened PR 1.0 Limit to `-11.46/-10.62 dB` and PR 0.5 Comp to `-21.12 dB`.
  Stage 121 zero-latency behavior retained.
- Silver host offline render: `29.7-32.0x` realtime. APEX core: `~393x` realtime,
  `52.97 ns/sample` (core-only, not directly comparable).
- Stage 121 GitHub-hosted `apex-compressor-core` workflow passed
  (push `47217630564`, dispatch `47217653954`).
