# Stage 118 Evidence

Sanitized Stage 118 adaptive-engine evidence. No WAV renders, plugin binaries, or
disassembly are published.

## Contents

- `opto_core_calibrated.json` - adaptive core static/envelope/level-envelope/zero-latency/CPU/stability harness.
- `opto_core_comparison.json` - adaptive core vs Silver static/envelope error.
- `opto_bench.json` - adaptive core timing across 44.1-192 kHz and 32-2048 buffers.
- `audio_compare.json` - adaptive core vs Silver synthetic sine/recgate nulls, reference and zero-latency, Color off/on.

## Verified Stage 118 results

- Adaptive attack uses input-dependent interpolation between Stage 117 measured points.
- Adaptive release uses a held release driver and measured gain-reduction-dependent interpolation.
- Static grid: mean absolute error `0.114 dB`, max `0.487 dB`.
- Level envelope after adaptation:
  - PR 0.5 Comp: -20 dBFS `a90 122 ms`, `r90 1339 ms`; -6 dBFS `a90 23 ms`, `r90 807 ms`.
  - PR 1.0 Limit: -20 dBFS `a90 24 ms`, `r90 491 ms`; -6 dBFS `a90 32 ms`, `r90 274 ms`.
- Zero-latency mode reports `0`; reference mode `87/87/119`.
- Same-machine Stage 117 vs Stage 118 core benchmark: `62.45` vs `62.28 ns/sample` mean; no regression. Absolute machine state is slower than the earlier `49.5-52.4` run.
- Synthetic nulls: PR 0.5 Comp sine `-23.36 dB` (Color on `-23.68`), PR 1.0 Limit sine `-27.46 dB` (Color on `-28.71`), PR 0.5 Comp recgate `-25.84 dB` (Color on `-26.33`), PR 1.0 Limit recgate `-11.23 dB` (Color on `-13.10`).

## Engineering target status

- PR 1.0 Limit recgate target was `-25 dB`; achieved `-13.10 dB` with Color on. Target not met.
- The remaining residual is concentrated in the attack segment; steady compressed high-level residual is about `-30 dB`.
- Full JUCE/VST3 build and DAW regression remain blocked by endpoint protection and missing JUCE materialization.
