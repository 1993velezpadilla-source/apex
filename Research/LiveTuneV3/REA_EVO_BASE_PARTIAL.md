# Evo VST base boundary — partial REA observation
Date: 2026-12-01. Continuation of REA_EVO_HOST_BOUNDARY.md.

Actual local REA invocation on the verified Evo reference: function 0x10022b30, provider ghidra. The invocation reached the 95-second host execution limit and returned a cancellation envelope. Its nested partial observation identified the AudioEffectX base initialization (37 function-body bytes, 14 assembly entries, one resolved direct callee, zero unresolved calls in this routine). All these are observations within a cancelled request, not a passed analysis.

Evidence ID: ev_fafbca1d87d9abdb2ff78b5f790c8cbd4671a3287272c5ac64f9c8439793be06
Cancellation envelope SHA-256: ee469ba403f0871d8a2181f6bb8a2a01d0b7f5463ba83b3c2ff7f31d75193140

REA's own returned limitations document REA_GHIDRA_CHECKPOINT_DIR for private native-program checkpoints, and REA_GHIDRA_DECOMPILE_TIMEOUT_SECONDS for bounded per-function decompilation. Investigate checkpoint reuse to reduce repeated import overhead. Do not count the cancelled result as complete or publish private checkpoints.

Next gate: complete base initialization analysis, establish audio callback mapping, then evaluate functional behavior against the licensed reference. No confirmed audio callback, DSP parity, native implementation, or audio-quality test in this step. No commercial pseudocode, binary or private checkpoint published.
