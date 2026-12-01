# Tune Live: default correction continuity

Status: focused portable runtime verified; Windows/Android builds and device
listening must be checked at the resulting GitHub commit. No Antares parity claim.

## Authority and scope

Continue from mobile branch `feature/mobile-portrait-tunelive-20261123`, baseline
`9d9fee6e93300dc9bcb91e2752db8b9ee88f8714`. The Windows counterpart at
`bfbfc009c3c83ef5e5101dafee7ea65de96ffe5c` has identical TuneLiveCore sources.
Melodyne remains deferred. This change concerns Tracking's correction, not its GUI.

The native Processor owns RealtimeCore and supplies an atomic parameter snapshot
to process() on the audio thread. That core owns tracker, oscillator banks,
envelopes, previous dry sample and previous correction. prepare/reset establish
their state; no buffers, locks or lifecycle operations were added to process().
The tracker, note policy, retune ramp, host parameter IDs, plugin identities and
Studio processor are retained. Tracking still reports zero plugin delay.

## Reproduction and correction

An eight-millisecond gap in a synthetic 447.691 Hz harmonic voice produced a
0.18 FS/sample correction step at 48 kHz with the default mode. Tightening the
existing dropout regression to 0.08 fails the original core (exit 7).

The excess-slope guard was behind researchPhaseSlew_, so the ordinary native
insert never used it. Make this guard unconditional and update lastDry_ in both
modes. It compares the requested output derivative with the actual dry derivative
and modifies only anomalous added correction. Preserve sample-rate scaling below
44.1 kHz. The input sample and the tracker/oscillator signal clocks do not move.

Do **not** promote the research mode's tighter 0.034 model-fade slew globally:
an initial candidate raised the peaks of Vocadito 13 and 30. The accepted change
keeps that tighter slew conditional. It preserves the baseline peaks of both
recordings, 1.334221 and 0.999969 respectively. A peak above unity still exists
in the former; this is not a new output limiter or a clipping-free certification.

## Observed portable results

Recorded raw evidence is in `../../evidence/tunelive-transition-guard-2026-11-30/`.

| Check | Before | Accepted candidate |
| --- | ---: | ---: |
| Default 48 kHz gap correction step | 0.180000 | 0.072852 |
| 96 sudden-note cases: largest correction step | 0.161671 | 0.085443 |
| 96 sudden-note cases: largest output/dry peak ratio | 1.44179 | 1.44179 |
| 40 voice excerpts: possible added discontinuity events | 63,858 | 772 |
| Per-voice corpus checks failed | — | 0 of 40 |
| 8 stereo inserts: C++ callback allocations | 0 | 0 |

Optimized GCC C++17 regression passed: emitted-PCM pitch/onset matrix at
44.1/48/96/192 kHz; 50 fastest-retune cases; impulse timing and amplitude;
callback partition identity and reset; exact bypass; vibrato; 96 note changes;
stereo isolation; and short-gap/long-pause recovery. Dropout coverage now also
includes 8/44.1/48/96/192 kHz, with a rate-scaled threshold.

Local ASan/UBSan execution passed with ASAN_OPTIONS=detect_leaks=0. The executor
uses ptrace, which prevents LeakSanitizer from running; no local leak-check pass
is claimed. The GitHub workflow retains the normal sanitizer configuration.

Measured first 0.02-FS output changes remain approximately 6.9–32.3 ms in this
synthetic pitch matrix. Finishing a new correction after detection takes at most
0.995 ms in the fastest-retune test. These timings have different starting points;
neither is measured microphone-to-headphone roundtrip.

The corpus test uses the first 15 seconds (or the entire shorter take) from all
40 Vocadito WAVs, MD5 `dea40fd18f14d899643c4ba221b33a46`, chromatic/A440/full
correction. It gates added steps, event counts, level, peak and nearest-tempered
pitch per excerpt. Derivative events are possible artifacts, not confirmed
audible clicks; nearest-tempered pitch is not annotation-labelled accuracy.
Attribution and individual measurements are retained in voices.json.

## Reproduce and continue

`.github/workflows/apex-tunelive-transition-guard.yml` builds the pinned original
core and current core as separate executables, runs release and ASan/UBSan tests,
evaluates all 40 recordings, and uploads raw evidence even on failure.
`Tests/TuneLive/Research/compare_tracking_transition_guard.py` implements the
comparison; gates must not be weakened to conceal a failing singer.

Official REA was identified from the user's topic link via its curated index:
https://github.com/morluto/rea (local inspected revision
`db9a0300208ff52cbb981a0213ff3b60fb1cd6c8`). CLI package `rea-agents@7.0.0`
was actually installed and used for inspect-artifact and inspect-elf-notes on
compiled APEX executables. The workflow repeats those inspections on both
renderers, retaining executable SHA-256 and full REA evidence. These are static
artifact observations; the PCM tests supply behavioral evidence separately.
No proprietary Antares binary or source was available for a differential run;
REA inspection of APEX must not be described as recovering Antares's algorithm.

Remaining: exact-commit Windows/Android build results; physical USB/ASIO/AAudio
monitoring and loopback; level-matched human listening and Antares A/B; further
articulation, timbre, octave and zipper-noise assessment. The measured 98.8%
event-proxy reduction does not establish zero clicks/pops or 1:1 equivalence.
