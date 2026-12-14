# APEX interface cleanup — December 14, 2026

Halo's unlabelled correlation bar and dot have been removed. Width, low bypass,
output, mono audition and the audio engine keep their existing behavior. The
clip renderer no longer paints its horizontal gain line or central dot; clip
gain still affects playback and waveform height through the existing controls.

Notes is available from **File > Notes on PC** and the compact Notes button on
mobile. Its shared editor has a notebook icon, a dark page, readable text and
direct minimize/close controls. Both desktop and mobile minimize to the same
draggable notebook bubble with a small Notes label. The default bubble position
leaves the transport/header clear. Restoring preserves the expanded bounds;
phone layouts follow portrait/landscape changes. The existing ProjectManager
lyrics property and MainComponent dirty notification remain the persistence
path. The placeholder uses ASCII punctuation to avoid corrupted source text.

Bubblegum Sends immediately captures a touch that starts on an active level,
including the dB label. The old 280 ms hold requirement is gone. Row-background
gestures retain scrolling; inactive routes still require a deliberate tap to
create/enable. The captured level retains ownership across rows, tiny jitter
does not change gain, and a second finger cancels further changes/toggle
eligibility while allowing the existing continuous topology gesture to close.
Touch classification uses the input source on Windows and Android. Compact
and matrix rows provide at least 44 logical pixels for touch; mouse controls,
level ranges and the routing/Undo begin/commit contract are retained.

Startup offers New Project, Open Project and Audio Settings on mobile. Desktop
also retains Rescan Plugins. Upgrade Project is removed from startup on both.
The recovery implementation and advanced settings action remain available.
Paint, hit testing and accessible children agree about the removed actions.

## Production captures

These are software-rendered production JUCE components captured locally on
Linux in desktop/mobile layouts. The dedicated CI runs the same probe on
Windows and Linux; these files do not represent physical phone touch testing.

| View | Capture |
| --- | --- |
| Notes on PC | [Desktop](frames/notes-desktop.png) |
| Empty PC notebook / clean placeholder | [Desktop](frames/notes-empty-desktop.png) |
| Notes on mobile | [Portrait](frames/notes-portrait.png), [landscape](frames/notes-landscape.png) |
| Empty mobile notebook | [Portrait](frames/notes-empty-portrait.png) |
| Shared notebook bubbles | [PC](frames/notes-bubble-desktop.png), [mobile](frames/notes-bubble-mobile.png) |
| Startup | [Desktop](frames/startup-desktop-1080x650.png), [portrait](frames/startup-mobile-360x680.png), [landscape](frames/startup-mobile-740x340.png) |
| Halo without the bar/dot | [Desktop](frames/Halo-1080x650.png), [portrait](frames/Halo-360x680.png), [landscape](frames/Halo-740x340.png) |

## Focused verification

- The production Notes/startup probe and shared send-touch classifier pass 87
  assertions: original text opening, Unicode write/dirty callbacks, empty
  presentation, desktop/mobile minimize and restore, constrained bubble drag,
  no accidental reopen after drag, close, landscape resize, three mobile/four
  desktop startup actions, removed hit/accessibility targets, no startup
  activation after drag, immediate level capture, scrolling, tap semantics,
  pointer ownership and multi-finger cancellation.
- The real native plugin manager, four effect processors and seven GUI sizes
  pass 134,503 assertions after rebuilding Halo's production editor.
- The modified ClipRenderCore, Sends panel and menu header parse against actual
  JUCE 8.0.12. Existing Vocal Tune interaction regressions use the stable Notes
  control name and check the real ProjectManager lyrics/dirty bridge on PC.
- Raw focused results and normalized source/frame hashes are saved here.

Reproduce with JUCE 8.0.12:

```sh
cmake -S 'My DAW/DAW_Core/Tests/InterfaceCleanup' -B interface-cleanup-build \
  -DJUCE_ROOT=/absolute/path/to/JUCE -DCMAKE_BUILD_TYPE=Release
cmake --build interface-cleanup-build --config Release --parallel 2
# Prefix with xvfb-run -a on headless Linux.
interface-cleanup-build/ApexInterfaceCleanup_artefacts/Release/ApexInterfaceCleanup interface-cleanup-frames
```

Full Windows/Android build results and physical touchscreen checks remain
separate validation. This change does not certify a complete DAW release.
