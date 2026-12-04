# APEX pitch development — resume here

Repository: `1993velezpadilla-source/apex`.
Working branch: `feature/pitch-quality-continuity-20261130`.
Base: `7e74a0299d9ca01b526f887ac4bc9f7307e57628` from PR #184,
`feature/mobile-portrait-premium-gui-20261130` (not main).

## User goal and durable workflow

Develop APEX's manual vocal note editor and live pitch correction toward the
capabilities and audible quality of Melodyne and Antares. Keep source, tests,
measurements, decisions and outstanding work in GitHub, so another chat can
resume without this conversation. Commit checkpoints; do not rely on chat memory.
Do not equate compilation, synthetic pitch accuracy or low reported plugin delay
with perceptual parity or glitch-free device monitoring.

## Source policy and references

Use original APEX code and appropriately licensed dependencies. No company source
code was supplied by the user. No leaked company code, protection bypass or copied
branding/assets is required. The requested GitHub topic is a repository index,
not access to Antares or Celemony source:
https://github.com/topics/reverse-engineer-anything

Public behavioral references (reviewed 2026-11-30):

- https://helpcenter.celemony.com/M5/doc/melodyneStudio5/en/M5tour_ToolPitch_2
- https://helpcenter.celemony.com/M5/doc/melodyneStudio5/en/M5tour_ToolModulationDrift_2
- https://helpcenter.celemony.com/M5/doc/melodyneStudio5/en/M5tour_ToolFormants
- https://help.antarestech.com/hc/en-us/articles/53453475818004-AutoTune-Advanced-FAQ
- https://www.antarestech.com/documentation/autotune-2026

The two supplied share.google links failed retrieval; do not pretend to have
read them. Use the official direct documentation above. Signalsmith dependencies
are pinned by the repository's existing submodules; retain their licenses.

## Verified implementation map

All paths below are relative to `My DAW/DAW_Core`:

| Area | Existing authority | Thread / lifecycle |
| --- | --- | --- |
| Manual note state | `Source/VocalTuneCore/ApexTuneTypes.h` | IDs, MIDI targets, drift/modulation, formant/gain; project persists decisions |
| Manual editor | `Source/VocalTuneUI/ApexTuneEditorComponent.*` | Message thread, session owns editor and analysis |
| Offline render | `Source/VocalTuneCore/ApexTuneRenderCore.cpp` | Worker, allocations permitted; cached result published by integration |
| Session/publication | `Source/VocalTuneCore/ApexTuneIntegrationCore.*` | Existing generation/stale-work guards and render cache must survive |
| Live native insert | `Source/TuneLiveCore/ApexTuneLiveProcessor.h` | Owns prepared DSP; parameter atomics read by callback; stable hosted IDs |
| Studio DSP | `Source/TuneLiveCore/ApexTuneLiveDspCore.h` | Signalsmith-based path; declared PDC retained |
| Desktop Tracking | `Source/TuneLiveCore/ApexTuneLiveRealtimeCore.h` | Causal harmonic renderer; reported zero PDC is not zero wet reaction time |
| Android Tracking | `Processor::prepareToPlay` spectral path | Current base has an explicitly experimental 18-ms candidate; do not certify it |

## Latest preview

[Studio + zero-PDC Tracking Windows VST3 preview](https://github.com/1993velezpadilla-source/apex/actions/runs/46515307556/artifacts/15426051989).
Runtime checkpoint `8c5fdf03e1420bd2e3b0bb721aafdf5c724a45a7` passed the real
external-host gate for both modules. Tracking's independent A440 probe measured
440.035 Hz and same-sample transient gain 1.0. Zero PDC is separate from pitch
acquisition and device roundtrip. See ITERATION_2.md for full limits.

## Work queue and acceptance

1. **Completed:** repair offline renderer alignment/tail loss. The baseline primed
   zeros and discarded their output rather than compensating input+output latency.
   Check identity reconstruction, finite audio, retained duration/tail and actual
   shifted F0 through the real pinned Signalsmith implementation.
2. **Completed:** preserve original audio exactly when no pitch/formant edit is active. Verify
   independent gain edits and protected consonants, including overlapping regions.
3. **Completed:** package Studio and causal Tracking as actual VST3 modules without a second DSP
   implementation. Keep native identities/automation state backward compatible.
4. Manual timing/stretch is implemented in iteration 3 with fixed source duration;
   validate its Windows GUI/audio gate before promoting it. Breath/amplitude workflow,
   multi-track/ARA and polyphonic editing require explicit implementation and evidence.
   Note split/merge and boundary/move gestures already exist; moving a correction
   region is not evidence that the source audio is time-stretched. Existing monophonic editing does not establish Melodyne Studio parity.
5. Live gaps: source/processed real sung vowels, consonants, glides and vibrato;
   parameter/bypass transitions; CPU deadline tails; multiple instances; physical
   Pixel Fold/USB and Windows interface loopback; level-matched authorized reference
   comparison. Never claim zero clicks/pops/zipper from a finite synthetic suite.

## Resume procedure

Read root/core AGENTS.md, this file, latest commits and linked CI results. Fetch
this branch before editing. Record exact reproduction, commands, outcomes and
limits in `VALIDATION.md`; keep this queue current. Preserve other active PRs;
do not merge or overwrite PR #184 from this independent branch.

## Current checkpoint

Read [ITERATION_3.md](ITERATION_3.md) first for source-audio timing and its
current validation gates. Then [ITERATION_2.md](ITERATION_2.md) for stereo dropout,
manual edit-continuity and Tracking VST3 work, including actual REA evidence.
The original baseline results below remain preserved for comparison.

- Renderer alignment/tail drain, exact neutral/gain-only PCM and overlapping
  consonant protection implemented; 72 focused Release checks passed locally and in Windows/Linux CI.
- Multi-note split selection and persistent-ID collision fixed through a shared
  edit plan used by the UI; 11 focused core checks passed locally and in Windows/Linux CI.
- Studio external VST3 target and real scan/load/process/state/editor host test
  added. Windows external VST3 host validation passed in run 46510055296; the preview
  is available as artifact 15421978472. Its coarse output estimate was 444 Hz
  toward a 440 Hz target, so intonation refinement remains open. Hardware and
  perceptual quality remain pending.
- See [VALIDATION.md](VALIDATION.md) for exact commands, baseline and limits.
- Pull request: https://github.com/1993velezpadilla-source/apex/pull/185

Next priority: finish the iteration-3 Windows manual timing/undo gate and real
sung-phrase evaluation; then note-separation behavior, native Windows/Android
integration, physical monitoring and
level-matched commercial-reference listening. Studio residual refinement remains
open. The real-singer workflow passed at QA checkpoint 609d55bc; see ITERATION_2.md.
No 1:1 parity is certified.
