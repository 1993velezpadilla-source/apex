# Stage 116 Evidence

Sanitized numeric evidence for the UA LA-2A Silver native capture and REA static analysis.

## Contents

- `latency.json` — impulse latency at 44.1/48/96 kHz.
- `sweep.json` — 39 Peak Reduction × input-level rows (Comp + Limit).
- `sweep_derived.json` — derived transfer rules.
- `sweep_table.md` — human-readable transfer table.
- `freq.json` — 14 frequency-response rows.
- `emphasis.json` — 6 Emphasis rows (raw normalized values; text mapping is inverted).
- `ar.json` — 6 attack/release rows (Comp/Limit at PR 0.5/0.75/1.0; no raw curves).
- `rea_static.json` — target identity, PE exports, and static inventory counts.

- `rea_factory.json` - `GetPluginFactory` behavior, parameter-registration summary, and embedded manifest order/bypass mapping.

Emphasis mapping: normalized `0` displays `100`, `0.5` displays `50`, `1` displays `0`.

## Not published

- Commercial plugin DLL/bundle.
- Raw WAV renders.
- Raw REA disassembly, decompilation, or string dumps.
- Licenses, iLok data, or credentials.

Raw WAVs: `C:\APEX_WORK\evidence\stage116` (local only).
Raw REA Evidence: `C:\APEX_WORK\evidence\stage116` (local only).
