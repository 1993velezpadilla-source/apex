# Prism EQ — behavioral parity release gates
2026-12-01. Branch experiment/prism-eq-proq4-rea.
Original APEX implementation, assets and identity. Reference behavior, not copied source or trade dress.

## Evidence
- REA invocation script exists; execution against supplied VST3 remains BLOCKED (portable executable unavailable in current environment, terminal GitHub DNS unavailable). No decompiler findings claimed.
- Source inspection: ApexQ4Editor.h has contextual controls, dynamic ring, selection and automation. Processor currently exposes a binary minimum/linear phase parameter. Natural Phase is not implemented by this selector. Do not rename minimum phase to Natural Phase or alter frozen parameter IDs.
- Commit aa9f7aeca69d852cbb91a63471ef2707ffeb92ee: shape/slope/placement menus apply to selected group, reject changed selection, bracket each host parameter write, commit one undo snapshot.
- Commit 6c37b9b7740b081d9c01a23741c12e033e5fc74c: focused regression for group edits, unrelated band, undo and stale selection. Compilation and execution remain UNVERIFIED. Popup callback is not directly exercised by the helper-level test.

## Acceptance matrix (not certification)
1. Band creation, default shape by location, selection/deselection, stable slot IDs, drag, Q, shortcuts, numeric entry and touch equivalents.
2. Contextual panel follows selected band, valid controls per shape; multi-selection changes all intended bands only. Audit mixed selections, slopes including fractional and brickwall, split stereo, bypass, delete, undo, host automation.
3. Dynamic range gesture, enable/disable, threshold auto/manual, sidechain detection, attack/release, per-band meter; measure responses for level steps and transients.
4. Spectral dynamics: per-band resolution and latency, simultaneous static/dynamic/spectral bands, PDC alignment, state reload; compare measured responses from legitimately licensed reference.
5. Zero, natural and linear phase: measure magnitude, impulse response, group delay, and transitions; preserve existing project parameter ABI.
6. Analyzer, solo, EQ match, instance navigation, output gain and character; actual host integration and gesture testing.
7. Windows x64 and Android ARM64, 44.1/48/96 kHz, varied host blocks, automation stress, no realtime allocations/locks, finite samples, measured discontinuity and CPU budget. Confirm with real Windows mouse/touch and Android device recordings.
8. No release or 1:1 claims until evidence collected and reviewed. APEX original visual treatment.

## Public reference (not binary evidence)
https://www.fabfilter.com/help/pro-q/using/eqdisplay
https://www.fabfilter.com/help/pro-q/using/bandcontrols
https://www.fabfilter.com/help/pro-q/using/dynamic-eq
https://www.fabfilter.com/help/pro-q/using/spectral-dynamics
https://www.fabfilter.com/help/pro-q/using/processingmode
