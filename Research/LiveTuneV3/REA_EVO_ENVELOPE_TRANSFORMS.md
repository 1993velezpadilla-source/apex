# Live Tune V3 — envelope coefficient transforms and history smoothing (phase 15)
2026-12-01. Continuation of REA_EVO_ENVELOPE_SOLVER.md.

Local reference SHA-256 reverified: 278d03b4a88fe6ef59b48e5c1f70bc921b3ae530ea672879ef2ae21f0ce873d5. Four actual local REA function probes with Ghidra 12.2 and private checkpoint; all exited 0 with complete JSON.

| Probe | Body bytes | Assembly entries | Direct callees | Unresolved calls | Wall time |
|---|---:|---:|---:|---:|---:|
| Coefficient transform A | 181 | 74 | 0 | 0 | 10.317 s |
| Complementary transform B | 182 | 72 | 0 | 0 | 9.818 s |
| Recursive coefficient conversion | 396 | 132 | 0 | 0 | 11.143 s |
| Vector moving average | 745 | 250 | 0 | 0 | 10.011 s |
| Total | 1504 | 528 | 0 | 0 | 41.289 s |

Static observations: first two helpers transform vectors of double-precision coefficients using complementary cumulative ratio / adjacent ratio operations. Third uses increasing-order recursive coefficient updates with temporary storage, consistent with conversion from reflection coefficients to direct-form prediction coefficients. Fourth maintains a circular history of vectors, removes the oldest contribution once full, accumulates incoming vectors, and normalizes by available history count; resets on initialization or vector dimension change. The parent call context supports the spectral-envelope interpretation, but these observations do not prove frequency modification or user-control semantics. None of the four is established as the actual pitch shifter.

Private evidence IDs / SHA-256:
- A: ev_873375d402b80d4f351c143413d13235fe3d06762a1bb7aa85a4c1f6f0e6a131 / 36a0622cd9e86cdbb0340dee27c546fb16b1bac96d8805fd99fcc5a2bc9eded3
- B: ev_b2e63a1226452bd82a51b09ae0f9bf3a075fc58152c66dfec0ea9fd9d1e3ee35 / b3b123810db62d6d0da222ba17f58f856a7db1b8467b28fc2c5042aebde89ddb
- Recursive conversion: ev_3ea50d553020a41a5c46e4a1c45df407825e0264e3a93dc131164c8d4fe4fb21 / 545de0a09943c717691976ba9501e795e4905e673dc48ba85e8f980af3f99aa3
- Vector average: ev_54ec7c7fb875262e8403e0540893b7a67148f0d6559ea9ecf0faff4a0c8c5c3e / 3af24afc4f25567dcea50ae48e02466fc979ad7c42315031346bcfbdf691f72d

Next gate: trace the pitch modification path outside these envelope helpers and validate reference behavior on a licensed host. Independent native V3 implementation, measured latency, and audio equivalence still pending. No vendor code, binary, or private checkpoints published; no product source changed.
