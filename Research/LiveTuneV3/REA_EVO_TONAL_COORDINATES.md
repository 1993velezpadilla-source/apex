# Live Tune V3 — filter and tonal-coordinate boundary (phase 11)
2026-12-01. Continuation of REA_EVO_ADAPTIVE_STATE.md.

Four local REA function probes on the verified Evo reference with Ghidra 12.2 and the existing private checkpoint. Each exited 0 and produced a complete JSON result with pseudocode.

| Probe | Body bytes | Assembly entries | Direct callees | Unresolved calls | Wall time |
|---|---:|---:|---:|---:|---:|
| Identity filter configuration | 44 | 13 | 1 | 0 | 10.52 s |
| Second-order low-pass-like configuration | 139 | 46 | 3 | 0 | 8.86 s |
| Symmetric rounding candidate | 114 | 31 | 2 | 0 | 10.60 s |
| Logarithmic tonal-coordinate candidate | 89 | 22 | 1 | 0 | 9.15 s |
| Total | 386 | 112 | 7 | 0 | 39.13 s |

Static evidence: the two filter routines call the same coefficient configuration helper; one uses identity coefficients and the other has trigonometric terms consistent with a second-order low-pass response. Another helper uses sign-aware rounding; the final helper uses logarithms and a musical-cents-compatible scale. Decompiler does not reliably recover implicit floating-point arguments. Exact pitch reference, coordinate inputs, note-selection policy, retune control mapping and synthesis are not established.

Private evidence identifiers / SHA-256:
- Identity: ev_ab67acbe96c2df7668e61ed792fa1aec247e2f82c1be204a8100b394276c5bad / 47c475530d1c80cc9674475dafca81b0cb2ce67260e7648df31aa47c597e2369
- Low-pass: ev_26da79229f15bd1e91e1a58d6593b7d6e834870629610cdd4610fe281f7f4b34 / d6469325e17f2ace47e1cef30217aea618b633db5f9f0f24ffe1e7c1c923e853
- Rounding: ev_a93549219c8a1b64b713cb5985fa05b55891117d5201a06af3fb4f258d32743b / 8cc9b3b0c115a5a27b925f5c9f1f2963d85775fbe75eb17b8b0f9d4e40aa9325
- Tonal coordinate: ev_c8931cd48c935c89b45d39b394e0e241d9fe4a6b127ff3fa852838607ce6b4be / 8c889931f43715843671d4bc8d4e3616e2434670909a523ab07f26cf3fa5b05e

All results are static observations. No vendor pseudocode, instruction bytes or binaries published. No native implementation, runtime audio test, or 1:1 certification. No product source modified. Next gate: validate musical-coordinate inputs and observable note-target behavior, then evaluate an independently implemented correction stage.
