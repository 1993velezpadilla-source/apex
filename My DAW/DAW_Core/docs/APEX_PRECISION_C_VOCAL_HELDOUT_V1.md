# Vocal V1.10 — held-out qualification PASS

Frozen candidate A and scoring gates from ee9a8195abedf1ca637d2f2d0b773e002803aba4. Native Windows run 47559215419, artifact 15949469130, SHA256 df24f2add513344d469ce960583d27b6c30bdc412f8d47fdfb53dc9cb2971dba. Reference Windows run 47559252158, artifact 15949353419, SHA256 1fd830d7adf26b80493e560025097d7e76c302a85e9d4509e2d5576d7a0f349d. Both archive hashes checked, eight held-out source filenames disjoint from calibration, manifests identical and all dry PCM arrays and hashes identical. 24 native Legacy, 24 native candidate A, 24 reference renders. Frozen scoring algorithm executed against extracted Windows artifacts.

20 ms equal-case MAE: 3.143411445923693 -> 0.7434775897733242 dB (-76.34806634246212%). 5 ms: 3.1454888426671666 -> 0.7518874127488665 dB. All six predetermined guards pass: 20 ms improvement, 5 ms improvement, per-source no regression, per-setting no regression, no additional clipping, initial silence.

| Setting | Legacy MAE 20 ms | A MAE 20 ms |
|---|---:|---:|
| -21 dB / 2:1 / 5 ms / 160 ms | 3.126789 | .507128 |
| -15 dB / 8:1 / 25 ms / 350 ms | 1.944662 | .643685 |
| -27 dB / 4:1 / 1 ms / 80 ms | 4.358783 | 1.079620 |

Decision: independent recording/settings gate PASS. Candidate stays laboratory-only until state/automation, mode isolation, latency, performance and listening checks. The recordings are from the same corpus; singer-disjoint status is not established. No claim of perceptual identity. The previously stated .5 dB exploratory goal was not reached (held-out .743478 dB). No production DSP change.
