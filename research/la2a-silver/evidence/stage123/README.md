# Stage 123 Evidence

Sanitized analog-character and production-integration evidence.

## Contents

- `color_trim.json` - Color gain-trim sweep; PR-dependent makeup accepted.
- `zero_candidates.json` - rejected causal zero-latency candidates; Stage 121 retained.
- `integration_test.json` - Windows integration dry/latency test fix and CI status.

## Results

- Accepted: PR-dependent Color makeup from 0 dB at PR 0.5 to +0.5 dB at PR 1.0.
  Color-on PR 1.0 Limit improved `-13.59` -> `-13.73 dB`; Color off unchanged
  `-20.13 dB`; PR 0.5 Color on unchanged `-26.86 dB`.
- Rejected: universal Color makeup; it degrades PR 0.5.
- Zero-latency candidates rejected: instantaneous fast target and slower 1.5 ms
  fast stage. Stage 121 zero-latency fallback retained (`-11.31/-13.19 dB`).
- Integration test now primes the 87-sample reference delay before checking dry
  pass-through. Standalone MSVC tests 11/11 PASS.
- Core CI runs `47217630564` and `47217653954` PASS. Windows integration is
  re-triggered after the test fix.
- REA Stage 123 search for `Saturat` returned one unrelated plugin identifier
  (`uad_bx_saturator_v2`); no saturation DSP constants found. Evidence in
  `rea_search_saturat.json` (id `ev_3d7b74e7...`).
