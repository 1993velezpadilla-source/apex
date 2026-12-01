# Prism REA Phase 09 — Brickwall feasibility
Actual REA 6.10.1 / Ghidra 12.2 checkpoint-backed search against the supplied VST3.
Regex brickwall|linear phase|resolution|natural phase; exit 0, 9489 ms, 22 matches.
Evidence ev_f332c8745fdedf0d09e0f57f98ba5c5e40118ec2e651d1ad5e1465128b7b709f; JSON SHA256 69ee274383626faada07128508a21e230615d048bec15f5cb20154cc83b09228.
Embedded reference descriptions establish separate steep Brickwall cuts intended to minimize phase distortion and separate processing modes; they do not establish filter topology or measured phase response.

## Independent prototype
Original 14th-order elliptic IIR candidate, seven double-precision second-order sections. Prototype constants computed with scipy.signal.ellipap(14, 0.1, 100); bilinear mapping with cutoff prewarping, anchor normalization. No reference code copied. This topology is an APEX engineering choice, not a recovered FabFilter algorithm. Isolated under tools/rea/prism-brickwall; not included in the production build and no hosted parameter changes.

Reproduce from that directory: g++ -std=c++17 -O2 -Wall -Wextra -pedantic test.cpp -o test && ./test
Local Linux C++17 execution:
- 48 combinations of sample rate, cutoff and high/low cut, 29,043 checks, 0 failures after settling.
- Worst sampled stopband -99.9118 dB; worst passband absolute ripple 0.1 dB; maximum settled sine RMS-vs-calculated response error 0.0236967 dB.
- Sampling uses prewarped frequency ratios, not a fixed Hz transition width.
- IMPORTANT initial run with fixed 131072 sample settling period failed four 100 Hz stopband tone cases at 96/192 kHz, maximum deviation 48.5786 dB. Longer settling based on slowest prototype pole was required. This is a transient/settling release blocker, NOT erased by steady-state success. No equivalence, low-phase-distortion, real-time automation, click/pop, or Android certification. Compare alternative topology and group delay/impulse response before integration.
- Tested local header SHA256 15805aa87cad58922bef435c202b3aa9d5cd258b05d7cdf0a846009c35599aa1; test SHA256 c116c869a0d6cb2d7b515932a93e8d4933de0b1ff4d017835f02bf1827570f53.
- Commits 7ecc15ab346ef555a47b3bf98e83970ee8fa89d2 and bed8ec42e9135cb546352ab2b36cb8293169ae34 preserve the isolated candidate and harness.
Do not wire prototype into production or label it as parity until transient, group delay, float precision, CPU, automation and licensed reference measurements pass.
