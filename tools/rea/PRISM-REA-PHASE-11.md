# Prism REA Phase 11 — common-transition architecture comparison
REA 6.10.1 / Ghidra 12.2, supplied reference SHA256 b2f60a936d6949b8c0dae0342ca639df726d1c765bb6e9c0d781b8bd93ee6f4c.
Executed search regex brickwall|phase distortion|latency|processing mode, strings, Ghidra provider: exit 0, 8782 ms, 12 matches.
Evidence ev_941876cdfa80e8a696bf5caa1781bb18536b63e0449f2133b2d9aa85a7d4c2cd; JSON SHA256 5ec0a80105ca2ddec9e31d691eb3a07c9cb776cc0efd25ecbcc6afffc4cc44dd.
Embedded descriptions confirm distinct Brickwall slope and minimizing phase distortion; no recovered topology or reference measurement.

## Actual local SciPy 1.17.0 execution
Script compare_architectures.py commit 8fd7ef946f47e91f150714cea5b04fc95348bc60. Local script SHA256 e708c56a6f171ff6508436d509769082a75619a08b51a97469350e559a81e1fa. Private measured JSON SHA256 c491d51d399e1805f76f3aa2fb75d68bdd8ca1ac7384a9a1bbd295671db67d80.
24 cases per candidate: 44.1/48/96/192 kHz, cutoffs 100/1000/8000 Hz, both cut directions. Independent comparison edges: LP pass 0.9fc stop 1.2fc; HP pass 1.1fc stop 0.8fc. Sampled 8192 points each pass and stop region. Pass gate <=0.11 dB absolute error, stop gate <=-99 dB. Step settles within 0.001 of actual DC output; FIR response sampled via interpolated FFT magnitude. IIR algorithmic delay zero does not imply zero group delay. FIR fixed latency 2047 samples.

| Candidate | Worst pass abs dB | Worst stop dB | Worst settling ms | Max algorithmic latency ms | Cases meeting magnitude gate |
|---|---:|---:|---:|---:|---:|
| Elliptic12 | 0.1000 | -99.9000 | 422.993 | 0 | 24/24 |
| Butter16 | 0.2010 | -25.3507 | 99.819 | 0 | 0/24 |
| Butter24 | 0.0445 | -38.0078 | 144.649 | 0 | 0/24 |
| FIR4095 | 4.1121 | -8.3104 | 79.002 | 46.417 | 14/24 |

These are engineering targets, not reference specifications. No topology meets both desired sharpness and a demonstrated low-transient/phase-distortion requirement. No production change or 1:1 claim. Next experiment could vary elliptic ripple and transition allocation and compare group delay, transient, CPU, and reference behavior before integration.

## CI
PR #190 open draft, mergeable as queried, not merged. On previous head 3802470aa64bedbc53611992cdb52a33f6ab5d5a, Repository checks and EQ Windows Focused Compile success, Flagship EQ Gauntlet and Windows build/tests in progress. Not certification of new commits or final audio validation.
