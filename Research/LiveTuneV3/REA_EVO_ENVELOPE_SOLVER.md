# Live Tune V3 — spectral-envelope coefficient solver evidence (phase 14)
2026-12-01. Continuation of REA_EVO_VIRTUAL_DSP_COVERAGE.md.

Four local REA 6.10.1 function queries with Ghidra 12.2 provider and existing private checkpoint, against Evo SHA-256 278d03b4a88fe6ef59b48e5c1f70bc921b3ae530ea672879ef2ae21f0ce873d5. All four commands exited 0; complete JSON read locally.

| Probe | Body bytes | Assembly entries | Direct callees | Unresolved calls | Wall time |
|---|---:|---:|---:|---:|---:|
| Analysis history rotation | 434 | 100 | 0 | 0 | 10.604 s |
| Table interpolation candidate | 144 | 48 | 1 | 0 | 9.476 s |
| Table coordinate preparation | 201 | 48 | 1 | 0 | 9.991 s |
| Recursive coefficient solver | 659 | 232 | 0 | 0 | 10.267 s |
| Total | 1438 | 428 | 2 | 0 | 40.338 s |

Static observations:
- History helper advances and clears one circular analysis-history section without resetting all history.
- Coordinate preparation and interpolation helpers share state and prepare/read a resampled table. Exact signal meaning remains unknown; these are not proven pitch-shifting routines. Implicit x87 data-flow in the interpolation pseudocode is imperfect.
- Coefficient solver has positive initial energy and order checks, recursive coefficient updates and rejects unstable reflection-coefficient magnitudes. Its structure is strongly consistent with Levinson-Durbin-type linear predictive analysis, strengthening the prior spectral-envelope interpretation. This is not a runtime measurement of formant preservation or proof of how pitch correction operates.

Private evidence IDs / file SHA-256:
- History: ev_3590575f1a16c94fd4a10761b3241d37b5a2da4f19a3c9910ceb210ff98d8c35 / c84a0f64652a83901142f95b7294b0a40e37c14f5c16a71d9146228d56fcc1c4
- Interpolation: ev_2da24ea2f268dab759746529a057390457227ff8495bbad3d0ce1bd428f5d5e1 / 738efabe0dfa6c3f8c7b26cfa7d83a4923b93e0a5fa9d7e68f212d8cb44f3f74
- Coordinates: ev_dc8932762bd0cd1f290dba51aa8441889724ca95fad26a350a7173839380612a / 1ac5de0d4daccb084f35c53e2908fa894e343dbd5d07664c8246bd5b05f78869
- Solver: ev_62803b2f71697027c0bc38f07a317cb14e3857ee99760a5a9b51d98cf6c78715 / 336331bdd162b43d260add045b71a5adba045e6b060300e35c08f63ba53fcd34

Next gate: establish where actual pitch modification occurs and obtain licensed reference-host behavioral measurements. No proprietary code, instructions, reference binaries, or private checkpoints published. No native V3 engine, audio parity, measured latency, or product source changes.
