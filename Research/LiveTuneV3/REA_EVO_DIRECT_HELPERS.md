# Live Tune V3 — direct DSP helper coverage (phase 12)
2026-12-01. Continuation of REA_EVO_TONAL_COORDINATES.md.

Verified the Evo reference SHA-256 again: 278d03b4a88fe6ef59b48e5c1f70bc921b3ae530ea672879ef2ae21f0ce873d5.
Three local REA function commands with Ghidra provider and private checkpoint completed with exit 0 and complete JSON. No vendor code or binaries included.

| Probe | Body bytes | Assembly entries | Direct callees | Unresolved calls | Wall time |
|---|---:|---:|---:|---:|---:|
| Recurrent filter sample update | 66 | 24 | 0 | 0 | 10.039 s |
| Numeric conversion helper | 145 | 47 | 0 | 0 | 9.963 s |
| State flag setter | 4 | 2 | 0 | 0 | 10.142 s |
| Total | 215 | 73 | 0 | 0 | 30.144 s |

Static observations: the first helper is consistent with a second-order recursive filter using double-precision state and coefficients; the second is consistent with x87 floating-point to integer conversion, and contains compiler/runtime-like control logic; the third sets a state flag. No evidence that any of these alone selects a target note. This closes the remaining three non-external, non-thunk direct callee probes of the Phase 8 candidate: 13/13 have individual observations, excluding the two import thunks and one external function. Nine computed calls in that parent function remain unresolved. Static coverage does not establish full DSP behavior.

Evidence ID / SHA-256:
- Filter: ev_e7c2edc04892eab46f2d0b87b28dba69a0804a00e9b7468c35515902310b8192 / 48ac224a61e69f98fbd6c1f78ddf548ab7fd1d20366f60d1fdbbdfeae712ad57
- Conversion: ev_6012b608c0492c8eb04e67b9d2ee3f1df503d5a5a31e3981455ab66cdfb30169 / 9e3913b2810e424e210bd3c084c8ccf260fd2b891dea991be8c638fe5cd8cc4b
- Flag: ev_d00b6ba2a3b9f436aa52fad974c10754d7bdb4bf0c4d11209d35051c988254b4 / ef663666421d652202ff7fcb1bc04e29c5e7e7255e226e5c622f129ac512b015

Next gate: classify the parent computed calls and distinguish actual note selection from numeric support. Validate observable behavior in a licensed host before equivalence claims. No native V3 implementation, runtime audio measurements, or product source changes.
