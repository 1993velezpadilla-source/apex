# Prism REA Phase 13 — multi-objective Brickwall search
REA 6.10.1 / Ghidra 12.2, target SHA256 b2f60a936d6949b8c0dae0342ca639df726d1c765bb6e9c0d781b8bd93ee6f4c. Search brickwall|phase distortion|minimum phase|group delay, strings, regex, Ghidra: exit 0, 8589 ms. Evidence ev_e94ed016806e62fb5bf0c77cfc6ca816ea187b19c2abc61bf6566a1988020e3a; JSON SHA256 04044f95ae9e003ed422256ddf2bc1c690f799008639f291829bfffa781ef581. Reused private checkpoint configuration. Embedded help confirms the distinct Brickwall cut choice and qualitative phase goal; no proprietary topology or measured reference transfer obtained.

## Actual local independent SciPy 1.17.0 search
385 combinations of order 8–14, five ripple values and 11 prewarped cutoff factors, with nominal 100 dB stop target. Screening on 48 kHz/100 Hz both directions at 1024 frequency samples: 164 candidates met gates, eight non-dominated candidates advanced. All eight passed all 24 dense-grid configurations (192 final cases), plus 24 same-grid baseline cases. Gates and step tolerance as Phase 11; passband group delay sampled at 8192 warped points. Coarse screening may exclude candidates which would win on the full grid: not a global optimum.

| Metric | Baseline 12/.1/1.0 | Selected 12/.01/.987 |
|---|---:|---:|
| Worst step settling ms | 422.993 | 309.063 |
| Worst sampled passband group delay ms | 37.902 | 34.038 |
| Worst pass error dB | 0.100 | 0.010 |
| Worst stop dB | -99.900 | -99.990 |

Selected compromise prioritizes simultaneous improvement and ripple; settling -26.93%, group delay -10.19%. Other verified tradeoffs include 12/.01/.975 at 305.306 ms and 36.521 ms; 13/.01/1.037 at 405.188 ms and 30.224 ms. Phase 12 fastest candidate remains faster at 261.068 ms but has worse sampled delay (59.758 ms, slightly different grid density). Prewarped cutoff shift changes the meaning of the nominal cutoff, an engineering choice needing reference measurements. No low-phase-distortion claim, no zero-click/pop claim. No production changes; next stage must test low frequencies, impulse energy, float runtime, modulation and transitions; still need licensed reference measurements. 

Reproduce: python tools/rea/prism-brickwall/pareto_elliptic.py. Commit 09f3ba3614a2abf21eb0b4e4bcac81d558c85db5. Local script SHA256 00d7184f80098958bbcc09667ad6e13dca7117a821d9c965c66caedb73ecd8c2. Private result SHA256 de52f81b41260098f701e3445dce04316f6be8bdfd4e610b23fc6aa9dac1d83f.
