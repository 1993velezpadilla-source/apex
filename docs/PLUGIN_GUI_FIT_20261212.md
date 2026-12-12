# Plugin GUI fit and flat selection

Applies to Windows (mouse and touch) and Android. DSP, parameter IDs, session
serialization, plugin format registration, scanning and loading remain authoritative.

- Precision C landscape: the curve uses the main upper workspace, compact settings
  use a right-hand bank, all eight primary knobs remain visible along the bottom.
  At 740x340 usable host pixels the plot height increases from 68 to 152 pixels.
  Portrait keeps its compact controls and responsive graph.
- Add Effect: searchable virtualized list with All/APEX/Third-party filters. A tap
  commits on release; a touch swipe scrolls. Each result retains its full scanned
  PluginDescription (format, manufacturer, UID and path); filters do not restrict
  supported third-party formats. Main FX, inline slots and clip FX use the picker.
- Precision C choices and host settings use the same flat, bounded sheet.
  On Windows a temporary peer keeps it above native third-party HWND editors.
- Host window: Mix, Bypass, current automation mode, size settings, minimize,
  maximize and close. The shell remains resizable independently of the plugin.
  Responsive editors negotiate their bounds with their own constrainer. Fixed
  editors receive JUCE host scale requests. A vendor may decline scaling; its
  complete native surface then stays reachable through a viewport, never centered
  at negative offsets. This does not claim arbitrary VST editors support scaling.
- Plugin editor creation retains the SEH boundary. Scale/bounds vendor entry
  points use that boundary too. Native editor detachment still precedes window
  teardown and editor destruction follows HWND teardown.

Validation: 36 standalone layout/panel combinations; ARM64 header compilation;
production Windows GUI diagnostic renders Precision C, picker (3 sizes, stable
IDs/search/native-external filters), and host (9 cases: responsive, fixed scaled,
scaling declined at portrait/landscape/desktop sizes). Host fixtures are clearly
identified and do not substitute for real third-party plugin evidence.

Real REAPER reference: the user-supplied MediaFire portable was executed on
Windows-2022, isolated from user projects/configuration. Reference workflow and
script: `.github/workflows/reaper-gui-audit.yml`, `tools/reaper-gui-audit/audit.py`.
Version observed: REAPER 7.86/x64. ReaComp, ReaEQ and external WetCompressor VST3
are loaded through actual REAPER. Record actual screenshots/window dimensions;
do not infer universal scaling merely because the outer window changes size.

## Verified portable reference

[Real Windows audit run](https://github.com/1993velezpadilla-source/apex/actions/runs/48917364436)
completed successfully: 3 real FX, 5 interactive border-drag sizes each. Actual
outer sizes reached 900x650, 700x420, 620x300 and 340x620 for all three plugins.

Source ZIP SHA-256: `b1267cbf5c820b5f96951107b4f0ffb4ad9fd4d25f170d0ed71679bac557ad79`.
Executable SHA-256: `1d3befc95395b722d16647dc92b9fc6ba35b8f67037227fe1f6dbb12e35a7c1d`.

Visual inspection: ReaComp retains its fixed controls in the enlarged window;
shrinking it exposes a scrollbar. ReaEQ expands its graph horizontally; reducing
the height clips lower controls rather than uniformly scaling all controls.
WetCompressor VST3 retains its GUI footprint; small windows show part of that
surface with scrolling. The outer window resizing is verified; a universal
content-scale claim is disproven by these examples. APEX's vendor negotiation
and accessible viewport fallback reflect that distinction.

Sanitized measured rectangles are in `docs/reaper-gui-resize-measurements.json`.
The run artifact contains the actual screenshots, not an AI reconstruction.
