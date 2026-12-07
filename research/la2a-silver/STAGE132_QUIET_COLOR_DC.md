# Stage 132 — isolated quiet color prototype and DC control

Stage 131 evidence: evidence/stage131/quiet_color_fit.json. Retain the same fit/held-out split. The quadratic coefficient is retained; an odd fractional-power residual is fitted by log-amplitude regression to the three training H3 measurements (-40,-24,-20 dBFS), with exponent 0.7689285714285715 and coefficient -0.005176228893698945. Signs are hypotheses, not measured phases. A 5 Hz one-pole DC estimate is subtracted from the even residual alone. Input to nonlinear residual is bounded at +/-0.126; outside the calibrated interval the stage is not a validated reference model.

## Numerical evaluation (1 kHz, PR0, 48 kHz)
| Input dBFS | Candidate H2 dBc | Candidate H3 dBc | Fundamental change dB |
|---|---:|---:|---:|
| -40 | -72.6151 | -93.4604 | -0.001144 |
| -30 (held out) | -62.6135 | -85.7694 | -0.002772 |
| -24 | -56.6115 | -81.1539 | -0.004716 |
| -20 | -52.6095 | -78.0762 | -0.006721 |
| -18 (held out) | -50.6082 | -76.5370 | -0.008023 |

Numerical steady-state DC magnitude < 1e-12. This is a synthetic isolated stage, not a render of APEX or Silver.

## Standalone C++ verification
Locally compiled and executed GCC C++17 optimized with -Wall -Wextra -Werror: PASS 96041 checks. ASan+UBSan build: PASS 96041 checks. Each includes nine sample rate/frequency combinations (44.1,48,96 kHz x 100,1000,5000 Hz), two held-out 1 kHz harmonic checks, 48000 paired finite/isolation checks, reset. Repeated per-sample checks are not independent acoustic scenarios. Frequency tests verify internal stability only; no corresponding quiet Silver frequency targets exist. No production code changed.

Reproduce from tools/apex-analysis:
    g++ -std=c++17 -O2 -Wall -Wextra -Werror opto-quiet-color-stage-test.cpp -o test && ./test
    g++ -std=c++17 -O1 -fsanitize=address,undefined -fno-omit-frame-pointer opto-quiet-color-stage-test.cpp -o test-san && ./test-san

## Unresolved
PR25 factory quiet reference is missing; PR25 -12 dBFS exists but is outside this prototype's calibrated interval. No target phase, intermodulation, alias, transition, CPU, full chain or vocal validation. The fractional power is not claimed to be a physical tube model. Do not enable this prototype in production until these gates are qualified. Stage 128 UI and optical baseline unchanged.
