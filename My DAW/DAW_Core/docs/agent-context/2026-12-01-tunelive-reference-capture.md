# Antares modules received; reproducible reference capture implemented

Date: 2026-12-01 (America/Puerto_Rico).
User supplied the actual Evo DLL and Pro VST3 after the installer-only blockers.
The module-acquisition blocker is resolved. The activated Windows runtime
comparison remains unresolved; do not request the same modules again.

## Verified file identities, not runtime claims

| Module | Bytes | SHA-256 | Observed architecture/interface |
|---|---:|---|---|
| Auto-Tune_Evo_VST.dll | 8,790,016 | `278d03b4a88fe6ef59b48e5c1f70bc921b3ae530ea672879ef2ae21f0ce873d5` | x86 PE32; `VSTPluginMain` and `main` exports |
| Auto-Tune Pro.vst3 | 44,975,616 | `38c42d0b4b260fa72e7ed4af58cb9e271cc48c9fc72372463254f040bbbf76f3` | x64 PE32+; `GetPluginFactory`, `InitDll`, `ExitDll` exports |

Actual REA CLI executed from the official `rea-agents@7.0.0` package from
https://github.com/morluto/rea : native exports, PE imports/certificates and Pro
resources. Complete reports are retained in the evidence directory below.
Native export Evidence IDs:

- Pro: `ev_482ec32778f06189f0a9a0cdf2e7c4ed0e15dc99ee64b23fab2c98e416b028ba`.
- Evo: `ev_fef62881707714da501776b6204689988dbe07b808537b53476628f41c39f6a3`.

PE resource version metadata was separately read using pefile without loading
the images. Evo declares `6.0.9` and Antares Audio Technologies. Pro lacks a
version resource; an ASCII `11.0.0` string exists at file offset 0xaa9ed4 next
to `Auto-Tune Pro`. That is a version candidate, not a verified factory version.
Signature authenticity has not been verified. The Pro certificate table is
absent; this alone establishes neither authenticity nor maliciousness.

Evo imports MSVCR80/MSVCP80 as well as Windows libraries. Pro's standard import
table names Windows system libraries. An import inventory cannot exclude
dynamic dependencies, runtime-loaded licensing or supporting data. Pro contains
`AntaresCommonData0.bf`/`1.bf`/`2.bf` references; whether these are required for
DSP, GUI or both remains unobserved.

Evo cannot run in APEX's x64 process without cross-bitness support, and its
VST2 format is not enabled in the inspected shipping configuration. Pro's x64
VST3 interface matches the existing host format/bitness. This is static
compatibility evidence, not proof of successful Antares instantiation or Graph
Mode in APEX. Vendor binaries, resources and activation material stay local.

## New concrete implementation

`Tools/TuneReference` builds an independent executable, `ApexTuneReference`:

- Loads VST3 through JUCE 8.0.12's actual headless host, or renders the exact
  current `RealtimeCore` for an APEX Tracking comparison.
- Queries native parameter IDs, units, values, discrete flags and display
  conversions. Rejects unknown IDs instead of substituting indices or names.
- Streams mono/stereo input at the original rate, exact chosen callback size,
  explicit tail and offline/live-style plugin processing mode. It applies no
  implicit resampling, channel conversion, normalization, PDC crop or wet mix.
- Supplies advancing sample/PPQ transport (120 BPM, 4/4, not looping), records
  input/config/module/output SHA256, reported delay, effective settings and
  parameter values before/after the render. Writes float32 PCM WAV.
- Requires a new output directory; a failure has no complete capture manifest.
  Separate-process scanning/rendering keeps vendor lifecycle work out of the
  DAW callback. A failed standalone capture is not an APEX audio-thread event.
- Comparator refuses partial/tampered captures and mismatched input, format,
  length or processing mode; reports delay-aligned RMS/peak/correlation and
  sample-step metrics, explicitly without an automatic 1:1/audio-artifact verdict.

This does not add a shipping APEX insert or replace the existing plugin editor.
The existing full APEX VST3 editor path is still needed for vendor Graph Mode.
A host parameter panel cannot be presumed to expose Graph Mode's object model.
This capture helper has no graphical editing UI or automation timeline yet.
Its optional state input is a JUCE host chunk, not a generic `.vstpreset` parser.

## Actual validation

The first implementation is mobile commit
`eb8ecf4c96fdde95b76febbf22bd29542050ba97`.

- Local GCC 14 Release with linked JUCE 8.0.12: 22 successful checked invocations,
  including expected rejection cases. Mono/stereo partial-block PCM, explicit
  gain fixture, no-overwrite, native settings validation, hash tampering, and
  production Tracking partition equality were exercised. No Antares executed.
- Windows x64 Release: workflow run **46580955683**, job **142415168707**, fully
  completed **success**. 25 checked invocations, production Tracking partition
  error zero; actual external VST3 canary loading/parameters/rendering passed.
- The actual canary is MIT WetEQ v1.2.1 from the publisher release, SHA256
  `856c47c221ee07fbc25fcc481612de78e23b43dbb8e0bb96b555bc0cbedc244f`.
  No commercial module was uploaded to CI or executed there.
- The Windows result explicitly reports `antares_runtime_tested: false`.
- Initial tool artifact **15454463839**, `APEX-Tune-Reference-Windows-x64`:
  https://github.com/1993velezpadilla-source/apex/actions/runs/46580955683/artifacts/15454463839 .

Subsequent packaging work sets a static MSVC runtime and flattens the ZIP.
Its exact commit/build status must be checked separately; the first run does
not certify changed compiler/linker settings. No production DSP changed here.

## Additional full-wet measurement: unresolved native quality limitation

`probe_source_residual.py` runs 12 synthetic cases at 48 kHz: six source
fundamentals (55.7..997 Hz), with one/four harmonics, full correction/full wet,
fast retune, zero Humanize/FlexTune/Stability, formant preservation off. It
jointly fits source and intended target harmonics over 0.75..1.75 seconds of
each two-second input. The final method uses Hann weighting to reduce finite
window sidelobes and includes a detuned-target-only negative control.
Condition numbers and file hashes are recorded. Frequency drift can still
project into the source band; fitted amplitude is not source-phase attribution.

The worst Hann-weighted source-to-target fitted amplitude ratio was
**-21.047 dB**, at 997 Hz with four harmonics; 449 Hz/four harmonics was
**-40.257 dB**. The corresponding detuned-target-only control projections
were -89.637 dB and -90.005 dB. The earlier rectangular-window estimates
(-20.179/-30.955 dB) are retained separately as an initial measurement,
not used as the final values. These are source-band projections in synthetic PCM.
It is not a perceptual chorus diagnosis, a commercial-reference comparison,
or proof that the new continuity guard caused it. Do not remove the guard
without reproducing/cross-checking the 40-voice discontinuity regression.
Tracking's residual/model/oscillator behavior still needs investigation.

An isolated ablation on the 997 Hz/four-harmonic input changed the projection
from -21.047 dB to -38.461 dB when the excess-slope guard was disabled, with
the same peak in that input. This implicates the guard in part of the synthetic
residue; it does not justify removing its click protection on real voices.

A separate clean-model-gated prototype achieved -38.461 dB on that signal
and passed the existing Tracking regression, but **failed 54/90 hot-automation
cases**. It was rejected before corpus testing and was not promoted into
`Source/TuneLiveCore`. Its small candidate patch and raw failing automation log
are retained for diagnosis, explicitly marked rejected. No regression threshold
was relaxed. The shipping core remains the previously tested continuity guard.

## Runtime boundary and continuation

The selected workspace is Linux. A private Debian Wine 8 x64 runtime was
unpacked into scratch as an alternative; startup was refused with
`wineserver: socket: Operation not permitted` before Antares or the Windows
capture executable was launched. No activation bypass, target patch, or
licensing changes were attempted. No actual Antares PCM has been produced.

Next step: execute the tested helper in an accessible Windows x64 installation
with normal Antares activation, collect its runtime parameter/version manifest,
then produce matched renders. The modules already provided are sufficient for
static inspection; further file requests should follow an actual runtime error.
Avoid claims of exact matching based only on static exports, native unit tests,
other VST3 canaries, or an EXE successfully building.

Keep the original goal: improve APEX's own core for Windows/Android, with low
latency and no clicks/pops/zipper or residual double-pitch artifacts, and retain
Graph Mode in the original-hosting path. Antares on Android and a bit-exact or
perceptually equivalent native clone remain unimplemented/unverified.

Evidence: `evidence/tunelive-reference-modules-2026-12-01/`.
Concurrent unrelated `AudioEngine.h` and `VST3EnumerationDiagnosticCore.h`
worktree edits were preserved and excluded from this work.
