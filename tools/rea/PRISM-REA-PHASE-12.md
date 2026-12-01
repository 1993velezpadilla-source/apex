# Prism REA Phase 12 — elliptic design optimization
Actual REA 6.10.1 / Ghidra 12.2 search regex brickwall|cut filter|phase response|filter slope, strings, provider ghidra. Exit 0, 8993 ms, 14 matches.
Evidence ev_287c4e26abc632a5a75c55589cf8baca05a0939e7f097e92ede94b0fa186aa26; JSON SHA256 edb11d5e50e0c428bd9cd95ecfd66b72680017e65c7af8c3446ef056d06d83a9.
Target SHA256 b2f60a936d6949b8c0dae0342ca639df726d1c765bb6e9c0d781b8bd93ee6f4c. Existing checkpoint directory configured. Embedded descriptions reaffirm steep Brickwall and minimizing phase distortion; no topology or reference audio measurement recovered.

## Measured independent optimization
Local SciPy 1.17.0, 15 ripple/rejection combinations, 24 configurations per candidate (44.1/48/96/192 kHz, 100/1000/8000 Hz, both cut directions), 360 total. Digital ellipord chooses minimum order for independent pass/stop edges defined in Phase 11. All 360 passed sampled magnitude gates (<=0.11 dB pass error and >=99 dB attenuation) and finite/settled step response within observation window. Additional 24 baseline cases rerun at identical evaluation edges. Baseline uses order 12, 0.1 dB ripple, 100 dB target with design cutoff fc. Group delay measured in pass region ending at wp, NOT the different Phase 10 design-edge grid.

| Metric | Baseline | Fastest candidate |
|---|---:|---:|
| Order range | 12 | 10–11 |
| Worst pass error dB | 0.100 | 0.010 |
| Worst stop dB | -99.90 | -99.99 |
| Worst step settling ms | 422.993 | 261.068 |
| Worst sampled passband group delay ms | 37.858 | 59.758 |

Settling improves 38.28%, but group delay worsens 57.85% under equal measurement edges. Do not claim phase improvement. Candidate is not production-ready; further multi-objective optimization or different topology required, plus measured reference transfer and automation/CPU/transient testing. No production changes. Script commits 14cbaf93958241ca90821f24076d988871dd9945 and 00f41ffe624de6b476945adeb8e27678724cd3bf. Local original script SHA256 9f45cc55e4af144532d7ed5ece5c29bfc953dcbd73bfd8809b7909cb1b5218e4; private output SHA256 2d7dd928c758a264d197f2b97dcb888e0ecbf99d648799a9d848e684edaa9923. Baseline reproducible with --baseline (equivalent to the locally tested fixed-order variant).

CI on c2bdba1b5baaf292e02dfba3a525fc6450b40b0b: focused compile and repository checks success; Windows full build and flagship EQ gauntlet in progress when queried. PR #190 remains draft. No certification of latest commits.
