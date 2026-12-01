# APEX Live Tune V2 — experimental host

This experiment preserves the existing APEX pitch-correction engine. It uses an independently written Win32 VST2 interoperability probe for a user-installed, legitimately authorized Auto-Tune Evo DLL. The DLL is not bundled, renamed, patched, or redistributed.

## Windows first milestone

From a Visual Studio developer environment with x86 C++ tools:

```powershell
cmake -S experiments/evo-lab -B build/evo-lab -A Win32
cmake --build build/evo-lab --config Release
& .\build\evo-lab\Release\evo_probe.exe "C:\path\to\Auto-Tune_Evo_VST.dll"
```

Use an absolute path to the installed plugin. Run outside the production DAW. The probe reports the actual exposed parameter names and initial delay; it does not process audio yet. A valid license and installed dependencies may be required.

## Product gates

- Windows: verify actual plugin initialization before implementing isolated x86 helper and x64 shared-memory audio/control transport.
- Custom APEX editor: map only verified exposed parameters; retain original authorization and vendor attribution.
- Real-time transport: no audio-thread waits, locks, allocations or file I/O. Measure bridge latency; define underrun and crash handling; compensate reported delay.
- Android ARM64: Windows x86 DLL is not a native Android library. Do not include or pretend to load it. Native Android availability requires an authorized compatible DSP build or independently developed DSP.
- Do not substitute any experimental engine silently for the production plugin.
- Verify impulse latency, 44.1/48 kHz, variable block sizes, bypass and parameter changes, state restoration, dropouts, and pitch-correction behavior before claiming quality.

Status: source-only offline IPC prototype; Windows compilation and execution not yet verified, no DAW registration, no mobile APK or DSP port.

## Offline cross-process test

Build Win32 and x64 separately. These commands exercise the isolated IPC prototype, not an APEX audio callback:

```powershell
cmake -S experiments/evo-lab -B build/evo-x86 -A Win32
cmake --build build/evo-x86 --config Release
cmake -S experiments/evo-lab -B build/evo-x64 -A x64
cmake --build build/evo-x64 --config Release
& .\build\evo-x64\Release\bridge_client.exe .\build\evo-x86\Release\evo_probe.exe --test
& .\build\evo-x64\Release\bridge_client.exe .\build\evo-x86\Release\evo_probe.exe "C:\path\to\Auto-Tune_Evo_VST.dll"
```

The first command uses a clearly marked transport-only half-gain fixture; the second calls the installed DLL's original processReplacing callback if initialization and authorization succeed. Both use 44.1 kHz, 256 frames. The polling round-trip metric is not real-time audio latency. No automatic correction quality, artifact-free behavior, parameter control, custom UI, or Android support has been certified.
