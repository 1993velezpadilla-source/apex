# Stage 129: Scientific Color evidence audit

Primary target: authorized historical UADx Silver Stage 126.1 float captures. Physical LA-2A literature is architectural guidance only, not a substitute target.

Sources for follow-up verification:
- Moore, Objective Analysis and Perceptual Evaluation of LA-2A Compressors and Vocal Recordings, DOI 10.17743/jaes.2022.0240.
- Universal Audio hardware manual https://media.uaudio.com/assetlibrary/l/a/la-2a_manual.pdf
- Stroe, optical cell thesis https://eprints.hud.ac.uk/id/eprint/34532/
- Simionato and Fasciani, DOI 10.17743/jaes.2022.0194; https://riccardovib.github.io/Optical-DRC-SSM_pages/
- Pakarinen and Karjalainen, https://research.spa.aalto.fi/publications/papers/IEEETASLP-wdftube/

These literature links are carried forward from the preceding research; no external audio dataset imported or license verified in this commit.

## Measured findings
- PR0 1 kHz -40 through -18 dBFS H2 correction +15.41 to +16.16 dB (approximately sixfold amplitude). At -12 dBFS +0.06; at -9 dBFS -8.87. A global drive increase is unsuitable.
- PR0.5 -12 dBFS H3 correction at 100/1000/5000 Hz: +14.39/+0.81/-11.55 dB.
- 10 kHz H3 zeros are missing/out-of-band, not measured zero dB; exclude.
- PR1 grid differs from CURRENT_STATE.md at extreme settings. Preserve source provenance and resolve render/configuration mismatch before fitting.
- Magnitude-only differences cannot establish cancellation phase or physical circuit topology.

## Next gates
Recover H2-H9 complex harmonic phase, float exports and settings; separate fitting and held-out conditions. Compare level-dependent asymmetric stages and frequency-dependent nonlinear residuals, preserve optical baseline, test intermodulation and aliasing. No extra GUI controls. Do not claim vocal ABX or new Silver renders. No DSP coefficient change in Stage 129.
