# RESEARCH_LOG

## 2026-12-03 — Stage 115 (OpenCode, Lenovo Legion Go)

- Environment verified: Windows 11 Home x64 (10.0.26200), Visual Studio 18 2026 (MSVC 19.51),
  CMake 4.3.1, git 2.53, JUCE 8.0.6 fetched.
- iLok License Manager 5.10.0 present; `iloktool auths` reports 14 auth chains incl.
  `Teletronix LA-2A Leveler Collection` and `LA-2A Tube Compressor` (both Authorized).
- UA LA-2A Silver VST3 installed at
  `C:\Program Files\Common Files\VST3\uaudio_teletronix_la-2a_silver.vst3`
  (class `UADx LA-2A Silver Compressor`, v1.3.16).
- Built the certified host pattern (`tools/vst3-lab` → extended `tools/apex-vst3-lab`) locally
  against JUCE 8.0.6. Fixture self-test (CTest) 1/1 PASS.
- Headless discovery + instantiation of the real Silver plugin: PASS (2088 params, stereo).
- First real audio renders: PASS at 48 kHz and 44.1 kHz. Render 2.5 s offline in ~65 ms.
- Four priority experiments executed (bypass, coloration, 1 s recovery, 10 s recovery).
  Numbers recorded in `DSP_EVIDENCE.json` and `CURRENT_STATE.md`.
- REA Portable, Craft Anything Portable, Ghidra: NOT found anywhere on `C:\`, `E:\`, or user
  profile. Documented as blocker; nothing fabricated.
- Continuity docs + host source published to branch `research/stage115-la2a-silver-native-capture`.

### Notable findings
- `Mix=0` is a true bypass (RMS identical, THD ≈ −156 dB).
- Coloration at Peak Reduction Min / Gain 0.5: +14.51 dB, THD 0.23 % (−52.7 dB), stable across
  sample rates.
- Gain-release with low-level probe: fast early release, mild program dependence between 1 s
  and 10 s tones; within ~1 dB of final by 1–2 s.
- `Gain=0` mutes; `Peak Reduct=0`/`Gain` low display as `Min`.
