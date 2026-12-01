# Live Tune V3 — periodicity-analysis evidence (phase 9)
2026-12-01. Continuation of REA_EVO_DSP_OBJECT.md.

Three actual REA 6.10.1 / Ghidra 12.2 function queries completed locally on the original Evo x86 reference using the private checkpoint. All exited 0 and produced valid evidence JSON.

| Probe | Body bytes | Assembly entries | Direct callees | Unresolved calls | Wall time |
|---|---:|---:|---:|---:|---:|
| Periodicity candidate | 2214 | 737 | 2 | 0 | 12.188 s |
| Secondary correlation candidate | 696 | 215 | 1 | 0 | 10.641 s |
| Filter configuration helper | 133 | 36 | 2 | 0 | 10.385 s |

Static observations: the first routine maintains circular sample history, updates lag-dependent correlations/energy terms, searches local minima of a normalized measure, refines candidate periods via interpolation and checks consistency among candidates. This is strongly consistent with a periodicity estimator; the decompiler reports a type-propagation warning. The second routine accumulates signal energy, applies an energy threshold and computes lagged cross-products over sample history before invoking a helper. The third configures two similar stages via shared helper calls; exact filter response and operating rate not established.

No behavioral execution of the vendor DSP has occurred. Do not infer latency, final pitch accuracy, tuning control mapping, exact filter response, synthesis behavior or audio equivalence from these static observations. The next gate is to establish the relationship between the candidate period estimate and correction/synthesis, and validate observable reference behavior. An independently authored native engine and regression suite remain pending.

Private evidence identifiers / SHA-256:
- Periodicity: ev_e3b3401253648b01ee9003dd0fbe52ccf9c100cb0a01a6bdb6da93d6f68d1e4e / 7b70a8a3f219834977df5bce45e829b57aa8cd2e5229b25755cd8866e3c34c98
- Secondary correlation: ev_bdf9254b50184bde403e8e7c3175a8f077c6083194cac9a32c1618f2b5b7b605 / 190ea04784a1e79e858b48496df6fa4f706e5053dd1d5ccf40e231b9937eb575
- Configuration: ev_8bbc2ed0019b2af9a0146f504dbcf8805a930135048ef20503fc84f057fc217c / 662f5dfd05fe28c9a878e23a49cf64731bb31f88100926a26d6bd22d1377ef0c

No vendor code, instruction bytes, binaries or private checkpoints published. No product source changed.
