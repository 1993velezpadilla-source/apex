# Precision C V3 native baseline — measured evidence, 2026-12-04

- Evaluated commit: 5100b48be47e24cf8a8fd7474aeabacbf18a2ca0.
- Windows run: https://github.com/1993velezpadilla-source/apex/actions/runs/47449484392 (success).
- Artifact: https://github.com/1993velezpadilla-source/apex/actions/runs/47449484392/artifacts/15902021812
- Artifact SHA-256: 59bc541d01b50dc0f3bb5b6c91f93b24c6fe28c75e04eff286ab91055968c8e1; ZIP CRC check passed.
- 1470 rows, 0 duplicate rate/block/style/signal keys, no missing numeric values; 15 WAVs (dry + 14 styles), all configurations reported 0 latency (default lookahead/oversampling off).
- 0/1470 P99 callback wall-time measurements exceeded the nominal block duration; 14/1470 cases had at least one max wall-time measurement above it. Shared runner wall time is not real-device CPU qualification.
- At 48k/256, fixed stepped sine, threshold -24 dB, ratio 4:1, knee 0, attack 10 ms, release 120 ms, no auto gain: loud-window output/input RMS delta Clean -15.008992 dB, Punch -15.096260 dB, Classic -8.798647 dB, Vari-Mu -8.630024 dB, Upward +21.450231 dB and TTM -11.400219 dB. Quiet-window Upward +27.647492 dB, TTM +19.869056 dB. Investigate upward level definition, detector behavior and output headroom before changing algorithm; these are measurements, not proof of defects or reference parity.
- RMS delta is not direct gain-reduction telemetry; impulse silent windows cannot be interpreted as gain estimates.
- Commercial reference not run. Original VST3 preserved privately and SHA-256 verified. The official FabFilter license agreement (https://www.fabfilter.com/site/page?view=license-agreement, updated March 10 2026) restricts automated server processing under personal/site licenses without prior vendor permission and custom agreement. Do not assume an ephemeral runner or trial automatically grants permission. Confirm applicable terms and authorization before activating the existing REA reference workflow. No binary, credential or decompiled source committed.
- No DSP change or FULL GREEN claim. Focused native matrix only. Next independent baseline work: transfer-curve, time-to-fraction envelope and headroom measurement; commercial comparison gated separately.
