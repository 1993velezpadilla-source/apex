---
description: Resume the APEX/REA autonomous research protocol from persistent state
---

# /apex-research

Persistent continuation protocol for the APEX ↔ REA ↔ GitHub research loop.

## Trigger words
`GO`, `CONTINUAR`, `OPENCODE`, `OPENPOSE`, `APEX RESEARCH` mean: continue the next
pending technical task within the established scope. Do not answer with a plan when
you have enough access to execute.

## Each run, in order
1. Read `research/la2a-silver/CURRENT_STATE.md`, `NEXT_TASK.md`, `CHECKPOINTS.json`,
   `DSP_EVIDENCE.json`, `CHATGPT_HANDOFF.md`, `REA_BRIDGE.md`.
2. Verify GitHub state (`git log`, branch, open PRs/artifacts) and that local evidence
   still matches the recorded hashes.
3. Confirm the tools actually present (`TOOL_REGISTRY.json`). REA 6.10.1 + Ghidra 12.2 is
   present on the Windows host; the REA Audio add-on is still absent. Never assume
   checkpoint archives exist.
4. Identify the next executable task from `NEXT_TASK.md`.
5. Execute it with real tools (build, run, measure, REA). Never fabricate results.
6. Save numeric evidence; update `DSP_EVIDENCE.json`, `BENCHMARKS.json`, `RESEARCH_LOG.md`,
   `CURRENT_STATE.md`, `NEXT_TASK.md`, `CHATGPT_HANDOFF.md`. Rebuild the REA bridge with
   `tools/apex-rea-bridge/build-manifests.mjs` when measurements change.
7. Commit/push to a `research/...` branch (never commit proprietary DLLs, lunacomponent
   bundles, licenses, iLok data, or commercial-plugin audio renders).

## Guardrails
- Do not modify licenses, authorization mechanisms, or proprietary binaries.
- Publish only own code, documentation, and permitted numeric experimental results.
- Request user input only for real blockers: missing tools/archives, credentials,
  purchases, or destructive changes.
