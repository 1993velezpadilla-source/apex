# APEX Tune Live VST3 previews — Windows x64

Two existing APEX native processors, packaged as external VST3 modules with
their own stable identities. The wrapper reuses their DSP, editor, hosted
parameter IDs and state; it does not introduce another DSP implementation.

| Module | Plugin PDC at 48 kHz | Use / remaining validation |
| --- | --- | --- |
| APEX Tune Live | 1920 samples / 40 ms | Existing Studio spectral renderer for mixing; existing projects retain its identity |
| APEX Tune Live Tracking | 0 samples | Existing Windows causal voiced renderer for tracking auditions; device latency and note-acquisition response are additional measurements |

Zero reported Tracking PDC does **not** mean zero device roundtrip, instantaneous
pitch acquisition or Antares equivalence. These are previews requiring real
vocal listening and physical-device checks. The native manual note editor remains
inside APEX; neither module is an external Melodyne-style manual editor.

Copy the entire desired `.vst3` directory from this archive to your VST3
directory, keeping its internal structure, then rescan in the host. No installer
or test changes your audio device or installs files automatically. The host must
compensate the displayed PDC. Avoid duplicate hardware/software monitoring.

Build with CMake 3.22+, JUCE 8.0.12 and the repository's pinned Signalsmith
submodules. Configure `JUCE_SOURCE_DIR`, then build `ApexTuneLive_VST3`,
`ApexTuneTracking_VST3` and `PitchPluginHost`. The host tests each actual built
module's PDC, controls, state, fine measured output pitch and real editor.
Tracking additionally checks same-sample injected-transient passage.

See `docs/pitch-quality/README.md` and `ITERATION_2.md` at the repository root
for source, evidence, current CI conclusions, limitations and future work.

Original APEX implementation, with MIT-licensed Signalsmith Stretch/Linear.
JUCE 8 licensing also applies to builds/distribution; the build does not confer
a commercial JUCE license. No proprietary Antares or Celemony code/assets used.
