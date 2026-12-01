# Live Tune V3 — virtual DSP call coverage (phase 13)
2026-12-01. Continuation of REA_EVO_DIRECT_HELPERS.md.

Verified original Evo reference SHA-256: 278d03b4a88fe6ef59b48e5c1f70bc921b3ae530ea672879ef2ae21f0ce873d5. REA 6.10.1 with Ghidra 12.2, private checkpoint. The Phase 8 parent assembly contains nine computed call sites referencing six distinct virtual slots on the receiver. Existing constructor evidence identifies the class table. One new REA read-bytes command returned all 24 requested bytes (8.728 s), sufficient to resolve the six static pointer candidates. Six subsequent REA function commands all exited 0 with complete JSON.

| Static candidate | Parent call sites | Body bytes | Assembly entries | Direct callees | Unresolved calls |
|---|---:|---:|---:|---:|---:|
| Constant-return helper | 1 | 6 | 2 | 0 | 0 |
| Sample difference/pre-emphasis-like helper | 2 | 53 | 16 | 0 | 0 |
| Periodic history/coefficient-analysis candidate | 1 | 2025 | 578 | 11 | 0 |
| Coefficient-interpolated residual filter | 2 | 427 | 128 | 0 | 1 |
| Coefficient-interpolated recursive synthesis filter | 2 | 611 | 192 | 0 | 0 |
| Parameter storage/forwarding helper | 1 | 30 | 7 | 1 | 0 |
| Total | 9 | 3152 | 923 | 12 | 1 |

Observed analysis and synthesis filters appear complementary; LPC-style spectral-envelope processing is a plausible interpretation, not established runtime semantics. Pre-emphasis-like difference, circular history, interpolated coefficients and feedback accumulation are observed. One newly recovered indirect call refers to the same slot as the constant-return helper. Static pointer mapping is conditional on runtime object identity and table not being replaced. No proof of actual formant preservation, note quantization policy, retune parameter mapping, latency, pitch-shift method, or audible quality.

Private evidence IDs / SHA-256:
- Table read: ev_f50bf5af566aade1129e9c403aa1eca41d9b8d641ab1d6599131744705cef99d / 682a4a9aa4f773d1c732b1faef342f75341f172d81b668d0cad645cb68ac66ba
- Constant: ev_92209cf2961b322c18f346047d9166c8007217f3aaf7d582c4add82bf9bafa38 / 7b94f3a0c6c7e9364a0df04f55569e89b74c1d3a0fa7a96f772744216274b4d3
- Difference: ev_bfe9dacbed005ed2f73c35c6f49cf0b43a9af4690fc09fa0cbdde7de64c6752e / 93a40acc3e18930ce73e658df4da849c4d52e53c8a286c1472b62d9db24c86d8
- History: ev_bc5364efc8af045d2cfd499bc1e49d3f2ab517ecafa9e9956b8dcc650f827ed6 / e5947fc43d0862d0a4c967a0a880a0bbb0893b43b469afb01bcd8bfd76ada3cc
- Residual: ev_87ce6ef81a55c662177ea0fce82a86aa6026d33b8d593d01621e12be8f3d7dc4 / 032ecef3acc60c7e47beccab2afd8990372deaf20260508f588d15ddaefbfbdc
- Synthesis: ev_a439ee277198c3237e882bf812a308e8b28a76cede770829c392401a3182e12c / d01f44b2e2010e9a34cffcdcaa1c0bc457151269cb6eb5f770d1f00cc7d81f79
- Forwarding: ev_56dd2e2b7f49f2cd97a8fac57cb81cb822bb87f9ac49419d03fbb807bdfe6548 / 3bf8ab9141f48a63d82d2aecda3d24fa61ba281584c4182094b682768ad66de4

No extracted vendor instructions, pseudocode, binaries or private checkpoints published. Next gate: distinguish envelope processing from pitch modification and verify observable reference behavior on a licensed host. V3 implementation and runtime verification pending. Original product code unchanged.
