# Precision C — Adaptive timing candidate (V3.0.31)

Retrospective analysis of verified Windows native artifact 15906721838 and reference artifact 15905200835. No new DSP execution or interpolation. 144 matched windows per profile, 1728 candidate observations. No threshold offset.

| Nominal attack | Selected multiplier | Baseline MAE dB | Fixed timing MAE dB | Selected MAE dB |
|---|---:|---:|---:|---:|
| 1 ms | 1.00 | 0.797048 | 0.911043 | 0.751817 |
| 10 ms | 0.50 | 0.978213 | 0.552176 | 0.552176 |
| 50 ms | 0.75 | 1.028879 | 0.471504 | 0.250471 |

Release multiplier 0.50 throughout; threshold offset 0.00 dB. Aggregate MAE: legacy 0.934713, fixed 0.644908, selected 0.518155 dB. Phase-balanced MAE: 1.005918, 0.542676, 0.495494 dB respectively. Maximum absolute error: 4.770934, 2.731095, 2.771717 dB respectively. Selected profile slightly worsens attack/release phase MAE and maximum error relative to fixed timing but improves sustained compression and overall MAE.

Leave-one-frequency-out selection: minimize training MAE independently per nominal attack among multipliers 0.50, 0.75, 1.00, with release fixed at 0.50. Every fold selected (1.00,0.50,0.75).

| Held-out frequency | Legacy MAE dB | Fixed MAE dB | Selected MAE dB |
|---|---:|---:|---:|
| 100 Hz | 0.851561 | 0.666217 | 0.545996 |
| 1000 Hz | 0.838035 | 0.667082 | 0.564212 |
| 8000 Hz | 1.114543 | 0.601424 | 0.444256 |

This is retrospective model selection, not independent validation. The nominal points do not establish a continuous attack mapping or prove behavior during automation. A future experiment may interpolate smoothly in log-time between these anchors, with conservative behavior outside them, and must validate intermediate settings, threshold transfer, automation, unity and musical material before production use. Do not launch additional redundant Windows builds while the current qualification queue is blocked. No production DSP changes.
