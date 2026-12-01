# Auto-Tune Evo supplied setup: acquisition and host compatibility

Date: 2026-12-01 (America/Puerto_Rico). User requests Evo 6.0.9 as a sound
reference or hosted original, including its Graphical Mode. Melodyne is still
deferred. This checkpoint records static findings; it implements no new DSP,
editor, VST2 adapter, or 32-bit bridge.

## Actual input and REA observations

- Input: uploaded `setup.exe`, 4,922,346 bytes.
- SHA-256: `ec815652769b8547a36d6d50145b36da5688184f4148a64faeee41e4c93d053e`.
- Official tool: https://github.com/morluto/rea ; executed `rea-agents@7.0.0`
  CLI installed with npm lifecycle scripts disabled outside APEX.
- Operations: `inspect-artifact`, `inspect-pe-certificates`,
  `inspect-pe-overlay`, `inspect-native-exports`, `inspect-pe-resources`.
- Artifact Evidence ID:
  `ev_1292c9983d26bafa41e4f49fe33e2559cdc0b97a9fc7b747867079e1ffa581e7`.
- Overlay Evidence ID:
  `ev_5f9f65cae03bcbcfe1b44c6cd7ea265f38f587cdc1871364fb1bf59d88c1b4f9`.
- Exports Evidence ID:
  `ev_732748692aefa5c1cab0363004e7010807279dc42a7816ea513ad6aab0e0e742`.

REA observed an x86 PE32 **installer**, with no export directory. It cannot
be loaded as a plugin. The mapped image ends at byte 104448; the following
4,817,898 bytes have an unrecognized overlay prefix. Those facts do not
establish the architecture, exact version or behavior of any enclosed plugin.
There is no PE certificate-table directory; signature authenticity was not
verified, and the observation does not identify malware or licensing status.

The visible installer title claims `Antares Autotune Evo VST RTAS Setup`.
Two format labels read `AiR Setup Setup Data (5.2.0)`, at offsets 0x12a04
and 0x3f0c04. This is a nonstandard installer representation, not proof of
the contents or provenance of its plugin payload.

## Extraction result and bounded alternative

Official innoextract 1.9 reported `Could not determine setup data version!`
on the original. A separate parser-input copy replaced ONLY the two
NUL-padded archive-format labels with the standard Inno 5.2.0 labels, with
the total byte length unchanged. The original upload remained unchanged and
was rehashed afterwards. Neither copy was executed. No plugin, password,
activation or licensing logic was patched.

The reader then recognized the format label but failed to parse the headers
(`Stream error while parsing setup headers!`, unexpected Windows-1252 data).
No member inventory, DLL, code, GUI assets or audio was recovered. Parser-copy
provenance and stderr are retained as evidence of that **failed** alternative;
the modified copy and vendor installer are not committed.

The extractor's own unresolved issue describes this same custom label and
header parsing failure after recognition is added:
https://github.com/dscharrer/innoextract/issues/125 . This is an extraction
compatibility limitation, not an indication that an activation bypass is needed.

## Existing APEX host versus requested reference

Source inspected at mobile `dbf158a70456d92a26e4647bcf4d22c5f0b699d6`:

- `DAW_Core.jucer` enables `JUCE_PLUGINHOST_VST3=1`.
- `Builds/VisualStudio2026/DAW_Core_App.vcxproj` declares Debug/Release x64
  configurations and enables VST3 hosting; no explicit VST2 host definition
  was found in the inspected configuration.
- `Source/PluginScanCore/PluginScanFormatsCore.h` registers VST3 when enabled.
  VST2 registration is conditional on `JUCE_PLUGINHOST_VST`; the presence of
  that source branch is not evidence that the shipping configuration enables it.
- `PluginInstanceCore` and `PluginChainCore` already own hosted processing,
  editor/state, parameter identity and bus lifecycle. Do not substitute the
  installer for the module or change native Tune Live IDs to impersonate it.

Antares' own end-of-support table lists Evo 6.0.9 for Windows as VST2/RTAS:
https://help.antarestech.com/hc/en-us/articles/41115334630164-Antares-End-Of-Support-Document .
The vendor-authored Evo manual describes Automatic and Graphical modes,
Track Pitch capture, Lines/Curves/Notes, and per-object Retune Speed. A hosted
generic parameter panel alone cannot be presumed to expose the graphical
editing model. APEX must either preserve the original plugin editor or build
and validate an independent graphical engine.
Manual copy reviewed:
https://www.manuallib.com/download/pdf11/ANTARES-AUTO-TUNE-EVO-USER-MANUAL.PDF .

Consequences: this reference is not an existing drop-in VST3 path. If the
actual plugin proves to be 32-bit, loading it from APEX x64 requires a
separate 32-bit host process and tested IPC/editor/state/transport/latency
handling, or a suitable existing bridge. Plugin bitness remains unverified.
Changing GUI or file extension cannot convert VST2 to VST3, x86 to x64,
or a Windows module to Android ARM64.

## Next required artifact and acceptance gates

Obtain the actual Evo plugin DLL from the user's existing installation
(the file that their DAW loads, not another installer). If there are multiple
DLLs, the user can provide the plugin directory to identify them. Inspect its
PE architecture, exports, version metadata, dependencies and license/runtime
requirements before choosing the integration implementation. Keep vendor
binaries and activation material out of GitHub.

Once the actual reference is available, either host the original with its
normal activation and editor, or generate paired PCM captures to guide APEX's
independent Tune Live core. Record exact version, settings, input hashes,
sample rate, callback sizes, reported latency and transport before claiming
matching behavior. Graphical Mode also needs capture/edit/save/reopen and
transport-sync tests; editor appearance alone cannot establish correctness.

Current status: installer analysis complete within these readers; plugin
extraction unresolved; native hosting unverified; automatic/graphical audio
unobserved; 1:1 sound and artifact-free/hardware latency certification pending.

## Preservation and local scope

Raw static reports and extraction diagnostics are in
`evidence/antares-evo-artifact-2026-12-01/`. Only this report and non-binary
evidence are committed. No production code was edited and no builds were
rerun for documentation-only additions. Concurrent unrelated worktree edits
in `AudioEngine.h` and `VST3EnumerationDiagnosticCore.h` were preserved and
excluded from this commit.
