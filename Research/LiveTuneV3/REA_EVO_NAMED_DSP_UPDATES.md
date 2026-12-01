# Live Tune V3 — named parameter DSP update paths (phase 24)
2026-12-01. Continuation of REA_EVO_PARAMETER_NAMES.md.

Local Evo SHA-256 reverified: 278d03b4a88fe6ef59b48e5c1f70bc921b3ae530ea672879ef2ae21f0ce873d5. Reopened the phase 21 parameter-write evidence and matched its branches to the phase 23 name mapping. Four new local REA function commands with Ghidra provider and private checkpoint completed with exit 0 and complete JSON.

| Probe | Body bytes | Assembly entries | Direct callees | Unresolved calls |
|---|---:|---:|---:|---:|
| Auto retune/Humanize forwarding | 36 | 10 | 1 | 0 |
| Shared DSP update | 226 | 60 | 2 | 0 |
| Pitch ref forwarding | 26 | 8 | 1 | 0 |
| Pitch ref DSP storage | 15 | 3 | 0 | 0 |
| Total | 303 | 81 | 4 | 0 |

Observed: named Auto retune (4) and Humanize (61) share a host update branch under an internal mode condition. Both current values are forwarded to a DSP helper with double-precision arguments. The receiving routine stores both values, computes two related nonlinear coefficients and a state increment. Implicit x87 power-function arguments are not established by the pseudocode; exact time constants and audible effects remain unverified. Named Pitch ref (34) follows a separate forwarding path that stores a 16-bit value in the DSP object. Its physical units and connection to actual A4 frequency have not been demonstrated.

Evidence IDs / private JSON SHA-256:
- Shared forwarding: ev_25921252aa49626b8d836b1c7b0bf1d8638f1edcd42168873fda2e6c3fa907dc / f105c4f5eb428189b7b574cee3a7b4954a97f647b3230d795429ce5492e7cfa8
- Shared DSP update: ev_6360537c4af16cafce736fdb2dc2ff2e098c401684701b60f1c69650277cb6e2 / 28c5472966aac377ab07e58deeae9ed4ddaf8a546bc6792574c99077090049af
- Pitch ref forwarding: ev_bb9670909340db5cca9e48237b227291d095eae29c502db6a18a866f639f3f91 / c0c606dfa8812e170d19d34778093c1eea2c1b00dc01e86de1742410d959dc4d
- Pitch ref storage: ev_826f85f768d865fbdcb701344abdec89b46351eb447e9b160a3e3c115ee600e1 / 834b1ed1975ff920b706a40f32e3628946e242cf0d76969f8de47d4d11a6c1ac

Next gate: verify actual control timing, sustained-note behavior and tuning-reference behavior with a licensed reference host. No vendor code, constants, instruction bytes, binary or private checkpoint published. No native V3 implementation, runtime parity or original product changes.
