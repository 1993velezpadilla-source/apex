# APEX Opto 2A Silver vs UADx LA-2A Silver

Final qualification: `research/la2a-silver/FINAL_SONIC_QUALIFICATION.md`.
Latest fresh reference measurements and Stage180 comparison: `research/la2a-silver/STAGE182_DIRECT_SILVER_CALIBRATION.md`.

Comparison inventory for the LA-2A Silver research. Status classification:

- **Implemented** - verified and accepted into APEX source.
- **Partial** - implemented but not fully calibrated.
- **Experimental** - tested, not accepted.
- **Rejected** - tested and rejected.
- **Not implemented**.
- **Unknown** - not investigated.

## Static transfer curve

- Discovered via 39-run A- input sweep on the authorized Silver (Stage 116).
- Implemented: measured static-reduction table with PR/mode interpolation in
  `My DAW/DAW_Core/Source/CompressorCore/ApexOptoLevelerCore.h`
  (`staticReductionDb`).
- Validation: mean absolute error `0.112 dB`, max `0.492 dB` (Stage 121).
- Status: **Implemented**.

## Reference latency and mode selection

- Discovered: 87 samples at 44.1/48 kHz, 119 at 96 kHz.
- Implemented: reference-mode delay line, host `setLatencySamples`, and a
  host-automatable `opto.monitor` parameter with an editor toggle that switches to
  zero-latency monitoring.
- Validation: exact reference match; monitoring mode reports `0`; mode changes are
  deferred while the host reports playback/recording.
- Status: **Implemented**.

## Detector lookahead (transient anticipation)

- Discovered behaviorally: the Silver anticipates its own latency; APEX overshoot
  was caused by a detector running on the delayed output path (Stage 120).
- Implemented: PR-dependent lookahead `round(86 - 36 * peak_reduction)` samples at
  48 kHz, time-scaled and clamped (Stage 121).
- Validation: PR 1.0 Limit recgate `-20.13 dB`; peak `0.3609` vs reference `0.3435`.
- Status: **Implemented** (attack segment `-13.5 dB`, `-15 dB` target open).

## Attack / release ballistics

- Discovered: adaptive level-dependent attack/release from Stage 117 grids.
- Implemented: two-stage attack (1.5/2 ms), multi-stage release, limit long tail,
  adaptive interpolation, voicing scaling.
- Validation: static and dynamic nulls above.
- Status: **Partial** (attack segment below target).

## Zero-latency monitoring mode

- Implemented: separate fast 0.3 ms fallback attack; no lookahead.
- Validation: PR 1.0 Limit `-11.31 dB`; PR 0.5 Comp `-26.26 dB`.
- Rejected: instantaneous static-table fast target (Stage 122); slower 1.5 ms fast
  stage (Stage 123).
- Status: **Partial** (below `-15 dB` target not met).

## Emphasis / sidechain filtering

- Discovered: inverted text mapping; high-pass + fixed high-cut sidechain.
- Implemented: band-pass sidechain, default flat Emphasis.
- Validation: within `0.42 dB` on 1/10 kHz grid.
- Status: **Implemented**.

## Harmonic engine (Color)

- Discovered: H2-H10 grids; low-frequency H3 dominance, high-frequency H2 dominance.
  Stage 126 fingerprint (H2-H15 with phases): H3 is matched within 1-4 dB and about
  22 degrees of phase; H2 at PR minimum is the main gap (+25 dB at -12 dBFS,
  -13 dB at -6 dBFS).
- Implemented: PR-dependent drive after-gain saturation plus a PR-dependent makeup
  (0 dB at PR 0.5, +0.5 dB at PR 1.0).
- Validation (Stage 126.1 float lab): PR0 -6 dBFS H2 `-28.72` target vs
  `-29.67` APEX; PR0 -12 H2 `-57.95` vs `-58.01`; PR0.5 H2 `-50.47` vs `-50.96`;
  PR1 Limit H2 `-36.66` vs `-37.67`. PR1 Limit recgate improved to `-15.25 dB` Color on
  versus `-20.13 dB` Color off; residual attribution is envelope/timing, not H2.
  Integer-clipped Stage 126 H2 values are invalid.
- Status: **Partial** (Stage126.1 data above are historical; current HEAD initializes
  `opto.color` to on and the Stage182 captures measure that current default).

## REA static architecture

- Verified: `JuceVST3Component` -> `UAPW::Application::processBlock` ->
  `UAPW::ServerRoot` -> inner vtable `+0x88`.
- Verified: `UASrv` classes are a property/network server, not audio DSP.
- Verified: wrapper can load a separate UAD2Lib DLL for hardware mode.
- Unknown: native UADx algorithm internals; no DSP constants recovered.
- Status: **Unknown** (algorithm internals); **Implemented** (behavioral model).

## Performance

- Silver host render (offline, 1.5 s at 48 kHz): `29.7-32.0x` realtime.
- APEX core Stage 126.1: Color off `53.5 ns/sample`, Color on `94.6 ns/sample`,
  zero benchmark overruns. Stage 126 value was `52.97 ns/sample` Color off.
- Caveat: core-only vs full wrapper; not directly comparable.
- Status: **Partial** (like-for-like plugin CPU comparison outstanding).

## Build and regression

- Standalone MSVC `ApexOptoLevelerCoreTests`: 11/11 suites PASS (Stage 126.1).
- Windows integration test updated to prime the 87-sample reference delay before dry
  pass-through validation; integration workflow re-triggered.
- GitHub-hosted `apex-compressor-core` workflow: PASS (push `47217630564`,
  dispatch `47217653954`).
- Full APEX Windows Debug + Release integration (JUCE build + Opto 2A Native host)
  PASSED in GitHub Actions run `47242349675`; both Debug and Release jobs succeeded.
- Full DAW broad regression certification, Android ARM64 qualification, and local
  endpoint-protection remediation remain separate gates.
- Status: **Partial** (Windows integration green; broad DAW certification pending).

## Vocal validation

- No authorized vocal recordings available; synthetic vocal-like corpus not yet
  generated.
- Status: **Not implemented**.
