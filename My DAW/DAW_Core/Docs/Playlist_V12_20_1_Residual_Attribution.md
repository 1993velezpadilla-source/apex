# Playlist V12.20.1 — Residual callback attribution (historical evidence)
Date: 2026-12-04. Diagnostic only; no production authorization.

## Provenance
Source: V12.19.5 commit 9eb4dca1af57ce085263b42f24aa2d83e9af6570, [focused Windows Release job 145402408611](https://github.com/1993velezpadilla-source/apex/actions/runs/47436355794/job/145402408611). Parsed 36 PLAYLIST-PRIMED-CACHED and 144 PLAYLIST-RESIDUAL-STAGES rows. Job failed twelve primed-accounting assertions (expected 24/48, observed 20/40); V12.19.6 fixes that accounting, but new Release certification is pending. Do not present this historical failed job as a pass. No REA Portable or physical ASIO run.

## Owner service overruns by class
Each route contains 12 initial, 60 repeated-boundary, 0 other-startup and 936 steady callbacks. Owner service includes scheduler work; absolute misses also include delivery lag.

| Route | Initial | Repeated boundary | Other startup | Steady | Total service overruns | Absolute misses |
|---|---:|---:|---:|---:|---:|---:|
| Native | 12 | 60 | 0 | 36 | 108 | 555 |
| Worker, unprimed | 12 | 0 | 0 | 37 | 49 | 337 |
| Worker, primed | 0 | 0 | 0 | 37 | 37 | 300 |

Primed route: 72 initial prepared hits, 221184 stereo sample comparisons (12 x 18432), zero reported delta and zero fixture PCM failures. All 72 initial/repeated boundary owner services meet their individual budget, but 19 repeated-boundary absolute misses remain. Only two of twelve primed cells have zero absolute misses, both 256 frames/4 DSP. Priming does not eliminate steady work. Native-to-primed service overrun count reduction 65.74%; not a production latency guarantee.

## Worst steady observed service at 64 frames
| Rate | Active DSP | Owner max us | Budget us | Service overruns | Absolute misses |
|---|---:|---:|---:|---:|---:|
| 44100 | 4 | 2270.8 | 1451.247 | 6 | 57 |
| 44100 | 8 | 4189.2 | 1451.247 | 6 | 65 |
| 48000 | 4 | 2264.6 | 1333.333 | 6 | 58 |
| 48000 | 8 | 4195.1 | 1333.333 | 6 | 73 |

Worst primed steady service across all cells: 4939.0 us (44100/256/8 DSP; callback index 35, zero-based), graph/guards 4859.1 us, independent render 3698.8 us, input read 17.8 us, startup 0, reset 0, fallback 0. Graph and independent times are nested; never add them. This particular callback is within its 5804.989 us budget; it demonstrates work composition, not the worst normalized deadline violation. The 48 kHz/64/8 DSP service maximum is 3.146x its budget. Steady deadline misses must be attributed per cell before changing DSP.

## Next experiment and stop conditions
1. Confirm V12.20.0 fresh Release and focused Debug build, and repeat the corrected primed matrix; preserve raw logs. Existing TrackCreationInputTests.cpp already has four-class attribution, so no duplicate instrumentation is needed.
2. Prioritize steady independent rendering at 64 and 128 frames. Compare matched native/worker/primed routes with and without competing workers; preserve sample equality, same source/transport state and report owner service and absolute deadlines separately. Investigate pre-rendered immutable steady blocks only if real production validity and bounded fallback are demonstrated.
3. Initial-startup optimization is conditional on fresh regressions, rather than an unconditional new optimization cycle; historical primed start already meets service deadlines in 12/12 cells.
4. No production arm until supported cells satisfy the existing strict absolute deadlines, zero PCM delta, allocation and dynamic-edit checks, fallback deadlines, actual production integration, independent Release/Debug review and physical predictive ASIO qualification. Do not weaken gates or omit the first callback.

No DSP or tests modified in this documentation commit. Separate branch preserves the original recovery PR head and its running CI.
