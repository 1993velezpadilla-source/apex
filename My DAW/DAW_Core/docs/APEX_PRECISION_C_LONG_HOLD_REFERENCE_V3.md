# Precision C V3 — Long-hold reference findings

Verified private Windows REA run 47456947497, artifact 15905200835, SHA-256 928086e03ae4862586f6d5f4538a8a15f5664549eda19bbaee9128ca47374c15; archive CRC passed. 9 long-hold configurations, 144 channel/window observations. Reference binary hash verified by runner. Native long-hold run 47456922443 is pending.

Clean; -24 dB threshold; 4:1 ratio; 0 dB knee; release 120 ms; 48 kHz/256; right channel 0.6 times left; loud tone 0.75 peak from 1 to 10 s. Left channel RMS output/input gain at 9.7–9.9 s:

| Carrier | Attack 1 ms | Attack 10 ms | Attack 50 ms |
|---|---:|---:|---:|
| 100 Hz | -14.7404 | -14.3778 | -12.8371 |
| 1000 Hz | -14.7433 | -14.3830 | -12.8540 |
| 8000 Hz | -14.2044 | -13.8520 | -11.6400 |

At 1 kHz the late gain difference between 1 and 50 ms attack is 1.8893 dB. At 8 kHz it is 2.5644 dB. For 50 ms attack, the 8 kHz vs 1 kHz difference is 1.2140 dB. Late-window gains at 5.7–5.9 s vs 9.7–9.9 s differ by under 0.002 dB across these left-channel configurations. Thus the attack-dependent level is not merely a slow initial transient over this observation period.

Interpretation: fixed peak amplitude is not sufficient to predict reference output; periodic signal sampling, detector behavior, and attack/release interactions are possible contributing factors. The carrier comparison is at 48 kHz only (8 kHz is six samples per period), so do not infer a unique frequency-dependent filter or exact internal topology. Compare other rates and carrier phases before attributing causality. No production DSP modifications.

Native comparison pending; these values are measured reference RMS gains, not instantaneous gain-reduction telemetry. License status not independently verified.
