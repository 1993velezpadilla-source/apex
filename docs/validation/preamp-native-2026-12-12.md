# APEX Preamp native preview

APEX Preamp is a new original native effect, appended to the existing APEX
Native family. Its stable identifier is `APEX::Preamp`, unique ID 0x41585050.
The unified format discovers, names, validates and instantiates it. The plugin
scanner seeds its cache entry at startup and on rebuilds. Existing nine visible
native identities retain their order; Preamp is the tenth. Existing family
host tests now expect ten entries and verify the new factory/cache route.

## Audio and controls

Six automated rotary parameters: Input (-24..24 dB), Drive (0..24 dB),
Tone (-6..6 dB tilt around 1 kHz), Low Cut (OFF or up to 300 Hz), Output
(-24..12 dB), Colour Mix (0..100%). Character selects Clean, Warm or Edge.
Drive Link compensates the linear gain added by Drive; Polarity inverts the
processed signal; Bypass crossfades to the unprocessed input. Settled bypass
is sample-identical for ordinary finite input samples.

Clean is linear, Warm uses a biased soft nonlinearity, and Edge uses a bounded
cubic soft clip. These are original colour algorithms, not hardware models.
The nonlinearity uses fixed 4x processing and the existing fixed-size G10
Butterworth anti-alias filters. Dry colour blend and wet colour share that
filter path. Residual DC is removed at 2 Hz. Control targets smooth over about
20 ms and advance once per base-rate sample, shared across channels.
All coefficient setup for the resampling filters happens in prepare. The
callback has fixed state, no buffers to resize, locks, GUI or file access.
The minimum-phase filters retain frequency-dependent phase; no lookahead or
additional integer/block delay is introduced. This preview is not a latency
or hardware-emulation certification.

Six original programs: APEX Default, Clean Input, Vocal Warmth, Airy Vocal,
Drum Edge and Gentle Colour. Program identity, manual changes and all ten
stable parameter IDs are serialized in ApexPreampState.

## UI

The editor uses the shared APEX SpaceUI skin, rotary controls and searchable
selection sheet. Its content occupies exactly the real host bounds, with no
viewport, scrolling or scale-to-fit canvas. Portrait puts six knobs below the
colour-transfer display; short landscape puts them beside it; desktop uses
one row. The display curve is the static colour-stage transfer, not an audio
waveform. Input/output peak readings and clip status come from bounded atomic
observations of processed audio. Presentation uses ApexPresentationClock and
is released when the editor is hidden.

## Focused verification

Actual JUCE 8.0.12 / GCC / C++17 tests: **38,560 passed, zero failures**.
Coverage includes 44.1/48/96 kHz, exact settled bypass, block-partition
invariance, finite output during automation and invalid-input handling,
silence, stereo isolation, clean gain, tilt/low-cut response, even/odd
harmonic generation, factory recall and custom project-state restoration.
A 10 kHz stress case at 48 kHz measured 15.78 dB less third-harmonic foldback
at 18 kHz than the same nonlinearity without the anti-alias path. This is one
focused case, not an alias-free or industry-parity claim.

The real processor was also run with thread-local malloc/calloc/realloc/free
and C++ new/delete instrumentation in a separate Linux probe: **zero heap
operations across 30 prepared scenarios**, including first callbacks (six
programs, buffers 1/64/128/512/2048). The permanent suite includes the JUCE
allocation checker when allocation hooks are enabled in Windows tests.

UI tests cover 357x575, 357x590, 393x715, 360x520, 320x420, 740x300, 852x340,
1080x620, 1400x900, 700x700 and 600x300. They check every selector/toggle and
knob remains inside the host, actual visible hit routing, parameter binding,
character selection and hide/show lifecycle. Native portrait, landscape and
PC snapshots were inspected. Full native-factory tests and Windows compilation
are tracked separately in CI. Physical Pixel Fold touch, keyboard, rotation,
audition and display frame pacing remain pending.
