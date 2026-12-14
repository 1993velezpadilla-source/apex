# APEX adaptive display — universal mobile acceptance contract (2026-12-14)

## Product invariants

Keep the approved Android UI, colors, ordering, interaction model and DSP. Portrait: arranger-first, inline mixer, bottom transport. Landscape: existing PC-like workspace, floating/fullscreen mixer and plugin host, bottom mobile transport. A wider portrait tablet does not switch to a desktop layout merely because it is a tablet. Windows desktop remains unchanged. No model-name whitelist, no fixed physical-pixel canvas, no blanket scale-to-fit transform. Use actual usable window geometry, density-independent coordinates and the same geometry for painting and hit testing. Larger screens should reveal more tracks/time and permit modest bounded control growth, never make essential controls tiny.

## Evidence and first changes

- MainComponent::resized already reflows the mixer, track list and mobile transport; some plugin editors have independent responsive geometry. Existing mobile validation docs explicitly leave foldable and hardware touch QA open.
- Previous MainComponent mobile policy excluded iPads by model name. This branch makes Android and iOS share the current mobile policy.
- Previous MainWindow border returned zero on Android. This branch computes the intersection of the active window and JUCE-reported safe area for Android/iOS; desktop frame unchanged. This is a candidate, not a validated native release. Verify inset refresh on same-size system-bar changes, peer recreation and split-window transitions; prevent double subtraction when a platform already excludes system bars. Native keyboard insets and occluding hinges need separate validation/integration.
- No DSP, routing, serialization, buffer or recording configuration changes are intended.

## External requirements

- Android window width classes: <600, 600–839, 840–1199, 1200–1599, >=1600 dp; height <480, 480–899, >=900 dp. Use classes as coverage strata, not compulsory layout switches. https://developer.android.com/develop/adaptive-apps/guides/use-window-size-classes
- Android density changes on fold/unfold and natural landscape orientation: https://developer.android.com/develop/adaptive-apps/guides/foldables/trifolds-and-landscape-foldables
- Logical dp and scalable text: https://developer.android.com/training/multiscreen/screendensities
- Android touch target >=48dp recommended; Apple recommended default 44pt. Larger invisible hit regions may be used if they do not overlap or steal adjacent gestures: https://developer.android.com/guide/topics/ui/accessibility/apps ; https://developer.apple.com/design/human-interface-guidelines/accessibility
- Apple layout, safe area, Display Zoom, resizable windows: https://developer.apple.com/design/human-interface-guidelines/layout ; https://developer.apple.com/documentation/uikit/positioning-content-relative-to-the-safe-area
- JUCE logical display area, scale and safe/keyboard insets: https://docs.juce.com/master/structjuce_1_1Displays_1_1Display.html
- Emulator foldable and resize testing: https://developer.android.com/training/testing/different-screens/tools

## Synthetic test matrix (planned, not results)

Logical width x height, not physical panel resolution. Cases are test fixtures, not claims of exact specifications for named devices. Exercise each and its transposed orientation unless explicitly testing a constrained window.

| Group | Logical dimensions |
| --- | --- |
| Small phone | 320x568, 360x640 |
| Modern narrow/tall phone | 360x800, 390x844, 430x932 |
| Foldable cover / unfolded | 320x800, 600x720, 673x841, 840x720, 900x900 |
| Tablet / iPad mini and regular | 600x960, 744x1133, 768x1024, 820x1180, 834x1194 |
| Large tablet / iPad Pro | 1024x1366, 1032x1376, 1200x1600 |
| Narrow split windows / short landscape | 320x480, 480x320, 600x300, 740x340, 840x480 |
| Large window | 1600x900, 1920x1080 |

Sweep Android density scales 0.75, 1, 1.25, 1.5, 2, 2.625, 3, 3.5, 4 and Apple 2x/3x; also test display zoom, font scaling 1–2x, asymmetric cutouts, system bars transient/visible, gesture navigation, keyboard and occluding hinges, window resizing and orientation during real operation. These values are coverage samples, not supported-device limits. Include boundary +/-1 around width/height classes and all existing component breakpoints. Use available component bounds in logical units, update density-dependent assets and input coordinates on every configuration change. Never reapply OS scale as UI zoom.

## Acceptance gates — pending

1. Component screenshots and actual native hit tests: all visible essential controls within usable area and reachable, no overlaps or dead areas; press actual button centers/edges and verify real model state. Check menu, transport, ruler/loop, fades, trim, mixer, FX bubble, radial menus, every native plugin, import/export dialogs and keyboard controls. Compare baseline approved phone portrait/landscape snapshots and verify order unchanged. Optional control sizing only if touch/legibility warrants it; proposed modest upper limit 1.15x subject to fit and visual verification, not implemented by this commit.
2. Geometry regression: repeated resize/rotate/fold/unfold, same-size density/inset changes, window minimized/restored, split screen and hinge exclusion. Reposition floating panels/bubbles without losing user state. Audit iPad-specific policies elsewhere in repository and Android Activity configuration; avoid destructive Activity restart where safe and preserve session regardless of restart. No unbounded scaling or invalid rectangles.
3. Real audio continuity: record/play/monitor while changing layout; verify sample count/timestamps, clip content, transport/loop position, no extra dropped buffers, stuck gestures, crashes or unintended parameter changes. Record native OS route interruptions separately; a simulator cannot certify real audio continuity.
4. Native Android emulator matrix and hardware smoke tests; free tools first, no paid device purchase or service required for initial work. Test Apple simulator matrix on macOS only once an iOS target exists, then physical iPad and volunteer iPhone/TestFlight before release. Windows build/regression and mouse/touch unchanged.
5. Publish per-case results and screenshots, distinguish failures, skips and hardware pending. No claim of FULL GREEN or merge to main based on geometry-only tests. No iOS distribution implied by this branch.

