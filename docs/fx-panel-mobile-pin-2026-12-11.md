# FX panel placement and touch interaction

The phone FX panel is owned by MainComponent independently of Mixer. It starts
hidden and detached; FX opens it within the visible workspace, clear of the
phone header and bottom transport. Opening, closing and orientation changes
fit the actual bounds and scale the organic outline/content to the available
width/height rather than retaining the desktop 320x370 footprint off screen.

The phone header's former detach arrow is a pin with a 36px hit target. With
pin enabled, X and the FX button collapse the panel into the purple bubble;
with pin disabled, closing hides it. The pinned bubble retains its position
and may move across the full app surface. A movement of at least 8px commits
to dragging and suppresses opening on release; a tap reopens the panel fitted
inside the workspace. Closed pinned bubbles remain above ordinary app panels.

Desktop retains attachment to Mixer by default. Detaching immediately offsets
the panel by 32px horizontally and 20px vertically (leftward if the right edge
has insufficient space), with bounds constrained to the app surface. Attaching
again restores the Mixer anchor.

Touch row swipes scroll. Delete/bypass/editor actions wait until release and
cancel on a swipe. Reordering requires holding the dotted left grip for at
least 400ms before dragging; once scrolling starts, it cannot become a reorder.
Vertical swipes over Mix scroll; deliberate horizontal Mix gestures adjust wet.
Desktop mouse dragging and wheel scrolling retain their existing behavior.
The canonical plugin edit/reorder callbacks, Undo and DSP ownership are intact.

The Living Seal now uses full shared prominence for its forged strokes instead
of a 12% watermark mixed with an unattenuated spine/eye. Gradient opacity is
applied after selecting its fill. Occupied plugin cards continue masking the
decoration so controls and names stay readable.

## Verification

- Standalone shared geometry/gesture test: 85 checks passed, covering narrow
  portrait, short landscape, offscreen positions, resize, touch swipe lock,
  grip hold, buttons and Mix classification.
- Android NDK r26d ARM64 syntax compile of actual SlimeSidePanel,
  MixerPluginSidePanel and ApexLivingSeal headers passed, using the pinned
  JUCE SDK and Signalsmith submodules.
- The optimized Android workflow runs the focused test before the full APK.
- Full APK/Windows builds and physical touch interaction are separate runtime
  gates; local syntax/tests alone do not certify those outcomes.

Import decoding and the selected-buffer negotiation correction are retained.

## Windows manual UI preview

The `fix/windows-fx-panel-preview-*` branch publishes a clearly named UI
preview only after the real app builds, native import regression passes,
Evo Eye GUI launch/render checks pass, and the focused FX test passes. It
contains the EXE, Opus DLL, notices and a preview scope note. The full suite
and project persistence smoke still run, and the verified shipping artifact
remains gated by both. No suite or assertion is disabled for this preview.

## Android dependency download recovery

Run804 failed during Gradle configuration, before C++ compilation: Maven
Central returned HTTP429 for pinned Kotlin2.1.0/httpmime4.5.6/ASM9.7.1 POMs
on all three retries. Generated root repositories now try Google's documented
Central mirror before the original Central endpoint. google(), Central, TLS,
dependency versions and all gates remain. A sampled Kotlin POM from canonical
Central and the mirror both returned200 with identical SHA256
`e762b8c45690ae8a6a35df584f54be9c9da65885e61a905426aeafca5937e1ce`.
The generated-file patch is tested for both repository blocks and idempotence.
Application/FX source is unchanged from95a94dd.
