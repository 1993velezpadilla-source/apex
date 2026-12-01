# Live Tune V3 — host parameter initialization and tonal table construction (phase 18)
2026-12-01. Continuation of REA_EVO_RESET_DOWNSAMPLE.md.
Local original Evo SHA-256 reverified: 278d03b4a88fe6ef59b48e5c1f70bc921b3ae530ea672879ef2ae21f0ce873d5. Four actual local REA 6.10.1 / Ghidra 12.2 function queries, using the existing private checkpoint, completed with exit 0 and complete JSON.

| Probe | Body bytes | Assembly entries | Direct callees | Unresolved calls | Wall time |
|---|---:|---:|---:|---:|---:|
| Host parameter defaults and initialization | 453 | 78 | 7 | 0 | 10.485 s |
| Host state initialization | 25 | 8 | 1 | 0 | 9.694 s |
| Tonal table construction candidate | 477 | 125 | 2 | 0 | 9.655 s |
| Parameter forwarding candidate | 47 | 19 | 2 | 0 | 8.969 s |
| Total | 1002 | 230 | 12 | 0 | 38.803 s |

Static evidence: the host initializer sets many default state fields and forwards three fields to a tonal configuration routine. The latter bounds one selector to 29 possible values and another to 12, distinguishes changes of these selectors from changes of a third argument, invokes a table lookup helper, and constructs a bounded table by repeating a pattern over octaves. This strongly supports a scale/key-related table construction interpretation. The names and contents of the available scale choices, exact third-argument semantics, downstream link to the period table in the correction DSP and public control mapping are not yet verified. The short initialization function sets an internal flag; the forwarding function checks object state before calling two helpers. No claim that either is Retune Speed or Humanize.

Private evidence IDs / SHA-256:
- Defaults: ev_39b2ae0fccd1789c07727e09cf06ddbeb1af7f1c98ea786d5d769e5e6033d7c7 / d9ab2121b40b972bd9af852bb584ef516d999d5e294df5a080bfbc0d600ac5f0
- State: ev_bb080010a8be07896a675d6325246c01235fd24c8f7d93a22a60f6001289e127 / e29dd9afa99db8b878f0beb71b2834ba51a45f7a8b713dea0cd12a4156d99209
- Tonal table: ev_8b980ef8705aed20f620f0097ce090e921b240afc05cccd8edef29e2ba3eacc4 / ffde60aa312a24bfe68cb6253ade297af892794da7c304b72daf6d3feaf3e826
- Forwarding: ev_a6bf083f0f47686c37624e014d31b8a0ff33502d4b9aca35e68f32feb99936c3 / 57fc673c756d49511ba619734a6cbb5551c87a1c0aa92214c0d81ddc4f2142c1

Next gate: identify the tonal table lookup and adjustment boundaries, establish the observable scale/key behavior and confirm the parameter connection to pitch correction. Independent V3 implementation and licensed reference-host audio tests remain pending. No vendor code, table contents, binary or private checkpoint committed; no original product source changed.
