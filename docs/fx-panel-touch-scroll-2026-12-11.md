# FX list scrolling, autoscroll and visible controls

Applies to Windows (mouse and touchscreen) and Android. The project defaults
to feature parity across both platforms, with touch gestures selected from
JUCE's actual input-source type rather than an Android-only condition.

The content previously used the entire Viewport width, including space later
taken by its vertical scrollbar. Although the horizontal bar was hidden,
touch dragging could still scroll into that overflow and conceal one grip
column. The list now reserves the vertical rail before laying out content,
and the Viewport enforces x=0. Both grip columns are drawn on every platform.
Delete X is always painted at the right of Wet, with the existing deferred
touch action so a swipe over it does not delete a plugin.

Dragging a plugin into a 24-unit top/bottom edge band scrolls continuously
from the existing 60Hz UI timer, including when the pointer stays still.
Speed varies from 1 to 8 units per tick and stops at the list limits or when
the drag exits, drops, is canceled, or the panel hides. This is UI-only work;
no realtime audio path is changed.

The insertion preview and committed drop now share one conversion through
the actual viewport top, content padding and current scroll offset. A downward
insertion adjusts for removal of the source item. This fixes the previous
mismatch where the drop ignored scrolling and used a different header offset.
The existing plugin move command/Undo path remains the commit authority.

## Verification

- Shared geometry/gesture/autoscroll test: 388 checks pass. Includes scrollbar
  widths/DPI sizes, stationary-pointer edge scrolling through a 20-plugin list,
  both end limits, middle stop, insertion/drop agreement after scrolling, and
  the earlier touch/mouse interaction cases.
- Real MixerPluginSidePanel header passes Android ARM64 NDK syntax compilation
  with the pinned JUCE and Signalsmith dependencies.
- Full APK and Windows preview builds remain separate gates. Physical Pixel
  and Windows touchscreen validation is still needed after delivery.
