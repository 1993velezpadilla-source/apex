# Live Tune V3 — scale/key dispatch and FlexTune availability (phase 28)
2026-12-01. Continuation of REA_EVO_FORMANTS_TRANSPOSE.md.

Both local reference SHA-256 values were reverified:
- Evo: 278d03b4a88fe6ef59b48e5c1f70bc921b3ae530ea672879ef2ae21f0ce873d5
- Pro: 38c42d0b4b260fa72e7ed4af58cb9e271cc48c9fc72372463254f040bbbf76f3

Actual local REA 6.10.1 / Ghidra 12.2 commands; Evo used the existing private checkpoint.

| Probe | Status | Observation |
|---|---|---|
| Evo analyzed-string regex search for FlexTune | Exit 0, 9.427 s | Zero matches |
| Pro analyzed-string regex search for FlexTune | Timeout | No complete JSON result |
| Scale/Key host dispatch | Exit 0, 9.353 s | 173 body bytes, 57 assembly entries, 4 direct callees, 0 unresolved calls |
| Detune host dispatch | Exit 0, 8.780 s | 61 body bytes, 19 assembly entries, 2 direct callees, 0 unresolved calls |

The previously verified named parameter-write mapping identifies Scale and Key as sharing an update routine. The new REA query confirms that it consults tonal configuration helpers and dispatches to one of two DSP update functions depending on a selector. The other probe confirms a separate Detune update path involving a power operation and a DSP call. Exact numerical semantics and implicit x87 arguments remain unverified. An empty analyzed-string search is not proof of absence from the binary: REA explicitly limits this search to Ghidra-defined string data. Pro's incomplete initial analysis is not a passing probe. FlexTune availability and behavior remain unverified.

Evidence IDs / SHA-256:
- Evo FlexTune search: ev_dfc742f75c8ad1f1a48801bb8c157c77883406802859b9aeaf78db022743b2d6 / dea310832b7859ca55749c3195b9c5d1dade660fe38f125e5bb1f6988d64c97c
- Scale/Key: ev_6f6e4fe6b07c54fc419c1727b1b083071f5ddfe9c31dcf843b931d76f1780da5 / bb7e68aa37e18265736292fed1e7b08fc068ad5e5a357b99b04abb6b1aad1588
- Detune: ev_f60db343e3194944f95118764241c35f9acfc752ae752951e06a6dc19db3c02a / ef508feee5d9d9767df7d2a41e82cd6bc3488717be14cb93e0db602e612d4367

Next gate: examine the two DSP configuration recipients, and measure named control behavior on a licensed host. No vendor code, formula constants, instructions, binaries or private checkpoints published. No native V3 implementation, measured audio equivalence or product source changes.
