# Vocal V1.8 — progressive engine ranking

Windows native run 47557029213, artifact 15947869130, SHA256 bd727f92931016ea96ba3c79fa559faedda85a5d6f7613b8b70ee4086b5c63c9. Reference run 47555434983, artifact 15947277361, SHA256 81220e80ec40f9f5f3be3fdbad099dfe33fd2cee324815f9b498f274ef57d202. Both archive hashes and all eight dry PCM hashes verified, dry arrays identical. 72 native musical renders, 243 native tone cases, 24 reference musical renders, 81 reference tone cases. 1458 matched tone rows across three candidates. Vocal envelope scores use nonoverlapping RMS windows, dry >= -45 dBFS, equal weight across 24 voice/settings pairs.

| Profile | MAE 5 ms | MAE 20 ms | Bias 20 ms | Mean case P95 20 ms | Tone MAE |
|---|---:|---:|---:|---:|---:|
| Legacy | 3.000876 | 2.991572 | 2.991194 | 4.226663 | 1.769012 |
| A, softplus offset 0 | .665299 | .658102 | -.197727 | 1.478775 | .182914 |
| B, softplus offset +3 dB | 1.667382 | 1.655062 | -1.618216 | 3.001622 | .785984 |

A improves 20 ms MAE by 78.0%, tone MAE by 89.66%, all eight voice averages and all six tone phases. Per voice A MAE: .873432, .583716, .581211, .709675, .586803, .676819, .744257, .508904. Legacy: 2.575212, 3.041948, 2.605240, 3.014523, 3.354657, 2.991473, 3.434999, 2.914523. Per setting A .703486/.729074/.541746. Native initial silent padding exact zero for all candidates; output finite; zero latency asserted. Max absolute tone error 5.618987 legacy, 1.189016 A, 3.787907 B.

Decision: retain A as lab-only candidate, reject B for further promotion. Tone matrix is fitting data and the eight recordings were previously inspected; neither constitutes a fresh held-out validation. Need new recordings, nominal threshold/settings sweep, guard/recall/performance tests and listening prior to production promotion. No production DSP or hosted parameter change.
