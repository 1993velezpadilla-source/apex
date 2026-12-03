# Stage 119 Evidence

Sanitized high-resolution attack analysis. No raw WAVs, plugin binaries, or disassembly
are published.

## Contents

- `attack_hr.json` - 5 kHz recgate, 0.2 ms RMS window, target vs Stage 118 baseline core.
- `attack_1k.json` - 1 kHz recgate, 0.5 ms RMS window, target vs baseline core.
- `attack_residual.json` - peak/timing and segment attribution for PR 1.0 Limit recgate.
- `audio_compare.json` - baseline nulls (Color off/on, reference/zero-latency).
- `opto_core_calibrated.json` / `opto_core_comparison.json` - preserved Stage 118 baseline.
- `opto_bench.json` - same-machine Stage 118 timing.

## Verified findings

- The PR 1.0 Limit recgate residual is concentrated at the first ~1–2 ms of attack.
- Reference peak at 502.5 ms is `0.3435`; baseline APEX peak at 502.0 ms is `0.7971`.
- Reference attack `t63` is `3.17 ms` (0.5 ms window); baseline core is about `1.5 ms`.
- Steady compressed high-level residual is about `-30 dB`; release residual is about `-27 dB`.
- The initial transient is real waveform overshoot, not a measurement-window artifact.

## Tested and rejected attack models

- Slowing the fast attack stage to 2 ms: Color-on null `-13.92 dB`, Color-off `-5.66 dB`;
  large overshoot remains and the default path regresses.
- Three-stage attack (0.2 ms + 3 ms + 21 ms): Color-on `-13.84 dB`, Color-off `-8.99 dB`;
  default path regresses.
- Stage 118 baseline retained. No Stage 119 DSP change was accepted.

## Preserved baseline

- Static mean `0.114 dB`, max `0.487 dB`.
- Reference latency `87/87/119`; zero-latency `0`.
- Core harness `51.91 ns/sample`; block benchmark mean `55.2 ns/sample`, zero overruns.
- Nulls: PR 0.5 Comp sine `-23.36 dB`, PR 1.0 Limit sine `-27.46 dB`,
  PR 0.5 Comp recgate `-25.84 dB`, PR 1.0 Limit recgate `-11.23 dB`
  (Color on `-13.10 dB`).
