# Precision C compact host-area layout

The initial responsive editor still overflowed the Pixel front screen: a
740 x 340 landscape host received two rows of 164-high cards, and portrait
received a tall canvas. Those large minimum dimensions were inappropriate for
actual usable mobile client areas. Source file/layout containment alone was
insufficient validation; a scroll canvas could still pass those checks.

Windows and Android now share compact, bounded controls. Landscape uses eight
columns on one row. Portrait uses two columns and four 52-high rows. Knob disks
are capped at 40 logical pixels on phones and 56 on taller landscape hosts;
wide desktop cards do not grow their disks. Header, selector rows and quality
footer use compact dimensions; spare height belongs to the real live graph.
Default desktop is 1080 x 700. Closing advanced sections resets view position.
Wet Gain and Output show their real dB units. Presets, DSP, stable parameter IDs,
latency, recording and host state are unchanged.

Side Chain and Details are mutually exclusive advanced workspaces. They use the
graph region. On a short host that region also uses the primary controls' space
while an advanced page is open; closing it restores the complete dynamics view.
This keeps detector EQ, touch Q, trigger, stereo domain and quality controls
visible without scrolling through a large document. On roomier hosts primary
controls remain visible beside the advanced workspace. Secondary controls are
accessible under Details, including character routing/Auto Gain in portrait.

Focused regression: 36 actual client-size/panel-state combinations require
canvas height == host height, bounded control rectangles, bounded knob diameter,
eight landscape columns and visible primary controls in the closed view. Sizes
include 320x560, 350x600/680, 740x340 and 620x300. The actual C++ render gate now
uses 350x680 portrait and 740x340 landscape, requires no vertical scrollbar and
parameter preservation, and produces 24 PNGs. This replaces the earlier gate
that accepted tall overflowing canvases. Hardware/visual review remains a
separate step from compiling or passing the geometry probe.
