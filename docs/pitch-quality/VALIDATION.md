# Pitch validation — 2026-11-30

Scope: APEX manual vocal renderer, note splitting and external Studio VST3
packaging. This is a focused engineering checkpoint, not a completed Melodyne
or Antares equivalent. No physical device or commercial reference was available.

## Reproduced defects and corrections

`Source/VocalTuneCore/ApexTuneRenderCore.cpp`, relative to `My DAW/DAW_Core`:

- The old renderer primed zeros, discarded those zeros and returned the first
  N output samples after feeding the source. That retained the full spectral
  delay and discarded the tail. Before the fix, impulse displacement was 5292
  samples at 44.1 kHz, 5760 at 48 kHz and 11520 at 96 kHz: **120 ms**. The
  baseline had **21 failed assertions**, including neutral PCM and tail loss.
- The worker now processes the source, drains input+output latency with zeros,
  and retains exactly the aligned N-sample output span. Pitch/formant control
  evaluation follows Signalsmith's processing time (`input time - inputLatency`).
- Neutral pitch/formant curves bypass spectral processing; independent gain
  edits still apply. Exactly dry consonants and neutral audio retain original
  PCM, rather than a dry/wet arithmetic round trip.
- Consonant ramps combine by minimum wet amount. Overlapping regions cannot
  undo another region's protection. Fully out-of-source regions are ignored.
- Non-finite source, rate, fade duration, control curves and output cannot be
  published as successful audio. Existing integration generation/ticket checks
  and preservation of the preceding valid render on worker failure are retained.

`Source/VocalTuneUI/ApexTunePitchTraceComponent.cpp::splitSelectedNotes`:

- Splitting several selected notes inserted elements then reconstructed selection
  with stale indices. Repeatedly splitting the left half reused the `_b` suffix.
- The UI now applies `Source/VocalTuneCore/ApexTuneNoteEditCore.h::planNoteSplit`
  after capturing the existing undo snapshot. The plan constructs selection in
  output order, preserves existing IDs/decisions, and generates fresh IDs only
  for newly created notes. Short notes create no edit transaction.

## Local verified results

Linux, GCC 14.2, real JUCE 8.0.12
(`29396c22c93392d6738e021b83196283d6e4d850`), pinned Signalsmith Stretch
`57b93f4e9206a089a45387eaa39bdc9f310d3308` and Linear
`88c701ce8d581946de5ee587848cde4a572ed6b5`. Tests compile actual production
sources against real JUCE Core/audio-basics, not replacement JUCE types or DSP.

| Test | Observed result | Limit |
| --- | --- | --- |
| `VocalTuneRenderRegression` | 72 checks passed | Focused offline synthetic PCM |
| Impulses and tail at 44.1/48/96 kHz, blocks 32/257/512 | 0-sample displacement in all nine cases | Unity pitch with active formant edit forces actual spectral path |
| Real octave shift 220 → 440 Hz | Independent crossing estimates 440.991 / 439.482 / 439.481 Hz | Synthetic sine, not sung quality certification |
| Neutral/no-note PCM, gain-only edits, consonant overlap in both orders, 1/31/200-sample clips | Passed | Finite specified cases |
| `VocalTuneNoteEditRegression` | 11 checks passed | Shared edit core; Windows GUI gesture/undo execution still pending |
| ASan + UBSan on both new executables | Both passed | `ASAN_OPTIONS=detect_leaks=0`; LSan is unsupported under this environment's ptrace and failed before assertions could be reported |
| Existing `test_live_control_switch.cpp` | Passed all six mono/stereo/engine variants; final dry mismatch 0 | Three synthetic seconds per variant, not hardware xrun proof |
| Existing `test_no_alloc.cpp` | 0 observed scalar/array C++ new allocations in two streaming seconds | Does not detect malloc-only external allocations or certify deadlines |

Reproduction from repository root, after initializing submodules and fetching
JUCE 8.0.12 to a chosen SDK directory:

```sh
cmake -S 'My DAW/DAW_Core/Tests/VocalTune' -B build-vocal \
  -D JUCE_SOURCE_DIR=/absolute/path/to/JUCE -D CMAKE_BUILD_TYPE=Release
cmake --build build-vocal --config Release --parallel 2
ctest --test-dir build-vocal -C Release --output-on-failure
```

Actual local runs used `.codex/build-tools/cmake/data/bin/{cmake,ctest}` and SDK
`.codex/juce-pitch`. Sanitized build used `-O1 -g -fsanitize=address,undefined
-fno-omit-frame-pointer` and the corresponding executable linker sanitizer flags.
Leak detection was disabled only because LSan explicitly rejects ptrace here;
no leak-free claim is made. Raw before/after regression output is retained in
the adjacent evidence directory.

## External plugin and CI

`My DAW/DAW_Core/Plugins/TuneLive` builds a **Studio VST3**, directly returning
the existing native `APEX::TuneLive::Processor(Engine::Studio)`. Stable native
IDs and parameters are preserved. Its fixed PDC is 40 ms, 1920 samples at
48 kHz. It is not the Android experimental spectral Tracking profile.

`.github/workflows/apex-pitch-quality.yml` runs offline regression on Linux and
Windows, existing live DSP gates, then builds an actual Windows x64 VST3 and
scans/loads it through JUCE's VST3 host. The host checks PDC, parameters, saved
state, processed audio and the actual editor before uploading a preview bundle.

On code checkpoint `54ed16189079cb2ca3abe8310b9dbb18163ea0b5`, run
https://github.com/1993velezpadilla-source/apex/actions/runs/46508563031
has confirmed **PASS** for Linux offline rendering, Windows offline rendering
and the live DSP matrix/allocation test. The earlier Windows configure failure
was a backslash-path escape in CMake, repaired by converting SDK paths with
`file(TO_CMAKE_PATH ...)`. The same run compiled both the actual VST3 module and the host successfully.
Its runtime step failed because the workflow used the console product label
instead of the real output filename `PitchPluginHost.exe`; that path was fixed
in code checkpoint `054b4db074b718af042fb47a33b1b298bbef99c1`. The new host
execution must pass before a preview is advertised. Read the latest job's
actual conclusion before claiming success. Full APEX Windows/Android builds, GUI interactions, device
monitoring, CPU deadlines and listening comparisons remain pending. Artifact
retention is 30 days; source/build/test instructions remain in Git indefinitely.


### Final external VST3 result

**PASS**, all four jobs in run
https://github.com/1993velezpadilla-source/apex/actions/runs/46510055296
at code checkpoint `054b4db074b718af042fb47a33b1b298bbef99c1`:
Linux offline render, Windows offline render, live DSP and Windows external VST3.
The actual compiled module passed scan/load, 1920-sample PDC, hosted controls,
state restoration, wet output and editor construction.

Preview download:
https://github.com/1993velezpadilla-source/apex/actions/runs/46510055296/artifacts/15421978472

Archive SHA-256 reported by GitHub:
`a7a80c20892c6aea7bd4a67dfc6eb12d61ceb49a3b2dce7ef60f57254b1d3178`.
Size: 2,854,982 bytes. GitHub artifact expires 2026-12-30; source and rebuild
instructions remain committed. No production release or merge was performed.

The external-host test estimated **444 Hz** from a +30-cent source
(approximately 447.69 Hz) targeting 440 Hz. This is a coarse one-second crossing
count with a ±6 Hz gate; **it confirms actual pitch-changing output, not exact
intonation or Antares parity**. The remaining approximately 16-cent residual
(and estimator quantization) requires finer spectral/real-voice evaluation and
further DSP work. Native PDC remains 40 ms. The raw host success lines are in
`evidence/vst3-host-after.txt`.

## Remaining feature and quality gaps

- Existing manual note boundary/move gestures change correction regions; the
  current renderer has no source-time mapping for true Melodyne-style timing.
- Existing manual note merge needs its own behavior/undo audit. Multi-track/ARA,
  polyphonic separation and full edition parity are not implemented by this work.
- The external VST3 is live/automatic **Studio** correction, not an external
  manual-note-editor plugin. The manual editor remains APEX's native clip editor.
- Real voices, sibilants, vibrato, glides, tails, parameter transitions, multiple
  instances, session reopen/export and physical Windows/Pixel Fold USB loopback
  must be validated. No zero-click/pop/zipper or 1:1 parity claim is supported.
- No commercial binaries/licenses or company source were supplied. Public manuals
  establish observable feature targets, not access to the proprietary algorithms.

Next chat: fetch `feature/pitch-quality-continuity-20261130`, read this report and
the latest PR #185 checks, finish the Windows VST3 gate, then proceed through the
remaining feature/quality queue without assuming those goals are already done.
