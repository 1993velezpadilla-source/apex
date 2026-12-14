# G10 responsive editor preview

G10 previously fitted a fixed 1000 x 612 canvas inside every host area. In a
portrait phone window, this shrank all labels and input targets and left most
of the window unused. The editor now lays out controls in native logical
coordinates, using five bands per row below 600 logical pixels and ten bands
in a single row in wider windows. The existing color assignments, procedural
eye handles, parameter IDs and audio processing are preserved.

The analyzer, band rows and input/output footer receive independent bounds.
Unusually short host windows can scroll vertically; faders, trims and graph
edits opt out of viewport drag scrolling. Relative band dragging preserves
the starting gain when a finger lands away from the eye. Double click/tap on
a fader resets its gain. Double click/tap on a gain readout edits its numeric
value through balanced JUCE host gestures, clamped to the real band range.

## Focused verification

The actual JUCE 8.0.12 G10 editor and G10.EditorHook regression suite were built
and run on Linux with GCC/C++17. Result: **1,614 passed, zero failures**.
The suite covers responsive containment and independent hit regions at
393x715, 360x640, 320x590, 740x300, 852x340, 1000x612, 1400x900, 700x700,
1500x918, 300x260, 600x260, 605x260, 600x300 and 610x260. It also exercises gain preservation while resizing,
relative drag without a touch-down jump, neighbour isolation, unity reset,
numeric entry, invalid text and range clamping. Scrollbar-induced breakpoint
changes are covered explicitly so a 600-pixel-wide short host cannot select
two band rows without reserving enough height for them. Existing Mini EQ interaction,
inspector, host resize policy, FIFO visibility gate and live meter tests pass.

Native component snapshots were inspected at phone portrait, phone landscape
and desktop sizes. This verifies rendering and the mouse-handler input path
in a JUCE harness. Physical Android multitouch, sensor rotation and screen
frame pacing still need device validation. Android packaging and Windows
compilation/test outcomes are reported separately by their CI runs; the Linux
results do not certify those platforms or a global APEX release.
