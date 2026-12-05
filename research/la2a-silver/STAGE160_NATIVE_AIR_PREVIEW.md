# Stage 160 — Native Air Color preview

Research-only Windows Release integration of the Stage 157 candidate. The default production core and Stage 143 preview remain available unchanged. Define APEX_OPTO_STAGE157_PREVIEW=1 consistently across all translation units to select this candidate; generated headers must be on the include path. No user-facing controls, state IDs or defaults are changed.

Evidence:
- Stage 158 run 47557240034: eight real-audio comparisons, maximum native/offline PCM difference 1.2201380572562925e-7, cross-material gate passed. Vocal validation error 0.3346337626 -> 0.2844770704 dB; R37 0.2870815315 -> 0.3230518831 dB; intense 2.3749796188 -> 2.2605184150 dB; mix 0.2854843605 -> 0.1529049059 dB.
- Stage 159 run 47557349455: optimized and ASan/UBSan each 90,290,047 checks passed, 360 configurations per suite; historical 1 kHz anchors passed tolerance. Max PCM discrepancy versus shelf on Stage 143 float output 1.2361281e-7.
- These are not proof of perceptual equivalence or verification of the current UADx factory preset. Public recordings have unknown exact settings; the shelf is an original experimental correction, not a recovered Silver circuit. Heavy compression remains discrepant.

Promotion requires complete Windows preview build/tests and listening validation, independent reference material and evaluation of heavy compression. Do not activate this macro in the shipping build by default.
