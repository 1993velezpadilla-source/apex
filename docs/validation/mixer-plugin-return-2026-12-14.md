# Phone mixer controls and plugin orientation return

Base: `0d7330d75003fd6232f2ecd89c043dd7bd4e5011`, PR #471.

Three requested corrections:

- The portrait/Quick Mix fader cap is 16x20 logical units, reduced from 20x26.
  The existing 48x48 touch acquisition target and gesture ownership/axis handling
  are unchanged. Vertical desktop fader geometry is unchanged.
- The phone Mixer launcher dispatches the same `ViewToggleMixer` action as the
  menu. This action opens or hides the existing floating mixer in landscape and
  toggles inline mixing in portrait. The explicitly labelled fullscreen Restore
  action retains its restore behavior.
- All Android fullscreen plugin owners share one orientation session. On first
  entry it records both the allowed orientation policy and the actual displayed
  orientation. The last exit, close, minimize or destruction actively requests
  the recorded orientation, waits for it to settle, and then restores the prior
  auto-rotation policy. Entering another fullscreen plugin during restoration
  cancels pending cleanup without capturing temporary landscape as the origin.
  A two-second fallback restores the previous policy on displays which reject
  the orientation request, so the app cannot acquire a permanent rotation lock.

The previous implementation restored only the allowed-orientation mask. That
mask maps to Android's USER orientation policy and does not itself explicitly
request the original portrait display. The new implementation first requests a
specific orientation through the existing JUCE API; it does not depend on a new
sensor event. See JUCE 8.0.12 `getAndroidOrientationFlag` and
`Desktop::allowedOrientationsChanged` in `juce_Windowing_android.cpp`, and the
[Android Activity orientation API](https://developer.android.com/reference/android/app/Activity#setRequestedOrientation(int)).

## Verification

`PluginFullscreenOrientationPortableTests.cpp` passed 117 checks in normal
C++17 and with UndefinedBehaviorSanitizer, warnings treated as errors. These
cover both portrait orientations, both landscape orientations, restricted and
automatic policies, nested windows, close order, delayed/unstable rotations,
reopening during restoration, subsequent independent sessions and rejected
platform requests. The existing portable-touch CI runs this regression.

The full `MainComponent.cpp` translation unit passed GCC C++17 syntax compilation,
including the modified launcher and mixer strip headers. Existing Android
immersive-activity generation tests also passed.

The orientation regression exercises the actual session policy with controlled
platform observations; it does not emulate Android's sensor or window manager.
Android integration builds and physical-device checks remain necessary to
verify real rotation and touch behavior. No DSP, routing, saved song state,
Limiter or De-Esser processing is changed.
