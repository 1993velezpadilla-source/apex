# Evo REA checkpoint reuse and host callback boundary
2026-12-01. Continuation of REA_EVO_BASE_PARTIAL.md.

Private Ghidra checkpoint mode enabled with REA_GHIDRA_CHECKPOINT_DIR. REA 6.10.1 / Ghidra 12.2 completed the previously cancelled base function and its direct base initialization callee. The checkpoint directory is about 8 MiB and is not committed.

| Probe | Exit | Body bytes | Assembly entries | Direct callees | Unresolved calls |
|---|---|---:|---:|---:|---:|
| Base retry | 0 | 37 | 14 | 1 | 0 |
| Host interface initialization | 0 | 179 | 50 | 2 | 0 |

Both contain pseudocode. The second command completed in 10.450 seconds with checkpoint reuse enabled (not a controlled speed benchmark). Host initialization contains VST interface callback references; their behavior is not established.

Evidence IDs and local SHA-256:
- Base retry: ev_c8fc338d3604e5c1062d653279d15b5f3079057160ebe972919a157feec17be7; 94fd0235b258cbd746caf609fb375f84cb3704fa52b07df2e41bec26c80a821f
- Host initialization: ev_bcf4a14652c2178cac909b6c959adb5ea898da9cc66cbbfd2c0359b806aa9e37; 14132d20a15d1b3e155814d1a6f9f063555e52dc3f65f10ee34ebd828f9d65b8
- Candidate callback instruction: ev_cf2b1714aad8c6ce43a3e1f0dda52960d616d2bc2570e787b2060b09667f3223; e86b8ff56219244b4c8ba722572ce03044c4d41b4b266e0438b5f3e9803fab59

Candidate callback function query returned exit 1: no procedure defined at observed label. REA inspect-native-instruction returned exit 0, decoded x86 instruction and one incoming DATA reference from the host initializer; no containing procedure. This is a candidate, not a confirmed processing implementation. REA suggests a fresh session with explicit function seeds (incompatible with checkpoint mode). No proprietary instruction bytes, pseudocode or checkpoint published.

No V3 engine or parity verification yet. No product source changed.
