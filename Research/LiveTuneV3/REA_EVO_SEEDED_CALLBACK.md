# Live Tune V3 — seeded host callback boundary
2026-12-01. Continuation of REA_EVO_CHECKPOINT_REUSE.md.

Actual local REA 6.10.1 function query with Ghidra 12.2 on the SHA-256 verified Evo reference. A fresh REA process used REA_GHIDRA_SEED_FILE (one explicit function seed at the previously observed callback candidate) with checkpoint mode disabled, as required by the provider.

- Exit code 0, valid complete evidence JSON.
- Seed outcome: one function created; zero failed.
- Function body: 30 bytes, 12 assembly entries, one basic block, pseudocode present.
- Zero statically resolved callees, one unresolved indirect call.
- Evidence ID: ev_92857a2484dde298bfce47364fc01c1bcec9c59b7ce796a66170ae8073bec0c0
- Private evidence SHA-256: c4d9598fa953b22a82a9a1542598bcb72788bf16271d47ba67130b6e8cf47836

The wrapper forwards arguments through an indirect virtual dispatch. This is consistent with the observed VST callback boundary, not proof of the target's DSP semantics. A function seed is a caller assertion, not independent discovery. Next gate: establish the runtime dispatch target and validate host audio behavior. No commercial pseudocode, instruction bytes or private checkpoints committed. V3 implementation and audio equivalence remain unverified. No product source changed.
