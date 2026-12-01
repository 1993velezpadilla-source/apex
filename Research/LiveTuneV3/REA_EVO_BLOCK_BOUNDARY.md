# Live Tune V3 — static dispatch resolution and block processing boundary
2026-12-01. Continuation of REA_EVO_SEEDED_CALLBACK.md.

Actual local REA 6.10.1 / Ghidra 12.2 queries on verified Evo x86 SHA-256 278d03b4a88fe6ef59b48e5c1f70bc921b3ae530ea672879ef2ae21f0ce873d5; private checkpoint mode reused. No reference bytes, pseudocode or checkpoint published.

| Probe | Exit | Time | Observation |
|---|---:|---:|---|
| inspect-native-instruction | 0 | 8.755 s | Constructor-associated class table: 158 pointer entries |
| inspect-native-data-type | 0 | 10.187 s | Unavailable at interior slot; not positive type evidence |
| read-bytes | 0 | 10.309 s | Complete four-byte pointer read; static dispatch candidate resolved |
| function (dispatch target) | 0 | 10.296 s | 391 body bytes, 116 assembly entries, 5 resolved callees, 2 indirect unresolved |
| function (block processing callee) | 0 | 11.218 s | 2270 body bytes, 746 assembly entries, 2 resolved callees, 2 indirect unresolved |

The static candidate is derived by matching the constructor's class-table assignment with the callback wrapper's virtual-slot offset, then reading the slot through REA. Runtime dispatch has not been observed. The target forwards the three block arguments to a second recovered function. That function includes conditional buffer copy, very low amplitude noise addition consistent with denormal avoidance (purpose inferred), recurrent filter stages preserving history, and sample-rate conversion-like loops. There are two unresolved indirect calls. These observations do not prove the pitch detector, correction algorithm or reason for any specific APEX click/pop.

Evidence IDs / private JSON SHA-256:
- Table: ev_131d6056a2ec85d29c8823d096847a77ffd7d07eb6e81d7eb48d3d44849033c9 / 7df35bc4b7ef2514cb805410bf13f20e19ce123d74103402297fb25469c53695
- Interior type: ev_03b3535eb14576a34785a24443eca57d3cfbec98156a79ab32085298817eff4f / 2270ad6c1fe1935141be1fdc48fbe5f3278ead571807c48babb59a69668f368c
- Pointer: ev_294bf8b79533ad982b72ab3226fda05406c28d02b9bdc3ed60ada92ea1cdd457 / 82d0d13edb901328f322fc4e82ad5e59f11d95bb39cf91dfbcf3fd7f7ed7816d
- Dispatch target: ev_320117b74cdd5357d1a21aa99168a5c6a65ad026393ed8415fdd6a596490fcce / dae0dfa23e2f406c0362416836ab83a0c83a932a56fefd17890cd25054447c63
- Block callee: ev_a715a027e33a433d5e53d56040e934e8240ac90f8402bc648748894ae11c0a50 / 87379ec1d6f786f7beabd80884c1357d4b357deed089d773574e5fde151a4985

Next: resolve the two indirect calls in the block callee; confirm runtime path using a licensed supported host before any parity assertion. V3 native implementation and audio tests are pending. No APEX product code modified.
