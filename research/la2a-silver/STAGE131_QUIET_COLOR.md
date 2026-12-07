# Stage 131 — quiet amplifier color candidate

Primary evidence: OpenCode historical float captures in evidence/stage126_1/level_compare_selected.json (blob f17fd6e32c12e7e1334b9fddb14a659f7971d36c). This is a new offline numerical fit, not a plugin measurement.

## External evidence and scope
- Universal Audio, LA-2A Tube Compressor Manual (updated 2025-06-18), https://help.uaudio.com/hc/en-us/articles/19378009641748-LA-2A-Tube-Compressor-Manual : identifies simplified Silver lineage, amplifier coloration at minimum PR, frequency/program-dependent T4 and low-frequency sidechain distortion at extreme settings.
- Moore (2026), University of Huddersfield, Journal of the AES 74(1/2), https://pure.hud.ac.uk/en/publications/objective-analysis-and-perceptual-evaluation-of-la-2a-compressors-2/ : six hardware compressors, objective measurement and perceptual tests. Hardware variation is not Silver ground truth.
- Simionato & Fasciani (2025), University of Oslo, https://riccardovib.github.io/Optical-DRC-SSM_pages/ : public hardware examples and UAD comparison; exact UAD variant not confirmed. No dataset imported.
- Colburn & Hawley, SignalTrain LA2A dataset v1.1, https://zenodo.org/records/3824876 : analog hardware dataset 20.7 GB; historical input/target alignment issues corrected in v1.1. No audio downloaded; check individual terms before use.

## Method
Fit isolated polynomial y=x+a*x^2+b*x^3 to H2/H3 magnitude at -40,-24,-20 dBFS, PR0, 1 kHz. Fit in linear amplitude domain; evaluate -30,-18 dBFS without fitting them. Negative coefficient signs are hypotheses, not measured phase. Numerical harmonic extraction via 4096 equally spaced phase samples. Comparison baseline is historical APEX measurements, not a contemporaneous core render.

## Results
- a=-0.04681242759679967, b=-0.04926000976529984.
- Held-out H2 errors <0.5 dB at both levels; held-out amplitude ratio RMSE 0.001966644034951819 -> 0.00007275224474689363.
- H3 at -30 dBFS degrades from 6.12 dB error to 18.231 dB; at -18 dBFS improves from 28.09 to 3.824 dB.
- Fundamental change <0.01 dB at held-out cases in isolated polynomial. DC is nonzero; DC removal and nonlinear phase still require study.
- This model is not valid outside its tested interval, not enabled in the plugin, and not calibrated at factory PR25. No production core changes, no new reference render, no full-chain certification.

Reproduce: node tools/apex-analysis/opto-quiet-color-fit.mjs
Next: obtain quiet reference phase, model DC/transition, compare actual core at PR0 and PR25, test frequencies, IMD, aliasing and vocal material before selecting production candidate.
