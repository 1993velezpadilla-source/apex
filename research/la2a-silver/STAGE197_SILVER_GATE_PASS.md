# Stage197 - Silver gate pass and production promotion

Date: 2026-12-07

## Scope

Promoted the validated experimental opto model into
`My DAW/DAW_Core/Source/CompressorCore/ApexOptoLevelerCore.h`. No environment
variables are required by the production core. Vocal ABX remains pending until
authorized stems are available.

## Production changes

- Sidechain low-mid detection band: 80-320 Hz, +3.5 dB.
- Sidechain high-cut corner moved from 9 kHz to 24 kHz.
- Pre-color slope: `0.5 + 2.2 * max(0, drive - 0.375)`.
- Pre-color bias: `clamp(colorBiasBase * 11.23, 0, 0.50)`.
- Added quadratic-odd color term `0.020 * x * |x|`.
- Post-color bias suppression: `0.08 * (1 - 0.999 * smoothstep((outputEnv - 0.45) / 0.55))`.
- Level makeup coefficient reduced from `0.30` to `0.15`.
- Fixed output HF shelf: `+1.6 dB` at `12 kHz`.
- Level-gated output HF shelf: `+1.2 dB` at `8 kHz`, active above `outputEnv = 0.80`.
- PR25/CLASSIC release row: weights `0.25/0.20/0.25/0.30`, taus
  `0.008/0.030/0.120/0.875 s`.
- Memory-dependent release scale: `1 + 0.16 * smoothstep((memory - 0.07) / 0.08)`.
- Latency contract unchanged: `87/87/119` samples; zero-latency mode remains `0`.

## Silver comparison

Measurement method: REA native 48 kHz probes, PR25, Gain 14.5 dB, latency 0,
Silver JSON from `C:\APEX_WORK\rea-tools-evidence\rea-analysis-48000\silver`.

| Metric | BEFORE | AFTER |
|---|---:|---:|
| Response mean abs error | `0.318 dB` | `0.090 dB` |
| Response max abs error | `1.514 dB` | `0.432 dB` |
| H2 mean abs error | `20.894 dB` | `2.144 dB` |
| H2 max abs error | `41.131 dB` | `5.728 dB` |
| H3 mean abs error | `7.336 dB` | `0.665 dB` |
| H3 max abs error | `15.002 dB` | `0.930 dB` |
| Level ladder `-3 dBFS` error | `+0.490 dB` | `+0.076 dB` |
| Level ladder `-6 dBFS` error | `+0.280 dB` | `-0.017 dB` |
| Level ladder `-12 dBFS` error | `+0.008 dB` | `+0.266 dB` |
| Recovery 1 s release 50/63.2/90% | `106.20/209.54/1273.84 ms` | `56.56/135.72/1189.91 ms` |
| Recovery 10 s release 50/63.2/90% | `106.22/209.55/1273.84 ms` | `65.09/157.01/1379.13 ms` |

Silver targets:

- Recovery 1 s: `48.37/129.68/1218.46 ms`.
- Recovery 10 s: `63.10/161.71/1372.57 ms`.

## Gate results

- H3 error within 3 dB at all tested harmonic levels: PASS (`max 0.930 dB`).
- H2 improvement preserved: PASS (`mean 2.144 dB`, better than BEFORE).
- Response mean error below `0.1 dB`: PASS (`0.090 dB`).
- Response maximum error below `0.5 dB`: PASS (`0.432 dB`).
- `-3 dBFS` level-ladder error below `0.1 dB`: PASS (`+0.076 dB`).
- Zero-sample latency mode: PASS (`latencySamples() == 0`; impulse at sample 100).
- Realtime safety: PASS by inspection and standalone tests; no allocation, file
  I/O, locks, or GUI work added to `process()`.

## Additional validation matrix

`validate-core.exe` exercised:

- Sample rates: 44.1, 48, 96 kHz.
- Frequencies: 100, 250, 1000, 4000, 10000 Hz.
- Levels: -36, -18, -6 dBFS.
- Voicings: FAST, CLASSIC, SLOW.
- PR: 0, 25, 50, 75, 100.
- Gain: 0, 14.5, 29 dB.
- Compress and Limit.
- Stereo path and zero-latency impulse alignment.

Result: `failures=0`.

## Regression evidence

- `Tests/Standalone/ApexOptoLevelerCoreTests.cpp`: `11` suites PASS, exit `0`.
- `Scripts/test_repository_policy.ps1`: PASS, exit `0`.
- `Scripts/test_validate_test_evidence.ps1`: `6 passed, 0 failed`, exit `0`.
- `Scripts/build_apex.ps1 -Configuration Debug -Rebuild -Unsigned`: blocked before
  compilation by missing pinned Projucer
  `My DAW/Sdk setups/juce-8.0.12-windows/JUCE/Projucer.exe`.
- `Scripts/verify_dependencies.ps1`: blocked locally by endpoint protection
  (`ScriptContainedMaliciousContent`), matching the historical Stage116 note.

## Before/after evidence roots

Local temp workspaces used for this comparison:

- BEFORE: `C:\Users\1993v\AppData\Local\Temp\opencode\opto-exp\run-base\compare`
- AFTER: `C:\Users\1993v\AppData\Local\Temp\opencode\opto-exp\run-prod2\compare`
- Checkpoint settings: `C:\Users\1993v\AppData\Local\Temp\opencode\opto-exp\best-settings.txt`

These are not committed because they are generated REA analysis artifacts and
contain machine-local paths.
