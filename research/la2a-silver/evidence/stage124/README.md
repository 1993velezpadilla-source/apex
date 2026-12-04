# Stage 124 Evidence

Production integration and signal-path audit evidence.

- `integration_success.json` - full APEX Windows Debug + Release integration PASS
  (GitHub Actions run `47242349675`).
- `../stage123/integration_test.json` - latency dry-test root cause and fix.
- `../../SIGNAL_PATH_AUDIT.md` - production DSP/parameter path audit.

## Current state

- Monitoring mode is now a host-automatable parameter (`opto.monitor`) and has an
  editor toggle; it switches the core to zero latency and reports `0`.
- Reference mode remains `87/87/119`.
- Accepted DSP values: static `0.112/0.492 dB`; reference null `-20.13 dB`;
  Color-on `-13.73 dB`; PR 0.5 Color-on `-26.86 dB`.
- Zero-latency PR 1.0 Limit `-11.31/-13.19 dB`; `-15 dB` target open.
- Full broad DAW regression and Android ARM64 remain pending.
