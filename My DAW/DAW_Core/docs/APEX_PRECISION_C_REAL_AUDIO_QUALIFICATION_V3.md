# Precision C V3.0.35 — Certified timing-only and musical comparison

Native Windows run 47480526560 PASS, artifact 15916127261 SHA256 e416a55093d904684b6e293c087064571a5710d3460ef18e8fe7fd7e5a397232. Reference Windows run 47464432322 PASS, artifact 15909275607 SHA256 1159e8aa67a183afa714868e5fb781aae234b8ea108406b57ce85b2e9cdc77b0. Both ZIP CRC checks passed. All three dry PCM arrays, source manifests and prepared PCM hashes matched exactly. Objective analysis of recorded outputs only.

## Musical envelope error, equal weight per source, active 20 ms windows
| Source | Baseline dB | Timing only dB | Timing + threshold offset dB |
|---|---:|---:|---:|
| Vocal | 0.612314 | 0.502073 | 0.193594 |
| Djembe | 0.713176 | 0.266234 | 0.113342 |
| Bongo | 0.846963 | 0.549826 | 0.326978 |
| Mean | 0.724151 | 0.439377 | 0.211305 |

Timing-only improvement 39.325%; full calibration 70.820%. Both meet 12/12 per-source safety/accuracy guards and 15% aggregate improvement gate. 5 ms mean MAE 0.740711 / 0.450373 / 0.217088 dB.

## Independent synthetic timing-only (threshold unchanged)
256 matched windows per profile. MAE 0.720317 -> 0.386501 dB. Balanced MAE 0.688323 -> 0.295217 dB. Maximum absolute error 2.469870 -> 0.823366 dB. All eight preregistered checks and all eight strata pass. Integration 25/25: nine fixed equivalence comparisons max PCM delta 2.980232239e-8, nine automation comparisons exact PCM, seven DC static transfer guards <0.01 dB, all zero latency. Native regression 1470 cases passed; full research integration 26 passed. 

Timing-only is the safer candidate for opt-in Clean refinement because nominal static transfer is preserved. Full calibration uses a +0.75 dB threshold offset, so closer envelope alone does not justify replacing existing behavior. Adaptive attack candidate is not yet implemented or independently validated. Blind listening and compatibility/versioning policy remain outstanding. No production DSP changed.
