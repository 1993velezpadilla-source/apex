# Precision C V3.0.40 — independent adaptive qualification

Native Windows run 47519008034 passed; artifact 15932292643, SHA256 adb045ab65e26fcba8f3fc1610a438d55d51ffad527ead661901484e3efb7df3.
Private reference run 47519033100 passed; artifact 15932611158, SHA256 b1ea6320db252807ef0a66c92cc08c884b38cea020d6a886b320a3181b47fb76.
Both ZIP hashes and CRC checked; 480 native and 160 reference rows, exact expected unique keys, finite values, and nominal reference readback guards verified. Applied the previously committed rank_precision_adaptive.py scoring logic.

| Metric (dB) | Legacy | Refined | Adaptive |
|---|---:|---:|---:|
| MAE | 0.937988734 | 0.497768621 | 0.502831170 |
| Balanced MAE | 0.866061891 | 0.390373498 | 0.376739445 |
| RMSE | 1.211599181 | 0.689434259 | 0.685888173 |
| Maximum | 2.995866714 | 2.188080787 | 2.018748438 |
| Attack MAE | 1.223897370 | 0.651424486 | 0.789895381 |
| Hold MAE | 0.725805678 | 0.727432502 | 0.559161375 |
| Release MAE | 2.231130410 | 0.541155090 | 0.502718890 |

Adaptive improves balanced MAE by 3.49% versus Refined, below the frozen 5% requirement. Seven of eight checks and all seven strata pass; aggregate unbalanced MAE is slightly worse than Refined. The mapping passes 4097 monotonicity/bound checks. No promotion; leave stable Refined unchanged. This is a narrow synthetic test, not a listening evaluation. The native qualification passed; six of seven workflows on the adaptive commit succeeded, one general Windows workflow was cancelled, not certified. Do not count a cancelled workflow as PASS.

Next: blind, level-matched musical listening for the existing certified profiles; adaptive remains lab-only. Further adaptive experiments need a fresh holdout matrix and must not relax the frozen threshold.
