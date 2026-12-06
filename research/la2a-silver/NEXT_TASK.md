# APEX LA-2A Silver — next tasks after Stage182

Owner: OpenCode local Windows + ChatGPT continuity.

## Current status

Stage182 re-verified the installed, iLok-authorized UADx Silver and produced direct
float32 measurements plus matched synthetic Stage157/Stage176 comparisons. The
Stage180 candidate remains the rollback/reference. No production DSP was changed;
the gain-conditioned residual remains experimental. See
`STAGE182_DIRECT_SILVER_CALIBRATION.md` and `evidence/stage182-final/`.

## Completed in Stage182

1. Synced/deepened the requested research branch and reviewed the Stage116–181 evidence.
2. Verified UADx Silver v1.3.16 SHA-256, iLok authorization, factory readbacks,
   active processing, host-reported latency and impulse-peak latency.
3. Captured 340 real-Silver matrix cases over PR, Gain, level, frequency, sample rate,
   mode, dual-tone products and an aligned time-memory probe.
4. Compared 24 same-input Silver / Stage157 / Stage176 synthetic cases; measured the
   Air shelf and tested the residual over crossed gain/input/PR conditions.
5. Repeated the PR25/−6 dBFS cancellation capture bit-identically; preserved only
   hashes and numeric windows in the evidence output.
6. Built the local lab and passed its Release CTest fixture 1/1.

## Pending, in priority order

1. Publish the new Stage180 Windows Release preview artifact from the current branch head.
2. Obtain authorized dry vocal stems (soft/intense male voice, rap, melody, sibilance,
   breaths, and transients) and run same-input, latency-aligned comparisons.
3. Run level-matched human ABX/preference trials; the Stage181 kit is not a human test
   result and public excerpts with unknown settings are not treated as authorized
   calibration references.
4. Revisit the residual only with a crossed, held-out validation design; current
   measurements show its gain-only policy can improve H2 in one case while worsening
   H1/H3/THD elsewhere.
5. Complete a like-for-like full-plugin CPU/callback-allocation and compatible
   sanitizer run if the residual or production DSP changes.
6. Android ARM64 qualification, if suitable hardware becomes available.

## Do not repeat

- Generic wrapper/string REA searches; no actionable DSP constants were found.
- Already-certified Stage116 latency and optical-core sweeps unless new behavior
  contradicts them; Stage182 rechecked Silver latency directly at all three rates.
- Integer WAV harmonic measurements; use float captures only.
- Redesigning the optical detector or gain cell without new behavioral evidence.
- Treating correlation, one harmonic, one voice, or a CI assertion count as proof of
  1:1 equivalence.
