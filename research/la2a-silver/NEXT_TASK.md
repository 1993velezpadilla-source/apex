# APEX Stage 126.1 - Next Tasks

Owner: OpenCode local Windows + ChatGPT continuity.

## Current status

Stage 126.1 float-precision repair, fresh Silver fingerprint, Color refinement and
independent validation are complete for the 1 kHz core dataset. The accepted optical
baseline and Color-off default are preserved.

## Completed in Stage 126.1

1. Float32 WAV in `tools/apex-vst3-lab` and `opto-wav-compare`.
2. Fingerprint tool supports float, stereo, peak/RMS/DC, clipping detection,
   Nyquist handling, latency alignment and H2-H15 phase.
3. Synthetic and host float round-trip validation passed.
4. Invalidated clipped Stage 126 values and published corrected H2/H3.
5. Fresh Silver PR 0/0.25/0.5/0.75/1.0 Comp/Limit at 1 kHz.
6. Level sweep -60 to -3 dBFS at PR0.
7. Frequency spot checks 100/1k/5k/10k Hz.
8. Accepted post-gain high-level Color saturation and PR0.5 bias bump.
9. Color-on 1 kHz null improved at PR0 -6 and across the PR grid.
10. Standalone tests 11/11 PASS; performance measured Color off/on.

## Pending, in priority order

1. Push Stage 126.1 and record hosted core/integration/broad Windows CI results.
2. Human authorized-vocal ABX/preference test. The randomized, level-matched,\n   latency-corrected lab is prepared in `tools/apex-analysis/abx-lab.mjs`; no result\n   exists yet. Do not fabricate results.
3. Android ARM64 device qualification, if hardware becomes available.
4. Like-for-like complete APEX vs UADx CPU comparison under the same host.
5. Optional targeted follow-up only if justified:
   - frequency-dependent H3 interaction at low PR0.5 (100 Hz high, 5 kHz low);
   - H2 cancellation near -9 dBFS (multiple-stage hypothesis);
   - H4-H7 residual at extreme PR1 Limit;
   - Color-on PR1 Limit recgate envelope/timing residual.
6. Broad DAW regression on Windows: Debug/Release, multiple instances, PDC,
   automation, preset persistence, record/playback transition.

## Do not repeat

- Generic wrapper/string REA searches; no actionable DSP constants were found.
- Integer WAV harmonic measurements; use float captures only.
- Redesigning the optical detector or gain cell without new behavioral evidence.
- Optimizing components below the reliable noise floor.
