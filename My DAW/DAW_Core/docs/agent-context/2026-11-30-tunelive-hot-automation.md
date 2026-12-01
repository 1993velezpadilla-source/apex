# Tune Live: hot controls and callback partition verification

This checkpoint adds regression coverage; it does not change the DSP or GUI.
The reference audio code is mobile commit
`1bcc3f420c316efeb6a3dc7a725b2b1c5c10a08f`, whose correction core is identical
to Windows commit `677bbe5f689a4b1a27740104284fd87a420b4313`.

## Confirmed GitHub results for the preceding audio correction

- Mobile full Windows Debug and Release native-host and smoke run:
  https://github.com/1993velezpadilla-source/apex/actions/runs/46561553001
  Both jobs completed successfully.
- ARM64 optimized preview APK build, signing and verification:
  https://github.com/1993velezpadilla-source/apex/actions/runs/46561543865
  Successful. The preview is not evidence of physical Pixel Fold playback.
- All 40 licensed voice excerpts and official REA 7.0.0 compiled-artifact
  inspection: https://github.com/1993velezpadilla-source/apex/actions/runs/46561553049
  Successful, 63,858 -> 772 derivative-event flags. Those are possible artifacts,
  not confirmed audible clicks. Eight stereo inserts reported 0 C++ callback
  allocations and approximately 0.403 ms p95 at 48k/128 on that CI runner.

## New regression

`Tests/TuneLive/test_tracking_automation.cpp` exercises the actual RealtimeCore.
It runs 90 cases: 5 sample rates (8/44.1/48/96/192 kHz), 3 channel layouts
(mono, right-only stereo, opposite-polarity stereo), both oscillator modes and
3 host chunk schedules. Each case compares emitted PCM with a one-sample
callback reference while applying exactly the same absolute-time controls.
Requested chunk sizes include 32/64/128/256/512, 2048, and irregular 1/7/257/521/3.
Chunks split at the 25ms control events; actual maximum callback size therefore
depends on sample rate. This does not assert a 2048-sample callback at 8 kHz.

The harmonic-rich voice changes frequency and vibrato, includes two 8ms gaps
and a longer pause, and automates key, scale, A4, retune, Humanize, FlexTune,
formants, vocal range, vibrato preservation, wet, correction amount and bypass.

Required outcomes:

- Exact PCM identity across callback partitions, including live control changes.
- Finite, bounded output and exact isolation of the silent stereo channel.
- Detectable active correction after automation, preventing an always-dry pass.
- Exact dry PCM at the end of a sustained bypass, after its transition settles.
- Added output slopes stay below the existing rate-scaled continuity threshold.
- Reported Tracking sample delay stays zero.

Optimized GCC and local ASan/UBSan execution passed all 90 cases. Local
LeakSanitizer was disabled because the executor uses ptrace; this is not a leak
check pass. Raw measurements are retained in
`../../evidence/tunelive-hot-automation-2026-11-30/`. The portable DSP workflow
now compiles and executes the same test on Linux ASan/UBSan and Windows MSVC.
Do not claim those new hosted jobs passed before their actual results arrive.

This verifies callback and control behavior on synthetic signals. It does not
establish perceptual zipper-noise immunity, Antares equivalence, pitch/formant
quality on all voices, or microphone-to-headphones hardware latency. No
proprietary Antares code or binary was recovered during this checkpoint.

## Baseline countercheck

Compiling the same test against the pinned pre-guard core at
`9d9fee6e93300dc9bcb91e2752db8b9ee88f8714` fails 18 of 90 cases, all default
mode at 44.1/48 kHz, due to excessive added PCM steps. The current core passes
all 90 with the same threshold. At 48 kHz mono the baseline's largest added
output step is approximately 0.1023 FS/sample; the current result is 0.0476. Callback identity and settled
bypass already pass in the baseline; the new regression verifies both existing
behavior and protection against reintroducing the corrected dropout spikes.
