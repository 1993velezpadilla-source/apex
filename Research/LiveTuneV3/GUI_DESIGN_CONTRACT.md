# APEX Live Tune V3 — GUI design contract (revision 2026-12-01)
Status: design iteration, not final visual approval. User requested these rules be implemented when the GUI is coded. No runtime changes or main integration in this revision.

## Primary hierarchy
- Portrait: dominant Retune Speed centered above smaller Humanize (left) and Flex Tune (right). Landscape: Humanize left, dominant Retune Speed center, Flex Tune right; equal visual weight for both secondary knobs.
- Keep all six primary controls visible without vertical scrolling in supported phone portrait and landscape viewports; fit inside Android safe insets. No controls behind system bars. Values legible, drag targets generous. Numeric display is not a duplicate of another value box.
- A4 calibration lives in a single settings gear; default 440 Hz. No separate A4 knob or large card in primary view. Remove technical 25 ms / 10 ms footer, research label, decorative waveforms, hamburger, extra eye button, and More scales placeholder.
- Plugin GUI omits Audio/Mute/Stop toolbar; the independent monitor still needs an accessible, immediate Stop/Mute and explicit arming/device settings in its host shell. Do not remove monitor safety functionality.

## Compact Range, Key, Scale (both orientations)
- Three intrinsic-width controls grouped in one centered row. Each is just one small icon, label and current value with a chevron. No enclosing box, card, pill, nested border, artificial separator, or fixed-width dropdown.
- Suggested compact structure: icon + label on top; value + down chevron centered directly below. May tune label/icon alignment during visual review, but no wasted horizontal space.
- Use label Range, Key, Scale (accessible name Vocal Range for Range). Mic, musical note and scale/layers icon respectively. Only one visible value and one chevron per selector.
- Compute the visible value text width with the actual JUCE font and set chevron position to text right edge + approximately 4 logical px. Shorter values (C, Full, Minor) pull the chevron inward automatically; no reserved arrow column or text stretching. Intrinsic group width accounts for the greater of label/icon and value/chevron line widths. Recenter when value changes; avoid overlap and text clipping for longer labels and narrow screens. Keep minimum 44 logical px touch target (invisible padding is allowed; no visible box).
- Tapping anywhere on a selector opens its own menu; no permanent note grid. Show all 12 pitch classes, with clear enharmonic labels C, C#/Db, D, D#/Eb, E, F, F#/Gb, G, G#/Ab, A, A#/Bb, B. Enharmonic aliases map to the same existing pitch-class ID. Preserve canonical spelling in state; do not remap automation indices.
- Show all actually supported scales and ranges; current V3 supports Chromatic, Major, Minor, and Full, Baritone/Bass, Alto/Tenor, Soprano. Additional Evo-compatible scales require verified mapping and independent DSP tests; no inert placeholder or mislabeled equivalence. Do not silently add unsupported masks.

## Visual identity (actual repository reference)
Source: My DAW/DAW_Core/Source/ThemeCore/Theme.h (ApexTokens::Color, Metric, State) and ApexLivingSeal.h (ApexLivingEye).
- Base #05070C / #070A10; panels #0A0D15 / #0E111B / #111522; structural border #1A2233 / #22283A; shell #2E6FF2.
- Brand magenta #FF1678, deep #E91572, bright #FF2A91, pink #FF3D9F; transformation violet #813CFF; signal cyan #00C8FF and blue #087BFF. Primary text #F2F4FA, secondary #A6ADBC.
- Use restrained near-black surfaces, tactile depth and crisp typography; not candy-like neon gradients, not aggressive red industrial metal, not gold. APEX brand eye is almond-shaped with dark pink/wine iris and narrow black pupil; one brand mark near title, no duplicate bottom emblem. Decorative texture only if consistent with existing APEX design and never competes with controls.
- Prefer existing Apex Bubblegum knob components and semantic token roles where appropriate; active value arcs magenta (hero), violet/cyan secondary accents. Glow only for actual active state. No stock waveform art.

## Implementation acceptance gates
- Keep current 0.3.1 audio behavior, parameter IDs, state and automation stable while making visual changes. Verify exact Evo control ranges using reliable reference-host evidence before changing parameter limits; previously recovered static names do not prove numeric limits. Flex Tune is an Apex control; do not claim it exists in Evo without evidence. Do not change DSP in a GUI-only commit.
- Test portrait and landscape safe-area layouts, text measurement and chevron adjacency with every option, font scaling, tap hit targets and popup dismissal, selection-to-parameter mapping, state recall, rotation, keyboard and touch drag. Verify no clipping or overlaps and no scroll on the primary page at supported sizes. Test settings navigation and reset/recovery of A4 without unintended parameter changes.
- Render actual JUCE screenshots on Windows and Android for review. Generated mockups are not screenshots or code. User must explicitly approve visual design and remaining pre-main release gates before integration.
