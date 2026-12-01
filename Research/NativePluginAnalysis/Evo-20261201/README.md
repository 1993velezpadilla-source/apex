# Evo native analysis checkpoint — December 1, 2026

Analysis of the user-supplied Windows x86 VST2 binary. `manifest.json`
identifies both supplied plugins by SHA-256 and records the actual tools,
results and unresolved functions. The archive contains **Ghidra pseudocode
for 1,549 functions** plus a 1,574-entry function inventory; 25 entries did
not produce pseudocode. Candidate function discovery is not proof of total
binary coverage. Some unresolved candidates fall in data sections.

This is **not the original Antares C++ project**, a compiling source port,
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
- `1002f330.c`: candidate audio processing loop with sample-buffer reads,
  writes and frame count. Its exact vtable slot and complete dependency
  boundary still require mapping; do not assume its inferred signature is
  a portable ABI.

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
