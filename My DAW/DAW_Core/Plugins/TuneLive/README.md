# APEX Tune Live VST3 — preview

Windows x64 external VST3 packaging of the existing APEX native Studio processor.
This is the same DSP, editor, hosted parameter IDs and state implementation;
there is no second pitch engine inside the wrapper.

**Mixing/offline preview.** Studio reports 40 ms of plugin latency (1920 samples
at 48 kHz), in addition to host/device latency. This is not the native Tracking
insert and is not a sub-millisecond live monitor. It is not a Melodyne manual
editor or an Antares clone. Physical device and artist listening validation are
still required. See `docs/pitch-quality` at the repository root for continuation.

Build with CMake 3.22+, JUCE 8.0.12 and the repository's pinned Signalsmith
submodules. Configure `JUCE_SOURCE_DIR`, then build target `ApexTuneLive_VST3`.
Target `PitchPluginHost` scans and loads the actual compiled VST3, validates
PDC/controls/state, processes detuned audio and creates its real editor.

Copy the entire `APEX Tune Live.vst3` bundle directory to your VST3 directory,
then rescan in your host. Keep the directory structure intact. No installation
is performed by the build or test. Existing APEX Native project IDs are unchanged.

Original APEX implementation, with MIT-licensed Signalsmith Stretch/Linear.
JUCE 8 licensing also applies to builds/distribution; the build does not confer
a commercial JUCE license. No proprietary Antares or Celemony code/assets used.
