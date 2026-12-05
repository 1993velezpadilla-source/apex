# Precision C V3.0.20 — Independent frozen Clean calibration

Windows native run 47459775266 (success), artifact 15905449029, SHA-256 b316dece66409323c115edba445072bf01e72ca5eb1e20d758649029700ef298. Reference run 47459803041 (success), artifact 15906198176, SHA-256 feae98f8363aff1c0a8a7d9b4f12f6ec55586d1f2d6b56ad5a2422ae705c4d7f. Both ZIP CRC and hashes verified. 256 unique finite matched keys per baseline, candidate and reference; 768 source rows. Scoring uses the preregistered independent acceptance definitions.

Frozen research settings: attack multiplier 0.5, release multiplier 0.5, threshold offset +0.75 dB. Nominal independent settings: 7 ms attack, 200 ms release, -18 dB threshold. Reference readback 7.028 ms, 200.1 ms, -18 dB, ratios 2.00:1 and 8.00:1.

| Error | Baseline dB | Candidate dB |
|---|---:|---:|
| Mean absolute | 0.7203166284 | 0.1776937764 |
| RMS | 0.9788966282 | 0.2719865150 |
| Max absolute | 2.4698701025 | 1.0022212026 |
| Phase-balanced mean | 0.6883228124 | 0.1669452767 |
| Attack MAE | 0.8447572495 | 0.2309706991 |
| Hold MAE | 0.6314044660 | 0.1248824290 |
| Release MAE | 1.8304541373 | 0.4467910725 |
| Recovery MAE | 0.1349982046 | 0.0320821781 |

All 8 preregistered criteria pass, including all 8 rate/frequency/ratio/amplitude strata. Mean absolute error reduction 75.33%. Scope is synthetic Clean tones, not perceptual equivalence or all modes. No production change yet. The threshold offset changes absolute threshold semantics; qualify this explicitly before any release. Next: unity, static threshold, automation, latency and other styles; retain legacy preset behavior. No commercial binaries or source in this repo. License activation was not independently verified.
