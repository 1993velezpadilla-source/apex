# Iteration 3 — source-audio note timing (2026-11-30)

Continuation of PR #185, based on `65b9c06edb329d4a56755245b7db6bf797fcc65a`.

## Reproduction and ownership

`ApexTunePitchTraceComponent::mouseDrag` previously changed note start/end
samples for Alt-drag and edge drag. `ApexTuneRenderCore` always consumed and
produced equal-sized buffers, with no source/output map: these gestures moved
correction regions, not the original recorded syllable. Source loading in
`ApplicationCoreVocalTuneAdapter::loadClipMonoAudio` reads the entire original
file. Notes, analysis, clip source offsets and correction curves therefore stay
in source-file coordinates.

The message thread now owns a separate fixed-length, strictly increasing map.
Its source sample is the persistent anchor key. Alt-drag translates both chosen
boundaries by one constrained delta; edge-drag moves one shared boundary.
Neighboring spans stretch/compress to keep connections. Ctrl/Command edge-drag
retains the original correction-region boundary editing without changing timing.
The trace tooltip explains these gestures. Endpoint anchors remain
fixed, and local output/input ratios stay between 0.25 and 4.0. Edits that cannot
respect these limits stop at the constraint; reversal/overlap is not supported.
Pitch decisions, note IDs and source segmentation stay intact when time changes.
Splits retain the same map; internal anchors deliberately survive note merges.

`ApexTuneTimeMapCore` builds the gesture from the mouse-down snapshot, so repeated
events do not accumulate a warped coordinate error. The actual canvas maps note
bounds, detected trace and source waveform forward/inverse; the transport cursor
already lives in output time and is not mapped twice. A single undo/redo snapshot
includes all timing decisions. Schema 2 persists the map; schema 1 without it
loads with exact identity. Projects containing malformed maps retain the data
but the renderer rejects publication rather than guessing a replacement.

## Offline DSP

The original renderer creates the source-domain pitch/formant/gain/protected
consonant result. A timing edit then runs a second, isolated Signalsmith pass,
consuming the inverse map at absolute block endpoints, independently of pitch.
No timing edit (including explicit identity anchors) bypasses this extra pass.
The original file and output sample count/rate remain unchanged. All work and
scratch allocation stay in the existing background renderer; publication still
checks generation/ticket/version. Both active-session render and reopen render
snapshot the timing map. The standalone smoke editor uses the same parameters.

The first impulse matrix exposed a real final-drain error: default `flush()`
uses a zero playback-rate hint, producing a dominant pre-echo roughly 16–22 ms
before a heavily compressed tail in six cases. Passing the last source/output
slope into `flush()` fixed the measured dominant tail location without widening
the 2-ms gate. See committed before/after logs once final validation completes.

## First local evidence

Actual pinned JUCE 8.0.12 and Signalsmith dependencies; GCC 14.2, Release.

```
.codex/build-tools/cmake/data/bin/cmake -S "My DAW/DAW_Core/Tests/VocalTune" -B .codex/build-vocal -D JUCE_SOURCE_DIR="$PWD/.codex/juce-pitch-sdk" -D CMAKE_BUILD_TYPE=Release
.codex/build-tools/cmake/data/bin/cmake --build .codex/build-vocal --parallel 2
.codex/build-tools/cmake/data/bin/ctest --test-dir .codex/build-vocal --output-on-failure
```

All four local suites pass: the previous 98 checks and 81 new map/audio/XML
checks. The new suite covers connected movement, common group delta, inverse
mapping, repeat gesture, split compatibility, fixed endpoints, schema 1/2,
value snapshots, preserved interior timing when moving merged notes, invalid maps, sub-window clips and real PCM stretching at 44.1/48/96 kHz with
32/257/512-sample calls. Impulses at two moved boundaries and near the file tail
retain the requested frame count and pass the unchanged 2-ms location gate.
A separate interpolated zero-crossing estimate measures 220-Hz time-only output
within 0.005 cents and combined +2-semitone/time output within 6.7 cents in both
stretched and compressed spans. This is synthetic evidence, not perceptual parity.

The focused Windows job now compiles the actual manual core, integration,
standalone launcher and UI, injects real JUCE pointer/key events, checks one-step
undo/redo and paints the mapped canvas before exercising both external VST3s.
**That new Windows/UI gate is pending at this checkpoint.** Full native Windows
and Android application builds and device interaction remain separate gates.

## Limits and next work

This implements monophonic fixed-duration manual timing. It does not add an
external manual-editor plugin, ARA, polyphonic source separation, musical-onset
quantization, tempo grids, arbitrary clip extension, time-handle UI, independent
consonant-duration preservation or commercial DSP/source access. The second
spectral pass can add coloration when timing and tuning are combined; evaluate
real sung phrases and consonant artifacts before release. Human/Windows/Android
listening and physical monitoring checks remain open. Studio/Tracking live DSP
is unchanged by this iteration; its previous latency and stereo-dropout evidence
remains scoped as documented in ITERATION_2.md.

Observable target references: official Celemony timing manual/training, not
proprietary algorithms:
https://helpcenter.celemony.com/M5/doc/melodyneStudio5Training/en/HC2-Training_R3T7_Timing_Wortanfaenge_M5?env=standAlone
https://helpcenter.celemony.com/M5/doc/melodyneStudio5/en/M5tour_MacroTiming?env=logic

## Licensed real-singing reproduction

`VocalTuneVoiceProbe` runs the actual YIN analysis, note segmentation, consonant
detection, correction and time renderer on the full pinned singer-24 phrase.
`create_timing_voice_audition.py` retains the original 44.1-kHz rate and generates
source/time/pitch_and_time WAVs plus map, descriptive PCM metrics and attribution.
The central span moves 80 ms (3,528 samples); the third file also raises detected
notes by two semitones. Local output retained all 650,820 samples, with 44 detected
notes and 29 protected consonant regions. All outputs are finite, have altered
PCM when edited, and are retained for listening; no perceptual pass is claimed.
A separate GitHub workflow rebuilds the real renderer and packages these files.
The archive MD5 and author/license details are verified against the official
Zenodo record, and no reference-commercial recording is substituted.

Local ASan/UBSan passed the map regression with leak detection disabled under
this ptrace environment, as in the previous iteration. The four new short-buffer
cases are also checked under sanitizers. Linux syntax checks compile the actual
modified UI, integration, launcher and injected-event test against real JUCE;
this does not substitute for the Windows linked/runtime gate.
