# NEXT_TASK — Stage 116+

Owner: OpenCode (local Windows) + ChatGPT.

## Goal
Complete the measurable LA-2A Silver model and connect the static REA evidence to the
APEX Opto 2A Silver DSP without publishing proprietary artifacts.

## Status

| # | Task | Status |
|---:|---|---|
| 1 | Latency quantification (44.1/48/96 kHz) | **COMPLETE** |
| 2 | Static curve sweep (Peak Reduction × input) | **COMPLETE** |
| 3 | Emphasis sweep | **COMPLETE** |
| 4 | Comp/Limit A/B | **COMPLETE** |
| 5 | Attack/release step tests | **COMPLETE** |
| 6 | Frequency response / phase | **COMPLETE** (magnitude; latency separated) |
| 7 | 44-experiment matrix | **PENDING** (archives still missing) |
| 8 | APEX DSP model / fit | **PENDING** |
| 9 | Repo hygiene | **ONGOING** |
| 10 | REA bridge + static target analysis | **COMPLETE** |
| 11 | REA factory + parameter registration pass | **COMPLETE** |

## Immediate ordered tasks

1. **REA DSP constants** — follow the registered parameter storage into the processing code
   and locate DSP-side constants; save only APEX-owned summaries, not proprietary code.
2. **DSP model** — fit static curve + attack/release + harmonic coloration + emphasis;
   validate with null/THD tests against the measured data.
3. **Publish** — commit `tools/apex-analysis`, `tools/apex-rea-bridge`, Stage 116 evidence,
   and updated continuity docs. Never publish DLLs, WAV renders, licenses, or iLok data.

Attack/release is complete: `t63` about `1.5-3.5 ms`, `t90` about `13-40 ms`; release
`t63` about `115-175 ms`, `t90` about `404-1030 ms`. See `evidence/stage116/ar.json`.

APEX source inspected at HEAD: `My DAW/DAW_Core/Source/CompressorCore/ApexOptoLevelerCore.h`
is a clean-room zero-latency model. Its parameter order and threshold/ratio/ballistics differ
from the measured Silver; calibration is still required.

## Constraints
- Do not install REAPER.
- Do not modify the installed plugin bundle.
- Keep raw WAVs and disassembly local; publish only numeric measurements and APEX code.
- REA Audio add-on is still missing; ask the user if audio-domain add-on features are required.
