# APEX De-Esser responsive editor

Base: `5005916670582d7146f5bca0e21301bf0047c959`
(`feature/android-port-public-beta-polish`), the implementation matching the
reported generic-editor screenshots. Only the De-Esser is changed.

The three generic horizontal sliders are replaced by a native APEX editor with
Frequency, Threshold and Max Reduction rotary controls, directly editable
values, double-tap default reset, brief descriptions and an eight-second
reduction history. Threshold is highlighted in APEX pink. Narrow hosts stack
the history above the controls; short landscape hosts put them beside it. All
controls remain visible without scrolling. Very small hosts retain the numerical
reduction readout while omitting a plot that would not fit.

The plot and dB readout represent attenuation applied to the high-frequency band,
not full-band output level or a spectrum. Audio publishes a bounded atomic peak
and latest-block reduction; the UI consumes peaks at presentation cadence.
Short bursts survive between frames. The last measurement holds between sparse
audio callbacks, then decays to zero after callbacks stop. Visible editors use
the existing APEX presentation clock; hidden editors release their update request.
No UI methods, allocation, locks, file access or unbounded CAS loops were added
to the audio path. Existing audio processing and parameter IDs/ranges/defaults
are preserved.

Five original starting points are exposed through the APEX selection sheet and
JUCE programs. Presets do not normalize the recording level; adjust Threshold.

| Preset | Frequency | Threshold | Max reduction |
| --- | --- | --- | --- |
| APEX Default | 5200 Hz | -25 dB | 8 dB |
| Gentle Vocal | 6000 Hz | -22 dB | 3 dB |
| Lead Vocal | 5200 Hz | -28 dB | 6 dB |
| Strong S | 4500 Hz | -34 dB | 10 dB |
| Airy Vocal | 8000 Hz | -26 dB | 4 dB |

The selected program is saved as optional XML metadata. Older `ApexDeEsser`
state without that property continues to restore its original three parameter
values. Edited values are retained and the preset label displays an asterisk.
Preset selection through the editor brackets parameter changes with host gestures.

## Local verification

Compiled and linked the actual C++ processor/editor against pinned JUCE 8.0.12
with GCC C++17. The local probe reused precompiled JUCE framework objects;
all De-Esser source and probe source were compiled for this change.

- 817,546 assertions, zero failures.
- Mono/stereo at 44.1/48/96 kHz and blocks 64/128/512/2048.
- Actual reduction, configured cap, quiet input, range-zero exact passthrough,
  finite samples, peak retention and consumption.
- Five presets, modified values, save/restore and legacy XML without program metadata.
- Actual JUCE component snapshots and control containment/no overlap at
  360x640, 390x480, 760x360, 1280x720, 300x320, 600x320 and 480x360.
- Parameter attachments, preset selection, sparse callback display and stale
  readout clearing when callbacks stop.
- Independent old/new processor comparison: the baseline processor was loaded
  from the exact Git base above into a separate test namespace. All 7,925,760
  rendered sample values were bit-identical across five preset parameter sets,
  three sample rates, mono/stereo and the four block sizes. That temporary
  reference fixture is not an application dependency.

The included PNGs are actual JUCE component snapshots with deterministic
synthetic high-frequency bursts, not HTML or image-generation mockups. The
`desktop.png` dimensions represent a desktop layout rendered locally on Linux;
Windows-native rendering is checked separately in CI.

## Reproducible focused build

```sh
cmake -S "My DAW/DAW_Core/Tests/DeEsserProbe" -B deesser-build \
  -DCMAKE_BUILD_TYPE=Release -DJUCE_ROOT=/absolute/path/to/JUCE-8.0.12
cmake --build deesser-build --config Release --parallel 2
```

Run the resulting `ApexDeEsserProbe` with an output directory argument.
`.github/workflows/apex-deesser-ui.yml` builds and runs it on Ubuntu 24.04 and
Windows 2022, publishing all seven screenshots. Existing Android and Windows
application workflows perform integration builds on the feature branch.

Local results do not certify Android hardware touch interactions, Windows-native
window behavior, a complete DAW regression, or a published APK/EXE. Read the CI
results for the exact source commit before claiming those builds passed.
