# Evo native analysis checkpoint — December 1, 2026

Analysis of the user-supplied Windows x86 VST2 binary. `manifest.json`
identifies both supplied plugins by SHA-256 and records the actual tools,
results and unresolved functions. The archive contains **Ghidra pseudocode
for 1,549 functions** plus a 1,574-entry function inventory; 25 entries did
not produce pseudocode. Candidate function discovery is not proof of total
binary coverage. Some unresolved candidates fall in data sections.

This is **not the original Antares C++ project**, a complete compiling source port,
or a finished native APEX plugin. The extracted pseudocode remains derived
from the supplied Antares binary; it is not labelled original APEX code.
It contains inferred calling conventions, untyped pointers, unresolved
indirect calls, x87 types and absolute global references. It has not been
executed or sound-compared with either original plugin.

REA 7.0.0 inspected both binaries and Evo's import table. Its Ghidra bridge
completed native analysis but could not create its Unix-domain socket in
this executor. Ghidra 12.2's standalone `analyzeHeadless` exporter completed
the pseudocode export without that bridge. The original DLL is unchanged.

## Verified navigation points

- `10022070.c`: exported VSTPluginMain/main entry, host callback and factory.
- `10008c50.c`: factory allocates a 0x12f4-byte object and calls constructor.
- `10007bc0.c`: App_Effect constructor; installs its vtable, initializes
  two input/output channels and creates a DT_DSPObject.
- `10032070.c`: DT_DSPObject constructor, including DSP buffer allocation.
- `1002f330.c`: processing loop reached through DT_DSPObject vtable offset
  `+0x10`. The VST replacing callback, wrapper receiver and vtable target
  are now checked against the original bytes by `analyze_evo_boundary.py`.
  Its complete dependency boundary and portable ABI still need reconstruction.

## Reproduce

Use Ghidra 12.2 and a full compatible JDK. Put the supplied DLL outside the
source tree, and select new paths for the analysis project and export:

```sh
"$GHIDRA_INSTALL_DIR/support/analyzeHeadless" "$PROJECT_PARENT" Evo \
  -import "$EVO_DLL" -scriptPath "$EXPORT_SCRIPT_DIRECTORY" \
  -postScript ApexExportPluginPseudocode.java "$PSEUDOCODE_DIRECTORY"
```

`EXPORT_SCRIPT_DIRECTORY` must contain only the exporter and any intended
Ghidra scripts; using the entire workspace can include unrelated Java
sources. Confirm `PLUGIN_DECOMPILE` in the actual log: Ghidra may exit zero
after a script error. Verify the archive against `manifest.json` before
using it. No original DLL, VST3 or GUI assets are included in this checkpoint.

## Native integration status

No extracted functions are compiled into shipping APEX. A portable source
reconstruction still needs explicit state layouts and global data, correct
x87/32-bit calling semantics, Win32 separation, full dependency closure and
real PCM equivalence tests. Android needs an ARM64 source build; renaming a
Windows DLL does not provide one.

The separate original APEX stability fix is PR #186, branch
`feature/mobile-portrait-tune-stereo-20261201`, with baseline/after evidence
and 36 production-DSP regression cases. That fixes stereo detector flapping
and does not establish Antares sound parity or universally click-free audio.

## Continued native reconstruction

`Boundary/dsp-boundary.json` maps the original replacing callback through
App_Effect, its DSP receiver and the DT_DSPObject processing slot. It records
a 57-function direct-call closure and 92 referenced globals. `Boundary/`
retains the original `.rdata`/`.data` bytes needed to recover constants and
arrays. Indirect/external calls and inferred signatures remain explicit
limits; this is not a complete reconstructed engine.

`Native/EvoBiquadPort.h` now reconstructs four original routines for sample
processing, coefficient normalization, history reset and DC priming. Actual
supplied instruction bytes and native C++ agree in 53-bit and 64-bit x87
precision modes on the recorded x86_64 host: 65,536 audio samples and
262,144 streaming history values are bit-identical across both runs. These
results cover this filter component, not the complete pitch engine.

See `Native/README.md` and its two parity reports for reproducible evidence.
The complete plugin, physical x87 CPU, Windows/Android native application
and ARM64 floating-point equivalence remain unverified.

The continuation now includes the LPC sample pipeline, coefficient solver and
frame averaging. Thirteen original numeric/state routines have native C++
reconstructions, plus the mapped history-offset leaf. See
`Native/README.md`, `Native/LPC_LAYOUT.md` and the new component parity
reports. A complete native pitch engine is still under reconstruction.

## ARM64 continuation

Native aarch64 Linux/QEMU fixtures now pass for the LPC sample, coefficient
and averaging components. Strict binary64 biquad parity still fails for
subnormal state and signed zero. See `Native/ARM64_STATUS.md` for exact results,
reproduction and DLL-free original-digest CI. This is partial component work;
the Android pitch-correction plugin is not complete.

Gain profile configuration and remapping now also match original instruction
traces, including both integer-conversion helper branches. The native total
is 16 routines plus the history-offset constant; 12 have passing emulated
ARM64 PC53 component fixtures. Whole-engine integration remains pending.
