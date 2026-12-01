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

Status: source-only discovery probe; not built or run on Windows, no DAW registration, no mobile APK or DSP port.
