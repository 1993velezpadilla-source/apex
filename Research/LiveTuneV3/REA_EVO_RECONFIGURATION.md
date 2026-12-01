# Live Tune V3 — parameter reconfiguration lifecycle (phase 25)
2026-12-01. Continuation of REA_EVO_NAMED_DSP_UPDATES.md.

Local Evo SHA-256 reverified: 278d03b4a88fe6ef59b48e5c1f70bc921b3ae530ea672879ef2ae21f0ce873d5. Three REA 6.10.1 / Ghidra 12.2 function commands with the existing private checkpoint completed with exit 0, complete JSON and pseudocode.

| Probe | Body bytes | Assembly entries | Direct callees | Unresolved calls | Wall time |
|---|---:|---:|---:|---:|---:|
| Host-wide configuration refresh | 326 | 92 | 24 | 3 | 10.35 s |
| DSP configuration refresh | 300 | 85 | 7 | 0 | 10.07 s |
| Mode-dependent analysis setup | 225 | 59 | 3 | 0 | 9.84 s |
| Total | 851 | 236 | 34 | 3 | 30.26 s |

Static observations: the host refresh forwards Pitch ref and, in one mode, both current Auto retune and Humanize values through the already verified helpers. An alternate mode calls the shared update with zero-valued inputs; the audible meaning and mode identity are not established. The DSP refresh guards against two zero-valued rate-related fields, reconfigures filters, invokes the previously verified shared retune/Humanize update using stored values, and calls a mode-dependent analysis setup. The latter has five switch cases with differing configuration values and two filter-configuration calls. Its decompiled argument signature is incomplete; the previous hypothesis that this routine builds a tonal scale is not supported. This establishes an additional static update path, not a proof of when a host triggers reconfiguration, of audio-thread safety, or of the exact named vocal-range mapping.

Private evidence IDs / JSON SHA-256:
- Host refresh: ev_7256d083f1790e89ff5b02f8cd3e68a8e1974f321ffcdd040452ebe7fa8e0fc3 / c6d70df2dc88ab8758c21072e3d1e912687ff67d6d994bbe57f896d25e0b874f
- DSP refresh: ev_5308309ab1f4eaa03a0146a83e78b1d0d2e17861d1bfd5d11fea004d9e6f9b2c / 5fa704566c95085705f03d748e0db41e8699973f32eecdcc941264210b7adddc
- Mode setup: ev_0e303104fcd7803a60b0cf463e172a455d5c142c01cac41db120f45e734e5b41 / 06ff686e358926958c63773c1f7786ddf309115dc4ba78ec06c44d9c53d39235

Independent V3 acceptance gate: sample-rate preparation must retain user controls and recompute rate-dependent coefficients outside the audio callback; ordinary block processing must not reset state. Verify control step response and mode transitions with audio measurements before claiming parity. No proprietary implementation, constants, instruction bytes, binaries or private checkpoint committed. No native V3 code or original product changes.
