# APEX Essential FX

Four native inserts share the existing APEX Space look and feel, flat preset
picker and display-aware presentation clock. Each has its own stable plugin
identity, independent parameter IDs, four original presets, state recall,
automation and a smoothed bypass. They are included by the common native
format and seeded into the browser at startup and before rescans on Windows
and Android. No external VST installation is required.

## Production GUI captures

These are the real JUCE editors, driven by synthetic audio through the native
processors, rather than visual mockups.

| Plugin | Desktop layout | Portrait layout | Landscape layout |
| --- | --- | --- | --- |
| Halo Wide | [1080x650](frames/Halo-1080x650.png) | [360x680](frames/Halo-360x680.png) | [740x340](frames/Halo-740x340.png) |
| Flux Flanger | [1080x650](frames/Flux-1080x650.png) | [360x680](frames/Flux-360x680.png) | [740x340](frames/Flux-740x340.png) |
| De-click | [1080x650](frames/Declick-1080x650.png) | [360x680](frames/Declick-360x680.png) | [740x340](frames/Declick-740x340.png) |
| Bloom Chorus | [1080x650](frames/Bloom-1080x650.png) | [360x680](frames/Bloom-360x680.png) | [740x340](frames/Bloom-740x340.png) |

Local verification on December 14, 2026: the standalone suite passed
2,829,770 assertions at four sample rates, including ASan/UBSan with local
leak detection disabled under the execution tracer. The real-JUCE probe
passed 134,503 assertions across four processors and seven layouts. The
full native-format syntax probe also passed after updating the branch with
the current main. Source/frame hashes and scope are in [verification.json](verification.json);
raw focused results are retained beside this document. The four-effect Windows/Linux CI and sanitizers passed on `f64735b0`; the
expanded native-catalog probe passed locally after preserving the original
11-entry prefix and appending the four effects. New full Windows/Android
builds and physical device listening/touch checks remain separate gates.

| Insert | Processing | Controls |
| --- | --- | --- |
| Halo Wide | Cascaded all-pass decorrelation added with opposite polarity to L/R; original mono sum retained | Width, low bypass, output, mono check |
| Flux Flanger | Short, continuously modulated fractional delay, stereo LFO offset and bipolar feedback | Rate, depth, delay, feedback, mix, output |
| De-click | Bounded short-impulse detector with two-sided evidence and cubic interpolation | Sensitivity, maximum impulse length, repair amount, output, clicks only |
| Bloom Chorus | Three phase-offset delay taps per channel with adjustable stereo offset | Rate, depth, delay, stereo, mix, output |

Halo is an original implementation of mono-compatible widening, inspired by
the use case of Polyverse Wider. It is not a reconstruction of Polyverse DSP.
Width zero preserves the original stereo image. Low bypass filters only the
added side information. Mono check folds the output down for auditioning;
the original image's low-frequency stereo content is not forced to mono.
Widening can increase stereo peak level; use Output to leave headroom.

Flux uses sub-20 ms modulation and feedback for comb filtering. Bloom uses
longer delays and three voices without the feedback loop. Their graphs are
labelled modulation/sweep previews of the controls, not audio analysers.
Input/output levels, Halo correlation indication and the De-click envelope
and repair activity come from the processor. Nothing is animated as fake
audio activity when processing stops.

De-click repairs brief impulsive discontinuities up to 1 ms. It is not a
de-clipper, noise remover, plosive remover or recovery tool for missing audio.
It cannot prevent device underruns or repair a glitch introduced downstream
of the plugin. It first establishes 32 samples of preceding context. Very
short intentional transients can resemble clicks; audition Clicks Only and
reduce Sensitivity/Repair if wanted audio is being removed. A fixed
`ceil(sampleRate * 0.001) + 4` samples of latency is reported to the host,
including while bypassed. Maximum Click changes do not rebuild PDC.

The portrait layout places the graph above controls. Short landscape layouts
put the graph beside the controls. All controls remain directly available;
there are no floating band panels, horizontal viewports or nested menus.
Windows mouse and touchscreen use the same native controls as Android.
The host remains responsible for fullscreen and orientation restoration.

## Ownership and realtime contract

`ApexEssentialProcessors.h` owns APVTS parameter state, meter atomics and each
prepared engine. The control thread creates processors, prepares storage and
restores state. Audio reads cached parameter atomics and processes bounded
sample loops. Delay/ring storage is allocated only in prepare. The message
thread owns editor attachments, preset gestures, rendering and presentation
clock registration. Editor destruction removes the clock receiver before
destroying widgets. There are no engine, monitoring or recording-route changes.

`PluginHostCore/ApexNativePluginFormat.h` publishes descriptions and validates
format, UID and identifier before instantiation. `PluginScannerCore.h` seeds
the descriptions on startup and rescan so the inserts are discoverable and
saved plugin identities can resolve.

## Reproducible verification

From the repository root:

```sh
g++ -std=c++17 -O2 -Wall -Wextra -Wpedantic -Werror \
  'My DAW/DAW_Core/Tests/Standalone/ApexEssentialFXTests.cpp' -o essential-dsp
./essential-dsp

cmake -S 'My DAW/DAW_Core/Tests/EssentialFX' -B essential-build \
  -DJUCE_ROOT=/absolute/path/to/JUCE-8.0.12 -DCMAKE_BUILD_TYPE=Release
cmake --build essential-build --config Release --parallel 2
# Linux: prefix with xvfb-run -a when no display is available.
essential-build/ApexEssentialFXProbe_artefacts/Release/ApexEssentialFXProbe essential-frames
```

The standalone suite tests 44.1/48/96/192 kHz, mono-sum preservation, bass
protection, zero width/mix, real delayed impulse response, stereo modulation,
feedback decay, flanger comb cancellation, short-click error reduction,
unaltered clean tones/broadband noise/wanted drum attack, long-step rejection,
reset, nonfinite-input guards and an allocation guard around sample processing.

The real JUCE probe instantiates the actual unified host format, preserves
the original eleven-entry catalog order, checks all fifteen IDs for duplicates,
opens the four effects through the real manager, tests saved state and editor
creation, and confirms that hidden legacy C4 still reopens. It also tests
native construction and identity rejection, all
presets and parameter recall, mono/stereo buses, output and meters, fixed
bypass alignment, varying host blocks and touch layout bounds/overlap. It
renders the production C++ editors at 360x680, 740x340, 1080x650, 320x580,
600x300, 320x300 and 360x400. At the smallest portrait host height the plot
yields its space to the controls. CI runs the native probe on Windows/MSVC and Linux, and the
standalone DSP suite under AddressSanitizer/UndefinedBehaviorSanitizer.

These focused checks do not certify a full DAW release or physical Android
touchscreen/audio-interface behavior. Full host builds and listening tests
on real vocal recordings remain separate validation.
