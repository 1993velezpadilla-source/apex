# Tune Live stereo detector continuity — December 1, 2026

A sustained detuned voice in opposite-polarity stereo, with relative gain
oscillating around the old 1.2x selection threshold, repeatedly changed the
microphone feeding YIN. That introduced phase jumps into the detector, lost
voicing and repeatedly faded the pitch correction. This reproduces one
signal-dependent instability; it does not establish the cause of every
reported click/pop or a physical device underrun.

`DspCore::process` now retains the selected microphone until the other is
1.2x stronger. `prepare` and `reset` restore selection to left. Both shipping
spectral profiles share this fix. The realtime harmonic renderer already
had symmetric hysteresis and is unchanged.

The original code and corrected code ran the same new regression against
actual production DSP, 36 cases across 44.1/48/96 kHz, 18/40 ms profiles,
regular/fragmented callbacks, inverted stereo, right-only and same-polarity
stereo. In the inverted case, regular callbacks, after 250 ms startup:

| Rate | Before: voiced observations | After | Before: max F0 error | After |
| --- | --- | --- | --- | --- |
| 44,100 Hz | 11/301 | 301/301 | 40.60 cents | 0.66 cents |
| 48,000 Hz | 55/329 | 329/329 | 41.23 cents | 0.77 cents |
| 96,000 Hz | 110/657 | 657/657 | 41.00 cents | 0.77 cents |

Both profiles produced these detector results. This measures the input F0
estimate, not final sung-output accuracy. All 36 corrected cases pass.
Existing variable-callback wet audio, exact bypass/PDC, corrupt input,
zero-correction transparency, spectral silence/resume across eight phase
slots, and prepare/reset lifecycle tests pass. C++ new sentinel reports zero
callback allocations. ASan/UBSan passes with local LeakSanitizer disabled
because this executor's ptrace setup prevents leak scanning. The initial
GCC O2 allocation-sentinel compile encountered `-Wmismatched-new-delete` in
the test's intentional malloc-backed global new override; the established
O1 sanitizer configuration compiled and ran it successfully.

Logs and validation metadata: `evidence/TuneLive/stereo-detector-20261201/`.
The new test is wired into Linux sanitizers and Windows MSVC DSP CI.
Native hosted Windows/Android builds and human listening remain distinct
gates; these local results do not certify zero audible artefacts.
