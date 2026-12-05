# Stage 133 — isolated full-chain experiment

The experiment generates a renamed copy of the current production core from its actual header. No production header, preset or GUI is changed. Quiet residual replaces the original pre-gain Color only inside the experimental copy, linked envelope crossfade from peak 0.13 to 0.22, 20 ms peak release and 5 ms blend smoothing. PR weighting fades from PR25 to PR50. These transition constants are engineering hypotheses, not Silver measurements. The post-gain stage and optical detector remain identical.

Automated checks: Stage 132 standalone rerun; PR0/PR25 at seven levels, held-out harmonic targets at PR0, strong-state preservation, optical GR equality, Color-off PCM equivalence and bounded residual steps during amplitude ramps at 44.1/48/96 kHz. PR25 quiet tests are engineering observations only, not matched Silver targets. No voice or reference phase test. No production activation or CI pass claimed until logs are available.

The inherited Stage 132 note reports local C++ execution; this commit adds a reproducible CI rerun so the result can be independently confirmed.
