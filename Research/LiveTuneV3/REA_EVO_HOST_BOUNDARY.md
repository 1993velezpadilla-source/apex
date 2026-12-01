# Live Tune V3 — Evo host boundary trace
Date: 2026-12-01. Continuation of REA_OFFLINE_CHECKPOINT.md.
Private local target: exact Evo x86 DLL (SHA-256 278d03b4a88fe6ef59b48e5c1f70bc921b3ae530ea672879ef2ae21f0ce873d5). REA 6.10.1, Ghidra 12.2; both probes exited 0 with valid complete JSON. Only aggregate evidence is published here, not vendor pseudocode or binaries.

| Stage | Body bytes | Assembly entries | Directly resolved callees | Unresolved calls | Pseudocode |
|---|---:|---:|---:|---:|---|
| Plugin creation routine reached from VSTPluginMain | 127 | 39 | 2 | 1 | Present |
| Constructor reached from creation routine | 1826 | 473 | 19 | 52 | Present |

Evidence identifiers and local SHA-256:
- Creation: ev_58ea10f6fe06c65ce208e584d8630511fda8e7d6b283db4cf61335e4116d561c; fdc4a6e45f3d16ed9fd7eef36a2e9bf639ab3d658e84b7871f09471fd898e4e1.
- Constructor: ev_a18e762c560c599b344b56888e013d9a0852bcc39ed866c1d2abc510d4c9fda9; e74fd6688a1c23bc7a6a319e03618c57da715a0c5b40dbdb840cf73d16323751.

Observed host-side creation and initialization are not pitch detection or pitch shifting. Indirect call targets are not proven by this trace. Next gate: identify host audio processing callback using VST interface semantics and evidence, then validate observable behavior against licensed reference on a supported host. No DSP, latency, artifact-free audio, 1:1 equivalence or Android compatibility claim is made. No product source modified.
