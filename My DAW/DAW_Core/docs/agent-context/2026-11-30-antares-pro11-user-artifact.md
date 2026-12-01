# Antares Pro 11 supplied installer: reference acquisition checkpoint

User-facing date: 2026-11-30 (America/Puerto_Rico). Analysis host: Linux x86-64.
User request: use the supplied commercial copy in APEX, provide an APEX-owned
control surface, and investigate sound/behavior equivalence for Tune Live.
Melodyne remains deferred.

## Result and immediate blocker

The supplied file is an Inno Setup installer, not a directly loadable VST3.
Its readable installation inventory declares `cf/VST3/Antares/Auto-Tune Pro.vst3`
(42.9 MiB), Auto-Key, AAX components, factory presets and supporting data.
The VST3 and other file payloads are marked **encrypted**. No extraction
password was supplied. The inventory was read without running the installer.
No password guessing, decryption bypass, activation changes, or target execution
was performed.

Required next input: the installer password, or the already installed VST3
module (plus its required supporting installation when runtime testing starts).
The next operator must not treat the presence of filenames as recovered code,
verified version/architecture, or observed DSP behavior.

## Artifact identity and actual REA use

- Uploaded filename: `Antares Auto-Tune Pro v11.0.0.exe`.
- Bytes: 92,729,737.
- SHA-256: `0b179109486e02dd80791d663054331ec7651545ea27052e9c9cb843f06d55b3`.
- Official REA project: https://github.com/morluto/rea .
- Repository inspected at `0b7f2229b52b02dd34b0f5e84819ef76e352171d`.
- Actual executed package: `rea-agents@7.0.0`, installed with lifecycle scripts
  disabled outside APEX. Used its CLI, without changing client configuration.
- Operations: `inspect-artifact`, `inspect-pe-certificates`,
  `inspect-native-exports`, `inspect-pe-imports`.
- Artifact evidence: `ev_5e5484b02950ff2b6fbf367422d026be033a23a4e832361788a1b22519724bcb`.
- Certificate evidence: `ev_480d821776ef515e1271fe061836a97bd07822808bce0c53bbf832bc69655d5c`.
- Export evidence: `ev_4409b6155de4e4028fc72ceab5ef2eb67af396838e30fd712d1e7b0181e404d4`.

REA observed a 32-bit x86 PE loader with export-directory name `SetupLdr.exe`;
it has no VST3 factory export. This describes the **installer**, not the
architecture of the encrypted plugin. The PE security directory is absent;
REA did not verify a signature or authenticity. Do not infer a crack, malware,
or the absence of every possible signing mechanism from that observation.
REA's generic artifact inventory covers root bytes only; the Inno member list
comes from the separately identified extractor below.

innoextract 1.9 could not parse the Inno 6.3.0 headers. Debian innoextract
1.13.0-1+b1, with private Boost 1.92 runtime libraries, successfully listed the
members and reported encryption. It did not extract or execute their contents.
The analysis tools were unpacked into scratch, not installed into APEX.

## APEX integration evidence (source inspection, not Antares runtime approval)

Inspected mobile source at `806301602a321a43a1c6976f730f2b38eba94fef`:

- `Source/PluginScanCore/PluginScanFormatsCore.h`: registers JUCE's VST3 format
  when `JUCE_PLUGINHOST_VST3` is enabled.
- `Source/PluginHostCore/PluginChainCore.h`: uses the guarded plugin creation
  path; existing host owns instance lifecycle and processing.
- `Source/PluginHostCore/PluginInstanceCore.h`: `openEditor` opens the vendor
  editor through `safelyCreateEditor`; existing controls, parameter listeners,
  state, bus negotiation and PDC belong to the hosted instance.
- `Source/PluginSafetyCore/PluginSehGuardCore.cpp`: guarded creation/editor
  calls; existing comments mention previous Antares EFX+ issues. Those comments
  are not proof that Pro 11 works, or fails, in this build.

Windows interoperability should use the original activated VST3 processor.
An APEX-owned parameter panel would control the plugin's exposed parameters;
parameter IDs, units, ranges and display conversion must be discovered from
the actual plugin, not guessed or copied from Tune Live indices. No Antares
GUI, binary, proprietary source, presets or activation material is committed.

A Windows plugin cannot run natively in the Android ARM64 build by changing
its GUI. Tune Live remains APEX's separate cross-platform implementation.
Any claim of equivalent sound requires paired input/output captures from an
activated reference under recorded settings. A GUI change establishes no
algorithm, licensing, or ownership equivalence.

## Validation and remaining unknowns

Retained static REA JSON and successful Inno inventory are in
`evidence/antares-pro11-artifact-2026-11-30/`.
No APEX production code was changed in this checkpoint; builds were not rerun
for these documentation/evidence additions.

Unresolved: encrypted plugin bytes, installation authenticity, plugin version
and architecture, VST3 class IDs/parameters, actual activation/runtime, native
APEX hosting, paired PCM behavior, perceptual artifacts and hardware latency.
No Antares audio was rendered and no 1:1 certification is claimed.

Continuation: obtain the missing input, inspect the actual plugin with REA,
then exercise the existing Windows VST3 host with normal activation. Keep
commercial binaries local. Preserve evidence in GitHub without bundling the
vendor software. After parameter discovery, implement the requested APEX
control surface and differential capture against Tune Live.
