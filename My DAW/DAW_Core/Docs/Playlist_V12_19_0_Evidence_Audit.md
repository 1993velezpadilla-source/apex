# Playlist V12.19.0 — Release evidence audit

Date: 2026-12-04. Diagnostic only; production remains blocked.

## Provenance

- V12.18.3 commit 8ee50b12ce4f59895609fc19c2f3dbde82bf409b, focused Release job [145348771086](https://github.com/1993velezpadilla-source/apex/actions/runs/47420875569/job/145348771086).
- V12.18.4 commit 7e84bbdcb9092cd6c746fb78084323e3b7c16426, focused Release job [145351166471](https://github.com/1993velezpadilla-source/apex/actions/runs/47421566199/job/145351166471).
- Both jobs reported success; workflow Debug and full-suite qualification still incomplete at audit time. V12.18.5 24-loop evidence was not yet available. No hardware or REA Portable execution.

## Exact PCM

The later Release job exposes 12 direct, 36 recycle, 48 parallel and 48 adaptive rows (144 rows). Their comparison counts are 122880, 442368, 663552 and 663552 respectively, totaling 1892352, maximum delta 0, zero reported failures. The earlier job exposes the first three matrices (1228800 comparisons), also delta 0. These are separate test executions, not distinct input stimuli. Earlier workflow green status is not a latency guarantee.

## Natural deadline results, later Release job

| Matrix | Route | Worker ready | Worker misses | Boundary overruns | Non-boundary overruns | Total overruns | Zero-overrun cells |
|---|---|---:|---:|---:|---:|---:|---:|
| Parallel | Native | 0 | 0 | 60 | 48 | 108 | 0/12 |
| Parallel | 1 worker | 360 | 0 | 0 | 48 | 48 | 0/12 |
| Parallel | 2 workers | 360 | 0 | 0 | 48 | 48 | 0/12 |
| Parallel | Matched workers | 360 | 0 | 2 | 63 | 65 | 0/12 |
| Adaptive | Native | 0 | 0 | 60 | 48 | 108 | 0/12 |
| Adaptive | Fixed 2 | 360 | 0 | 0 | 48 | 48 | 0/12 |
| Adaptive | Reserve 1 callback | 360 | 0 | 0 | 48 | 48 | 0/12 |
| Adaptive | Reserve 2 callbacks | 355 | 5 | 1 | 48 | 49 | 0/12 |

Boundary definition excludes callback index zero. Counts outside boundaries combine the initial capture/startup and other non-boundary callbacks; they are not necessarily steady state. No zero-overrun configuration exists in these matrices.

At 48000 Hz / 64 samples / 8 DSP, parallel native boundary maximum 12938.8 us, 1 worker 1103.4 us, 2 workers 1112.4 us, matched 1112.3 us. Two-worker reduction 91.40%, boundary budget 1333.333 us, all five repeated boundaries met budget. However two-worker total seven overruns and callback max 13528.3 us. Earlier independent job: native 13396.1 us, 2 workers 1089.8 us, seven total overruns. Adaptive fixed 2 and reserve 1 each had 360/360 ready, zero boundary overruns and 48 total overruns across 12 cells; no evidence of improvement from reserve 1 versus fixed 2 on these aggregate counts. Matched worker contention is a candidate explanation for additional misses, not a proven causal mechanism.

## Next discriminating experiment

Attribute each overrun by callback index, initial capture, repeated boundary, or non-boundary, with graph/guard, input read, independent reset/startup/render, fallback, click, master and monitor stages. Preserve exact PCM and measure scheduler service separately. Test initial preparation before starting the paced interval only if a real producer can establish identity, source and transport validity without moving hidden work into the audio deadline. Keep native fallback; do not discard the first callback from production qualification. Repeat paired Release runs and validate absolute deadlines including scheduler work.

No production authorization. Outstanding: 24-loop qualification, direct continuous allocation audit, dynamic edits, forced fallback absolute deadlines, actual callback integration and ASIO device proof.
