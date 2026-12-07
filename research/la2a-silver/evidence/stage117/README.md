# Stage 117 Evidence

Sanitized Stage 117 measurements for the authorized UADx LA-2A Silver and the
independent APEX Opto 2A core. Raw WAVs, plugin binaries, and raw disassembly remain local.

## Contents

- `harmonics.json` - Silver H2-H10 grid at 1 kHz plus 100 Hz/10 kHz probes.
- `dynamics.json` - Silver release after 0.1/0.5/1/5/10/30 s compression.
- `attack_level.json` - Silver attack/release at -30/-20/-12/-6 dBFS.
- `opto_harmonics.json` - APEX core H2-H10 grid with the calibrated Color path.
- `opto_bench.json` - core CPU/block timing across 44.1/48/88.2/96/192 kHz and 32-2048 buffers.
- `audio_compare.json` - core-vs-Silver time-aligned null residual on synthetic sine/recgate WAVs, including zero-latency mode.
- `opto_core_calibrated.json` - core static/envelope/latency/CPU/stability harness output.
- `opto_core_comparison.json` - calibrated core vs Silver static/envelope error.

## Verified Stage 117 results

- Static grid: mean absolute error `0.111 dB`, max `0.488 dB` (30 rows).
- Latency: target `87/87/119`; reference mode matches; zero-latency mode reports `0` and matches the aligned reference null residual.
- Core CPU: `49.6-52.42 ns/sample` across tested rates/buffers, about `400x` realtime; zero deadline overruns in the offline block benchmark.
- PR `0.5` Comp sine null residual: `-23.8 dB`, correlation `0.999671`.
- PR `1.0` Limit sine null residual: `-27.2 dB`, correlation `0.999135`.
- PR `0.5` Comp recgate null residual: `-27.7 dB`, correlation `0.999236`.
- PR `1.0` Limit recgate null residual: `-10.9 dB`, correlation `0.964133` (dynamic residual remains).

## Caveats

- The full JUCE/VST3 build and DAW regression suite were not run: the endpoint
  protection policy blocked the repository PowerShell verification/build scripts,
  and the JUCE dependency is not materialized in this sparse checkout.
- Harmonic matching is approximate. Silver H2/H3 ratios vary with PR and frequency;
  the APEX Color path is an independent empirical model, not a circuit clone.
- No dry vocal, rap vocal, melodic vocal, drum, or bass corpus is present locally.
  Only synthetic sine/recgate comparisons were possible.
