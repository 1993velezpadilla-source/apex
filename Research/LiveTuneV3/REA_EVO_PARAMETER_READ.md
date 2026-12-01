# Live Tune V3 — VST parameter-read path (phase 22)
2026-12-01. Continuation of REA_EVO_PARAMETER_WRITE.md.

Reverified original Evo SHA-256: 278d03b4a88fe6ef59b48e5c1f70bc921b3ae530ea672879ef2ae21f0ce873d5. Five actual local REA 6.10.1 / Ghidra 12.2 function probes completed with exit 0 and complete evidence JSON. The callback wrapper required a seeded session; the other four reused the private checkpoint.

| Probe | Body bytes | Assembly entries | Direct callees | Unresolved calls |
|---|---:|---:|---:|---:|
| Seeded parameter-read wrapper | 20 | 8 | 0 | 1 |
| Static parameter-read target | 39 | 14 | 1 | 0 |
| Host notification wrapper | 77 | 35 | 0 | 3 |
| Constant-return candidate | 3 | 2 | 0 | 0 |
| Read conversion helper | 750 | 199 | 1 | 4 |
| Total | 889 | 258 | 2 | 8 |

The read wrapper completed in 37.484 s and forwards an index through a virtual slot. The previously recovered host table resolves a static target, which checks the same exclusive upper bound of 75 as the write target, retrieves a stored parameter and invokes a conversion function. The conversion probe completed in 10.795 s; evidence contains index-specific affine, inverted and nonlinear normalization branches plus indirect queries for selectable item counts. This supports bidirectional parameter normalization, not a verified round-trip for all values or an identification of named controls. The notification wrapper invokes the same write slot before conditional host notification. A neighboring candidate is a constant-return function and is not a parameter-name implementation.

Evidence IDs / private JSON SHA-256:
- Read wrapper: ev_8789d5111fc5310a1f19a0f2a4dc1d6e9fd71fa296e788a634a12728baef4919 / 0e4c013735b86958db274a8a5a92d070469fa16abecc99211a57a3bd9f7b4a01
- Read target: ev_801e24886a078de22c4482e5a8825952b32c2842c260da4db1371e38dc19f617 / b2efca6dba5314b81d54c52b03056759a395535599d20eb898be0cea0ce3a6a3
- Notification: ev_205ba9982caa3d0d94ebeb3636691237173255fef6c3e5f597c9905d37e55742 / 9e3e7db3dbd6eb413c02b47dc71e487cb3d023043650eff403c4aac7dfccef4a
- Constant: ev_9bcfe2922dc40212a4eddad4048d8c129f8e6316cf4e151376c71dd729f0d2cd / d3e1451608116a470d1833de69a264d5fface85916c7066b98e875084a7837c6
- Conversion: ev_8a8c7258e7a58046623f05f1318f60149b97452a2ee11fb01bf1ea07a929e8fd / 49f01a6f2aae6e99945308ee4ac43837eb5688a0d951dac62ddf085f0c437dfa

Next gate: named parameter enumeration, ideally in a licensed reference host, and behavioral measurement. Exact Retune Speed, Humanize, A4 mapping, sound parity and latency remain unverified. No vendor code, formula constants, reference binaries or private checkpoint published. No native V3 implementation or original product code changes.
