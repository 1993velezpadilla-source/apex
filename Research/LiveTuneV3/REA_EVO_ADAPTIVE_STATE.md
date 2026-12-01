# Live Tune V3 — adaptive smoothing and reset boundary (phase 10)
2026-12-01. Continuation of REA_EVO_PERIODICITY.md.

Three actual local REA 6.10.1 function queries, Ghidra 12.2 provider, private checkpoint reused on the original Evo DLL. Each command exited 0 and yielded valid evidence JSON with pseudocode.

| Probe | Body bytes | Assembly entries | Direct callees | Unresolved calls |
|---|---:|---:|---:|---:|
| Adaptive smoothing candidate | 268 | 85 | 2 | 0 |
| State reset helper | 45 | 9 | 0 | 0 |
| Higher-level reset helper | 69 | 13 | 1 | 0 |
| Total | 382 | 107 | 3 | 0 |

Static observations:
- The first routine contains an enable gate, first-use initialization, filter calls, persistent prior state, adaptive blending and a bounded response to changes. Its exact signal semantics and relation to user-visible tuning parameters are not yet established.
- The second routine initializes persistent state fields. The third resets additional state and calls the second helper. This distinguishes reset paths from continuously running processing.
- Independently authored APEX requirements: retain state across ordinary blocks; reserve resets for explicit lifecycle/discontinuity events; test continuity under changing control values and varying block sizes. These are design requirements, not vendor implementation or measured Antares equivalence.

Private evidence ID / SHA-256:
- Adaptive candidate: ev_33749bfbd1e89bb2c6087145e5d3be797ada3d6bbecf1a7a655a84fce8505add / 757767910c7b9e643ddfffc4b0689e65d1a9a0c5e56d49b5cffa108841df0903
- Reset: ev_ba1e655444a1a2f6f6e9ff6741f93da594b296555313b57d9ca42dfa119eb906 / 43dc9143fda82d84dbfe7e01900d0ee8f12d8f87d4c22fd9057cad8460ae880d
- Higher reset: ev_9339c359bfe01cbed899b0df83fdac5ff6d4acc124dea2563c83bee6105a3f1f / f3490a42595e61a84348c6e7c4f77f10360183f62ff9bbe25a9f701345ff83b7

No vendor source, pseudocode, instructions, binary, or private checkpoint published. No verified mapping to Retune Speed, Humanize or FlexTune; no runtime tests or latency measurement. Pitch correction and synthesis paths remain unverified. No product source changed.