# Prism REA Phase 04 — 2026-12-01
Actual REA 6.10.1 search, Ghidra 12.2, checkpoint restored (SHA256 c57b7bbb5f81077936648ed7e0d99041af5f327aceba9a95f9e1ea4374e4d64e).
Command: rea search <private-vst3> <feature-regex> --mode regex --kind strings --provider ghidra --json --timings
Exit 0; 9483 ms; 139 matching defined strings (including irrelevant runtime and resource labels).
Evidence: ev_9485d408c10135d21965250f3b27228a08109cd410db2b97b612345d8d2253a9
JSON SHA256 47268fe190121f993c18e88ddcce4aedc2d442ee6d4e61f1135f1681c43b8ed4.
Reference SHA256 b2f60a936d6949b8c0dae0342ca639df726d1c765bb6e9c0d781b8bd93ee6f4c.
No target execution. The evidence is embedded feature descriptions and parameter labels, not measured DSP or implementation equivalence. No proprietary source or visual assets reproduced.

## Independent behavior requirements and APEX source gaps
| Feature | Reference evidence address | APEX gap / acceptance |
|---|---|---|
| Slope control | 0x18022cbf0, 0x18022cdd0 | Current ApexQ4Editor menu offers ten fixed choices; add continuous editing and verify actual filter response; distinct brickwall behavior must be measured. |
| Dynamics auto/manual | 0x18022d7b0, 0x18022d870 | Existing editor expansion only changes visibility, processor threshold auto defaults off for old-session compatibility; new-band auto behavior must be explicit without altering saved state. |
| Dynamic range and bypass | 0x18022d980, 0x18022dc80, 0x18022dd00 | Verify enable, bypass retaining range, clear, signed visual range, group gestures and measured gain. |
| Program-dependent envelope | 0x18022e0c0, 0x18022e1d0 | Processor currently uses explicit seconds; require adaptive envelope response tests rather than a cosmetic percentage label. |
| Per-band trigger filter | 0x18022e000, 0x18022e2e0 | Editor explicitly has shared external input selection and band-linked/full-band filter; independent source, free high/low cutoff and audition are missing. |
| Spectral dynamics | 0x18022db00, 0x18022e440, 0x18022e6b0, 0x180235960 | Per-band spectral switch exists but density and tilt are global hosted parameters. Add independent state only with append-only ABI and migration; verify selective gain via two-tone tests. |
| Phase and resolution | 0x180231020, 0x1802311e0, 0x180231590, 0x180231950 | Processor phase is binary; genuine third mode and resolution-dependent restrictions need measurement and PDC testing. |
| EQ Sketch | 0x18022f920 | Verify replace-vs-append semantics, undo and cancellation in APEX implementation. |
| Output compensation | 0x1802321f0 | Verify static estimate independent of incoming level; no equivalence claimed. |

Compared against APEX editor blob 93a5b55be29032ae661f93525393e98721171a84, processor CPP 3a0f48886012ea4e4ef5f07cad59b1a38e61c59a and header 96a4db61d9f7edb997ec97be65bf8fb1f00baabf.
Priority: first fix new-band auto workflow without mutating legacy presets, then continuous slopes with numerical response validation, then per-band trigger and spectral state. Do not change existing normalized parameter meanings or advertise features before their DSP is functional.
No production changes or CI execution in this phase. Raw evidence remains private workspace; cross-session persistence not certified.
