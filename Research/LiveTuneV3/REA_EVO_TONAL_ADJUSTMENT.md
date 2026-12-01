# Live Tune V3 — tonal lookup and adjustment boundary (phase 19)
2026-12-01. Continuation of REA_EVO_TONAL_TABLE.md.
Local Evo reference SHA-256 reverified: 278d03b4a88fe6ef59b48e5c1f70bc921b3ae530ea672879ef2ae21f0ce873d5. Four local REA 6.10.1 / Ghidra 12.2 function queries using the existing private checkpoint completed successfully, with full JSON.

| Probe | Body bytes | Assembly entries | Direct callees | Unresolved calls | Wall time |
|---|---:|---:|---:|---:|---:|
| Tonal lookup wrapper | 36 | 10 | 1 | 0 | 10.36 s |
| Uniform table adjustment | 85 | 27 | 0 | 0 | 9.05 s |
| Host configuration candidate | 143 | 48 | 5 | 1 | 9.78 s |
| Lookup metadata helper | 217 | 43 | 1 | 0 | 9.94 s |
| Total | 481 | 128 | 7 | 1 | 39.13 s |

Static observations: the lookup wrapper calls a helper and writes a short value and a pointer selected from a table. The adjustment helper updates all active tonal table entries by a common integer offset and saves a state field. This supports a global tonal adjustment interpretation but does not establish the mapping to A4 calibration or transpose. The metadata helper initializes a local array; its decompiled signature and implicit return-register flow are incomplete, so the selection rule is not proven. Host configuration candidate contains conditional state changes and an indirect virtual notification; its user-facing parameter identity remains unknown.

Evidence IDs / private JSON SHA-256:
- Lookup wrapper: ev_45f061cb14bf48a8b0c2f7103aa0a1479cd9d7575a32fb11e1db5779e22e42ab / b4341e69406d2e70823485cae985c076d8f4276e337db629dfbd33e5c19fc89e
- Adjustment: ev_551cfe10bef289f675fe1071af866eb24df549dcf98bbda06211efb1ce655626 / 5390c691fbb4704f7e2a2e4055ce870f44c4d52c58b535ee5978800ba9b9f004
- Configuration: ev_036f567953f6f27bf1ab6cffd706d517bfdf571536dc62886c6335d2fac0a7cf / 2bd68bc228a78dc471b2e3b36d6448bba4d4dbc127a103786118b8dddc115cd3
- Metadata: ev_c6b04b038d6a47e8d41a78714a3b8618ed7b6305e79cdb304cb1d517b4ec71dc / 869c618eedc5f509b21e8a933a61dd051ba3fb1a3a21f6060237fd59f8dea431

Next gate: validate observable control behavior and parameter-to-DSP connection, rather than equating successful function queries with functional parity. No vendor code, table contents, instructions, binaries or private checkpoints published. Native V3 implementation and licensed reference-host runtime tests remain pending. No product source modified.
