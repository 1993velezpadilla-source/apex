# Prism REA Phase 10 — transient comparison
REA 6.10.1 Ghidra 12.2, same private checkpoint and target SHA256 b2f60a936d6949b8c0dae0342ca639df726d1c765bb6e9c0d781b8bd93ee6f4c.
Search regex brickwall|ringing|group delay|phase distortion; exit 0, 9632 ms, eight matches. Evidence ev_077f861ba3a03d866ee28124d780e236627206dd5ac0e2a0578f94eff2c3bca7; JSON SHA256 13799cc5b5787e5f182c9ea8323ee599f787665737cdbe858ea9846d3187ebd4. Confirms embedded UI descriptions of steep cut and minimal phase distortion; no recovered topology or measured reference response.

Independent SciPy 1.17.0 test: five elliptic candidates, 24 digital configurations each (44.1/48/96/192 kHz, 100/1000/8000 Hz, both cuts). Passband anchor normalized to unity. Step settling is last sample outside 0.001 absolute error relative to actual DC response; sampled passband group delay is maximum across 4096 warped frequencies per case. Rejection column is nominal analog prototype target, stop ratio is first sampled warped ratio after which rejection holds (50k frequency grid), not reference measurements.

| Order | Stop target dB | Stop ratio | Worst step ms | Worst group delay ms |
|---|---:|---:|---:|---:|
| 14 | 100 | 1.077558 | 658.333 | 253.619 |
| 12 | 100 | 1.156755 | 422.993 | 132.875 |
| 10 | 80 | 1.165739 | 322.857 | 89.712 |
| 12 | 80 | 1.072014 | 558.231 | 194.186 |
| 8 | 60 | 1.179781 | 228.083 | 54.735 |

All 120 configurations settled within observation window after the test corrected its DC target. Initial test assumed exact zero DC for all highpasses; order 8/60 dB candidate retains ~0.001012 DC, correctly revealing that finite-rejection elliptic designs cannot be assumed to remove DC exactly. No production certification. Order 12/100 dB reduces worst settling by 35.7% and sampled group delay by 47.6%, but widens transition and still takes 423 ms worst case. Do not integrate either candidate until transient, phase, low frequency/DC, automation and reference comparison gates are resolved. Script commit c3ea885e54546d6f7066717eb418e5cbed97d604. No production DSP/UI changes. Next compare less resonant alternatives with explicit rejection versus transition-width requirements and assess real reference transfer on licensed host.

CI queried on d0c653137afb3b6c80be9e9f4217166b70e898a7: Repository Checks and EQ Windows Focused Compile success; Windows build and tests and Flagship EQ Gauntlet cancelled, not pass. No new native compile/test claimed for this phase.
