# Live Tune V3 — input mode and pitch tracking (phase 26)
2026-12-01. Continuation of REA_EVO_RECONFIGURATION.md.
Local Evo SHA-256 reverified as 278d03b4a88fe6ef59b48e5c1f70bc921b3ae530ea672879ef2ae21f0ce873d5. Reopened the existing REA parameter-write evidence and ran four new local REA function queries with Ghidra 12.2 and private checkpoint reuse. All exited 0 with complete JSON.

| Probe | Body bytes | Assembly entries | Direct callees | Unresolved calls | Time |
|---|---:|---:|---:|---:|---:|
| Audio Type host update | 25 | 8 | 1 | 0 | 10.07 s |
| Pitch Tracking host update | 95 | 25 | 1 | 1 | 8.89 s |
| Audio Type DSP update | 18 | 4 | 1 | 0 | 9.61 s |
| Pitch Tracking DSP storage | 13 | 3 | 0 | 0 | 9.02 s |
| Total | 151 | 40 | 3 | 1 | 37.59 s |

Audio Type (named index 10) is forwarded when the DSP object is available, stored in its state and triggers the same DSP configuration refresh previously verified in phase 25. Pitch Tracking (named index 9) follows a distinct path with a mode-dependent scaling condition and is stored as a double-width value. The condition queries an unresolved virtual method, and the exact public mode names and tracking response remain unknown. These findings connect both named controls to DSP state but do not establish the actual vocal frequency limits or tracking threshold semantics.

Evidence IDs / private JSON SHA-256:
- Audio Type host: ev_878b354dc428f0c0f4f88b1af56beb70c020e5e576ec02e4ddf30e6ffa5d141f / 230054adeff13c39cf284ac37066365c95bdc64a0ba7e3d572c918bf0b3624ea
- Tracking host: ev_5eeac48f5c700feeca0266f3fbaf006b781e662e2f7e6f2080bd5bb043c2506a / 98d9afdc247b48d3b801218965c566f0b8ab198ae9a14907e4a839eb5392f41f
- Tracking DSP: ev_daab39c6ad6234e82df6cb5e0b4c1338721b3d7bfa56501452a89f0ff0cd4746 / 0cb2279e5aeb690a4ff1aed00703b1d4ea8ace0446277550a7320d29effce1d8
- Audio Type DSP: ev_98ecad9f9f75b54556ee00d42e204753918f617b140b59b47344dab3a9dc737a / 313a2540ae2b8992f8ee31b61c4ac32a390a0f20786979e90ddd2506170e2d4f

Independent acceptance requirements: measure pitch tracking with voiced/unvoiced signals and varied noise; test each vocal range with frequency sweeps and verify mode changes do not create discontinuities. No vendor code, constants, binaries or private checkpoints published. No native V3 implementation, runtime audio parity, or original product source changes.
