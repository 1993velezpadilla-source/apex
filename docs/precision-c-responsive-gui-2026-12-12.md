# Precision C responsive editor

Windows and Android share the same JUCE editor. The default desktop size is
1120 x 820; resizing to a narrow/tall host or rotating a phone reflows into two
columns. The old fixed 1080:740 aspect/letterbox transform is removed. Controls
keep their logical size, with vertical scrolling only when the host cannot fit
the contents. Side Chain starts closed; its space enlarges the main graph.
Details contains Range, Hold, Drive and Input; portrait also places character
routing and Auto Gain there. Wet Gain and Dry Gain retain their real dB units;
the concept's percentage Mix is not substituted for a different DSP parameter.
All 112 existing preset entries/loading expressions are preserved verbatim.

The large graph still uses the processor's actual static gain-computer transfer
expression and bounded live input/output/signed action history. GR uses magenta
for reduction and green for upward action; the output meter uses gold. No fake
meter animation. GUI-only transfer/detector paths are reused until parameters,
sample rate or layout change; idle updates repaint just the scope at 30 Hz and
hidden editors stop polling. No audio callback, processor parameter ID, preset,
latency, sidechain routing or project persistence changes.

Detector node hit testing and dragging use the same responsive plot coordinates.
Q and L/R versus M/S now have visible touch controls as well as the existing
wheel/context gestures. The Precision host's compact toolbar retains Mix,
Bypass, a menu for all four automation modes, zoom, minimize, maximize and close,
without overlapping its title at narrow widths.

Validation: standalone layout probe covers 308 combinations of width/height,
collapsed/expanded Side Chain and Details, control containment, minimum sizes,
and chart space reclamation. Actual editor and actual host/panel headers pass
Android ARM64 NDK syntax compilation with pinned JUCE 8.0.12. The Windows preview
gate renders 24 PNGs from the real running C++ editor over 12 layouts and checks
visible control bounds and parameter-state preservation. APK, Windows GUI frames,
and physical mouse/touch behavior are separate gates; compilation is not a claim
of device validation. Full Windows suite remains after preview publication.
