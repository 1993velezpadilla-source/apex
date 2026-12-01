# APEX Tune Reference

Independent Windows x64 VST3 reference capture and APEX Tracking renderer.
Uses JUCE 8.0.12's headless VST3 implementation. Does not install, modify,
rename, bundle or activate any commercial plugin. Does not replace the APEX
DAW or register a new native insert. No live hardware/device callback is used.

## Build and regression

Use JUCE tag 8.0.12, commit `29396c22c93392d6738e021b83196283d6e4d850`:

```sh
cmake -S . -B build -D JUCE_SOURCE_DIR=/absolute/path/to/JUCE
cmake --build build --config Release --parallel 2
python test_capture.py build/Release/ApexTuneReference.exe
```

Linux module-only builds work without a display or audio hardware. A Windows
plugin still requires the matching Windows process/architecture and a complete,
normally activated installation. The CI workflow builds Windows x64 and tests
against the SHA256-pinned MIT WetEQ VST3 in addition to the deterministic file
fixture and actual production Tracking core. Canary success is not Antares
compatibility certification.

## Inspect the installed reference

Save this as a local `inspect.json`, with the actual installed module path:

```json
{
  "schema": 1,
  "engine": "vst3",
  "plugin": "C:/Program Files/Common Files/VST3/Antares/Auto-Tune Pro.vst3",
  "inspect_only": true,
  "output": "pro-inspection"
}
```

Run `ApexTuneReference.exe inspect.json`. Paths are relative to the config,
not to the current shell directory. The output directory must not already
exist. The manifest records factory version/vendor/component, hashes of the
module files, and native parameter IDs, defaults, normalized values, units,
discreteness and display conversions sampled at five normalized values.
IDs are queried from the plugin; there is no guessed index/name mapping.

Inspection creates no audio and reports `capture_complete: false` with
`inspection_complete: true`. A consumer must not count it as a PCM capture.

## Render the reference and Tracking

Example reference config:

```json
{
  "schema": 1,
  "engine": "vst3",
  "plugin": "C:/Program Files/Common Files/VST3/Antares/Auto-Tune Pro.vst3",
  "input": "voice.wav",
  "output": "pro-capture-128",
  "block_size": 128,
  "tail_seconds": 0.5,
  "offline": false,
  "parameters": {}
}
```

An empty parameters object explicitly captures the installed plugin's defaults.
For controlled comparisons, populate it with **native IDs** and normalized
values from the inspection; retain their displayed physical values. Never
assume that APEX's normalized retune/humanize controls equal another plugin's.
Unknown IDs, nonnumeric/nonfinite/out-of-range values, and nonautomatable
parameters fail rather than silently leaving the reference unchanged.

Optional `state_input` accepts a local opaque **JUCE host state chunk** of at
most 16 MiB, not an arbitrary `.vstpreset`. The chunk is applied before explicit
parameters and prepare. Its hash is recorded. This tool currently has no GUI
for producing graphical editing state. Use the normal vendor editor in APEX
for Graph Mode; this measurement helper is not that graphical editor.

Example native config for full correction, fastest Tracking retune:

```json
{
  "schema": 1,
  "engine": "tracking",
  "input": "voice.wav",
  "output": "tracking-capture-128",
  "block_size": 128,
  "tail_seconds": 0.5,
  "offline": false,
  "native_settings": {
    "correction": 1,
    "retune": 0,
    "key": 0,
    "scale": 0,
    "wet": 1,
    "humanize": 0,
    "flexTune": 0,
    "stability": 0,
    "referenceHz": 440,
    "vocalRange": 0
  }
}
```

All effective native values, including omitted defaults, are serialized in the
manifest. Key is C=0..B=11; scale is Chromatic=0, Major=1, NaturalMinor=2;
range is Automatic=0, Low=1, Medium=2, High=3. Native retune is normalized,
with zero selecting its fastest post-detection ramp. Zero reported plugin
delay is not zero detection or microphone-to-headphone latency.

The input's original sample rate and mono/stereo layout are preserved. No
resampling, mono/stereo conversion, gain normalization, latency cropping or
dry/wet mixing is silently applied by the capture tool. Output is float32
WAV, including the explicitly requested tail. A 120 BPM 4/4 playhead advances
at the input sample rate; transport starts at sample zero and is not looping.
Live-style/offline processing is explicitly selected by `offline` (default
false); both are offline file renders, not realtime deadline tests.

## Compare completed captures

```sh
python pcm_compare.py pro-capture-128 tracking-capture-128
```

The comparator requires matching original input hash, rate, channels, input
length and processing mode. It checks the output hashes and WAV lengths,
refuses partial captures, and aligns only by the plugins' reported sample
delays. It reports RMS/peak differences, correlation, and adjacent-sample
steps. Phase differences can produce a large waveform error despite similar
pitch. Adjacent-sample steps are not perceptual click detection. No result is
automatically labelled a 1:1, artifact-free, or low-hardware-latency pass.

A failed render has no complete manifest. Inspect its stderr and preserve the
partial directory for diagnosis; do not compare its output as a valid capture.
Plugin scanning/creation executes vendor code in this independent process.
Normal installation/activation is required. The Python test driver bounds each
child to 90 seconds; standalone invocations should also be externally bounded.
Keep local reference outputs/state outside public CI and share only material
you are authorized to distribute.

## Scope and current limits

Evo's uploaded VST2 DLL is x86 and cannot be loaded by this x64 VST3 tool.
Cross-bitness hosting, VST2, graphical editing, parameter automation timelines,
APEX whole-session persistence and hardware loopback are not implemented here.
The internal `gain-fixture` engine exists only to test capture integrity; it is
not a pitch corrector or a substitute commercial reference.
