# Live Tune V3 — verified offline REA checkpoint

## Reproducible toolchain
- REA 6.10.1, Node 24.22.1, Ghidra 12.2, Temurin JDK 25.0.5.1.
- GitHub Actions readiness: 46661417903 (PASS).
- Portable CLI: 46667457914 (PASS), artifact 15497851993.
- Split offline provider: 46668295855, artifacts 15500295217, 15500735112, 15500485223. All downloaded and assembled locally; SHA256SUMS verified for Ghidra and JDK.
- Local rea doctor reports Ghidra available, version 12.2.
- Commercial references remain private. No extracted code or reference binaries are published by this checkpoint.

## Local reference verification
| Input | SHA-256 | REA inspect-artifact |
| --- | --- | --- |
| Evo | 278d03b4a88fe6ef59b48e5c1f70bc921b3ae530ea672879ef2ae21f0ce873d5 | PASS |
| Pro | 38c42d0b4b260fa72e7ed4af58cb9e271cc48c9fc72372463254f040bbbf76f3 | PASS |

Actual command: rea function <private-evo-file> VSTPluginMain --provider ghidra --json

- Exit 0, valid complete JSON.
- x86 entry: VSTPluginMain, 0x10022070.
- Provider reports 58 function-body bytes, 31 assembly entries, one callee, and pseudocode present.
- Evidence ID: ev_38ea2748b572b483123c7ea19860e88e0b0c2f407a7129c4d19d78d41226b195
- Local evidence SHA-256: 8ecc4e099003e2ccb34929b78e32d4e3b4754ef51c77e917debea6cecbf8aba7

Pro GetPluginFactory deep analysis returned cancelled after the local execution time limit. Not a passing deep-analysis result.

## Scope
Static entry-point analysis does not establish pitch-correction behavior, native ARM64 compatibility, latency, audio quality, or sound parity. V3 engine not implemented. The original APEX development branch is unchanged. Next independent engineering work should target measurable pitch-correction behavior and audio continuity, without copying proprietary implementation into the public repo absent appropriate rights.
