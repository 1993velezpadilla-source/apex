# Live Tune V3 Evo — isolated release gate

2026-12-01. User selected the Evo-inspired independent native engine and explicitly requested notification before main integration so the GUI can be revised together. Pro 11 research is parked; no work on that branch.

## Frozen reference
- baseline/live-tune-v3-evo-android-verified: 423c12501b25540604a76276cc98c1a6af4f190f.
- Standalone 0.3.1 user-confirmed on Pixel Fold with direct headphones. USB Volt 1 not yet verified.
- Android workflow 46764491778: ARM64 and x86_64 builds passed. x86_64 emulator launch passed; ARM64 emulator startup not executed. These are prior build results, not new results for this commit.

## Current checkpoint
- Strengthened emulator startup check: require launch Status ok, resumed activity for exact package, consistent process ID across samples, visible panel content and existing palette check. Retain foreground and screenshot evidence. This is a heuristic, not a full GUI certification.
- No DSP, GUI, parameters, Android runtime code, build signing, or main-branch edits.
- New startup test not yet executed in CI. Do not label it PASS until actual run results exist.

## Required before integration
- Verify isolated Windows and Android builds/regressions including bypass, parameter automation, sample-rate changes, block-size changes, reset, actual latency, clipping and discontinuity tests; retain measured results.
- Verify Pixel Fold with USB Volt 1 physically at supported 44.1/48 kHz and buffers; record routing and underruns. Do not infer USB performance from direct headphones.
- Preserve known-good Evo sound and avoid changing DSP without controlled comparison.
- STOP before merging, cherry-picking, or otherwise integrating into main. Notify user for GUI revision (including original Apex identity, no vendor icon); user approval required before integration. No automatic merge or production release. GUI gate remains open until explicit approval.

The gate is a documented project requirement, not a branch protection setting. Keep all work on the isolated branch until the user explicitly approves integration.
