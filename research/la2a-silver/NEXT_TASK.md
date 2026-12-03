# NEXT_TASK Ã¢â‚¬â€ Stage 116+

Owner: OpenCode (local Windows) + ChatGPT.

## Goal
Complete the measurable LA-2A Silver model and connect the static REA evidence to the
APEX Opto 2A Silver DSP without publishing proprietary artifacts.

## Status

| # | Task | Status |
|---:|---|---|
| 1 | Latency quantification (44.1/48/96 kHz) | **COMPLETE** |
| 2 | Static curve sweep (Peak Reduction Ãƒâ€” input) | **COMPLETE** |
| 3 | Emphasis sweep | **COMPLETE** |
| 4 | Comp/Limit A/B | **COMPLETE** |
| 5 | Attack/release step tests | **COMPLETE** |
| 6 | Frequency response / phase | **COMPLETE** (magnitude; latency separated) |
| 7 | 44-experiment matrix | **PENDING** (archives still missing) |
| 8 | APEX DSP model / fit | **IN PROGRESS** (core calibrated; full plugin pending) |
| 9 | Repo hygiene | **ONGOING** |
| 10 | REA bridge + static target analysis | **COMPLETE** |
| 11 | REA factory + parameter registration pass | **COMPLETE** |
| 12 | APEX core latency/static/ballistics/emphasis/color calibration | **COMPLETE** (header harness) |
| 13 | Silver H2-H10 harmonic grid | **COMPLETE** (22 runs) |
| 14 | Dynamic release vs compression duration | **COMPLETE** (0.1-30 s) |
| 15 | Attack/release vs input level | **COMPLETE** (-30 to -6 dBFS) |
| 16 | Zero-latency mode | **COMPLETE** (null matches aligned reference) |
| 17 | 44.1-192 kHz / 32-2048 buffer benchmark | **COMPLETE** (zero overruns, header core) |
| 18 | Synthetic audio null comparisons | **COMPLETE** (sine/recgate; no music corpus) |

## Immediate ordered tasks

1. **REA DSP constants** Ã¢â‚¬â€ follow the registered parameter storage into the processing code
   and locate DSP-side constants; save only APEX-owned summaries, not proprietary code.
2. **DSP model** Ã¢â‚¬â€ fit static curve + attack/release + harmonic coloration + emphasis;
   validate with null/THD tests against the measured data.
3. **Publish** Ã¢â‚¬â€ commit `tools/apex-analysis`, `tools/apex-rea-bridge`, Stage 116 evidence,
   and updated continuity docs. Never publish DLLs, WAV renders, licenses, or iLok data.

Attack/release is complete: `t63` about `1.5-3.5 ms`, `t90` about `13-40 ms`; release
`t63` about `115-175 ms`, `t90` about `404-1030 ms`. See `evidence/stage116/ar.json`.

APEX core is now calibrated against the Stage 116 static/emphasis data: latency `87/87/119`,
static mean error `0.111 dB`, max `0.488 dB`. Stage 117 added harmonics, duration/level
dynamics, zero-latency mode, performance benchmarks, and synthetic null comparisons.
The full plugin build and DAW regression suite remain blocked by endpoint protection.

## Constraints
- Do not install REAPER.
- Do not modify the installed plugin bundle.
- Keep raw WAVs and disassembly local; publish only numeric measurements and APEX code.
- REA Audio add-on is still missing; ask the user if audio-domain add-on features are required.
