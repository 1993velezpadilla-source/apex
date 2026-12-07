# Stage 126.1 evidence

Sanitized numeric evidence only. Raw WAVs and proprietary audio remain local.

- `summary.json`: corrected harmonic, null, level and frequency results.
- `synthetic_float_validation.json`: known float signal above 0 dBFS; H2 `-40.00`,
  H3 `-46.02`, no integer full-scale samples.
- `host_float_validation.json`: Silver float capture at PR0 1 kHz -6 dBFS; wet peak
  `1.686`; summary/WAV H2 `-28.72`.
- `pr_grid_compare.json`: 1 kHz, -12 dBFS, PR 0/0.25/0.5/0.75/1.0 Comp/Limit.
- `level_compare_selected.json`: PR0 1 kHz -3 to -40 dBFS selected points.
- `freq_compare_selected.json`: 100/1k/5k/10k Hz spot checks.
- `bench_s1261.json`, `bench_color_s1261.json`: Color off/on core benchmark.

Stage 126 24-bit H2/H3 values are invalid; see `FINAL_SONIC_QUALIFICATION.md`.
