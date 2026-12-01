# Reconstruction state — December 1, 2026

This is the continuation authority for the supplied Evo reconstruction.

## Completed

- The supplied Evo SHA-256 is in manifest.json; do not substitute a similarly named binary.
- Archive: 1,549 Ghidra pseudocode functions; 25 unresolved inventory candidates.
- analyze_evo_boundary.py verifies original instruction anchors and resolves the replacing callback through App_Effect +0x20, DSP receiver at +0x29c, wrapper 0x10035900 and DT_DSPObject +0x10 -> 0x1002f330.
- Boundary/dsp-boundary.json contains 57 direct-FUN-call functions, selected resolved virtual calls and 92 referenced globals. rdata.bin and data.bin preserve mapped constants/arrays. This is not complete external/indirect-call closure.
- Native/EvoBiquadPort.h reconstructs 0x10035000, 0x10024400, 0x10024440 and 0x10024450.
- The native math component passed original-instruction oracle comparisons in 53-bit and 64-bit x87 precision: 65,536 binary32 outputs, 262,144 streaming history values and 272 coefficient/setup values bit-identical across both runs.
- The generated research voice harness failure was corrected on PR #186 source head 4156c575cfc72a1972522b0f58573a07077e9013. Its complete real-voice CI run 46649674102 passed.

## LPC continuation

- Added four original LPC sample/state routines, four coefficient recursion/transforms and vector averaging (0x10035610) with fixed owned storage. Together with the prior filter routines there are 13 reconstructed routines, plus the 0x100318c0 history-offset leaf represented as a constant.
- In 53-bit and 64-bit original-instruction comparisons, LPC stages matched 196,608 audio values, 294,912 state values and 288 bank snapshots. Coefficient routines matched 55,944 values plus 72 status results. Frame averaging matched every output/sum/history/index snapshot across 3,072 updates.
- No original math calls were stubbed in these component comparisons. Native/LPC_LAYOUT.md records state offsets and the sequential extended accumulation corrected from the decompiler's misleading regrouped expression.
- The original analysis-window builder 0x10032410 remains to port. It must feed the native recursion and averaging with actual windows before claiming a complete LPC estimator.

## Next work

ARM64 continuation: `Native/ARM64_STATUS.md` records actual static aarch64
Linux execution under QEMU. Twelve LPC/averaging/configuration routines match the PC53
original-byte fixtures exactly using an explicit binary64 scalar. The biquad
sample recurrence fails strict binary64 parity at subnormal magnitudes; its
4,013 state differences and one signed-zero output difference are preserved
in reports. Both extended precision modes still pass for all 16 routines.
`evo-native-components.yml` adds DLL-free native replay against original trace
digests. This does not complete Android integration or resolve the full engine.

Gain configuration continuation: `Native/EvoLpcGainMapperPort.h` now also
reconstructs 0x10031ef0, 0x10031fc0 and 0x10031fe0. Original SSE/x87 conversion
branches execute in the oracle. For each mode, 224 prepared-profile and 604
configuration/remapping cases match exactly (274,448 binary64 and 4,072
integer values). PC53/PC64 extended and binary64 host/ARM64 runs pass.
Position setup is now ported for documented finite positive factors yielding
at least two positions; the complete original analysis-window builder remains
the next major dependency. This is 16 reconstructed routines plus the
history-offset constant, still outside the production plugin registry.

1. Reconstruct DT_DSPObject state construction/configuration and its pointer-owned arrays from 0x10032070, 0x10030ef0 and 0x10032410; retain explicit original offsets in evidence.
2. Resolve remaining indirect and named-runtime dependencies before treating the 57-function report as a linkable engine.
3. Port detector/retune/resampling stages incrementally and compare each against actual supplied instructions. Ghidra signatures are hypotheses: 0x10035000 was incorrectly inferred void even though it returns ST0.
4. Preserve callback safety when designing the native owner: 0x10035900 calls 0x10031750, which frees/reallocates four float buffers when a callback exceeds current capacity. Move equivalent capacity preparation off the audio thread; test variable/oversized buffers without changing processed sample order.
5. Resolve the binary64 filter's subnormal differences before claiming strict parity; add Windows x64 and physical ARM64 tests/performance measurements. Partial emulated ARM64 LPC parity does not establish whole-plugin or Android parity.
6. Register an APEX Live Tune V2 engine/editor only after its whole processing path compiles and passes actual PCM/continuity, bypass, latency, automation and persistence tests.

## Current limits

No extracted Evo engine is registered in shipping APEX. This research component is not the completed pitch corrector. The original plugin was not loaded as a Windows VST; isolated original filter instruction bytes were executed under Unicorn. Full Antares sound parity, real-device latency and freedom from clicks/pops/zipper noise remain unverified.

The separate APEX production stereo-detector fix is PR #186. Android release/audit passed for production source head 48f2b1774fd0a37aab60dc582380acb12a34e427; the later repair changes the research generator/tests only. Do not label that APK as a completed Evo-based V2.
