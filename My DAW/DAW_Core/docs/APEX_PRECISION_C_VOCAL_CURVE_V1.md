# Precision C Vocal V1.6 — measured transfer

Native Windows run 47555420436 / artifact 15947937082 / SHA256 186bf2b6ea0702f58890fe9be77d199d589a032ba3dcf992c284f66caedbb8e1. Reference Windows run 47555434983 / artifact 15947277361 / SHA256 81220e80ec40f9f5f3be3fdbad099dfe33fd2cee324815f9b498f274ef57d202. Both archives SHA256 verified; 486 unique matched measurement rows from 81 cases per engine. Aggregate MAE 1.7690117366 dB, max 5.6189873015 dB. Reference ratio 3/4/6 yields identical measured gains (max span 0 dB), though stored real-vocal parameter readback shows each requested ratio. Do not infer universal invariance beyond this matrix.

| Input sine peak dBFS | Native mean gain dB | Reference mean gain dB |
|---:|---:|---:|
| -36 | 0 | -0.798049 |
| -30 | 0 | -1.520487 |
| -24 | 0 | -2.795999 |
| -21 | 0 | -3.725643 |
| -18 | 0 | -4.905381 |
| -15 | -1.963342 | -6.381138 |
| -12 | -4.063545 | -8.179315 |
| -6 | -8.433479 | -12.564680 |
| -3 | -10.640727 | -15.037885 |

Phase MAE: quiet .409594, attack 1.852530, late attack 2.798840, steady 3.423054, release 1.730081, recovery .399971 dB.

Exploratory offline descriptive fit to nine averaged steady reference outputs: reduction = 1.129563351 * 8.748065282 * log(1+exp((sinePeakDb-thresholdDb-3.808817957)/8.748065282)). In-sample MAE .0204271914 dB, max .0435788917 dB. This is a fit to steady sine peak-input / output RMS behavior, NOT a measured internal detector law and NOT an independently validated DSP candidate. Before promotion, test detector-domain implementations on different levels, thresholds, envelopes and held-out vocal recordings, with preservation of range, latency, state and legacy behavior. No production DSP change.
