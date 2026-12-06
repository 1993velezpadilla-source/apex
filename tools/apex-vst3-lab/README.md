# Apex VST3 Lab (native Windows host)

Certified-pattern VST3 console host used to execute **licensed** reference plugins
headlessly on the Lenovo Legion Go and capture real audio for DSP research.

Derived from the certified host on `tools/windows-audio-host-preflight`
(commit `571b128`), extended with offline render, parameter control, Goertzel THD
analysis and gain-recovery envelope analysis.

## Build

```powershell
cmake -S tools/apex-vst3-lab -B build-apex-vst3-lab -G "Visual Studio 18 2026" -A x64
cmake --build build-apex-vst3-lab --config Release --parallel 4
ctest --test-dir build-apex-vst3-lab -C Release --output-on-failure
```

JUCE 8.0.6 is fetched automatically by CMake.

## Usage

```
ApexVst3Lab --probe   <plugin.vst3>
ApexVst3Lab --capture <plugin.vst3> <outdir> [options]
ApexVst3Lab --fixture <plugin.vst3>
```

Options: `--rate`, `--block`, `--seconds`, `--signal sine|impulse|step|burst|recprobe|recgate`,
`--freq`, `--amp`, `--tone`, `--set "Name=normalizedValue"` (repeatable).

`recgate` is the attack/release signal: `-40 dB` probe for `0.5 s`, high-level tone for
`--tone` seconds, then `-40 dB` probe for the remaining `--seconds`.

`--capture` writes 24-bit WAVs (dry/wet), `parameters.txt` (after `--set` is applied), and a
`summary_*.txt` with RMS, wet/dry ratio, correlation, harmonic amplitudes h1..h10, THD (dB),
and — for `burst`/`recprobe` — a recovery envelope relative to a low-level probe.

## Safety / scope

- Only runs plugins the user is licensed for, in their normal VST3 form.
- Does not modify licenses, authorization, or proprietary binaries.
- WAV renders of commercial plugins are produced **locally only** and are not committed.
