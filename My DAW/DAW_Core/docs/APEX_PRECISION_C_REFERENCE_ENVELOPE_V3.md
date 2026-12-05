# Precision C — Clean envelope reference qualification (V3.0.11)

## Verified Windows evidence
- Reference run 47455294907, private REA Windows lab; host Pedalboard 0.9.23, Windows Server 2022 x64.
- Artifact 15903413447; SHA-256 f0b54d4b56b433d91ff7bf6e0ec370b9ed45b1159b03e925b6d27134c0c4eeea, CRC pass.
- 27 configurations, 648 finite RMS gain observations, zero duplicate keys.
- Clean, threshold -24 dB, ratio 4:1, hard knee, 48 kHz, 256 samples, stereo link 100%. Owner-reported authorization; license activation not independently verified. No binary or source distributed.
- Observed attack settings: 1.00, 10.01, 50.05 ms. Release settings: 40.12, 120.00, 400.10 ms.
- Gain spread across tested right-channel factors 1, 0.6, -0.6: maximum 1.21104e-7 dB across matching windows/channels/settings. Maximum left/right gain difference: 1.09115e-7 dB. This supports a shared, polarity-invariant gain for these specific coherent stereo signals, not a general conclusion about all detector inputs.

## Measured RMS output/input gain (dB)
Left channel, right factor 0.6, fixed release 120 ms:

| Attack window | 1 ms | 10 ms | 50 ms |
|---|---:|---:|---:|
| 0–5 ms | -10.6729 | -4.2593 | -1.2256 |
| 5–10 ms | -14.0739 | -10.1237 | -3.4493 |
| 10–20 ms | -14.4332 | -12.7013 | -5.8804 |
| 20–50 ms | -14.5903 | -13.9847 | -9.4388 |
| 700–900 ms | -14.6971 | -14.3167 | -12.6937 |

Fixed attack 10 ms:

| Release window | 40 ms | 120 ms | 400 ms |
|---|---:|---:|---:|
| 0–10 ms | -10.8343 | -13.2742 | -14.6948 |
| 10–50 ms | -5.3883 | -9.2660 | -13.1088 |
| 50–100 ms | -2.8353 | -5.4353 | -10.7179 |
| 100–200 ms | -1.3560 | -2.6564 | -7.6440 |
| 700–900 ms | -0.0025 | -0.0171 | -0.4389 |

## Next validation
Native sweep run 47455028158 was still building at time of recording. Join by geometry, nominal attack, nominal release, channel and window, retain actual time readbacks. Compare RMS gain rather than assuming these are instantaneous gain reduction telemetry. Attack-dependent late-window levels in the reference merit a longer hold test before interpreting steady state or modifying static transfer. Test independent channel tones and unequal transient timing before concluding detector topology. No production DSP changes.
