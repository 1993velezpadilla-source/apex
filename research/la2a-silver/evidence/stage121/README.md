# Stage 121 Evidence

Sanitized precision-detector evidence. No raw WAVs, plugin binaries, or disassembly are
published.

## Accepted changes

- PR-dependent detector lookahead: `round(86 - 36 * peak_reduction)` samples at 48 kHz,
  time-scaled by sample rate and clamped to `latency - 1`.
- At PR 1.0 the lookahead is 50 samples; at PR 0.5 it is 68 samples.
- Voicing remains functional: attack scales 0.60/1.0/1.40 and release 0.80/1.0/1.20.
- Default sidechain Emphasis is flat (`normalized 1`, text `0`).
- Standalone DSP tests now account for reference latency and use zero-latency mode for
  sample-exact bypass/continuity gates.

## Verified results

- Static grid: mean `0.112 dB`, max `0.492 dB`.
- Reference latency `87/87/119`; zero-latency `0`.
- PR 1.0 Limit recgate: `-20.13 dB` (Color off), correlation `0.9952`.
  - Attack segment `-13.5 dB`; sustained `-29.8 dB`; release `-26.3 dB`;
    probe `-31.5 dB`.
  - Peak: reference `0.3435` at `502.5 ms`; APEX `0.3609` at `502.0 ms`.
- PR 0.5 Comp recgate `-26.51 dB`; PR 0.75 Comp `-24.19 dB`;
  PR 0.75 Limit `-20.25 dB`; PR 1.0 Comp `-22.30 dB`.
- Zero-latency PR 1.0 Limit `-11.31/-13.19 dB`; PR 0.5 Comp `-26.26/-26.77 dB`.
- Harness `53.03 ns/sample`; benchmark mean `52.97 ns/sample`, zero overruns.
- Standalone `ApexOptoLevelerCoreTests` 11/11 suites PASS under MSVC.

## Targets

- PR 1.0 Limit overall `-20 dB` target: **MET** at `-20.13 dB`.
- Attack segment `-15 dB` target: not met (`-13.5 dB`).
- `-25 dB` overall target remains open. Color-on path (`-13.59 dB`) is not optimized.
