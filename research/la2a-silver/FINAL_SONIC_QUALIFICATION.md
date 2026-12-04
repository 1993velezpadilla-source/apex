# APEX Opto 2A Silver - Final Sonic Qualification

This document closes the LA-2A Silver research campaign. It distinguishes measured
results, inferred behavior, and open subjective validation.

## Verified REA discoveries

- Target VST3 is a JUCE/UAPW wrapper with a UASrv property/network server.
- The wrapper optionally loads a separate UAD2Lib DLL for UAD2 hardware mode.
- No actionable DSP constants were recovered from string-level analysis; behavioral
  measurements are the calibration source. Raw disassembly remains local.

## Behavioral discoveries and implementation

- Static transfer table calibrated from 39 A- sweep rows: mean `0.112 dB`, max `0.492 dB`.
- Reference latency `87/87/119` samples implemented; zero-latency monitoring `0`.
- PR-dependent detector lookahead `round(86 - 36 * peak_reduction)` samples at 48 kHz.
- Adaptive attack/release, optical memory, limit long tail, voicing scaling.
- Host-automatable `opto.monitor` parameter with editor toggle and deferred
  transition while the host reports playback/recording.

## Harmonic DNA (Stage 126)

Fresh authorized Silver sine captures at PR minimum and PR 1.0 Limit, measured with a
new phase-aware H2-H15 fingerprint tool (`tools/apex-analysis/fingerprint.mjs`).

| Case | Silver H2 dB | APEX H2 dB | Silver H3 dB | APEX H3 dB | H3 phase deg (Sil/APEX) |
|---|---|---|---|---|---|
| PR0, 1 kHz, -12 dBFS | -77.9 | -52.7 | -19.4 | -20.4 | 341.1 / 337.5 |
| PR0, 1 kHz, -6 dBFS | -35.1 | -48.3 | -11.3 | -13.5 | 161.0 / 157.5 |
| PR1 Limit, 1 kHz, -12 dBFS | -36.7 | -39.1 | -49.7 | -45.9 | 359.6 / 337.8 |
| PR1 Limit, 1 kHz, -20 dBFS | -31.8 | -38.2 | -37.8 | -43.9 | 347.6 / 337.7 |

Interpretation:
- H3 is matched within 1-4 dB at high levels; phase within about 22 degrees.
- H2 at PR minimum is the main discrepancy: APEX produces 25 dB too much H2 at
  -12 dBFS and 13 dB too little at -6 dBFS. The reference H2 is strongly
  level-dependent, which the fixed-bias asymmetric stage cannot reproduce.
- Color remains optional. Color off is the production default and is the calibrated
  path (`-20.13 dB` dynamic residual).

## Dynamic and latency comparison

- Reference dynamic residual PR 1.0 Limit recgate: `-20.13 dB` (Color off),
  correlation `0.9952`.
- Zero-latency PR 1.0 Limit: `-11.31/-13.19 dB` (causal limit acknowledged).
- Attack segment `-13.5 dB`; sustained `-29.8 dB`; release `-26.3 dB`; probe `-31.5 dB`.

## Performance

- Silver offline host render: `29.7-32.0x` realtime (full wrapper).
- APEX core: `52.97 ns/sample` (`~393x` realtime core-only), zero overruns.
- Like-for-like complete-plugin CPU comparison remains unmeasured.

## Windows certification

- Standalone MSVC DSP tests 11/11 PASS.
- Core CI PASS: `47217630564`, `47217653954`, `47241027558`, `47273440348`.
- Full APEX Windows Debug + Release integration PASS: `47242349675` and
  `47273456478` (Monitoring parameter validated).
- Broad Windows regression `47273632683` in progress at publication.

## Android ARM64

Not qualified; no physical ARM64 hardware available. The DSP is portable C++17 and
should be qualified on-device before any Android claim.

## Vocal listening

No authorized dry vocal corpus is available. The comparison pipeline is prepared but
human ABX/preference validation is pending and is not fabricated.

## Exit assessment

- Static and dynamic optical response: within accepted tolerances.
- Harmonic behavior: H3 close; H2 level dependence is the remaining measurable gap
  and is confined to the optional Color path.
- Color off remains the reference-calibrated default; Color on is a creative option,
  not a claimed Silver clone.
- Further reverse engineering is judged to have diminishing practical returns unless
  a new behavioral hypothesis about H2 generation is tested.
