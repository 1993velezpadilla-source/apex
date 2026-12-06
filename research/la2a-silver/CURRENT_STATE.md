# APEX Research - LA-2A Silver Current State

Historical snapshot updated 2026-12-04 for Stage 126.1. For the current direct
UADx Silver capture, Stage180 comparison, and residual findings, see
`STAGE182_DIRECT_SILVER_CALIBRATION.md` and `evidence/stage182-final/`.

## Branch and status

- Repository: https://github.com/1993velezpadilla-source/apex
- Branch: `research/stage116-la2a-silver-rea-bridge`
- Stage 126.1 code commit: `9d9af65`; prior Stage 126 base `b5aee2d`.
- Accepted optical baseline is preserved: static mean `0.112 dB`, static max
  `0.492 dB`, PR 1.0 Limit Color-off recgate `-20.13 dB` (`r=0.9952`),
  latency `87/87/119`, zero-latency monitoring `0`, core about `53 ns/sample`.
- This historical Stage126.1 snapshot recorded Color off as the production default.
  At current HEAD, `OptoParameters::colorEnabled` and the `opto.color` parameter
  initialize to on; the current state is documented and measured in Stage182.

## Stage 126.1 measurement lab repair

The previous harmonic campaign used 24-bit PCM WAV exports. Any compressor output
above 1.0 was clipped by the file writer, not by the compressor. Stage 126.1
replaced both exporters with IEEE float32 PCM (WAV format 3):

- `tools/apex-vst3-lab/main.cpp`: float32 stereo WAV writer; no normalization or
  clamping; summary and WAV now preserve samples above 0 dBFS.
- `tools/apex-analysis/opto-wav-compare.cpp`: float32 output; reads float, 16-bit,
  24-bit and 32-bit PCM.
- `tools/apex-analysis/fingerprint.mjs`: float32/64 support, stereo channels,
  peak/RMS/dBFS, DC, integer full-scale detection, Nyquist exclusion, optional
  sample latency alignment, H2-H15 amplitudes and relative phases.
- Validation: synthetic float WAV at peak `3.505 dBFS` with known H2/H3 recovered
  H2 `-40.00 dB`, H3 `-46.02 dB`, zero full-scale integer samples.
- Host validation: Silver 1 kHz -6 dBFS captured wet peak `1.686`; summary and
  WAV both give H2 `-28.72 dB`.

## Corrected harmonic facts

Stage 126 values for PR0 1 kHz were invalidated by integer clipping:

| Case | Old Silver H2 | Corrected Silver H2 | Corrected Silver H3 | APEX H2 | APEX H3 |
|---|---:|---:|---:|---:|---:|
| PR0, 1 kHz, -12 dBFS | `-77.91` | `-57.95` | `-38.72` | `-58.01` | `-38.20` |
| PR0, 1 kHz, -6 dBFS | `-35.10` | `-28.72` | `-15.32` | `-29.67` | `-18.26` |
| PR1 Limit, 1 kHz, -12 dBFS | n/a | `-36.66` | `-49.66` | `-37.67` | `-52.24` |

Fresh float PR sweep at 1 kHz, -12 dBFS:

| PR | Mode | Silver H2 | APEX H2 | Silver H3 | APEX H3 |
|---:|---|---:|---:|---:|---:|
| 0 | Comp | `-57.95` | `-58.01` | `-38.72` | `-38.20` |
| 0.25 | Comp | `-57.27` | `-54.58` | `-39.40` | `-39.20` |
| 0.50 | Comp | `-50.47` | `-50.96` | `-57.21` | `-58.02` |
| 0.75 | Comp | `-49.78` | `-50.06` | `-55.52` | `-56.91` |
| 1.0 | Comp | `-30.04` | `-31.48` | `-43.80` | `-39.28` |
| 1.0 | Limit | `-36.66` | `-37.67` | `-49.66` | `-52.24` |

The PR0 -6 dBFS discrepancy is resolved: the real Silver H2 is `-28.72 dB`,
not `-35.10 dB`. APEX is within `0.95 dB` for H2 and `2.94 dB` for H3.

## Accepted Color changes

- Post-gain level-dependent soft clip for measured high-level saturation:
  knee `1.30`, softness `0.03`, bias `0.08`, smoothed makeup up to `0.30` when
  `output envelope > 1.0`. This is Color-on only and inactive below the knee.
- Bias model:
  `0.005 + 0.085*pr^3 + 0.030*exp(-((pr-0.5)/0.18)^2) + 0.060*pr^8`;
  PR-dependent drive cap `28` (Stage 126 used `40`).
- Color-on full-file 1 kHz null after gain-free comparison:
  PR0 -12 `-32.47 dB`, PR0 -6 `-21.05 dB` (was about `-16.1 dB`),
  PR0.25 `-32.83`, PR0.5 `-28.60`, PR0.75 `-30.10`,
  PR1 Comp `-25.80`, PR1 Limit `-21.45`.
- PR1 Limit recgate Color-on improved from `-13.74` to `-15.25 dB` (correlation
  `0.9852`); Color-off remains `-20.13 dB`. The recgate residual is dominated by
  compression envelope/timing, not H2 amplitude. Do not trade the optical baseline
  for this extreme case.

## Remaining measured gaps

- PR0 level sweep shows target H2 cancellation at -9 dBFS (`-39.45 dB`) that the
  single asymmetric stage does not reproduce (`-30.58 dB`).
- At 100 Hz / PR0.5 the target H3 is about 14 dB above APEX; at 5 kHz it is about
  11 dB below APEX. This is a frequency-dependent nonlinear/optical interaction,
  not a flat Color curve error.
- PR1 Limit target H4-H7 are 23-48 dB above APEX.
- Color-on at PR1 Limit recgate still trails Color-off.
- No authorized dry vocal corpus; ABX/listening remains pending, not fabricated.
- Android ARM64 not qualified; complete-plugin like-for-like CPU comparison not
  measured.

## Certification

- Standalone MSVC DSP tests: 11/11 PASS after Stage 126.1 changes.
- Core benchmark Color off: average `53.50 ns/sample`, max `58.27 ns/sample`,
  zero deadline overruns. Color on: average `94.60 ns/sample`, max `114.53`,
  zero overruns.
- Stage 126.1 evidence: `evidence/stage126_1/summary.json`,
  `synthetic_float_validation.json`, `host_float_validation.json`,
  `pr_grid_compare.json`, `level_compare_selected.json`,
  `freq_compare_selected.json`, `bench_s1261.json`,
  `bench_color_s1261.json`.
- Core CI on `9d9af65`: PASS (`47283828184`, MSVC + ASAN/UBSAN).
- Windows Debug+Release integration on `9d9af65`: PASS (`47283828137`, both
  live APEX Native host jobs and project state).
- Broad Windows Release: PASS after retry (`47321206035`, 53m, complete suite).
  The earlier attempt failed only in the unrelated plugin-sandbox milestone test.
- Repository checks PASS (`47321206115`).
- Windows CI gates are green on `44cf001`; overall not FULL GREEN: core, Debug+Release integration, broad
  Release suite, repository checks. External gates (authorized-vocal ABX, Android
  ARM64, complete-plugin CPU comparison) remain pending.
