# Live Tune V3 — correction-path evidence (phase 16)
2026-12-01. Continuation of REA_EVO_ENVELOPE_TRANSFORMS.md.
Reverified Evo SHA-256 278d03b4a88fe6ef59b48e5c1f70bc921b3ae530ea672879ef2ae21f0ce873d5. Reopened the existing Phase 8 REA evidence JSON and performed two new local REA 6.10.1 / Ghidra 12.2 function probes with private checkpoint reuse.

| New probe | Body bytes | Assembly entries | Direct callees | Unresolved calls | Time |
|---|---:|---:|---:|---:|---:|
| Sample-rate configuration | 736 | 139 | 0 | 1 | 10.37 s |
| Base DSP initialization | 824 | 179 | 10 | 0 | 9.88 s |

Both commands exited 0 and yielded valid complete JSON. Configuration selects internal rate divisors and coefficient sets depending on the supplied sample rate and dispatches an indirect configuration call. Base initialization establishes persistent DSP state, allocates history buffers and initializes default sample-rate-related fields.

Reopened Phase 8 parent evidence: after period estimation, one branch searches a table of lower/upper period boundaries, adjusts the index across octave boundaries, derives a correction ratio and smooths the ratio using persistent state. Later portions update two fractional read positions in circular sample history, use three-point polynomial interpolation and blend alternate reads with bounded transition weights. This is substantial static evidence consistent with period-target selection and time-domain pitch modification, and narrows the next investigation to table construction, parameter mapping and runtime validation. It does not establish the exact user-visible scale policy, Retune Speed/Humanize mapping, effective latency or absence of chorus/artifacts. x87 implicit dataflow remains a decompilation limitation.

Evidence IDs / SHA-256:
- Sample rate: ev_bff352000de6398d52339fa39ab5daaea61b6054f7799fed1b64a42ca7fa23b7 / 47f1f456e2f44f0e39500846ae37a34d7c706c5ca790121bad22ff8c6cfe690c
- Base init: ev_631876bcc1e45fca3b6d8ecd9d2e7d6ae31dae674c0197a9e322273b4942820b / f7a6aab00c02dc59be69d1313431bcff921256a4c931ad5ca6b3017eedcf3026
- Reopened parent (not a new probe): ev_5ca75f8883ffb7574c5127804de78f9f472c8a158e8815a59e505dd7032da3d3 / e59ed83dcf5891f60e6c6ef57c288715006e9c2480e2cd2ac94789adc7efcfb5

No vendor pseudocode, instruction bytes, coefficients, binaries or private checkpoints published. No native V3 implementation, audio runtime testing, or measured equivalence. Product source untouched.