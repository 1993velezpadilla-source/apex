# NEXT_TASK — Stage 116

Owner: OpenCode (local Windows) + ChatGPT.

## Goal
Turn the Stage 115 single-point captures into a characterized transfer model of the
UA LA-2A Silver, and use it to refine the APEX Opto 2A Silver DSP.

## Ordered tasks

1. **Latency quantification** — measure group delay / PDC of the plugin at
   44.1/48/96 kHz using an impulse through the host with `Mix=100` and `Power=On`.
   Resolve the ≈0.383 correlation seen in bypass.
2. **Static curve sweep** — Peak Reduction × input level grid (e.g. PR ∈ {0,0.25,0.5,0.75,1},
   input ∈ {−40,−30,−20,−12,−6 dBFS}) at 1 kHz; record gain reduction, THD, output RMS.
3. **Emphasis sweep** — Emphasis ∈ {0,0.5,1} with the same grid; separate sidechain
   coloration from gain reduction.
4. **Comp/Limit** — A/B the two modes at matched gain reduction; record ratio, knee, attack.
5. **Attack/release** — step and burst tests with a −40 dB probe; extract τ_attack and
   multi-stage release constants.
6. **Frequency response / phase** — log-sweep through `Mix=100`, Peak Reduction Min, Gain 0.5.
7. **Copy the Stage 107/108 experiment matrix** if the checkpoint archives are recovered;
   otherwise reconstruct 44 deterministic experiments matching the protocol list.
8. **APEX DSP model** — fit an opto (T4) model: static curve + program-dependent release,
   harmonic coloration, emphasis; validate against measured data with null/THD tests.
9. **Repo hygiene** — publish only own code + numeric measurements. Never commit
   proprietary DLLs, lunacomponent bundles, WAV renders of commercial plugins, licenses,
   or iLok data.

## Required before remaining static work
- Obtain a working **REA Portable** build + add-ons (not present on the machine).
- Obtain historical Stage 99–114 archives if available (ChatGPT Library).
