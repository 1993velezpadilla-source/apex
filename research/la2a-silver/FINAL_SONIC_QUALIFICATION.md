# APEX Opto 2A Silver - Final Sonic Qualification

Updated 2026-12-04, Stage 126.1. This report distinguishes measured results,
inferred behavior, rejected hypotheses and pending subjective validation.

This qualification is the historical Stage126.1 snapshot. Later direct UADx Silver
captures and Stage180 comparisons are documented in
`research/la2a-silver/STAGE182_DIRECT_SILVER_CALIBRATION.md`.

## Measurement-lab correction

Stage 126 used 24-bit PCM WAV captures. Signals above 0 dBFS were clipped by the file
writer, not by the compressor. All Stage 126 harmonic values affected by integer
clipping are explicitly invalidated here.

Stage 126.1 replaces both exporters with IEEE float32 WAV and validates the chain:

- A synthetic 1 kHz float signal at peak `3.505 dBFS`, with known H2/H3, is recovered
  as H2 `-40.00 dB` and H3 `-46.02 dB`; zero integer full-scale samples.
- A fresh Silver capture with wet peak `1.686` preserves the summary H2 `-28.72 dB`.
- The fingerprint tool reports format, peak/RMS, DC, full-scale integer samples,
  Nyquist-limited harmonics and relative phase.

## Corrected harmonic DNA

| Case | Silver H2 | APEX H2 | Silver H3 | APEX H3 |
|---|---:|---:|---:|---:|
| PR0, 1 kHz, -12 dBFS | `-57.95` | `-58.01` | `-38.72` | `-38.20` |
| PR0, 1 kHz, -6 dBFS | `-28.72` | `-29.67` | `-15.32` | `-18.26` |
| PR0.5 Comp, 1 kHz, -12 dBFS | `-50.47` | `-50.96` | `-57.21` | `-58.02` |
| PR0.75 Comp, 1 kHz, -12 dBFS | `-49.78` | `-50.06` | `-55.52` | `-56.91` |
| PR1 Comp, 1 kHz, -12 dBFS | `-30.04` | `-31.48` | `-43.80` | `-39.28` |
| PR1 Limit, 1 kHz, -12 dBFS | `-36.66` | `-37.67` | `-49.66` | `-52.24` |

Stage 126's claimed PR0 -6 discrepancy of `38 dB` was a clipping artifact. The real
gap at PR0 -6 is H2 `0.95 dB` and H3 `2.94 dB`. At PR0 -12, H2 is `0.06 dB` and H3
is `0.52 dB` from the target.

## Accepted implementation

- Optical detector, gain cell, lookahead, latency and monitoring behavior are
  unchanged from the accepted Stage 126 baseline.
- Color bias:
  `0.005 + 0.085*pr^3 + 0.030*exp(-((pr-0.5)/0.18)^2) + 0.060*pr^8`.
- Color output stage: envelope-smoothed post-gain soft clip, knee `1.30`,
  softness `0.03`, bias `0.08`, makeup up to `0.30` when the output envelope
  exceeds `1.0`. Color-off never enters this path.
- PR1 Limit Color-on recgate improved from `-13.74` to `-15.25 dB` with the
  balanced drive cap; Color-off recgate remains `-20.13 dB`, so the production
  default is unchanged.

## Independent validation

- Static mean `0.112 dB`, max `0.492 dB` preserved.
- Reference latency `87/87/119`; zero-latency monitoring `0` samples.
- Color-on 1 kHz full-file null: PR0 -12 `-32.47 dB`, PR0 -6 `-21.05 dB`,
  PR0.25 `-32.83`, PR0.5 `-28.60`, PR0.75 `-30.10`, PR1 Comp `-25.80`,
  PR1 Limit `-21.45`.
- Color-off PR1 Limit recgate remains the reference-calibrated `-20.13 dB`.
- Performance: Color off about `53.5 ns/sample`; Color on about `94.6 ns/sample`;
  zero deadline overruns.

## Remaining measurable gaps

- At PR0 -9 dBFS the target H2 falls to `-39.45 dB` (cancellation), while the
  single-stage APEX model gives `-30.58 dB`.
- At 100 Hz / PR0.5, target H3 is about 14 dB above APEX; at 5 kHz it is about
  11 dB below APEX. This is frequency-dependent optical/color interaction.
- PR1 Limit target H4-H7 are 23-48 dB above APEX.
- Color-on PR1 Limit recgate trails Color-off by about 4.9 dB. Residual attribution
  points to compression envelope/timing, not H2 amplitude.
- No authorized dry vocal corpus is available. A randomized, level-matched,\n  latency-corrected ABX/preference lab is prepared in\n  `tools/apex-analysis/abx-lab.mjs`; listening is pending and not fabricated.
- Android ARM64 is not qualified; direct complete-plugin CPU comparison is pending.

## REA exit assessment

Stage 126.1 found no new actionable DSP constant in the targeted analog search.
Wrapper/string work was not repeated. Behavioral float measurement is the primary
calibration source. Further proprietary reverse engineering is not justified for
the remaining gaps unless a specific multi-stage/frequency-dependent hypothesis is
tested behaviorally first.

## Certification status

Standalone MSVC tests: 11/11 PASS. Hosted core CI `47283828184` PASS (MSVC +
ASAN/UBSAN). Hosted Windows Debug+Release integration `47283828137` PASS (live APEX
Native host and project state). Broad Windows Release `47321206035` PASS after a
retry; the first attempt failed only in the unrelated plugin-sandbox milestone test.
Repository checks `47321206115` PASS. Windows CI gates are green on `44cf001`;\noverall certification is not FULL GREEN until the external gates pass.
Authorized-vocal ABX, Android ARM64 and complete-plugin CPU comparison remain
external pending gates.
