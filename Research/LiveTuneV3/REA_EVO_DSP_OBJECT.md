# Live Tune V3 — DSP object dispatch verification
2026-12-01. Continuation of REA_EVO_BUFFER_LIFECYCLE.md.

Actual local REA 6.10.1 / Ghidra 12.2 commands on verified Evo x86 reference using private checkpoint. Five new commands completed successfully.

| Probe | Result | Time (s) |
|---|---|---:|
| Host object slot read | Complete four-byte read | 9.031 |
| Host object candidate | One-byte return-only routine; rejected as DSP target | 9.069 |
| Separate DSP object constructor | 487 body bytes, 131 assembly entries, 7 direct callees, 0 unresolved calls | 9.594 |
| DSP object slot read | Complete four-byte read | 9.331 |
| DSP object processing candidate | 6794 body bytes, 1786 assembly entries, 16 direct callees, 9 unresolved calls, pseudocode present | 10.769 |

Correction to prior hypothesis: the block wrapper receives a distinct object pointer from its caller, rather than the host object itself. Existing REA assembly and constructor evidence establish the member assignment; the new constructor probe identifies the separate DSP class table. Both previously unresolved block-wrapper calls use the same virtual slot. Reading that slot on the separate object table and querying the resulting address yields the substantial processing candidate. Static resolution conditional on the observed constructor and object identity; runtime dispatch not observed. The return-only host candidate is retained as negative evidence.

Private evidence IDs / SHA-256:
- Host slot: ev_6563a1b07f39dce508cc929db1cb090ad44977098e0b0723934d367de43a1559 / cbde4964cb558dc119077ca30d23de7e35d05dcdfda6b9ad0c69c7390953dad1
- Rejected candidate: ev_e79d87cd8bf5ae82a9c66af6ab16505d992bb4fcbecd2bb2e1f55d7ddecd640e / 8e6d0877326c42756a93413e6ef683800457e443b9d6685b24d9b327e5137a75
- DSP constructor: ev_d75ed99c67835a4258a347a0ce924df047cb4ebefcfe270f7acc3041261cdbcd / 08c78d775e57b160f00c84a636823ea097ec28157b516aee7dc4c84f722d5888
- DSP slot: ev_dfbeb6b5d084ddbd4da79af195d711ecfff15f3d2f989c0f088fc53f70c11dde / 90443cb079406279f9af169463bfaa14a249a0f7f2c2e612ded7746d08217e03
- Processing candidate: ev_5ca75f8883ffb7574c5127804de78f9f472c8a158e8815a59e505dd7032da3d3 / e59ed83dcf5891f60e6c6ef57c288715006e9c2480e2cd2ac94789adc7efcfb5

No vendor pseudocode, binaries, instruction bytes or checkpoints published. This is structural static evidence, not a verified pitch detection/correction algorithm, audio-quality guarantee, latency measurement or native engine. Next gate: characterize observable audio behavior using a licensed supported reference host and independently implement/test APEX behavior. No product source modified.
