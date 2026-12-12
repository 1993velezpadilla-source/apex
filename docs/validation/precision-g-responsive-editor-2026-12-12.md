# Precision G native responsive editor

The generic JUCE parameter rows have been replaced by a native APEX editor
using the shared SpaceUI rotary controls, palette and searchable selection
sheet. All nine existing parameters are editable through APVTS attachments.
The detector threshold can also be dragged directly in the history display.
Narrow hosts use a three-by-three control grid below the detector; short wide
hosts place that grid beside it; wider desktop hosts use a single control row.
Short viewports scroll vertically instead of shrinking controls. Control drags
opt out of viewport scrolling.

The history observes the existing gate's detector envelope, applied gain and
open/closed decision. The audio callback publishes only bounded atomic values
and a sequence number; dB conversion, history storage, smoothing and drawing
run on the message thread. The graph uses the shared ApexPresentationClock.
The gate's filtering, envelope, threshold, hold, ratio, range and gain
algorithms are unchanged. The engine additions are read-only observations.

## Supported presets

The existing converted factory values and program indices are preserved:

| Program | Name | Source |
| --- | --- | --- |
| 0 | APEX Default | APEX |
| 1 | Default Setting | Compatible Pro-G conversion |
| 2 | Classic Channel Strip Gate | Compatible Pro-G conversion |
| 3 | Beats | Compatible Pro-G conversion |

The UI exposes these programs with previous/next buttons and a searchable
picker. Reselecting the current preset reloads it after manual edits. Manual
changes add an asterisk to its caption. Session state now includes the program
identity; old state without that property infers an exact matching program,
or shows the default program as modified when there is no exact match.
No unsupported Pro-G controls, algorithms or presets have been added.

## Focused verification

The actual JUCE 8.0.12 editor and the registered APEX.GateUI regression suite
were built with GCC/C++17 and run on Linux: **1,261 passed, zero failures**.
The test source is `My DAW/DAW_Core/Tests/Source/Gate/PrecisionGateEditorTests.cpp`
and is registered in both APEXTests.jucer and its Windows project.

Coverage includes thirteen sizes (393x715, 360x640, 320x590, 740x300,
852x340, 1080x620, 1400x900, 700x700, 300x260, 600x260, 605x260, 610x260,
1000x480), containment and actual component hit routing, exact factory
values, numeric kHz entry and visible frequency units, preset reloading,
custom-state restoration, legacy-state restoration, threshold dragging and
presentation-clock ownership on hide/show. With the UI open, four programs
produced exactly the same samples as a separate processor without an editor
across loud, quiet and silent stereo passages (200 blocks of 128 per program).
This is an editor-observation regression, not a new Pro-G parity benchmark.

Native portrait, landscape and desktop snapshots were rendered from actual
processed audio. Android packaging and Windows build/test results are tracked
separately in CI. Physical Pixel Fold touch input, keyboard entry, sensor
rotation and display frame pacing still require device validation.
